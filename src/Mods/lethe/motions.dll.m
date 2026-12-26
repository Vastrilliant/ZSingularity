#import "motions.dll.h"
#import "Lethe.dll.h"
#import "Hook.h"
#import "IL2CppIntrospection.h"
#import "ZTweakLog.h"

#import <dlfcn.h>

static NSString * const kMotionsPrefix = @"!motions_";
static NSString * const kMotionsDefaultBase = @"10101_YiSang_BaseAppearance";

static NSMutableDictionary<NSString *, NSString *> *gAppearanceBases;
static NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *gAppearanceBundles;
static NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *gMotionDefinitions;
static NSMutableDictionary<NSString *, NSString *> *gAppearanceVFX;
static NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *gSpriteMotions;
static NSMutableDictionary<NSString *, NSString *> *gDashboardBundles;
static NSMutableDictionary<NSString *, NSString *> *gScreenBundles;
static NSMutableDictionary<NSString *, NSString *> *gProduceBundles;
static NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *gBuffBundles;

static void *gOrigLoadScene;
static void *gOrigEndStage;
static void *gOrigCreateSkin;

static void MLog(NSString *message) {
    ZLog(@"[Motions] %@", message);
}

static NSString *MotionsModsRoot(void) {
    NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    return [support stringByAppendingPathComponent:@"ZSLethe/Mods"];
}

static NSArray<NSString *> *MotionsSubdirectories(NSString *path) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray<NSString *> *names = [[fm contentsOfDirectoryAtPath:path error:nil]
                                   sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
    NSMutableArray<NSString *> *dirs = [NSMutableArray array];
    for (NSString *name in names) {
        NSString *full = [path stringByAppendingPathComponent:name];
        BOOL isDir = NO;
        if ([fm fileExistsAtPath:full isDirectory:&isDir] && isDir) [dirs addObject:full];
    }
    return dirs;
}

static NSArray<NSString *> *MotionsFilesWithExtension(NSString *path, NSString *extension) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *result = [NSMutableArray array];
    for (NSString *relative in [fm enumeratorAtPath:path]) {
        if ([relative.pathExtension caseInsensitiveCompare:extension] != NSOrderedSame) continue;
        NSString *full = [path stringByAppendingPathComponent:relative];
        BOOL isDir = NO;
        if ([fm fileExistsAtPath:full isDirectory:&isDir] && !isDir) [result addObject:full];
    }
    return result;
}

static NSString *MotionsReadAppearanceBase(NSString *appearanceDir) {
    NSString *path = [appearanceDir stringByAppendingPathComponent:@"appearance.json"];
    NSData *data = [NSData dataWithContentsOfFile:path];
    if (!data) return kMotionsDefaultBase;
    id json = [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingAllowFragments error:nil];
    if (![json isKindOfClass:NSDictionary.class]) return kMotionsDefaultBase;
    NSString *base = json[@"base"];
    if (![base isKindOfClass:NSString.class] || base.length == 0) return kMotionsDefaultBase;
    return base;
}

static void MotionsRegisterNamedBundles(NSString *charDir, NSMutableDictionary<NSString *, NSString *> *into, BOOL trimExtension, NSString *label) {
    for (NSString *path in MotionsFilesWithExtension(charDir, @"bundle")) {
        NSString *bundleName = path.lastPathComponent;
        if (trimExtension && bundleName.length > @".bundle".length) bundleName = [bundleName substringToIndex:bundleName.length - @".bundle".length];
        if (into[bundleName]) {
            MLog([NSString stringWithFormat:@"[%@] duplicate bundle '%@' at %@", label, bundleName, path]);
        } else {
            into[bundleName] = path;
        }
    }
}

static void MotionsRegisterBuffBundles(NSString *charDir) {
    NSString *key = charDir.lastPathComponent;
    if (key.length <= @"MOTIONBUFF_".length) return;
    NSString *keyword = [key substringFromIndex:@"MOTIONBUFF_".length];
    NSMutableArray<NSString *> *bundles = gBuffBundles[keyword];
    if (!bundles) {
        bundles = [NSMutableArray array];
        gBuffBundles[keyword] = bundles;
    }
    for (NSString *path in MotionsFilesWithExtension(charDir, @"bundle")) [bundles addObject:path];
}

