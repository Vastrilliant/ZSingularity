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
static NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSDictionary *> *> *gMotionSpecs;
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
    [gMotionSpecs removeAllObjects];
    for (NSString *appearanceID in gMotionDefinitions.allKeys) {
        NSDictionary<NSString *, NSString *> *defs = gMotionDefinitions[appearanceID];
        NSMutableDictionary<NSString *, NSDictionary *> *specs = [NSMutableDictionary dictionary];
        for (NSString *detail in defs) {
            NSString *path = defs[detail];
            NSDictionary *spec = MotionsParseSkillData(path);
            if (spec) {
                valid++;
                specs[detail] = spec;
                NSArray *coins = spec[@"coins"];
                coinCount += coins.count;
                for (NSDictionary *coin in coins) phaseCount += [coin[@"phaseCount"] unsignedIntegerValue];
            } else {
                invalid++;
                MLog([NSString stringWithFormat:@"invalid motion definition %@ (%@)", path, detail]);
            }
        }
        if (specs.count) gMotionSpecs[appearanceID] = specs;
    }
    if (invalid > 0) MLog([NSString stringWithFormat:@"%lu of %lu motion definition(s) could not be parsed", (unsigned long)invalid, (unsigned long)(valid + invalid)]);
    if (valid > 0) MLog([NSString stringWithFormat:@"parsed %lu coin timeline(s) with %lu phase(s) from %lu motion definition(s)", (unsigned long)coinCount, (unsigned long)phaseCount, (unsigned long)valid]);
    return valid;
}

