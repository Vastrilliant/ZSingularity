#import "ModularSkillScripts.dll.h"
#import "Hook.h"
#import "IL2CppIntrospection.h"
#import "ZTweakLog.h"

#import <dlfcn.h>
#include <string.h>

static const NSInteger kLSValueCount = 32;
static NSString * const kLSPrefix = @"Modular/";

typedef struct {
    bool hasValue;
    bool value;
} LSNullableBool;

typedef struct {
    void *unit;
    void *action;
    void *opponentAction;
    void *target;
    void *victim;
    void *killer;
    void *coin;
    int32_t timing;
    BOOL critical;
    BOOL fromSkill;
} LSContext;

typedef struct {
    int32_t values[32];
    BOOL stop;
} LSState;

static NSMutableDictionary<NSString *, NSNumber *> *gData;
static NSMutableDictionary<NSString *, NSNumber *> *gKeywords;
static NSMutableSet<NSString *> *gReported;
static NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSNumber *> *> *> *gBonuses;
static NSString *gCurrentScript;

#define LSTrace(fmt, ...) ZLog(@"[LetheScripts][trace] " fmt, ##__VA_ARGS__)

static void LSReportOnce(NSString *message) {
    if ([gReported containsObject:message]) return;
    [gReported addObject:message];
    ZLog(@"[LetheScripts] %@", message);
}

static void *LSClass(const char *name) {
    return [IL2CppBridge classNamed:name inNamespace:"" assemblyContains:"Assembly-CSharp"];
}

static void *LSInvoke(void *instance, const void *method, void **args) {
    if (!method) return NULL;
    void *exception = NULL;
    void *result = [IL2CppBridge invokeMethod:method onInstance:instance args:args outException:&exception];
    if (exception) {
        const char *name = [IL2CppBridge nameOfMethod:method];
        LSReportOnce([NSString stringWithFormat:@"%s threw an exception", name ?: "?"]);
        return NULL;
    }
    return result;
}

static void *LSCall(void *instance, const char *name, int argCount, void **args) {
    if (!instance) return NULL;
    const void *method = [IL2CppBridge methodOnClass:[IL2CppBridge classOfInstance:instance] name:name argCount:argCount];
    if (!method) {
        LSReportOnce([NSString stringWithFormat:@"method %s/%d not found", name, argCount]);
        return NULL;
    }
    return LSInvoke(instance, method, args);
}

static int32_t LSInt(void *boxed, int32_t fallback) {
    return boxed ? *(int32_t *)((uint8_t *)boxed + 0x10) : fallback;
}

static BOOL LSBool(void *boxed) {
    return boxed && *(uint8_t *)((uint8_t *)boxed + 0x10);
}

static void *LSField(void *instance, const char *name) {
    if (!instance) return NULL;
    int32_t offset = [IL2CppBridge fieldOffsetOnClass:[IL2CppBridge classOfInstance:instance] name:name];
    if (offset < 0) {
        LSReportOnce([NSString stringWithFormat:@"field %s not found", name]);
        return NULL;
    }
    return *(void **)((uint8_t *)instance + offset);
}

static NSArray<NSValue *> *LSList(void *list) {
    NSMutableArray<NSValue *> *items = [NSMutableArray array];
    int32_t count = LSInt(LSCall(list, "get_Count", 0, NULL), 0);
    for (int32_t i = 0; i < count; i++) {
        void *args[] = { &i };
        void *item = LSCall(list, "get_Item", 1, args);
        if (item) [items addObject:[NSValue valueWithPointer:item]];
    }
    return items;
}

static void *LSSingleton(const char *className) {
    void *klass = LSClass(className);
    return klass ? LSInvoke(NULL, [IL2CppBridge methodOnClass:klass name:"get_Instance" argCount:0], NULL) : NULL;
}

static BOOL LSEnumValue(const char *enumName, NSString *member, int32_t *outValue) {
    NSString *key = [NSString stringWithFormat:@"%s.%@", enumName, member];
    NSNumber *cached = gKeywords[key];
    if (cached) {
        *outValue = cached.intValue;
        return YES;
    }
    void *klass = LSClass(enumName);
    void *type = klass ? [IL2CppBridge reflectionTypeForClass:klass] : NULL;
    void *enumClass = [IL2CppBridge classNamed:"Enum" inNamespace:"System" assemblyContains:"mscorlib"];
    void *typeClass = [IL2CppBridge classNamed:"Type" inNamespace:"System" assemblyContains:"mscorlib"];
    const void *parse = [IL2CppBridge methodOnClass:enumClass name:"Parse" argCount:2 param0ClassIs:typeClass];
    if (!type || !parse) return NO;
    void *args[] = { type, [IL2CppBridge il2CppStringFromNSString:member] };
    void *exception = NULL;
    void *boxed = [IL2CppBridge invokeMethod:parse onInstance:NULL args:args outException:&exception];
    if (!boxed || exception) return NO;
    int32_t value = *(int32_t *)((uint8_t *)boxed + 0x10);
    gKeywords[key] = @(value);
    *outValue = value;
    return YES;
}

static void *LSUnitByID(int32_t unitID) {
    void *manager = LSSingleton("BattleObjectManager");
    void *args[] = { &unitID };
    return manager ? LSCall(manager, "GetModelByUnitID", 1, args) : NULL;
}

static void *LSTargetOfContext(const LSContext *context) {
    if (context->target) return context->target;
    if (context->opponentAction) return LSCall(context->opponentAction, "get_Model", 0, NULL);
    return context->action ? LSCall(context->action, "GetMainTarget", 0, NULL) : NULL;
}