static void MotionsRegisterCharacter(NSString *charDir, NSString *appearanceID) {
    NSMutableArray<NSString *> *bundles = gAppearanceBundles[appearanceID];
    if (!bundles) {
        bundles = [NSMutableArray array];
        gAppearanceBundles[appearanceID] = bundles;
    }
    for (NSString *path in MotionsFilesWithExtension(charDir, @"bundle")) [bundles addObject:path];

    for (NSString *relative in [NSFileManager.defaultManager enumeratorAtPath:charDir]) {
        if ([relative.pathExtension caseInsensitiveCompare:@"json"] != NSOrderedSame) continue;
        NSString *fileName = relative.lastPathComponent;
        if ([fileName isEqualToString:@"appearance.json"] || [fileName isEqualToString:@"animation.json"]) continue;
        NSString *full = [charDir stringByAppendingPathComponent:relative];
        if ([fileName hasPrefix:@"CharacterVFX"]) {
            if (!gAppearanceVFX[appearanceID]) gAppearanceVFX[appearanceID] = full;
            continue;
        }
        NSString *parent = full.stringByDeletingLastPathComponent;
        if ([parent isEqualToString:charDir]) {
            NSMutableDictionary<NSString *, NSString *> *defs = gMotionDefinitions[appearanceID];
            if (!defs) {
                defs = [NSMutableDictionary dictionary];
                gMotionDefinitions[appearanceID] = defs;
            }
            NSString *detail = fileName.stringByDeletingPathExtension;
            if (!defs[detail]) defs[detail] = full;
        }
    }

    NSString *motionsDir = [charDir stringByAppendingPathComponent:@"motions"];
    NSMutableArray<NSString *> *sprites = gSpriteMotions[appearanceID];
    if (!sprites) {
        sprites = [NSMutableArray array];
        gSpriteMotions[appearanceID] = sprites;
    }
    for (NSString *dir in MotionsSubdirectories(motionsDir)) [sprites addObject:dir.lastPathComponent];

    MLog([NSString stringWithFormat:@"registered %@: %lu bundle(s), %lu definition(s), %lu sprite motion(s), vfx=%@",
          appearanceID, (unsigned long)bundles.count, (unsigned long)gMotionDefinitions[appearanceID].count,
          (unsigned long)sprites.count, gAppearanceVFX[appearanceID] ? @"yes" : @"no"]);
}

static void MotionsLoadMod(NSString *modDir) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *appearancesRoot = [modDir stringByAppendingPathComponent:@"motion_appearances"];
    for (NSString *dir in MotionsSubdirectories(appearancesRoot)) {
        NSString *name = dir.lastPathComponent;
        if ([name containsString:@"Appearance"]) {
            MLog([NSString stringWithFormat:@"[Appearance] folder '%@' cannot contain \"Appearance\" in its name", name]);
            continue;
        }
        NSString *appearanceID = [kMotionsPrefix stringByAppendingString:name];
        gAppearanceBases[appearanceID] = MotionsReadAppearanceBase(dir);
        MotionsRegisterCharacter(dir, appearanceID);
    }

    NSString *charactersRoot = [modDir stringByAppendingPathComponent:@"custom_motions"];
    if (![fm fileExistsAtPath:charactersRoot]) return;
    for (NSString *dir in MotionsSubdirectories(charactersRoot)) {
        NSString *name = dir.lastPathComponent;
        if ([name containsString:@"DASHBOARD"]) {
            MotionsRegisterNamedBundles(dir, gDashboardBundles, NO, @"dashboard");
        } else if ([name containsString:@"CUSTOMSCREEN"]) {
            MotionsRegisterNamedBundles(dir, gScreenBundles, YES, @"screeneffect");
        } else if ([name containsString:@"PRODUCE"]) {
            MotionsRegisterNamedBundles(dir, gProduceBundles, YES, @"produce");
        } else if ([name hasPrefix:@"MOTIONBUFF_"]) {
            MotionsRegisterBuffBundles(dir);
        } else {
            MotionsRegisterCharacter(dir, name);
        }
    }
}