static void MotionsLoadAll(void) {
    [gMotionSpecs removeAllObjects];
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
    [gMotionSpecs removeAllObjects];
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

static void MotionsAttachCustomMotion(void *appearance, NSString *appearanceID);

static void *MotionsHookCreateSkin(void *view, void *appearanceID, void *parent, void *handlePtr, const void *method) {
    void *effectiveID = appearanceID;
    NSString *text = appearanceID ? [IL2CppBridge nsStringFromIl2CppString:appearanceID] : nil;
    if (text && [text hasPrefix:kMotionsPrefix]) {
        NSString *base = gAppearanceBases[text];
        if (base.length) {
            void *baseString = [IL2CppBridge il2CppStringFromNSString:base];
            if (baseString) {
                effectiveID = baseString;
                MLog([NSString stringWithFormat:@"%@: using donor appearance %@", text, base]);
            }
        } else {
            MLog([NSString stringWithFormat:@"%@: no registered donor appearance", text]);
        }
    }
    void *result = NULL;
    if (gOrigCreateSkin) {
        result = ((void *(*)(void *, void *, void *, void *, const void *))gOrigCreateSkin)(view, effectiveID, parent, handlePtr, method);
    }
    if (result && text && [text hasPrefix:kMotionsPrefix]) {
        MotionsAttachCustomMotion(result, text);
    }
    return result;
}

static void *MotionsClass(const char *name, const char *ns, const char *asmSub) {
    return [IL2CppBridge classNamed:name inNamespace:ns assemblyContains:asmSub];
}

static void *MotionsTypeOf(void *klass) {
    return klass ? [IL2CppBridge reflectionTypeForClass:klass] : NULL;
}

static BOOL MotionsEnumValue(const char *enumName, NSString *member, int32_t *outValue) {
    void *klass = MotionsClass(enumName, "", "Assembly-CSharp");
    void *type = MotionsTypeOf(klass);
    void *enumClass = MotionsClass("Enum", "System", "mscorlib");
    void *typeClass = MotionsClass("Type", "System", "mscorlib");
    const void *parse = [IL2CppBridge methodOnClass:enumClass name:"Parse" argCount:2 param0ClassIs:typeClass];
    if (!type || !parse) return NO;
    void *args[] = { type, [IL2CppBridge il2CppStringFromNSString:member] };
    void *exception = NULL;
    void *boxed = [IL2CppBridge invokeMethod:parse onInstance:NULL args:args outException:&exception];
    if (!boxed || exception) return NO;
    *outValue = *(int32_t *)((uint8_t *)boxed + 0x10);
    return YES;
}

static void *MotionsNewList(void *elemCls) {
    void *listDef = MotionsClass("List`1", "System.Collections.Generic", "mscorlib");
    if (!listDef || !elemCls) return NULL;
    void *classes[1] = { elemCls };
    void *listCls = [IL2CppBridge inflateGenericClass:listDef withClasses:classes count:1];
    if (!listCls) return NULL;
    void *list = [IL2CppBridge newObjectForClass:listCls];
    const void *ctor = [IL2CppBridge methodOnClass:listCls name:".ctor" argCount:0];
    if (!list || !ctor) return NULL;
    void *exception = NULL;
    [IL2CppBridge invokeMethod:ctor onInstance:list args:NULL outException:&exception];
    return exception ?
NULL : list;
}

static void *MotionsBuildTimeline(NSString *name, double duration) {
    void *timelineCls = MotionsClass("TimelineAsset", "UnityEngine.Timeline", "Unity.Timeline");
    void *soCls = MotionsClass("ScriptableObject", "UnityEngine", "UnityEngine.CoreModule");
    void *typeCls = MotionsClass("Type", "System", "mscorlib");
    void *trackCls = MotionsClass("TrackAsset", "UnityEngine.Timeline", "Unity.Timeline");
    void *animTrackCls = MotionsClass("AnimationTrack", "UnityEngine.Timeline", "Unity.Timeline");
    void *animAssetCls = MotionsClass("AnimationPlayableAsset", "UnityEngine.Timeline", "Unity.Timeline");
    if (!timelineCls || !soCls || !typeCls || !trackCls || !animTrackCls || !animAssetCls) {
        MLog(@"timeline classes unavailable");
        return NULL;
    }
    const void *createInstance = [IL2CppBridge methodOnClass:soCls name:"CreateInstance" argCount:1 param0ClassIs:typeCls];
    const void *createTrack = [IL2CppBridge methodOnClass:timelineCls name:"CreateTrack" argCount:3];
    const void *createClip = [IL2CppBridge methodOnClass:trackCls name:"CreateClip" argCount:1 param0ClassIs:typeCls];
    if (!createInstance || !createTrack || !createClip) {
        MLog(@"timeline methods unavailable");
        return NULL;
    }
    void *timelineType = MotionsTypeOf(timelineCls);
    void *animTrackType = MotionsTypeOf(animTrackCls);
    void *animAssetType = MotionsTypeOf(animAssetCls);
    if (!timelineType || !animTrackType || !animAssetType) return NULL;

    void *exception = NULL;
    void *typeArg[] = { timelineType };
    void *timeline = [IL2CppBridge invokeMethod:createInstance onInstance:NULL args:typeArg outException:&exception];
    if (!timeline || exception) {
        MLog(@"TimelineAsset creation failed");
        return NULL;
    }

    void *trackArgs[] = { animTrackType, NULL, [IL2CppBridge il2CppStringFromNSString:@"Animation Track 0"] };
    exception = NULL;
    void *track = [IL2CppBridge invokeMethod:createTrack onInstance:timeline args:trackArgs outException:&exception];
    if (!track || exception) {
        MLog(@"AnimationTrack creation failed");
        return timeline;
    }

    exception = NULL;
    void *clipArg[] = { animAssetType };
    void *clip = [IL2CppBridge invokeMethod:createClip onInstance:track args:clipArg outException:&exception];
    if (clip && !exception) {
        void *clipCls = [IL2CppBridge classOfInstance:clip];
        const void *setStart = [IL2CppBridge methodOnClass:clipCls name:"set_start" argCount:1];
        const void *setDuration = [IL2CppBridge methodOnClass:clipCls name:"set_duration" argCount:1];
        double start = 0.0;
        double dur = duration > 0.0 ? duration : 1.0;
        void *startArg[] = { &start };
        void *durArg[] = { &dur };
        exception = NULL;
        if (setStart) [IL2CppBridge invokeMethod:setStart onInstance:clip args:startArg outException:&exception];
        if (setDuration) [IL2CppBridge invokeMethod:setDuration onInstance:clip args:durArg outException:&exception];
    }

    int32_t durationMode = 1;
    double fixedDuration = duration > 0.0 ? duration : 1.0;
    const void *setDurationMode = [IL2CppBridge methodOnClass:timelineCls name:"set_durationMode" argCount:1];
    const void *setFixedDuration = [IL2CppBridge methodOnClass:timelineCls name:"set_fixedDuration" argCount:1];
    if (setDurationMode) {
        void *modeArg[] = { &durationMode };
        [IL2CppBridge invokeMethod:setDurationMode onInstance:timeline args:modeArg outException:NULL];
    }
    if (setFixedDuration) {
        void *durArg[] = { &fixedDuration };
        [IL2CppBridge invokeMethod:setFixedDuration onInstance:timeline args:durArg outException:NULL];
    }
    const void *setName = [IL2CppBridge methodOnClass:timelineCls name:"set_name" argCount:1];
    if (setName) {
        void *nameStr = [IL2CppBridge il2CppStringFromNSString:name];
        void *nameArg[] = { nameStr };
        [IL2CppBridge invokeMethod:setName onInstance:timeline args:nameArg outException:NULL];
    }
    return timeline;
}

static void MotionsAttachCustomMotion(void *appearance, NSString *appearanceID) {
    NSDictionary<NSString *, NSDictionary *> *specs = gMotionSpecs[appearanceID];
    if (!appearance || !specs.count) return;
    void *timelineCls = MotionsClass("TimelineAsset", "UnityEngine.Timeline", "Unity.Timeline");
    void *gameObjectCls = MotionsClass("GameObject", "UnityEngine", "UnityEngine.CoreModule");
    if (!timelineCls || !gameObjectCls) return;
    void *objects = MotionsNewList(gameObjectCls);
    if (!objects) return;
    int attached = 0;
    for (NSString *detail in specs) {
        int32_t detailValue = 0;
        if (!MotionsEnumValue("MOTION_DETAIL", detail, &detailValue)) {
            MLog([NSString stringWithFormat:@"unknown MOTION_DETAIL '%@'", detail]);
            continue;
        }
        NSDictionary *spec = specs[detail];
        NSDictionary *firstCoin = [spec[@"coins"] firstObject];
        double duration = firstCoin ?
[firstCoin[@"totalDuration"] doubleValue] : 1.0;
        NSString *timelineName = [NSString stringWithFormat:@"Custom_Created_%@_Coin_0", detail];
        void *timeline = MotionsBuildTimeline(timelineName, duration);
        if (!timeline) continue;
        void *timelines = MotionsNewList(timelineCls);
        if (!timelines) continue;
        void *listCls = [IL2CppBridge classOfInstance:timelines];
        const void *add = [IL2CppBridge methodOnClass:listCls name:"Add" argCount:1];
        if (!add) continue;
        void *addArgs[] = { timeline };
        void *exception = NULL;
        [IL2CppBridge invokeMethod:add onInstance:timelines args:addArgs outException:&exception];
        if (exception) continue;
        void *appearanceCls = [IL2CppBridge classOfInstance:appearance];
        const void *addMotion = [IL2CppBridge methodOnClass:appearanceCls name:"AddMotion" argCount:3];
        if (!addMotion) {
            MLog(@"SD.CharacterAppearance.AddMotion not found");
            return;
        }
        void *motionArgs[] = { &detailValue, timelines, objects };
        exception = NULL;
        [IL2CppBridge invokeMethod:addMotion onInstance:appearance args:motionArgs outException:&exception];
        if (exception) {
            MLog([NSString stringWithFormat:@"AddMotion failed for %@/%@", appearanceID, detail]);
        } else {
            attached++;
        }
    }
    if (attached > 0) MLog([NSString stringWithFormat:@"attached %d custom timeline(s) to %@", attached, appearanceID]);
}

static void MotionsProbeTimelineApi(void) {
    void *timelineCls = [IL2CppBridge classNamed:"TimelineAsset" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *trackCls = [IL2CppBridge classNamed:"TrackAsset" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *animationTrackCls = [IL2CppBridge classNamed:"AnimationTrack" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *animationAssetCls = [IL2CppBridge classNamed:"AnimationPlayableAsset" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *appearanceCls = [IL2CppBridge classNamed:"CharacterAppearance" inNamespace:"SD" assemblyContains:"Assembly-CSharp"];
    void *skinCls = [IL2CppBridge classNamed:"Skin" inNamespace:"SD" assemblyContains:"Assembly-CSharp"];
    void *listCls = [IL2CppBridge classNamed:"List`1" inNamespace:"System.Collections.Generic" assemblyContains:"mscorlib"];
    const void *createTrack = timelineCls ? [IL2CppBridge methodOnClass:timelineCls name:"CreateTrack" argCount:3] : NULL;
    const void *createClip = trackCls ? [IL2CppBridge methodOnClass:trackCls name:"CreateClip" argCount:1] : NULL;
    const void *createMarker = trackCls ? [IL2CppBridge methodOnClass:trackCls name:"CreateMarker" argCount:2] : NULL;
    const void *addMotion = appearanceCls ? [IL2CppBridge methodOnClass:appearanceCls name:"AddMotion" argCount:3] : NULL;
    const void *removeMotion = appearanceCls ? [IL2CppBridge methodOnClass:appearanceCls name:"RemoveMotion" argCount:1] : NULL;
    const void *createSkin = skinCls ? [IL2CppBridge methodOnClass:skinCls name:"CreateSkin" argCount:4] : NULL;
    MLog([NSString stringWithFormat:@"timeline api: TimelineAsset=%p TrackAsset=%p AnimationTrack=%p AnimationPlayableAsset=%p CreateTrack/3=%p CreateClip/1=%p CreateMarker/2=%p List`1=%p",
          timelineCls, trackCls, animationTrackCls, animationAssetCls, (void *)createTrack, (void *)createClip, (void *)createMarker, listCls]);
    MLog([NSString stringWithFormat:@"skin api: SD.Skin=%p CreateSkin/4=%p SD.CharacterAppearance=%p AddMotion/3=%p RemoveMotion/1=%p",
          skinCls, (void *)createSkin, appearanceCls, (void *)addMotion, (void *)removeMotion]);
}

void zs_motions_install(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        gAppearanceBases = [NSMutableDictionary dictionary];
        gAppearanceBundles = [NSMutableDictionary dictionary];
        gMotionDefinitions = [NSMutableDictionary dictionary];
        gMotionSpecs = [NSMutableDictionary dictionary];
        gAppearanceVFX = [NSMutableDictionary dictionary];
        gSpriteMotions = [NSMutableDictionary dictionary];
        gDashboardBundles = [NSMutableDictionary dictionary];
        gScreenBundles = [NSMutableDictionary dictionary];
        gProduceBundles = [NSMutableDictionary dictionary];
        gBuffBundles = [NSMutableDictionary dictionary];

        MotionsLoadAll();
        MotionsProbeTimelineApi();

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