static NSArray<NSValue *> *LSRandomUnits(NSString *part, const LSContext *context) {
    void *manager = LSSingleton("BattleObjectManager");
    if (!manager || !context->unit) return @[];
    int32_t own = LSInt(LSCall(context->unit, "get_Faction", 0, NULL), -1);
    BOOL enemies = [part containsString:@"Enemy"];
    BOOL allies = [part containsString:@"Ally"];

    NSMutableOrderedSet<NSNumber *> *factions = [NSMutableOrderedSet orderedSet];
    for (NSValue *value in LSList(LSCall(manager, "GetModelList", 0, NULL))) {
        int32_t faction = LSInt(LSCall(value.pointerValue, "get_Faction", 0, NULL), -1);
        if ((enemies && faction == own) || (allies && faction != own)) continue;
        [factions addObject:@(faction)];
    }

    NSMutableArray<NSValue *> *pool = [NSMutableArray array];
    for (NSNumber *number in factions) {
        int32_t faction = number.intValue;
        bool assistance = false;
        void *list = NULL;
        if ([part containsString:@"NoCores"] || [part containsString:@"NoParts"]) {
            void *args[] = { &faction, &assistance };
            list = LSCall(manager, [part containsString:@"NoCores"] ? "GetAliveListExceptAbnormalitySelf" : "GetAliveListExceptAbnormalityPart", 2, args);
        } else {
            void *args[] = { &assistance, &faction };
            list = LSCall(manager, "GetAliveList", 2, args);
        }
        [pool addObjectsFromArray:LSList(list)];
    }

    NSString *digits = [[part componentsSeparatedByCharactersInSet:NSCharacterSet.decimalDigitCharacterSet.invertedSet] componentsJoinedByString:@""];
    NSUInteger wanted = digits.length ? (NSUInteger)digits.integerValue : 1;
    NSMutableArray<NSValue *> *picked = [NSMutableArray array];
    while (pool.count && picked.count < wanted) {
        NSUInteger index = arc4random_uniform((uint32_t)pool.count);
        [picked addObject:pool[index]];
        [pool removeObjectAtIndex:index];
    }
    return picked;
}

static NSArray<NSValue *> *LSTargets(NSString *name, const LSContext *context) {
    NSMutableArray<NSValue *> *result = [NSMutableArray array];
    for (NSString *part in [name componentsSeparatedByString:@"+"]) {
        void *unit = NULL;
        if ([part isEqualToString:@"Self"] || [part isEqualToString:@"SelfCore"]) unit = context->unit;
        else if ([part isEqualToString:@"Target"] || [part isEqualToString:@"MainTarget"] || [part isEqualToString:@"TargetCore"]) unit = LSTargetOfContext(context);
        else if ([part isEqualToString:@"Victim"]) unit = context->victim;
        else if ([part isEqualToString:@"Killer"]) unit = context->killer;
        else if ([part hasPrefix:@"id"]) unit = LSUnitByID([part substringFromIndex:2].intValue);
        else if ([part isEqualToString:@"All"] || [part hasPrefix:@"inst"]) {
            void *manager = LSSingleton("BattleObjectManager");
            for (NSValue *value in LSList(LSCall(manager, "GetModelList", 0, NULL))) {
                if ([part hasPrefix:@"inst"] &&
                    LSInt(LSCall(value.pointerValue, "get_InstanceID", 0, NULL), -1) != [part substringFromIndex:4].intValue) continue;
                if (![result containsObject:value]) [result addObject:value];
            }
            continue;
        } else if ([part hasPrefix:@"Random"]) {
            for (NSValue *value in LSRandomUnits(part, context)) {
                if (![result containsObject:value]) [result addObject:value];
            }
            continue;
        } else if (![part isEqualToString:@"Null"]) {
            LSReportOnce([NSString stringWithFormat:@"unsupported target: %@", part]);
        }
        NSValue *value = unit ? [NSValue valueWithPointer:unit] : nil;
        if (value && ![result containsObject:value]) [result addObject:value];
    }
    return result;
}

static void *LSTarget(NSString *name, const LSContext *context) {
    return LSTargets(name, context).firstObject.pointerValue;
}

static NSArray<NSString *> *LSSplit(NSString *text, unichar separator) {
    NSMutableArray<NSString *> *parts = [NSMutableArray array];
    NSInteger depth = 0;
    NSUInteger start = 0;
    for (NSUInteger i = 0; i < text.length; i++) {
        unichar c = [text characterAtIndex:i];
        if (c == '(' || c == '{') depth++;
        else if (c == ')' || c == '}') depth--;
        else if (c == separator && depth == 0) {
            [parts addObject:[text substringWithRange:NSMakeRange(start, i - start)]];
            start = i + 1;
        }
    }
    [parts addObject:[text substringFromIndex:start]];
    return parts;
}

static BOOL LSParseCall(NSString *text, NSString **outName, NSArray<NSString *> **outArgs) {
    NSRange open = [text rangeOfString:@"("];
    if (open.location == NSNotFound) {
        *outName = text;
        *outArgs = @[];
        return YES;
    }
    if (![text hasSuffix:@")"]) return NO;
    *outName = [text substringToIndex:open.location];
    NSString *inner = [text substringWithRange:NSMakeRange(NSMaxRange(open), text.length - NSMaxRange(open) - 1)];
    *outArgs = inner.length ? LSSplit(inner, ',') : @[];
    return YES;
}

static int32_t LSAcquire(NSString *text, const LSContext *context, LSState *state);

static int32_t LSNumber(NSString *text, const LSContext *context, LSState *state) {
    if (!text.length) return 0;
    if ([text hasPrefix:@"-"]) return -LSNumber([text substringFromIndex:1], context, state);

    static NSCharacterSet *operators;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        operators = [NSCharacterSet characterSetWithCharactersInString:@"+-*%!\u00a1?"];
    });

    NSUInteger start = 0;
    NSInteger depth = 0;
    unichar pending = 0;
    double total = 0;
    BOOL math = NO;
    for (NSUInteger i = 0; i <= text.length; i++) {
        unichar c = i < text.length ? [text characterAtIndex:i] : 0;
        if (c == '(' || c == '{') depth++;
        else if (c == ')' || c == '}') depth--;
        BOOL split = i == text.length || (depth == 0 && i > start && [operators characterIsMember:c]);
        if (!split) continue;
        if (i == text.length && !math) break;
        math = YES;
        double operand = LSNumber([text substringWithRange:NSMakeRange(start, i - start)], context, state);
        switch (pending) {
            case 0: total = operand; break;
            case '+': total += operand; break;
            case '-': total -= operand; break;
            case '*': total *= operand; break;
            case '%': total = operand ? total / operand : 0; break;
            case '!': total = MIN(total, operand); break;
            case 0xa1: total = MAX(total, operand); break;
            case '?': total = operand ? fmod(total, operand) : 0; break;
        }
        pending = c;
        start = i + 1;
    }
    if (math) return (int32_t)total;

    if ([text hasPrefix:@"VALUE_"]) {
        NSInteger index = [text substringFromIndex:6].integerValue;
        return index >= 0 && index < kLSValueCount ? state->values[index] : 0;
    }
    if ([text rangeOfString:@"{"].location != NSNotFound) {
        NSString *call = [[text stringByReplacingOccurrencesOfString:@"{" withString:@"("]
                          stringByReplacingOccurrencesOfString:@"}" withString:@")"];
        return LSAcquire(call, context, state);
    }
    NSScanner *scanner = [NSScanner scannerWithString:text];
    int value = 0;
    if ([scanner scanInt:&value] && scanner.isAtEnd) return value;
    return LSAcquire(text, context, state);
}