static NSDictionary *MotionsParseSkillData(NSString *path) {
    NSData *data = [NSData dataWithContentsOfFile:path];
    id json = data ? [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingAllowFragments error:nil] : nil;
    if (![json isKindOfClass:NSDictionary.class]) return nil;
    NSArray *coins = [json[@"coins"] isKindOfClass:NSArray.class] ? json[@"coins"] : nil;
    if (!coins) return nil;
    NSMutableArray<NSDictionary *> *parsedCoins = [NSMutableArray array];
    for (id rawCoin in coins) {
        if (![rawCoin isKindOfClass:NSDictionary.class]) continue;
        NSDictionary *coin = rawCoin;
        NSMutableDictionary *parsed = [NSMutableDictionary dictionary];
        if ([coin[@"totalDuration"] isKindOfClass:NSNumber.class]) parsed[@"totalDuration"] = coin[@"totalDuration"];
        NSArray *phases = [coin[@"phases"] isKindOfClass:NSArray.class] ? coin[@"phases"] : @[];
        NSArray *hitCheckers = [coin[@"hitCheckers"] isKindOfClass:NSArray.class] ? coin[@"hitCheckers"] : @[];
        NSArray *zooms = [coin[@"zooms"] isKindOfClass:NSArray.class] ? coin[@"zooms"] : @[];
        NSArray *rotates = [coin[@"rotates"] isKindOfClass:NSArray.class] ? coin[@"rotates"] : @[];
        NSArray *shakes = [coin[@"shakes"] isKindOfClass:NSArray.class] ? coin[@"shakes"] : @[];
        NSArray *vfx = [coin[@"vfx"] isKindOfClass:NSArray.class] ? coin[@"vfx"] : @[];
        parsed[@"phaseCount"] = @(phases.count);
        parsed[@"hitCheckerCount"] = @(hitCheckers.count);
        parsed[@"zoomCount"] = @(zooms.count);
        parsed[@"rotateCount"] = @(rotates.count);
        parsed[@"shakeCount"] = @(shakes.count);
        parsed[@"vfxCount"] = @(vfx.count);
        [parsedCoins addObject:parsed];
    }
    return @{@"path": path, @"coins": parsedCoins};
}

static NSUInteger MotionsValidateDefinitions(void) {
    NSUInteger valid = 0;
    NSUInteger invalid = 0;
    NSUInteger coinCount = 0;
    NSUInteger phaseCount = 0;
    for (NSString *appearanceID in gMotionDefinitions.allKeys) {
        NSDictionary<NSString *, NSString *> *defs = gMotionDefinitions[appearanceID];
        for (NSString *detail in defs) {
            NSString *path = defs[detail];
            NSDictionary *spec = MotionsParseSkillData(path);
            if (spec) {
                valid++;
                NSArray *coins = spec[@"coins"];
                coinCount += coins.count;
                for (NSDictionary *coin in coins) phaseCount += [coin[@"phaseCount"] unsignedIntegerValue];
            } else {
                invalid++;
                MLog([NSString stringWithFormat:@"invalid motion definition %@ (%@)", path, detail]);
            }
        }
    }
    if (invalid > 0) MLog([NSString stringWithFormat:@"%lu of %lu motion definition(s) could not be parsed", (unsigned long)invalid, (unsigned long)(valid + invalid)]);
    if (valid > 0) MLog([NSString stringWithFormat:@"parsed %lu coin timeline(s) with %lu phase(s) from %lu motion definition(s)", (unsigned long)coinCount, (unsigned long)phaseCount, (unsigned long)valid]);
    return valid;
}

static void MotionsLoadAll(void) {
    [gAppearanceBases removeAllObjects];
    [gAppearanceBundles removeAllObjects];
    [gMotionDefinitions removeAllObjects];
    [gAppearanceVFX removeAllObjects];
    [gSpriteMotions removeAllObjects];
    [gDashboardBundles removeAllObjects];
    [gScreenBundles removeAllObjects];
    [gProduceBundles removeAllObjects];
    [gBuffBundles removeAllObjects];

    NSUInteger modCount = 0;
    for (NSDictionary *mod in [LetheMods mods]) {
        if (![mod[@"enabled"] boolValue]) continue;
        NSString *modID = mod[@"id"];
        if (![modID isKindOfClass:NSString.class] || modID.length == 0) continue;
        NSString *modDir = [MotionsModsRoot() stringByAppendingPathComponent:modID];
        MotionsLoadMod(modDir);
        modCount++;
    }
    NSUInteger definitionCount = 0;
    for (NSDictionary *defs in gMotionDefinitions.allValues) definitionCount += defs.count;
    NSUInteger validDefinitions = MotionsValidateDefinitions();
    MLog([NSString stringWithFormat:@"loaded from %lu mod(s): %lu appearance(s), %lu definition(s) (%lu valid), %lu dashboard, %lu screeneffect, %lu produce, %lu buff bundle group(s), %lu sprite motion(s)",
          (unsigned long)modCount, (unsigned long)gAppearanceBundles.count, (unsigned long)definitionCount,
          (unsigned long)validDefinitions,
          (unsigned long)gDashboardBundles.count, (unsigned long)gScreenBundles.count,
          (unsigned long)gProduceBundles.count, (unsigned long)gBuffBundles.count,
          (unsigned long)gSpriteMotions.count]);
}