static int32_t LSBuffCount(void *unit, int32_t keyword, BOOL mainOnly, const char *method) {
    void *klass = [IL2CppBridge classOfInstance:unit];
    const void *info = [IL2CppBridge methodOnClass:klass name:method argCount:2 param0ClassIs:LSClass("BUFF_UNIQUE_KEYWORD")];
    bool flag = mainOnly;
    void *args[] = { &keyword, &flag };
    return LSInt(LSInvoke(unit, info, args), 0);
}

static int32_t LSHpValue(void *unit, NSString *mode) {
    int32_t hp = LSInt(LSCall(unit, "get_Hp", 0, NULL), 0);
    int32_t maxHp = LSInt(LSCall(unit, "get_MaxHp", 0, NULL), 0);
    int32_t percent = maxHp > 0 ? (int32_t)floor((float)hp / (float)maxHp * 100.0) : 0;
    if ([mode isEqualToString:@"%"]) return percent;
    if ([mode isEqualToString:@"max"]) return maxHp;
    if ([mode isEqualToString:@"missing"]) return maxHp - hp;
    if ([mode isEqualToString:@"missing%"]) return 100 - percent;
    return hp;
}

static NSString *LSBonusOwner(const void *owner) {
    return [NSString stringWithFormat:@"%p", owner];
}

static void LSSetBonus(const LSContext *context, NSString *kind, int32_t amount) {
    void *owner = context->action ?: context->unit;
    if (!owner || !gCurrentScript) return;
    NSString *key = LSBonusOwner(owner);
    NSMutableDictionary *scripts = gBonuses[key];
    if (!scripts) gBonuses[key] = scripts = [NSMutableDictionary dictionary];
    NSMutableDictionary *values = scripts[gCurrentScript];
    if (!values) scripts[gCurrentScript] = values = [NSMutableDictionary dictionary];
    values[kind] = @(amount);
}

static int32_t LSBonus(const void *unit, const void *action, NSString *kind, const void *coin) {
    if (!gBonuses.count) return 0;
    @autoreleasepool {
        NSString *coinKind = coin ? [NSString stringWithFormat:@"%@@%p", kind, coin] : nil;
        int32_t total = 0;
        const void *owners[] = { unit, action };
        for (size_t i = 0; i < 2; i++) {
            if (!owners[i]) continue;
            for (NSDictionary *values in gBonuses[LSBonusOwner(owners[i])].allValues) {
                total += [values[kind] intValue];
                if (coinKind) total += [values[coinKind] intValue];
            }
        }
        return total;
    }
}

static void LSScale(int32_t amount, NSInteger index, const LSContext *context) {
    if (index < 0) {
        LSSetBonus(context, @"scale", amount);
        return;
    }
    void *skill = LSCall(context->action, "get_Skill", 0, NULL);
    NSArray<NSValue *> *coins = LSList(LSCall(skill, "get_CoinList", 0, NULL));
    if ((NSUInteger)index >= coins.count) return;
    LSSetBonus(context, [NSString stringWithFormat:@"scale@%p", coins[index].pointerValue], amount);
}

static void *LSNewObject(const char *className, int argCount, void **args) {
    void *klass = LSClass(className);
    const void *constructor = klass ? [IL2CppBridge methodOnClass:klass name:".ctor" argCount:argCount] : NULL;
    void *object = constructor ? [IL2CppBridge newObjectForClass:klass] : NULL;
    if (!object) return NULL;
    void *exception = NULL;
    [IL2CppBridge invokeMethod:constructor onInstance:object args:args outException:&exception];
    if (exception) {
        LSReportOnce([NSString stringWithFormat:@"%s constructor threw an exception", className]);
        return NULL;
    }
    return object;
}

static int32_t LSSkillIDForToken(void *unit, NSString *token, const LSContext *context, LSState *state) {
    BOOL tier = [token hasPrefix:@"S"];
    BOOL defense = [token hasPrefix:@"D"];
    if (!tier && !defense) return LSNumber(token, context, state);
    int32_t number = token.length > 1 ? [token substringWithRange:NSMakeRange(1, 1)].intValue : 0;
    void *list = NULL;
    if (tier) {
        if (number <= 0) return -1;
        void *args[] = { &number };
        list = LSCall(unit, "GetSkillIdByTier", 1, args);
    } else {
        list = LSCall(unit, "GetDefenseSkillIDList", 0, NULL);
    }
    int32_t count = LSInt(LSCall(list, "get_Count", 0, NULL), 0);
    int32_t index = tier ? 0 : MIN(MAX(number - 1, 0), count - 1);
    if (count <= 0) return -1;
    void *args[] = { &index };
    return LSInt(LSCall(list, "get_Item", 1, args), -1);
}