static void MotionsUnloadAll(void) {
    [gAppearanceBases removeAllObjects];
    [gAppearanceBundles removeAllObjects];
    [gMotionDefinitions removeAllObjects];
    [gAppearanceVFX removeAllObjects];
    [gSpriteMotions removeAllObjects];
    [gDashboardBundles removeAllObjects];
    [gScreenBundles removeAllObjects];
    [gProduceBundles removeAllObjects];
    [gBuffBundles removeAllObjects];
}

static void MotionsHookLoadScene(void *self, int32_t state, void *onLoadScene, const void *method) {
    if (state == 1) MotionsLoadAll();
    else MotionsUnloadAll();
    if (gOrigLoadScene) ((void (*)(void *, int32_t, void *, const void *))gOrigLoadScene)(self, state, onLoadScene, method);
}

static void MotionsHookEndStage(void *self, const void *method) {
    if (gOrigEndStage) ((void (*)(void *, const void *))gOrigEndStage)(self, method);
    MotionsUnloadAll();
}

static void *MotionsHookCreateSkin(void *view, void *appearanceID, void *parent, void *handlePtr, const void *method) {
    void *effectiveID = appearanceID;
    NSString *text = appearanceID ? [IL2CppBridge nsStringFromIl2CppString:appearanceID] : nil;
    if (text && [text hasPrefix:kMotionsPrefix]) {
        NSString *base = gAppearanceBases[text];
        if (base.length) {
            void *baseString = [IL2CppBridge il2CppStringFromNSString:base];
            if (baseString) {
                effectiveID = baseString;
                MLog([NSString stringWithFormat:@"%@: using donor appearance %@ (timeline injection is not available in the static port)", text, base]);
            }
        } else {
            MLog([NSString stringWithFormat:@"%@: no registered donor appearance", text]);
        }
    }
    if (gOrigCreateSkin) {
        return ((void *(*)(void *, void *, void *, void *, const void *))gOrigCreateSkin)(view, effectiveID, parent, handlePtr, method);
    }
    return NULL;
}

void zs_motions_install(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        gAppearanceBases = [NSMutableDictionary dictionary];
        gAppearanceBundles = [NSMutableDictionary dictionary];
        gMotionDefinitions = [NSMutableDictionary dictionary];
        gAppearanceVFX = [NSMutableDictionary dictionary];
        gSpriteMotions = [NSMutableDictionary dictionary];
        gDashboardBundles = [NSMutableDictionary dictionary];
        gScreenBundles = [NSMutableDictionary dictionary];
        gProduceBundles = [NSMutableDictionary dictionary];
        gBuffBundles = [NSMutableDictionary dictionary];

        MotionsLoadAll();

        if (!zs_hook_il2cpp_named("", "GlobalGameManager", "Assembly-CSharp", "LoadScene", 2,
                                  (void *)MotionsHookLoadScene, &gOrigLoadScene)) {
            MLog(@"GlobalGameManager.LoadScene was not hooked; motion content stays loaded");
        }
        if (!zs_hook_il2cpp_named("", "StageController", "Assembly-CSharp", "EndStage", 0,
                                  (void *)MotionsHookEndStage, &gOrigEndStage)) {
            MLog(@"StageController.EndStage was not hooked");
        }
        if (!zs_hook_il2cpp_named("SD", "Skin", "Assembly-CSharp", "CreateSkin", 4,
                                  (void *)MotionsHookCreateSkin, &gOrigCreateSkin)) {
            MLog(@"SD.Skin.CreateSkin(BattleUnitView, string, Transform, out DelegateEvent) was not hooked");
        }
    });
}