static void LSSkillSend(NSArray<NSString *> *args, const LSContext *context, LSState *state) {
    void *caster = LSTarget(args[0], context);
    if (!caster) {
        LSTrace(@"abort: caster %@ not found", args[0]);
        return;
    }
    if (LSBool(LSCall(caster, "IsDead", 0, NULL))) {
        LSTrace(@"abort: caster %@ is dead", args[0]);
        return;
    }
    if (!LSBool(LSCall(caster, "IsActionable", 0, NULL))) {
        LSTrace(@"abort: caster %@ is not actionable", args[0]);
        return;
    }
    int32_t skillID = LSSkillIDForToken(caster, args[2], context, state);
    if (skillID < 0 || state->stop) {
        LSTrace(@"abort: skill token %@ resolved to %d, stop=%d", args[2], skillID, state->stop);
        return;
    }

    NSMutableArray<NSValue *> *targets = [NSMutableArray array];
    for (NSValue *value in LSTargets(args[1], context)) {
        if (LSBool(LSCall(value.pointerValue, "IsDead", 0, NULL))) continue;
        NSArray<NSValue *> *slots = LSList(LSCall(value.pointerValue, "GetSinActionList", 0, NULL));
        if (slots.count) [targets addObject:slots.firstObject];
    }
    if (!targets.count) {
        LSTrace(@"abort: no living target with a sin slot for %@", args[1]);
        return;
    }

    void *slot = LSCall(caster, "AddNewSinActionModel", 0, NULL);
    if (!slot) {
        LSTrace(@"abort: AddNewSinActionModel returned null");
        return;
    }
    bool overwritten = false;
    void *sinArgs[] = { &skillID, caster, slot, &overwritten };
    void *sin = LSNewObject("UnitSinModel", 4, sinArgs);
    if (!sin) {
        LSTrace(@"abort: UnitSinModel creation failed for %d", skillID);
        return;
    }
    int32_t commander = -1;
    void *actionArgs[] = { sin, caster, slot, &commander, NULL };
    void *action = LSNewObject("BattleActionModel", 5, actionArgs);
    if (!action) {
        LSTrace(@"abort: BattleActionModel creation failed for %d", skillID);
        return;
    }
    if (!LSCall(action, "get_Skill", 0, NULL)) LSTrace(@"warning: action for %d has no skill model", skillID);

    BOOL late = args.count > 4 && [args[4] isEqualToString:@"late"];
    if (args.count > 3 && [args[3] isEqualToString:@"def"]) {
        bool first = !late;
        void *defenseArgs[] = { action, &first };
        LSCall(caster, "CutInDefenseActionForcely", 2, defenseArgs);
        LSTrace(@"queued defense skill %d", skillID);
        return;
    }

    int32_t targetType = 4;
    int32_t insertType = late ? 1 : 0;
    void *cutInArgs[] = { action, &targetType, &insertType };
    LSCall(caster, "CutInAction", 3, cutInArgs);
    LSCall(action, "ResetAllTargetData", 0, NULL);

    bool canDuel = false;
    bool enemyOnly = false;
    int32_t randomType = 2;
    void *targetArgs[] = { &canDuel, &enemyOnly, &randomType };
    LSCall(action, "SetTargetAfterBattleStart_CutIn", 3, targetArgs);

    bool forcibly = true;
    void *mainArgs[] = { targets.firstObject.pointerValue, NULL, &forcibly };
    LSCall(action, "ChangeMainTargetSinAction", 3, mainArgs);

    void *targetSet = LSCall(LSField(action, "_targetDataDetail"), "GetCurrentTargetSet", 0, NULL);
    void *subTargets = LSField(targetSet, "_subTargetList");
    LSTrace(@"queued skill %d, targets=%lu, mainTarget=%p, targetSet=%p, subTargets=%p",
            skillID, (unsigned long)targets.count, LSCall(action, "GetMainTarget", 0, NULL), targetSet, subTargets);
    if (!subTargets) return;
    LSCall(subTargets, "Clear", 0, NULL);
    NSInteger limit = MIN((NSInteger)targets.count - 1, (NSInteger)LSInt(LSCall(action, "GetAttackWeight", 0, NULL), 1) - 1);
    for (NSInteger i = 0; i < limit; i++) {
        void *dataArgs[] = { targets[i + 1].pointerValue };
        void *data = LSNewObject("TargetSinActionData", 1, dataArgs);
        if (!data) continue;
        void *addArgs[] = { data };
        LSCall(subTargets, "Add", 1, addArgs);
    }
}

static int32_t LSAcquire(NSString *text, const LSContext *context, LSState *state) {
    NSString *name = nil;
    NSArray<NSString *> *args = nil;
    if (!LSParseCall(text, &name, &args)) {
        state->stop = YES;
        LSReportOnce([NSString stringWithFormat:@"cannot parse: %@", text]);
        return 0;
    }

    if (([name isEqualToString:@"getspeed"] || [name isEqualToString:@"speedcheck"]) && args.count >= 1) {
        void *unit = LSTarget(args[0], context);
        return unit ? LSInt(LSCall(unit, "GetIntegerOfOriginSpeed", 0, NULL), 0) : 0;
    }
    if ([name isEqualToString:@"hpcheck"] && args.count >= 2) {
        NSArray<NSValue *> *units = LSTargets(args[0], context);
        if (!units.count) return -1;
        int32_t total = 0;
        for (NSValue *value in units) total += LSHpValue(value.pointerValue, args[1]);
        return total;
    }
    if ([name isEqualToString:@"mpcheck"] && args.count >= 1) {
        void *unit = LSTarget(args[0], context);
        return unit ? LSInt(LSCall(unit, "get_Mp", 0, NULL), 0) : -1;
    }
    if ([name isEqualToString:@"random"] && args.count >= 2) {
        int32_t low = LSNumber(args[0], context, state);
        int32_t high = LSNumber(args[1], context, state);
        return high >= low ? low + (int32_t)arc4random_uniform((uint32_t)(high - low + 1)) : low;
    }
    if ([name isEqualToString:@"getround"] || [name isEqualToString:@"round"]) {
        return LSInt(LSCall(LSSingleton("StageController"), "GetCurrentRound", 0, NULL), 0);
    }
    if ([name isEqualToString:@"getbuff"] && args.count >= 3) {
        int32_t keyword = 0;
        if (!LSEnumValue("BUFF_UNIQUE_KEYWORD", args[1], &keyword)) {
            LSReportOnce([NSString stringWithFormat:@"unknown buff keyword: %@", args[1]]);
            return 0;
        }
        BOOL mainOnly = args.count > 3 && [args[3] isEqualToString:@"main"];
        int32_t total = 0;
        for (NSValue *value in LSTargets(args[0], context)) {
            int32_t stack = LSBuffCount(value.pointerValue, keyword, mainOnly, "GetActivatedBuffStack");
            int32_t turn = LSBuffCount(value.pointerValue, keyword, mainOnly, "GetActivatedBuffTurn");
            if ([args[2] isEqualToString:@"turn"]) total += turn;
            else if ([args[2] isEqualToString:@"+"]) total += stack + turn;
            else if ([args[2] isEqualToString:@"*"]) total += stack * turn;
            else total += stack;
        }
        return total;
    }
    if ([name isEqualToString:@"getskillrank"] && args.count >= 1) {
        void *action = [args[0] isEqualToString:@"Target"] ? context->opponentAction : context->action;
        void *skill = LSCall(action, "get_Skill", 0, NULL);
        return skill ? LSInt(LSCall(skill, "GetSkillTier", 0, NULL), -1) : -1;
    }
    if ([name isEqualToString:@"getunitstate"] && args.count >= 1) {
        void *unit = LSTarget(args[0], context);
        if (!unit) return -1;
        BOOL dead = LSBool(LSCall(unit, "IsDead", 0, NULL));
        if (args.count > 1) return dead ? -1 : 1;
        return dead ? 0 : 1;
    }
    if ([name isEqualToString:@"areallies"] && args.count >= 2) {
        void *first = LSTarget(args[0], context);
        void *second = LSTarget(args[1], context);
        if (!first || !second) return -1;
        return LSInt(LSCall(first, "get_Faction", 0, NULL), -1) == LSInt(LSCall(second, "get_Faction", 0, NULL), -2);
    }
    if ([name isEqualToString:@"getdata"] && args.count >= 2) {
        void *unit = LSTarget(args[0], context);
        if (!unit) return -1;
        return gData[[NSString stringWithFormat:@"%p:%d", unit, LSNumber(args[1], context, state)]].intValue;
    }

    state->stop = YES;
    LSReportOnce([NSString stringWithFormat:@"unsupported value: %@", name]);
    return 0;
}

static BOOL LSCondition(NSArray<NSString *> *args, const LSContext *context, LSState *state) {
    NSString *mode = @"AND";
    NSUInteger index = 0;
    if (args.count && [@[@"AND", @"OR", @"XOR"] containsObject:args[0]]) {
        mode = args[0];
        index = 1;
    }
    NSUInteger total = 0;
    NSUInteger passed = 0;
    NSCharacterSet *comparators = [NSCharacterSet characterSetWithCharactersInString:@"<>="];
    for (; index < args.count; index++) {
        NSString *condition = args[index];
        NSRange found = [condition rangeOfCharacterFromSet:comparators];
        if (found.location == NSNotFound) continue;
        int32_t left = LSNumber([condition substringToIndex:found.location], context, state);
        int32_t right = LSNumber([condition substringFromIndex:NSMaxRange(found)], context, state);
        unichar symbol = [condition characterAtIndex:found.location];
        total++;
        if (symbol == '<' ? left < right : (symbol == '>' ? left > right : left == right)) passed++;
    }
    if ([mode isEqualToString:@"OR"]) return passed > 0;
    if ([mode isEqualToString:@"XOR"]) return passed % 2 == 1;
    return passed == total;
}

static void LSApplyBuff(void *unit, int32_t keyword, int32_t stack, int32_t turn, int32_t activeRound, const LSContext *context) {
    int32_t timing = context->timing;
    void *klass = [IL2CppBridge classOfInstance:unit];
    if (stack < 0) {
        int32_t amount = -stack;
        int32_t round = 0;
        void *args[] = { &keyword, &amount, &timing, &round };
        LSCall(unit, "LoseBuffStack", 4, args);
        stack = 0;
    }
    if (turn < 0) {
        int32_t amount = -turn;
        void *args[] = { &keyword, &amount, &timing };
        LSCall(unit, "LoseBuffTurn", 3, args);
        turn = 0;
    }
    if (!stack && !turn) return;

    int32_t source = 0;
    LSEnumValue("ABILITY_SOURCE_TYPE", context->fromSkill ? @"SKILL" : @"PASSIVE", &source);
    int32_t addedKeyword = 0, addedStack = 0, addedTurn = 0;
    void *args[] = { &keyword, &stack, &turn, &activeRound, &source, &timing, context->action, &addedKeyword, &addedStack, &addedTurn };
    LSInvoke(unit, [IL2CppBridge methodOnClass:klass name:"TryAddBuff_NonGiver" argCount:10], args);
}

static void LSConsequence(NSString *text, const LSContext *context, LSState *state) {
    NSString *name = nil;
    NSArray<NSString *> *args = nil;
    if (!LSParseCall(text, &name, &args)) {
        LSReportOnce([NSString stringWithFormat:@"cannot parse: %@", text]);
        return;
    }

    if ([name isEqualToString:@"log"]) {
        NSString *value = args.count > 1 ? [NSString stringWithFormat:@": %d", LSNumber(args[1], context, state)] : @"";
        ZLog(@"[LetheScripts] log %@%@", args.firstObject ?: @"", value);
        return;
    }
    if (([name isEqualToString:@"buf"] || [name isEqualToString:@"buff"]) && args.count >= 5) {
        int32_t keyword = 0;
        if (!LSEnumValue("BUFF_UNIQUE_KEYWORD", args[1], &keyword)) {
            LSReportOnce([NSString stringWithFormat:@"unknown buff keyword: %@", args[1]]);
            return;
        }
        int32_t stack = LSNumber(args[2], context, state);
        int32_t turn = LSNumber(args[3], context, state);
        int32_t activeRound = LSNumber(args[4], context, state);
        if (state->stop) return;
        for (NSValue *value in LSTargets(args[0], context)) {
            LSApplyBuff(value.pointerValue, keyword, stack, turn, activeRound, context);
        }
        return;
    }
    if ([name isEqualToString:@"scale"] && args.count >= 1) {
        if ([@[@"ADD", @"SUB", @"MUL"] containsObject:args[0]]) {
            LSReportOnce(@"unsupported action: scale operator change");
            return;
        }
        int32_t amount = LSNumber(args[0], context, state);
        NSInteger index = args.count > 1 ? LSNumber(args[1], context, state) : -1;
        if (state->stop || (index >= 0 && !context->action)) return;
        LSScale(amount, index, context);
        return;
    }
    if ([@[@"base", @"final", @"clash", @"dmgadd", @"dmgmult"] containsObject:name] && args.count >= 1) {
        int32_t amount = LSNumber(args[0], context, state);
        if (!state->stop) LSSetBonus(context, name, amount);
        return;
    }
    if ([name isEqualToString:@"skillsend"] && args.count >= 3) {
        LSSkillSend(args, context, state);
        return;
    }
    if ([name isEqualToString:@"setdata"] && args.count >= 3) {
        int32_t dataID = LSNumber(args[1], context, state);
        int32_t value = LSNumber(args[2], context, state);
        if (state->stop) return;
        for (NSValue *unit in LSTargets(args[0], context)) {
            gData[[NSString stringWithFormat:@"%p:%d", unit.pointerValue, dataID]] = @(value);
        }
        return;
    }
    LSReportOnce([NSString stringWithFormat:@"unsupported action: %@", name]);
}

static NSString *LSTimingName(NSString *name) {
    static NSDictionary<NSString *, NSString *> *aliases;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        aliases = @{@"OSA": @"OnSucceedAttack", @"WH": @"WhenHit"};
    });
    return aliases[name] ?: name;
}

static void LSRunScript(NSString *script, NSString *timing, const LSContext *context) {
    if (![script hasPrefix:kLSPrefix]) return;
    NSString *body = [[[script substringFromIndex:kLSPrefix.length]
                       componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]
                      componentsJoinedByString:@""];
    NSArray<NSString *> *batches = LSSplit(body, '/');

    NSString *declared = nil;
    NSString *flags = @"";
    for (NSString *batch in batches) {
        if (![batch hasPrefix:@"TIMING:"]) continue;
        declared = [batch substringFromIndex:7];
        NSRange open = [declared rangeOfString:@"("];
        if (open.location != NSNotFound) {
            flags = [declared substringFromIndex:open.location];
            declared = [declared substringToIndex:open.location];
        }
    }
    if (![LSTimingName(declared) isEqualToString:timing]) return;

    if (context->coin) {
        if ([flags containsString:@"Head"] && !LSBool(LSCall(context->coin, "IsHead", 0, NULL))) return;
        if ([flags containsString:@"Tail"] && !LSBool(LSCall(context->coin, "IsTail", 0, NULL))) return;
    }
    if ([flags containsString:@"NoCrit"]) {
        if (context->critical) return;
    } else if ([flags containsString:@"Crit"] && !context->critical) {
        return;
    }

    LSReportOnce([NSString stringWithFormat:@"running %@ script", timing]);
    LSState state = {0};
    NSString *previousScript = gCurrentScript;
    gCurrentScript = script;
    BOOL traced = [script containsString:@"skillsend("];
    if (traced) LSTrace(@"%@ script matched, unit=%p", timing, context->unit);
    for (NSString *batch in batches) {
        if (!batch.length || [batch hasPrefix:@"TIMING:"]) continue;
        NSInteger pending = -1;
        for (NSString *step in LSSplit(batch, ':')) {
            if (pending >= 0) {
                int32_t value = LSAcquire(step, context, &state);
                if (pending < kLSValueCount) state.values[pending] = value;
                pending = -1;
            } else if ([step hasPrefix:@"VALUE_"]) {
                pending = [step substringFromIndex:6].integerValue;
            } else if ([step hasPrefix:@"IF"] || [step hasPrefix:@"CONTINUEIF"] || [step hasPrefix:@"STOPIF"]) {
                NSString *name = nil;
                NSArray<NSString *> *args = nil;
                if (!LSParseCall(step, &name, &args)) {
                    state.stop = YES;
                    break;
                }
                BOOL met = LSCondition(args, context, &state);
                if ([name hasSuffix:@"NOT"]) met = !met;
                if (!met) {
                    if (traced) LSTrace(@"blocked at %@, values 0=%d 1=%d 2=%d 4=%d 5=%d", step,
                                        state.values[0], state.values[1], state.values[2], state.values[4], state.values[5]);
                    if (![name hasPrefix:@"IF"]) state.stop = YES;
                    break;
                }
            } else {
                LSConsequence(step, context, &state);
            }
            if (state.stop) {
                if (traced) LSTrace(@"script stopped at %@", step);
                break;
            }
        }
        if (state.stop) break;
    }
    gCurrentScript = previousScript;
}

static NSArray<NSString *> *LSPassiveScripts(void *unit) {
    NSMutableArray<NSString *> *scripts = [NSMutableArray array];
    void *detail = LSField(unit, "_passiveDetail");
    for (NSValue *passive in LSList(LSCall(detail, "get_PassiveList", 0, NULL))) {
        void *info = LSCall(passive.pointerValue, "get_ClassInfo", 0, NULL);
        for (NSValue *entry in LSList(LSField(info, "requireIDList"))) {
            NSString *script = [IL2CppBridge nsStringFromIl2CppString:entry.pointerValue];
            if ([script hasPrefix:kLSPrefix]) [scripts addObject:script];
        }
    }
    return scripts;
}

static NSArray<NSString *> *LSSkillScripts(void *action) {
    NSMutableArray<NSString *> *scripts = [NSMutableArray array];
    void *skill = LSCall(action, "get_Skill", 0, NULL);
    void *data = LSCall(skill, "get_skillData", 0, NULL);
    for (NSValue *ability in LSList(LSField(data, "abilityScriptList"))) {
        void *name = LSCall(ability.pointerValue, "get_ScriptName", 0, NULL);
        NSString *script = name ? [IL2CppBridge nsStringFromIl2CppString:name] : nil;
        if ([script hasPrefix:kLSPrefix]) [scripts addObject:script];
    }
    return scripts;
}

static void LSDispatch(NSString *timing, LSContext context) {
    @autoreleasepool {
        if (!context.unit) return;
        if ([timing isEqualToString:@"EndSkill"]) {
            void *skill = LSCall(context.action, "get_Skill", 0, NULL);
            LSTrace(@"EndSkill unit=%p skill=%d passiveScripts=%lu skillScripts=%lu", context.unit,
                    LSInt(LSCall(skill, "GetID", 0, NULL), -1),
                    (unsigned long)LSPassiveScripts(context.unit).count,
                    (unsigned long)(context.action ? LSSkillScripts(context.action).count : 0));
        }
        for (NSString *script in LSPassiveScripts(context.unit)) LSRunScript(script, timing, &context);
        if (!context.action) return;
        context.fromSkill = YES;
        for (NSString *script in LSSkillScripts(context.action)) LSRunScript(script, timing, &context);
    }
}

#define LS_ORIGINAL(type) ((type)*(void * const *)method)

static void LSStageStart(void *self, int32_t timing, const void *method) {
    [gBonuses removeAllObjects];
    NSString *prefix = [NSString stringWithFormat:@"%p:", self];
    for (NSString *key in gData.allKeys) {
        if ([key hasPrefix:prefix]) [gData removeObjectForKey:key];
    }
    LS_ORIGINAL(void (*)(void *, int32_t, const void *))(self, timing, method);
}

static void LSRoundStart(void *self, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, int32_t, const void *))(self, timing, method);
    LSDispatch(@"RoundStart", (LSContext){.unit = self, .timing = timing});
}

static void LSStartBattle(void *self, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, int32_t, const void *))(self, timing, method);
    LSDispatch(@"StartBattle", (LSContext){.unit = self, .timing = timing});
}

static void LSEndBattle(void *self, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, int32_t, const void *))(self, timing, method);
    LSDispatch(@"EndBattle", (LSContext){.unit = self, .timing = timing});
    @autoreleasepool {
        [gBonuses removeObjectForKey:LSBonusOwner(self)];
    }
}

static void LSEndSkill(void *self, void *action, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, int32_t, const void *))(self, action, timing, method);
    LSDispatch(@"EndSkill", (LSContext){.unit = self, .action = action, .timing = timing});
    @autoreleasepool {
        [gBonuses removeObjectForKey:LSBonusOwner(action)];
    }
}

static void LSBeforeAttack(void *self, void *action, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, int32_t, const void *))(self, action, timing, method);
    LSDispatch(@"BeforeAttack", (LSContext){.unit = self, .action = action, .timing = timing});
}

static void LSWhenUse(void *self, void *action, bool duelExpected, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, bool, int32_t, const void *))(self, action, duelExpected, timing, method);
    LSDispatch(@"WhenUse", (LSContext){.unit = self, .action = action, .timing = timing});
}

static void LSStartDuel(void *self, void *action, void *opponent, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, void *, int32_t, const void *))(self, action, opponent, timing, method);
    LSDispatch(@"StartDuel", (LSContext){.unit = self, .action = action, .opponentAction = opponent, .timing = timing});
}

static void LSWinDuel(void *self, void *action, void *opponent, int32_t count, int32_t coins, int32_t opponentCoins, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, void *, int32_t, int32_t, int32_t, int32_t, const void *))(self, action, opponent, count, coins, opponentCoins, timing, method);
    LSDispatch(@"WinDuel", (LSContext){.unit = self, .action = action, .opponentAction = opponent, .timing = timing});
}

static void LSDefeatDuel(void *self, void *action, void *opponent, int32_t count, int32_t coins, int32_t opponentCoins, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, void *, int32_t, int32_t, int32_t, int32_t, const void *))(self, action, opponent, count, coins, opponentCoins, timing, method);
    LSDispatch(@"DefeatDuel", (LSContext){.unit = self, .action = action, .opponentAction = opponent, .timing = timing});
}

static void LSSucceedAttack(void *self, void *action, void *coin, void *target, int32_t finalDamage, int32_t realDamage, int32_t hpDamage,
                            bool critical, LSNullableBool wonDuel, int32_t timing, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, void *, void *, int32_t, int32_t, int32_t, bool, LSNullableBool, int32_t, const void *))
        (self, action, coin, target, finalDamage, realDamage, hpDamage, critical, wonDuel, timing, method);
    LSDispatch(@"OnSucceedAttack", (LSContext){.unit = self, .action = action, .coin = coin, .target = target, .critical = critical, .timing = timing});
}

static void LSWhenHit(void *self, void *action, void *coin, int32_t realDamage, int32_t hpDamage, int32_t timing, bool critical, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, void *, int32_t, int32_t, int32_t, bool, const void *))(self, action, coin, realDamage, hpDamage, timing, critical, method);
    @autoreleasepool {
        LSDispatch(@"WhenHit", (LSContext){.unit = self, .target = action ? LSCall(action, "get_Model", 0, NULL) : NULL, .critical = critical, .timing = timing});
    }
}

static void LSOnDie(void *self, void *killer, void *action, int32_t timing, int32_t source, int32_t keyword, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, void *, int32_t, int32_t, int32_t, const void *))(self, killer, action, timing, source, keyword, method);
    LSDispatch(@"OnDie", (LSContext){.unit = self, .killer = killer, .victim = self, .timing = timing});
}

static void LSEnemyKill(void *self, void *action, void *coin, void *target, int32_t source, int32_t timing, void *killer, const void *method) {
    LS_ORIGINAL(void (*)(void *, void *, void *, void *, int32_t, int32_t, void *, const void *))(self, action, coin, target, source, timing, killer, method);
    LSDispatch(@"EnemyKill", (LSContext){.unit = self, .action = action, .victim = target, .killer = killer, .target = target, .timing = timing});
}

static int32_t LSSkillPower(void *self, void *action, int32_t rollType, int32_t timing, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, int32_t, int32_t, const void *))(self, action, rollType, timing, method)
        + LSBonus(self, action, @"base", NULL);
}

static int32_t LSExpectedSkillPower(void *self, void *action, int32_t rollType, void *targetSin, void *previous, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, int32_t, void *, void *, const void *))(self, action, rollType, targetSin, previous, method)
        + LSBonus(self, action, @"base", NULL);
}

static int32_t LSPowerResult(void *self, void *action, int32_t timing, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, int32_t, const void *))(self, action, timing, method)
        + LSBonus(self, action, @"final", NULL);
}

static int32_t LSExpectedPowerResult(void *self, void *action, void *previous, void *targetSin, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, void *, void *, const void *))(self, action, previous, targetSin, method)
        + LSBonus(self, action, @"final", NULL);
}

static int32_t LSParrying(void *self, void *action, int32_t actorResult, void *opponent, int32_t opponentResult, int32_t count, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, int32_t, void *, int32_t, int32_t, const void *))(self, action, actorResult, opponent, opponentResult, count, method)
        + LSBonus(self, action, @"clash", NULL);
}

static int32_t LSExpectedParrying(void *self, void *action, int32_t actorResult, void *opponent, int32_t opponentResult, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, int32_t, void *, int32_t, const void *))(self, action, actorResult, opponent, opponentResult, method)
        + LSBonus(self, action, @"clash", NULL);
}

static int32_t LSDamageAdder(void *self, void *action, void *target, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, void *, const void *))(self, action, target, method)
        + LSBonus(self, action, @"dmgadd", NULL);
}

static float LSDamageMultiplier(void *self, void *action, void *coin, void *target, bool wonDuel, bool critical, bool oneSided, void *log, const void *method) {
    return LS_ORIGINAL(float (*)(void *, void *, void *, void *, bool, bool, bool, void *, const void *))(self, action, coin, target, wonDuel, critical, oneSided, log, method)
        + LSBonus(self, action, @"dmgmult", NULL) * 0.01f;
}

static float LSExpectedDamageMultiplier(void *self, void *action, void *coin, void *target, void *targetSin, const void *method) {
    return LS_ORIGINAL(float (*)(void *, void *, void *, void *, void *, const void *))(self, action, coin, target, targetSin, method)
        + LSBonus(self, action, @"dmgmult", NULL) * 0.01f;
}

static int32_t LSCoinScaleAdder(void *self, void *action, void *opponent, void *coin, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, void *, void *, const void *))(self, action, opponent, coin, method)
        + LSBonus(self, action, @"scale", coin);
}

static int32_t LSExpectedCoinScaleAdder(void *self, void *action, void *coin, int32_t rollType, void *targetSin, const void *method) {
    return LS_ORIGINAL(int32_t (*)(void *, void *, void *, int32_t, void *, const void *))(self, action, coin, rollType, targetSin, method)
        + LSBonus(self, action, @"scale", coin);
}

void zs_lethe_scripts_install(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        gData = [NSMutableDictionary dictionary];
        gKeywords = [NSMutableDictionary dictionary];
        gReported = [NSMutableSet set];
        gBonuses = [NSMutableDictionary dictionary];

        void *base = LSClass("BattleUnitModel");
        void *(*domainGet)(void) = dlsym(RTLD_DEFAULT, "il2cpp_domain_get");
        void **(*getAssemblies)(void *, size_t *) = dlsym(RTLD_DEFAULT, "il2cpp_domain_get_assemblies");
        void *(*getImage)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_assembly_get_image");
        const char *(*imageName)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_name");
        size_t (*classCount)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_class_count");
        void *(*classAt)(void *, size_t) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_class");
        bool (*assignable)(void *, void *) = dlsym(RTLD_DEFAULT, "il2cpp_class_is_assignable_from");
        if (!base || !domainGet || !getAssemblies || !getImage || !imageName || !classCount || !classAt || !assignable) {
            ZLog(@"[LetheScripts] not installed: il2cpp lookup failed (BattleUnitModel=%p)", base);
            return;
        }

        const struct {
            const char *name;
            int argCount;
            void *replacement;
        } events[] = {
            {"OnStageStart", 1, (void *)LSStageStart},
            {"OnRoundStart_After_Event", 1, (void *)LSRoundStart},
            {"OnBattleStart", 1, (void *)LSStartBattle},
            {"OnRoundEnd", 1, (void *)LSEndBattle},
            {"OnEndTurn", 2, (void *)LSEndSkill},
            {"OnBeforeAttack", 2, (void *)LSBeforeAttack},
            {"OnStartTurn_BeforeLog", 3, (void *)LSWhenUse},
            {"OnStartDuel", 3, (void *)LSStartDuel},
            {"OnWinDuel", 6, (void *)LSWinDuel},
            {"OnLoseDuel", 6, (void *)LSDefeatDuel},
            {"OnSucceedAttack", 9, (void *)LSSucceedAttack},
            {"OnTakeAttackDamage", 6, (void *)LSWhenHit},
            {"OnDie", 5, (void *)LSOnDie},
            {"OnKillTarget", 6, (void *)LSEnemyKill},
            {"GetSkillPowerAdder", 3, (void *)LSSkillPower},
            {"GetExpectedSkillPowerAdder", 4, (void *)LSExpectedSkillPower},
            {"GetSkillPowerResultAdder", 2, (void *)LSPowerResult},
            {"GetExpectedSkillPowerResultAdder", 3, (void *)LSExpectedPowerResult},
            {"GetParryingResultAdder", 5, (void *)LSParrying},
            {"GetExpectedParryingResultAdder", 4, (void *)LSExpectedParrying},
            {"GetAttackDmgAdder", 2, (void *)LSDamageAdder},
            {"GetExpectedAttackDmgAdder", 2, (void *)LSDamageAdder},
            {"GetAttackDmgMultiplier", 7, (void *)LSDamageMultiplier},
            {"GetExpectedAttackDmgMultiplier", 4, (void *)LSExpectedDamageMultiplier},
            {"GetCoinScaleAdder", 3, (void *)LSCoinScaleAdder},
            {"GetExpectedCoinScaleAdder", 4, (void *)LSExpectedCoinScaleAdder},
        };
        const size_t eventCount = sizeof(events) / sizeof(events[0]);
        NSUInteger patched[sizeof(events) / sizeof(events[0])] = {0};

        size_t assemblyCount = 0;
        void **assemblies = getAssemblies(domainGet(), &assemblyCount);
        NSUInteger classes = 0;
        for (size_t i = 0; i < assemblyCount; i++) {
            void *image = getImage(assemblies[i]);
            if (!strstr(imageName(image), "Assembly-CSharp")) continue;
            size_t count = classCount(image);
            for (size_t j = 0; j < count; j++) {
                void *klass = classAt(image, j);
                if (!klass || !assignable(base, klass)) continue;
                classes++;
                for (size_t e = 0; e < eventCount; e++) {
                    const void *info = [IL2CppBridge methodOnClass:klass name:events[e].name argCount:events[e].argCount];
                    if (zs_hook_il2cpp_virtual(klass, info, events[e].replacement, NULL)) patched[e]++;
                }
            }
        }
        for (size_t e = 0; e < eventCount; e++) {
            if (!patched[e]) ZLog(@"[LetheScripts] %s was not hooked", events[e].name);
        }
        ZLog(@"[LetheScripts] installed on %lu unit classes", (unsigned long)classes);
    });
}
