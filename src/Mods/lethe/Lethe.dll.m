#import "Lethe.dll.h"
#import "LetheInterpLoader.h"
#import "ModularSkillScripts.dll.h"
#import "motions.dll.h"
#import "Mods.h"
#import "Hook.h"
#import "IL2CppIntrospection.h"
#import "ZTweakLog.h"

#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <dlfcn.h>
#include <string.h>

NSNotificationName const ZSLetheModsDidChangeNotification = @"ZSLetheModsDidChange";

static NSString * const kLMUploadBase = @"https://api.lethelc.site/custom/upload/";
static NSString * const kLMDataFolder = @"custom_limbus_data";
static NSString * const kLMUnlistedKind = @"mirror-dungeon-common-data";
static NSString * const kLMLocaleFolder = @"custom_limbus_locale";
static NSString * const kLMStoredLocale = @"_locale";
static NSString * const kLMSpriteFolder = @"custom_sprites";
static NSString * const kLMStoredSprites = @"_sprites";
static NSString * const kLMDllFolder = @"custom_dlls";
static NSString * const kLMStoredDlls = @"dlls";
static NSString * const kLMMotionsFolder = @"custom_motions";
static NSString * const kLMAppearancesFolder = @"motion_appearances";
static NSString * const kLMStoredMotions = @"motions";
static NSString * const kLMStoredSource = @"_source";
static const NSTimeInterval kLMUploadTimeout = 10;

static NSUInteger gGeneration = 1;
static NSUInteger gSyncedGeneration;
static NSString *gSyncedAuthCode;
static NSDictionary *gUserAuth;
static BOOL gSyncing;
static NSMutableArray<dispatch_block_t> *gWaiting;
static NSDictionary<NSString *, NSString *> *gResults;

typedef int32_t (*LMCountFunction)(void *, const void *);
typedef void *(*LMDataFunction)(void *, int32_t, const void *);

typedef struct {
    void *klass;
    const void *getDataClass;
    const void *countMethod;
    LMCountFunction count;
    LMDataFunction data;
} LMSource;

static LMSource gSources[8];
static size_t gSourceCount;

static NSMutableDictionary<NSString *, NSDictionary *> *gContent;
static NSMutableSet<NSString *> *gServed;
static NSMutableDictionary<NSString *, NSNumber *> *gTextApplied;
static BOOL gContentHooked;

static NSArray<NSDictionary *> *gTextPlan;
static NSString *gTextPlanLanguage;
static NSMutableDictionary<NSString *, NSValue *> *gTextObjects;
static NSMutableSet<NSString *> *gTextMissingLists;

static NSDictionary<NSString *, NSString *> *gSpritePaths;
static NSMutableDictionary<NSString *, NSValue *> *gSprites;
static NSMutableSet<NSString *> *gSpritesShown;
static BOOL gSpriteHooked;

static void *(*gOrigGetSkillSprite)(void *, void *, void *, void *, void *, void *);
static void (*gOrigSetIcon)(void *, void *, void *, void *, void *, void *);
static void (*gOrigSetSkill)(void *, void *, void *, void *, void *, void *);

static BOOL LMValidKind(NSString *kind) {
    static NSRegularExpression *pattern;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        pattern = [NSRegularExpression regularExpressionWithPattern:@"^[A-Za-z][A-Za-z0-9_-]*$" options:0 error:nil];
    });
    return [pattern numberOfMatchesInString:kind options:0 range:NSMakeRange(0, kind.length)] == 1;
}

static NSInteger LMDllFolderIndex(NSArray<NSString *> *parts) {
    static NSSet<NSString *> *names;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        names = [NSSet setWithArray:@[@"custom_dlls", @"dlls", @"plugins", @"bepinex"]];
    });
    for (NSUInteger i = 0; i < parts.count; i++) {
        if ([names containsObject:parts[i].lowercaseString]) return (NSInteger)i;
    }
    return NSNotFound;
}

static dispatch_queue_t LMQueue(void) {
    static dispatch_queue_t queue;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        queue = dispatch_queue_create("zs.lethe.mods", DISPATCH_QUEUE_SERIAL);
        gWaiting = [NSMutableArray array];
    });
    return queue;
}

static NSString *LMRoot(void) {
    NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    NSString *root = [support stringByAppendingPathComponent:@"ZSLethe/Mods"];
    [NSFileManager.defaultManager createDirectoryAtPath:root withIntermediateDirectories:YES attributes:nil error:nil];
    return root;
}

static NSString *LMStaticModsRoot(void) {
    NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    return [documents stringByAppendingPathComponent:@"LetheStatic/Lethe/mods"];
}

static NSString *LMInfoPath(NSString *modID) {
    return [[LMRoot() stringByAppendingPathComponent:modID] stringByAppendingPathComponent:@"info.plist"];
}

static void LMNotify(void) {
    dispatch_async(dispatch_get_main_queue(), ^{
        [NSNotificationCenter.defaultCenter postNotificationName:ZSLetheModsDidChangeNotification object:nil];
    });
}

static id LMReadJSON(NSString *path) {
    NSData *data = [NSData dataWithContentsOfFile:path];
    if (!data) return nil;
    NSJSONReadingOptions options = 0;
    if (@available(iOS 15.0, *)) options = NSJSONReadingJSON5Allowed;
    return [NSJSONSerialization JSONObjectWithData:data options:options error:nil];
}

static NSArray *LMFilesForKind(NSString *kind, NSArray<NSDictionary *> *mods) {
    NSMutableArray *files = [NSMutableArray array];
    for (NSDictionary *mod in mods) {
        if (![mod[@"enabled"] boolValue]) continue;
        NSString *folder = [[LMRoot() stringByAppendingPathComponent:mod[@"id"]] stringByAppendingPathComponent:kind];
        NSArray<NSString *> *names = [[NSFileManager.defaultManager contentsOfDirectoryAtPath:folder error:nil]
                                      sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
        for (NSString *name in names) {
            id json = LMReadJSON([folder stringByAppendingPathComponent:name]);
            if (json) [files addObject:json];
        }
    }
    return files;
}

static NSSet<NSString *> *LMEnabledKinds(NSArray<NSDictionary *> *mods) {
    NSMutableSet<NSString *> *kinds = [NSMutableSet set];
    for (NSDictionary *mod in mods) {
        if ([mod[@"enabled"] boolValue]) [kinds addObjectsFromArray:[mod[@"kinds"] allKeys] ?: @[]];
    }
    return kinds;
}

static void LMStartSync(void) {
    gSyncing = YES;
    NSUInteger generation = gGeneration;
    NSDictionary *userAuth = gUserAuth;
    NSString *statePath = [LMRoot() stringByAppendingPathComponent:@"uploaded.plist"];
    NSMutableSet<NSString *> *uploaded = [NSMutableSet setWithArray:[NSArray arrayWithContentsOfFile:statePath] ?: @[]];
    NSArray<NSDictionary *> *mods = [LetheMods mods];
    NSMutableDictionary<NSString *, NSString *> *results = [NSMutableDictionary dictionary];
    dispatch_group_t group = dispatch_group_create();
    LMNotify();

    NSSet<NSString *> *kinds = [LMEnabledKinds(mods) setByAddingObjectsFromSet:uploaded];
    for (NSString *kind in [kinds.allObjects sortedArrayUsingSelector:@selector(compare:)]) {
        NSArray *files = LMFilesForKind(kind, mods);
        if (!files.count && ![uploaded containsObject:kind]) continue;

        NSDictionary *packet = @{@"userAuth": userAuth, @"parameters": @{@"list": files}};
        NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:
            [NSURL URLWithString:[kLMUploadBase stringByAppendingString:kind]]];
        request.HTTPMethod = @"POST";
        request.timeoutInterval = kLMUploadTimeout;
        [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
        request.HTTPBody = [NSJSONSerialization dataWithJSONObject:packet options:0 error:nil];

        dispatch_group_enter(group);
        [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            dispatch_async(LMQueue(), ^{
                NSInteger status = [response isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse *)response).statusCode : 0;
                id reply = data.length ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
                NSString *message = [reply isKindOfClass:NSDictionary.class] ? [reply[@"message"] description] : nil;
                if (status == 200) {
                    results[kind] = message ?: @"Uploaded";
                    if (files.count) [uploaded addObject:kind];
                    else [uploaded removeObject:kind];
                } else {
                    results[kind] = [NSString stringWithFormat:@"Upload failed: %@",
                                     error.localizedDescription ?: [NSString stringWithFormat:@"HTTP %ld", (long)status]];
                }
                ZLog(@"[Lethe] upload %@ (%lu files): %@", kind, (unsigned long)files.count, results[kind]);
                dispatch_group_leave(group);
            });
        }] resume];
    }

    dispatch_group_notify(group, LMQueue(), ^{
        [uploaded.allObjects writeToFile:statePath atomically:YES];
        gResults = [results copy];
        gSyncedGeneration = generation;
        gSyncedAuthCode = userAuth[@"authCode"];
        gSyncing = NO;
        if (gGeneration != generation || ![gUserAuth[@"authCode"] isEqual:gSyncedAuthCode]) {
            LMStartSync();
            return;
        }
        for (dispatch_block_t block in gWaiting) block();
        [gWaiting removeAllObjects];
        LMNotify();
    });
}

static NSString *LMEntryID(id entry) {
    if (![entry isKindOfClass:NSDictionary.class]) return nil;
    return [(entry[@"id"] ?: entry[@"personalityID"]) description];
}

static NSDictionary *LMContent(NSString *dataClass) {
    if (!dataClass.length || !LMValidKind(dataClass) || [dataClass isEqualToString:kLMUnlistedKind]) return nil;
    @synchronized (gContent) {
        NSDictionary *content = gContent[dataClass];
        if (content) return content;

        NSMutableArray<NSString *> *files = [NSMutableArray array];
        NSMutableSet<NSString *> *ids = [NSMutableSet set];
        NSArray<NSDictionary *> *mods = [LetheMods mods];
        NSMutableArray *sources = [LMFilesForKind(dataClass, mods) mutableCopy];
        NSString *underscored = [dataClass stringByReplacingOccurrencesOfString:@"-" withString:@"_"];
        if (![underscored isEqualToString:dataClass]) [sources addObjectsFromArray:LMFilesForKind(underscored, mods)];
        for (NSDictionary *file in [sources reverseObjectEnumerator]) {
            if (![file isKindOfClass:NSDictionary.class] || ![file[@"list"] isKindOfClass:NSArray.class]) continue;
            NSMutableArray *list = [NSMutableArray array];
            for (id entry in [file[@"list"] reverseObjectEnumerator]) {
                NSString *entryID = LMEntryID(entry);
                if (entryID && [ids containsObject:entryID]) continue;
                if (entryID) [ids addObject:entryID];
                [list insertObject:entry atIndex:0];
            }
            NSMutableDictionary *merged = [file mutableCopy];
            merged[@"list"] = list;
            NSData *data = [NSJSONSerialization dataWithJSONObject:merged options:0 error:nil];
            if (data) [files insertObject:[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] atIndex:0];
        }
        content = @{@"files": files, @"ids": ids};
        gContent[dataClass] = content;
        return content;
    }
}

static void *LMWithoutOverridden(void *vanilla, NSSet<NSString *> *ids) {
    NSString *text = [IL2CppBridge nsStringFromIl2CppString:vanilla];
    BOOL mentioned = NO;
    for (NSString *entryID in ids) {
        if ([text containsString:entryID]) {
            mentioned = YES;
            break;
        }
    }
    if (!mentioned) return vanilla;

    NSJSONReadingOptions options = 0;
    if (@available(iOS 15.0, *)) options = NSJSONReadingJSON5Allowed;
    id json = [NSJSONSerialization JSONObjectWithData:[text dataUsingEncoding:NSUTF8StringEncoding] options:options error:nil];
    if (![json isKindOfClass:NSDictionary.class] || ![json[@"list"] isKindOfClass:NSArray.class]) return vanilla;

    NSArray *original = json[@"list"];
    NSArray *kept = [original filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(id entry, NSDictionary *bindings) {
        NSString *entryID = LMEntryID(entry);
        return !entryID || ![ids containsObject:entryID];
    }]];
    if (kept.count == original.count) return vanilla;

    NSMutableDictionary *result = [json mutableCopy];
    result[@"list"] = kept;
    NSData *data = [NSJSONSerialization dataWithJSONObject:result options:0 error:nil];
    if (!data) return vanilla;
    return [IL2CppBridge il2CppStringFromNSString:[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]];
}

static NSDictionary *LMContentForSource(LMSource *source, void *instance, NSString **outClass) {
    void *exception = NULL;
    void *name = [IL2CppBridge invokeMethod:source->getDataClass onInstance:instance args:NULL outException:&exception];
    if (!name || exception) return nil;
    NSString *dataClass = [IL2CppBridge nsStringFromIl2CppString:name];
    if (outClass) *outClass = dataClass;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        ZLog(@"[Lethe] static data hook is live, first class: %@", dataClass);
    });
    return LMContent(dataClass);
}

static LMSource *LMSourceForInstance(void *instance) {
    void *klass = [IL2CppBridge classOfInstance:instance];
    for (size_t i = 0; i < gSourceCount; i++) {
        if (gSources[i].klass == klass) return &gSources[i];
    }
    return &gSources[0];
}

static int32_t LMCount(void *instance, const void *method) {
    LMSource *source = LMSourceForInstance(instance);
    int32_t count = source->count(instance, method);
    @autoreleasepool {
        return count + (int32_t)[LMContentForSource(source, instance, NULL)[@"files"] count];
    }
}

static void *LMData(void *instance, int32_t index, const void *method) {
    LMSource *source = LMSourceForInstance(instance);
    @autoreleasepool {
        NSString *dataClass = nil;
        NSDictionary *content = LMContentForSource(source, instance, &dataClass);
        NSArray<NSString *> *files = content[@"files"];
        if (!files.count) return source->data(instance, index, method);

        int32_t count = source->count(instance, source->countMethod);
        if (index < count) return LMWithoutOverridden(source->data(instance, index, method), content[@"ids"]);
        if (index - count >= (int32_t)files.count) return source->data(instance, index, method);

        @synchronized (gServed) {
            if (![gServed containsObject:dataClass]) {
                [gServed addObject:dataClass];
                ZLog(@"[Lethe] game is loading %@ with %lu modded file(s)", dataClass, (unsigned long)files.count);
            }
        }
        return [IL2CppBridge il2CppStringFromNSString:files[index - count]];
    }
}

static void LMHookStaticData(void) {
    void *managerClass = [IL2CppBridge classNamed:"StaticDataManager" inNamespace:"" assemblyContains:"Assembly-CSharp"];
    const void *load = managerClass ? [IL2CppBridge methodOnClass:managerClass name:"LoadStaticDataFromJsonFile" argCount:1] : NULL;
    const void *parameter = load ? [IL2CppBridge paramTypeForMethod:load index:0] : NULL;
    void *interface = parameter ? [IL2CppBridge classFromType:parameter] : NULL;

    const void *(*returnType)(const void *) = dlsym(RTLD_DEFAULT, "il2cpp_method_get_return_type");
    int (*typeKind)(const void *) = dlsym(RTLD_DEFAULT, "il2cpp_type_get_type");
    void *(*domainGet)(void) = dlsym(RTLD_DEFAULT, "il2cpp_domain_get");
    void **(*getAssemblies)(void *, size_t *) = dlsym(RTLD_DEFAULT, "il2cpp_domain_get_assemblies");
    void *(*getImage)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_assembly_get_image");
    const char *(*imageName)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_name");
    size_t (*classCount)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_class_count");
    void *(*classAt)(void *, size_t) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_class");
    bool (*assignable)(void *, void *) = dlsym(RTLD_DEFAULT, "il2cpp_class_is_assignable_from");
    if (!interface || !returnType || !typeKind || !domainGet || !getAssemblies || !getImage || !imageName || !classCount || !classAt || !assignable) {
        ZLog(@"[Lethe] static data loader not found (manager=%p load=%p interface=%p)", managerClass, load, interface);
        return;
    }

    const int kString = 0x0e;
    const int kInt32 = 0x08;
    const char *dataClassName = NULL;
    const char *countName = NULL;
    const char *dataName = NULL;
    void *iterator = NULL;
    const void *member;
    while ((member = [IL2CppBridge nextMethodOnClass:interface iterator:&iterator])) {
        int kind = typeKind(returnType(member));
        uint32_t arguments = [IL2CppBridge paramCountOfMethod:member];
        if (arguments == 0 && kind == kString) dataClassName = [IL2CppBridge nameOfMethod:member];
        else if (arguments == 0 && kind == kInt32) countName = [IL2CppBridge nameOfMethod:member];
        else if (arguments == 1 && kind == kString) dataName = [IL2CppBridge nameOfMethod:member];
    }
    if (!dataClassName || !countName || !dataName) {
        ZLog(@"[Lethe] static data interface has an unexpected shape");
        return;
    }

    size_t assemblyCount = 0;
    void **assemblies = getAssemblies(domainGet(), &assemblyCount);
    for (size_t i = 0; i < assemblyCount; i++) {
        void *image = getImage(assemblies[i]);
        if (!strstr(imageName(image), "Assembly-CSharp")) continue;
        size_t count = classCount(image);
        for (size_t j = 0; j < count && gSourceCount < sizeof(gSources) / sizeof(gSources[0]); j++) {
            void *klass = classAt(image, j);
            if (!klass || klass == interface || !assignable(interface, klass)) continue;
            const void *getDataClass = [IL2CppBridge methodOnClass:klass name:dataClassName argCount:0];
            const void *getCount = [IL2CppBridge methodOnClass:klass name:countName argCount:0];
            const void *getData = [IL2CppBridge methodOnClass:klass name:dataName argCount:1];
            if (!getDataClass || !getCount || !getData) continue;

            LMSource *source = &gSources[gSourceCount++];
            source->klass = klass;
            source->getDataClass = getDataClass;
            source->countMethod = getCount;
            source->count = (LMCountFunction)*(void * const *)getCount;
            source->data = (LMDataFunction)*(void * const *)getData;
            BOOL data = zs_hook_il2cpp_virtual(klass, getData, (void *)LMData, NULL);
            BOOL counted = data && zs_hook_il2cpp_virtual(klass, getCount, (void *)LMCount, NULL);
            ZLog(@"[Lethe] static data source %lu hooked (count=%d data=%d)", (unsigned long)gSourceCount, counted, data);
            gContentHooked = gContentHooked || counted;
        }
    }
    if (!gSourceCount) ZLog(@"[Lethe] no static data sources found");
}

static void *LMInvoke(void *instance, void *klass, const char *name, int argCount, void **args) {
    const void *method = klass ? [IL2CppBridge methodOnClass:klass name:name argCount:argCount] : NULL;
    if (!method) return NULL;
    void *exception = NULL;
    void *result = [IL2CppBridge invokeMethod:method onInstance:instance args:args outException:&exception];
    return exception ? NULL : result;
}

static void *LMGet(void *instance, const char *getter) {
    return instance ? LMInvoke(instance, [IL2CppBridge classOfInstance:instance], getter, 0, NULL) : NULL;
}

static NSString *LMLanguage(void) {
    void *managerClass = [IL2CppBridge classNamed:"GlobalGameManager" inNamespace:"" assemblyContains:"Assembly-CSharp"];
    void *manager = LMInvoke(NULL, managerClass, "get_Instance", 0, NULL);
    void *language = LMGet(manager, "get_Lang");
    void *enumClass = [IL2CppBridge classNamed:"Enum" inNamespace:"System" assemblyContains:"mscorlib"];
    void *name = language ? LMInvoke(language, enumClass, "ToString", 0, NULL) : NULL;
    return name ? [IL2CppBridge nsStringFromIl2CppString:name].uppercaseString : @"EN";
}

static void *LMObjectFromJSON(NSString *json, void *type) {
    void *utility = [IL2CppBridge classNamed:"JsonUtility" inNamespace:"UnityEngine" assemblyContains:"JSONSerializeModule"];
    void *text = [IL2CppBridge il2CppStringFromNSString:json];
    void *publicArgs[] = { text, type };
    void *object = LMInvoke(NULL, utility, "FromJson", 2, publicArgs);
    if (object) return object;
    void *internalArgs[] = { text, NULL, type };
    return LMInvoke(NULL, utility, "FromJsonInternal", 3, internalArgs);
}

static NSString *LMMatchingFolder(NSString *parent, NSString *name) {
    for (NSString *candidate in [NSFileManager.defaultManager contentsOfDirectoryAtPath:parent error:nil]) {
        if ([candidate caseInsensitiveCompare:name] == NSOrderedSame) return [parent stringByAppendingPathComponent:candidate];
    }
    return nil;
}

static NSArray<NSDictionary *> *LMBuildTextPlan(NSString *language) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableDictionary<NSString *, NSDictionary *> *plan = [NSMutableDictionary dictionary];
    for (NSDictionary *mod in [LetheMods mods]) {
        if (![mod[@"enabled"] boolValue] || ![mod[@"texts"] unsignedIntegerValue]) continue;
        NSString *root = [[LMRoot() stringByAppendingPathComponent:mod[@"id"]] stringByAppendingPathComponent:kLMStoredLocale];
        NSString *folder = LMMatchingFolder(root, language) ?: LMMatchingFolder(root, @"EN");
        if (!folder) continue;
        for (NSString *listName in [fm contentsOfDirectoryAtPath:folder error:nil]) {
            NSString *listFolder = [folder stringByAppendingPathComponent:listName];
            NSArray<NSString *> *names = [[fm contentsOfDirectoryAtPath:listFolder error:nil]
                                          sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
            for (NSString *name in names) {
                NSDictionary *entries = LMReadJSON([listFolder stringByAppendingPathComponent:name]);
                if (![entries isKindOfClass:NSDictionary.class]) continue;
                for (NSString *key in entries) {
                    if (![entries[key] isKindOfClass:NSDictionary.class]) continue;
                    NSData *data = [NSJSONSerialization dataWithJSONObject:entries[key] options:0 error:nil];
                    if (!data) continue;
                    plan[[NSString stringWithFormat:@"%@/%@", listName, key]] = @{
                        @"list": listName,
                        @"key": key,
                        @"json": [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding],
                        @"mod": mod[@"id"]
                    };
                }
            }
        }
    }
    return plan.allValues;
}

static void *LMTextDictionary(void *textData, NSString *listName) {
    NSString *property = [listName isEqualToString:@"bufffAbilityList"] ? @"buffAbilityList" : listName;
    if (!property.length) return NULL;
    NSString *getter = [NSString stringWithFormat:@"get_%@%@", [property substringToIndex:1].uppercaseString, [property substringFromIndex:1]];
    void *list = LMGet(textData, getter.UTF8String);
    int32_t offset = list ? [IL2CppBridge fieldOffsetOnClass:[IL2CppBridge classOfInstance:list] name:"_dic"] : -1;
    return offset >= 0 ? *(void **)((uint8_t *)list + offset) : NULL;
}

static void LMApplyText(void) {
    void *textClass = [IL2CppBridge classNamed:"TextDataManager" inNamespace:"" assemblyContains:"Assembly-CSharp"];
    void *textData = LMInvoke(NULL, textClass, "get_Instance", 0, NULL);
    if (!textData) return;

    NSString *language = LMLanguage();
    if (!gTextPlan || ![gTextPlanLanguage isEqualToString:language]) {
        gTextPlan = LMBuildTextPlan(language);
        gTextPlanLanguage = language;
        [gTextObjects removeAllObjects];
        [gTextMissingLists removeAllObjects];
    }
    if (!gTextPlan.count) return;

    NSMutableDictionary<NSString *, NSNumber *> *applied = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSValue *> *dictionaries = [NSMutableDictionary dictionary];
    NSUInteger added = 0, replaced = 0, restored = 0, failed = 0;

    for (NSDictionary *item in gTextPlan) {
        NSString *listName = item[@"list"];
        NSValue *cached = dictionaries[listName];
        if (!cached) {
            cached = [NSValue valueWithPointer:LMTextDictionary(textData, listName)];
            dictionaries[listName] = cached;
        }
        void *dictionary = cached.pointerValue;
        if (!dictionary) {
            if (![gTextMissingLists containsObject:listName]) {
                [gTextMissingLists addObject:listName];
                ZLog(@"[Lethe] text list %@ is not available yet", listName);
            }
            continue;
        }

        void *dictionaryClass = [IL2CppBridge classOfInstance:dictionary];
        void *keyArgs[] = { [IL2CppBridge il2CppStringFromNSString:item[@"key"]] };
        void *boxed = LMInvoke(dictionary, dictionaryClass, "ContainsKey", 1, keyArgs);
        BOOL exists = boxed && *(bool *)((uint8_t *)boxed + 0x10);
        void *current = exists ? LMInvoke(dictionary, dictionaryClass, "get_Item", 1, keyArgs) : NULL;

        NSString *identifier = [NSString stringWithFormat:@"%@/%@", listName, item[@"key"]];
        NSValue *previous = gTextObjects[identifier];
        NSString *modID = item[@"mod"];
        if (current && previous.pointerValue == current) {
            applied[modID] = @(applied[modID].unsignedIntegerValue + 1);
            continue;
        }

        const void *setItem = [IL2CppBridge methodOnClass:dictionaryClass name:"set_Item" argCount:2];
        void *valueClass = setItem ? [IL2CppBridge classFromType:[IL2CppBridge paramTypeForMethod:setItem index:1]] : NULL;
        void *type = valueClass ? [IL2CppBridge reflectionTypeForClass:valueClass] : NULL;
        void *value = type ? LMObjectFromJSON(item[@"json"], type) : NULL;
        if (!value) {
            failed++;
            continue;
        }
        void *args[] = { keyArgs[0], value };
        void *exception = NULL;
        [IL2CppBridge invokeMethod:setItem onInstance:dictionary args:args outException:&exception];
        if (exception) {
            failed++;
            continue;
        }
        gTextObjects[identifier] = [NSValue valueWithPointer:value];
        applied[modID] = @(applied[modID].unsignedIntegerValue + 1);
        if (previous) restored++;
        else if (exists) replaced++;
        else added++;
    }

    if (added || replaced || restored) {
        ZLog(@"[Lethe] text (%@): %lu added, %lu replaced, %lu restored after a game reload, %lu failed",
             language, (unsigned long)added, (unsigned long)replaced, (unsigned long)restored, (unsigned long)failed);
    }
    for (NSString *modID in applied) gTextApplied[modID] = applied[modID];
}

static void LMStartTextWatch(void) {
    static dispatch_source_t timer;
    timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), NSEC_PER_SEC, NSEC_PER_SEC / 4);
    dispatch_source_set_event_handler(timer, ^{
        @autoreleasepool {
            LMApplyText();
        }
    });
    dispatch_resume(timer);
}

static BOOL LMAlive(void *object) {
    return object && *(void **)((uint8_t *)object + 0x10);
}

static void *LMField(void *instance, const char *name) {
    if (!instance) return NULL;
    int32_t offset = [IL2CppBridge fieldOffsetOnClass:[IL2CppBridge classOfInstance:instance] name:name];
    return offset >= 0 ? *(void **)((uint8_t *)instance + offset) : NULL;
}

static void LMRetainUnityObject(void *object) {
    uintptr_t (*gcHandle)(void *, bool) = dlsym(RTLD_DEFAULT, "il2cpp_gchandle_new");
    if (gcHandle) gcHandle(object, false);
    int32_t hideFlags = 61;
    void *args[] = { &hideFlags };
    LMInvoke(object, [IL2CppBridge classOfInstance:object], "set_hideFlags", 1, args);
}

static NSMutableData *LMDecodePNG(NSString *path, int32_t *outWidth, int32_t *outHeight) {
    CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:path], NULL);
    if (!source) return nil;
    CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
    CFRelease(source);
    if (!image) return nil;
    size_t width = CGImageGetWidth(image);
    size_t height = CGImageGetHeight(image);
    if (!width || !height || width > 2048 || height > 2048) {
        CGImageRelease(image);
        return nil;
    }

    NSMutableData *pixels = [NSMutableData dataWithLength:width * height * 4];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(pixels.mutableBytes, width, height, 8, width * 4, space,
                                                 (CGBitmapInfo)kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(space);
    if (!context) {
        CGImageRelease(image);
        return nil;
    }
    CGContextTranslateCTM(context, 0, height);
    CGContextScaleCTM(context, 1, -1);
    CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);
    CGContextRelease(context);
    CGImageRelease(image);

    uint8_t *bytes = pixels.mutableBytes;
    for (size_t i = 0; i < width * height * 4; i += 4) {
        uint8_t alpha = bytes[i + 3];
        if (!alpha || alpha == 255) continue;
        for (size_t c = 0; c < 3; c++) bytes[i + c] = (uint8_t)MIN(255, bytes[i + c] * 255 / alpha);
    }
    *outWidth = (int32_t)width;
    *outHeight = (int32_t)height;
    return pixels;
}

static const void *LMTextureConstructor(void *textureClass) {
    void *stringClass = [IL2CppBridge classNamed:"String" inNamespace:"System" assemblyContains:"mscorlib"];
    void *iterator = NULL;
    const void *method;
    while ((method = [IL2CppBridge nextMethodOnClass:textureClass iterator:&iterator])) {
        if (strcmp([IL2CppBridge nameOfMethod:method], ".ctor") || [IL2CppBridge paramCountOfMethod:method] != 8) continue;
        const void *last = [IL2CppBridge paramTypeForMethod:method index:7];
        if (last && [IL2CppBridge classFromType:last] == stringClass) return method;
    }
    return NULL;
}

static void *LMCreateSprite(NSString *path) {
    int32_t width = 0, height = 0;
    NSMutableData *pixels = LMDecodePNG(path, &width, &height);
    void *textureClass = [IL2CppBridge classNamed:"Texture2D" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    void *spriteClass = [IL2CppBridge classNamed:"Sprite" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    if (!pixels || !textureClass || !spriteClass) return NULL;

    const void *constructor = LMTextureConstructor(textureClass);
    void *texture = constructor ? [IL2CppBridge newObjectForClass:textureClass] : NULL;
    if (!texture) return NULL;
    int32_t format = 4, mipCount = 1;
    bool linear = false, uninitialized = false, ignoreLimit = true;
    void *constructorArgs[] = { &width, &height, &format, &mipCount, &linear, &uninitialized, &ignoreLimit, NULL };
    void *exception = NULL;
    [IL2CppBridge invokeMethod:constructor onInstance:texture args:constructorArgs outException:&exception];
    if (exception || !LMAlive(texture)) return NULL;
    LMRetainUnityObject(texture);

    void *data = pixels.mutableBytes;
    int32_t size = (int32_t)pixels.length;
    void *loadArgs[] = { &data, &size };
    LMInvoke(texture, textureClass, "LoadRawTextureData", 2, loadArgs);
    LMInvoke(texture, textureClass, "Apply", 0, NULL);

    float rect[4] = { 0, 0, (float)width, (float)height };
    float pivot[2] = { 0.5f, 0.5f };
    float pixelsPerUnit = 100;
    uint32_t extrude = 0;
    void *spriteArgs[] = { texture, rect, pivot, &pixelsPerUnit, &extrude };
    void *sprite = LMInvoke(NULL, spriteClass, "Create", 5, spriteArgs);
    if (sprite) LMRetainUnityObject(sprite);
    return sprite;
}

static void *LMSpriteForKey(NSString *key) {
    NSString *path = gSpritePaths[key];
    if (!path) return NULL;
    void *sprite = gSprites[key].pointerValue;
    if (LMAlive(sprite)) return sprite;
    if (gSprites[key] && !sprite) return NULL;
    sprite = LMCreateSprite(path);
    gSprites[key] = [NSValue valueWithPointer:sprite];
    if (!sprite) ZLog(@"[Lethe] sprite %@ could not be created", key);
    return sprite;
}

static NSString *LMSpriteKeyForID(int32_t skillID) {
    NSString *key = [NSString stringWithFormat:@"skill_%d", skillID];
    return gSpritePaths[key] ? key : nil;
}

static NSString *LMSpriteKeyForSkill(void *skill) {
    if (!skill) return nil;
    void *icon = LMGet(skill, "GetSkillIconID");
    if (icon) {
        NSString *key = [@"skill_" stringByAppendingString:[IL2CppBridge nsStringFromIl2CppString:icon] ?: @""];
        if (gSpritePaths[key]) return key;
    }
    void *boxed = LMGet(skill, "GetID");
    return boxed ? LMSpriteKeyForID(*(int32_t *)((uint8_t *)boxed + 0x10)) : nil;
}

static void LMShowSprite(void *image, NSString *key, NSString *origin) {
    if (!key || !LMAlive(image)) return;
    void *sprite = LMSpriteForKey(key);
    if (!sprite || LMGet(image, "get_sprite") == sprite) return;
    void *imageClass = [IL2CppBridge classOfInstance:image];
    void *spriteArgs[] = { sprite };
    LMInvoke(image, imageClass, "set_sprite", 1, spriteArgs);
    bool enabled = true;
    void *enabledArgs[] = { &enabled };
    LMInvoke(image, imageClass, "set_enabled", 1, enabledArgs);
    void *object = LMGet(image, "get_gameObject");
    if (object) LMInvoke(object, [IL2CppBridge classOfInstance:object], "SetActive", 1, enabledArgs);
    NSString *shown = [NSString stringWithFormat:@"%@ on %@", key, origin];
    if (![gSpritesShown containsObject:shown]) {
        [gSpritesShown addObject:shown];
        ZLog(@"[Lethe] sprite %@", shown);
    }
}

static void LMLoadSpritePaths(void) {
    NSMutableDictionary<NSString *, NSString *> *paths = [NSMutableDictionary dictionary];
    for (NSDictionary *mod in [LetheMods mods]) {
        if (![mod[@"enabled"] boolValue]) continue;
        NSString *folder = [[LMRoot() stringByAppendingPathComponent:mod[@"id"]] stringByAppendingPathComponent:kLMStoredSprites];
        for (NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:folder error:nil]) {
            paths[name.stringByDeletingPathExtension] = [folder stringByAppendingPathComponent:name];
        }
    }
    gSpritePaths = paths;
    [gSprites removeAllObjects];
    [gSpritesShown removeAllObjects];
}

static void *LMHookGetSkillSprite(void *skill, void *a1, void *a2, void *a3, void *a4, void *a5) {
    if (gSpritePaths.count) {
        @autoreleasepool {
            NSString *key = LMSpriteKeyForSkill(skill);
            void *sprite = key ? LMSpriteForKey(key) : NULL;
            if (sprite) return sprite;
        }
    }
    return gOrigGetSkillSprite ? gOrigGetSkillSprite(skill, a1, a2, a3, a4, a5) : NULL;
}

static void LMHookSetIcon(void *icon, void *uiData, void *skill, void *a3, void *a4, void *a5) {
    int32_t skillID = uiData ? *(int32_t *)uiData : 0;
    if (gOrigSetIcon) gOrigSetIcon(icon, uiData, skill, a3, a4, a5);
    if (!gSpritePaths.count) return;
    @autoreleasepool {
        NSString *key = LMSpriteKeyForSkill(skill) ?: LMSpriteKeyForID(skillID);
        LMShowSprite(LMField(icon, "img_skillIcon"), key, @"skill icon");
    }
}

static void LMHookSetSkill(void *slot, void *sin, void *isEgo, void *a3, void *a4, void *a5) {
    if (gOrigSetSkill) gOrigSetSkill(slot, sin, isEgo, a3, a4, a5);
    if (!gSpritePaths.count) return;
    @autoreleasepool {
        LMShowSprite(LMField(slot, "img_skillIcon"), LMSpriteKeyForSkill(LMField(slot, "_skill")), @"battle slot");
    }
}

static BOOL LMHookSite(const char *namespaze, const char *className, const char *methodName, int argCount,
                       void *replacement, void **original) {
    if (zs_hook_site_named(namespaze, className, "Assembly-CSharp", methodName, argCount, replacement, original)) return YES;
    ZLog(@"[Lethe] %s.%s not hooked: %s", className, methodName,
         zs_hook_site_failure_reason(namespaze, className, "Assembly-CSharp", methodName, argCount));
    return NO;
}

static void LMInstallSpriteHooks(void) {
    LMLoadSpritePaths();
    BOOL sprite = LMHookSite("", "SkillModel", "GetSkillSprite", 0,
                             (void *)LMHookGetSkillSprite, (void **)&gOrigGetSkillSprite);
    BOOL icon = LMHookSite("BattleUI.BattleUnit", "SkillIconUI", "SetIcon", 2,
                           (void *)LMHookSetIcon, (void **)&gOrigSetIcon);
    BOOL slot = LMHookSite("BattleUI.Operation", "OperationSkillSlot", "SetSkill", 2,
                           (void *)LMHookSetSkill, (void **)&gOrigSetSkill);
    gSpriteHooked = sprite && icon && slot;
}

static void LMChanged(void) {
    [LetheMods linkStaticMods];
    @synchronized (gContent) {
        [gContent removeAllObjects];
    }
    dispatch_async(dispatch_get_main_queue(), ^{
        gTextPlan = nil;
        [gTextApplied removeAllObjects];
        LMLoadSpritePaths();
    });
    dispatch_async(LMQueue(), ^{
        gGeneration++;
        if (gUserAuth && !gSyncing) LMStartSync();
        LMNotify();
    });
}

@implementation LetheMods

+ (void)linkStaticMods {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *target = LMStaticModsRoot();
    [fm createDirectoryAtPath:target withIntermediateDirectories:YES attributes:nil error:nil];
    for (NSString *name in [fm contentsOfDirectoryAtPath:target error:nil]) {
        NSString *path = [target stringByAppendingPathComponent:name];
        NSString *destination = [fm destinationOfSymbolicLinkAtPath:path error:nil];
        if ([destination containsString:@"/ZSLethe/Mods/"]) [fm removeItemAtPath:path error:nil];
    }
    NSUInteger linked = 0;
    for (NSDictionary *mod in [self mods]) {
        if (![mod[@"enabled"] boolValue]) continue;
        NSString *source = [[LMRoot() stringByAppendingPathComponent:mod[@"id"]] stringByAppendingPathComponent:kLMStoredSource];
        if (![fm fileExistsAtPath:source]) {
            if (![mod[@"dlls"] unsignedIntegerValue]) ZLog(@"[Lethe] %@ was imported by an older build, import it again for Lethe.dll to see it", mod[@"name"]);
            continue;
        }
        NSString *name = [mod[@"name"] stringByReplacingOccurrencesOfString:@"/" withString:@"_"];
        NSError *error = nil;
        if ([fm createSymbolicLinkAtPath:[target stringByAppendingPathComponent:name] withDestinationPath:source error:&error]) linked++;
        else ZLog(@"[Lethe] could not link %@ for Lethe.dll: %@", name, error.localizedDescription);
    }
    ZLog(@"[Lethe] %lu mod(s) linked into %@", (unsigned long)linked, target);
}

+ (NSArray<NSDictionary *> *)mods {
    NSMutableArray<NSDictionary *> *mods = [NSMutableArray array];
    for (NSString *modID in [NSFileManager.defaultManager contentsOfDirectoryAtPath:LMRoot() error:nil]) {
        NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:LMInfoPath(modID)];
        if (!info) continue;
        NSMutableDictionary *mod = [info mutableCopy];
        mod[@"id"] = modID;
        [mods addObject:mod];
    }
    [mods sortUsingDescriptors:@[[NSSortDescriptor sortDescriptorWithKey:@"added" ascending:YES]]];
    return mods;
}

+ (NSArray<NSString *> *)importDllAtURL:(NSURL *)url {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *source = url.path;
    NSString *fileName = url.lastPathComponent;
    NSString *name = fileName.stringByDeletingPathExtension;
    NSFileHandle *handle = [NSFileHandle fileHandleForReadingAtPath:source];
    NSData *magic = [handle readDataOfLength:2];
    [handle closeFile];
    if (magic.length < 2 || memcmp(magic.bytes, "MZ", 2) != 0) {
        return @[[NSString stringWithFormat:@"%@: not a .NET assembly", fileName]];
    }
    NSDictionary *existing = nil;
    for (NSDictionary *candidate in [self mods]) {
        if ([candidate[@"name"] isEqualToString:name]) existing = candidate;
    }
    NSString *modID = existing[@"id"] ?: NSUUID.UUID.UUIDString;
    NSString *destination = [LMRoot() stringByAppendingPathComponent:modID];
    NSString *folder = [destination stringByAppendingPathComponent:kLMStoredDlls];
    [fm removeItemAtPath:folder error:nil];
    [fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
    NSString *target = [folder stringByAppendingPathComponent:fileName];
    if (![fm copyItemAtPath:source toPath:target error:nil]) {
        return @[[NSString stringWithFormat:@"%@: could not be saved", name]];
    }
    NSMutableDictionary *info = existing ? [existing mutableCopy] : [NSMutableDictionary dictionary];
    [info removeObjectForKey:@"id"];
    info[@"name"] = name;
    info[@"enabled"] = existing[@"enabled"] ?: @YES;
    info[@"added"] = existing[@"added"] ?: NSDate.date;
    info[@"kinds"] = existing[@"kinds"] ?: @{};
    info[@"texts"] = existing[@"texts"] ?: @0;
    info[@"sprites"] = existing[@"sprites"] ?: @0;
    info[@"dlls"] = @1;
    info[@"unsupported"] = existing[@"unsupported"] ?: @[];
    if (![info writeToFile:LMInfoPath(modID) atomically:YES]) {
        [fm removeItemAtPath:destination error:nil];
        return @[[NSString stringWithFormat:@"%@: could not be saved", name]];
    }
    return @[[NSString stringWithFormat:@"%@: %@", name, existing ? @"updated" : @"imported"]];
}

+ (NSArray<NSString *> *)importModsAtURL:(NSURL *)url {
    NSFileManager *fm = NSFileManager.defaultManager;
    BOOL accessing = [url startAccessingSecurityScopedResource];
    NSString *temporary = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSString *source = url.path;
    NSString *fallbackName = url.lastPathComponent.stringByDeletingPathExtension;
    NSString *prefix = url.lastPathComponent;
    NSMutableArray<NSString *> *lines = [NSMutableArray array];

    BOOL isDirectory = NO;
    [fm fileExistsAtPath:source isDirectory:&isDirectory];
    if (!isDirectory && [source.pathExtension caseInsensitiveCompare:@"dll"] == NSOrderedSame) {
        NSArray<NSString *> *dllLines = [self importDllAtURL:url];
        if (accessing) [url stopAccessingSecurityScopedResource];
        LMChanged();
        return dllLines;
    }
    if (!isDirectory) {
        NSError *error = nil;
        if (![LunartiqueModArchive extractAllEntriesOfZipAtURL:url toDirectoryURL:[NSURL fileURLWithPath:temporary isDirectory:YES] error:&error]) {
            if (accessing) [url stopAccessingSecurityScopedResource];
            [fm removeItemAtPath:temporary error:nil];
            return @[[NSString stringWithFormat:@"%@: %@", url.lastPathComponent, error.localizedDescription ?: @"not a zip or folder"]];
        }
        source = temporary;
        prefix = nil;
    }

    NSMutableDictionary<NSString *, NSMutableDictionary *> *found = [NSMutableDictionary dictionary];
    for (NSString *relative in [fm enumeratorAtPath:source]) {
        NSString *path = [source stringByAppendingPathComponent:relative];
        BOOL directory = NO;
        if (![fm fileExistsAtPath:path isDirectory:&directory] || directory) continue;

        NSArray<NSString *> *parts = prefix ? [@[prefix] arrayByAddingObjectsFromArray:relative.pathComponents] : relative.pathComponents;
        if ([parts containsObject:@"__MACOSX"] || [parts.lastObject hasPrefix:@"."]) continue;
        if ([parts.lastObject.pathExtension caseInsensitiveCompare:@"dll"] == NSOrderedSame) {
            NSInteger dllIndex = LMDllFolderIndex(parts);
            NSUInteger rootEnd = dllIndex == NSNotFound ? parts.count - 1 : (NSUInteger)dllIndex;
            NSString *root = [[parts subarrayWithRange:NSMakeRange(0, rootEnd)] componentsJoinedByString:@"/"];
            NSMutableDictionary *mod = found[root];
            if (!mod) {
                NSString *modName = rootEnd > 0 ? parts[rootEnd - 1] : fallbackName;
                mod = [@{@"name": modName, @"files": [NSMutableArray array],
                         @"unsupported": [NSMutableSet set], @"errors": [NSMutableArray array]} mutableCopy];
                found[root] = mod;
            }
            [mod[@"files"] addObject:@{@"folder": kLMStoredDlls, @"kind": kLMStoredDlls, @"path": path}];
            continue;
        }
        NSUInteger motionIndex = [parts indexOfObjectPassingTest:^BOOL(NSString *part, NSUInteger i, BOOL *stop) {
            return ([part isEqualToString:kLMMotionsFolder] || [part isEqualToString:kLMAppearancesFolder]) && i + 1 < parts.count;
        }];
        if (motionIndex != NSNotFound) {
            NSString *root = [[parts subarrayWithRange:NSMakeRange(0, motionIndex)] componentsJoinedByString:@"/"];
            NSMutableDictionary *mod = found[root];
            if (!mod) {
                NSString *modName = motionIndex > 0 ? parts[motionIndex - 1] : fallbackName;
                mod = [@{@"name": modName, @"files": [NSMutableArray array],
                         @"unsupported": [NSMutableSet set], @"errors": [NSMutableArray array]} mutableCopy];
                found[root] = mod;
            }
            NSString *relative = [[parts subarrayWithRange:NSMakeRange(motionIndex, parts.count - motionIndex)] componentsJoinedByString:@"/"];
            [mod[@"files"] addObject:@{@"folder": kLMStoredMotions, @"kind": kLMStoredMotions, @"path": path, @"relative": relative}];
            continue;
        }
        NSUInteger index = [parts indexOfObjectPassingTest:^BOOL(NSString *part, NSUInteger i, BOOL *stop) {
            return [part hasPrefix:@"custom_"] && i + 1 < parts.count;
        }];
        if (index == NSNotFound) continue;

        NSString *root = [[parts subarrayWithRange:NSMakeRange(0, index)] componentsJoinedByString:@"/"];
        NSMutableDictionary *mod = found[root];
        if (!mod) {
            mod = [@{@"name": index ? parts[index - 1] : fallbackName, @"files": [NSMutableArray array],
                     @"unsupported": [NSMutableSet set], @"errors": [NSMutableArray array]} mutableCopy];
            found[root] = mod;
        }

        BOOL isData = [parts[index] isEqualToString:kLMDataFolder] && index + 2 < parts.count;
        BOOL isText = [parts[index] isEqualToString:kLMLocaleFolder] && index + 4 == parts.count;
        NSString *kind = isData ? parts[index + 1] : nil;
        if ([parts[index] isEqualToString:kLMSpriteFolder]) {
            NSString *file = parts.lastObject;
            if ([file hasPrefix:@"skill_"] && [file.pathExtension isEqualToString:@"png"]) {
                [mod[@"files"] addObject:@{@"folder": kLMStoredSprites, @"kind": kLMStoredSprites, @"path": path}];
            } else {
                [mod[@"unsupported"] addObject:@"custom_sprites other than skill icons"];
            }
            continue;
        }
        if ([parts[index] isEqualToString:kLMDllFolder]) {
            NSString *file = parts.lastObject;
            if (index + 2 == parts.count && [file.pathExtension caseInsensitiveCompare:@"dll"] == NSOrderedSame) {
                [mod[@"files"] addObject:@{@"folder": kLMStoredDlls, @"kind": kLMStoredDlls, @"path": path}];
            } else {
                [mod[@"unsupported"] addObject:@"custom_dlls entries other than .dll files"];
            }
            continue;
        }
        if ((!kind || !LMValidKind(kind)) && !isText) {
            [mod[@"unsupported"] addObject:kind ?: parts[index]];
            continue;
        }
        if ([parts.lastObject.pathExtension caseInsensitiveCompare:@"json"] != NSOrderedSame) continue;

        id json = LMReadJSON(path);
        BOOL valid = [json isKindOfClass:NSDictionary.class] &&
                     (isText || [kind isEqualToString:kLMUnlistedKind] || [json[@"list"] isKindOfClass:NSArray.class]);
        NSString *folder = isText ? [NSString pathWithComponents:@[kLMStoredLocale, parts[index + 1], parts[index + 2]]] : kind;
        if (!valid) [mod[@"errors"] addObject:[NSString stringWithFormat:@"%@/%@", folder, parts.lastObject]];
        else [mod[@"files"] addObject:@{@"folder": folder, @"kind": kind ?: kLMStoredLocale, @"path": path}];
    }

    for (NSString *relative in [fm enumeratorAtPath:source]) {
        NSString *path = [source stringByAppendingPathComponent:relative];
        BOOL directory = NO;
        if (![fm fileExistsAtPath:path isDirectory:&directory] || directory) continue;

        NSArray<NSString *> *parts = prefix ? [@[prefix] arrayByAddingObjectsFromArray:relative.pathComponents] : relative.pathComponents;
        if ([parts containsObject:@"__MACOSX"] || [parts.lastObject hasPrefix:@"."]) continue;
        if ([parts.lastObject.pathExtension caseInsensitiveCompare:@"dll"] == NSOrderedSame) continue;
        for (NSUInteger depth = parts.count; depth-- > 0;) {
            NSString *root = [[parts subarrayWithRange:NSMakeRange(0, depth)] componentsJoinedByString:@"/"];
            NSMutableDictionary *mod = found[root];
            if (!mod) continue;
            NSString *inside = [[parts subarrayWithRange:NSMakeRange(depth, parts.count - depth)] componentsJoinedByString:@"/"];
            if (!mod[@"source"]) mod[@"source"] = [NSMutableArray array];
            [mod[@"source"] addObject:@{@"path": path, @"relative": inside}];
            break;
        }
    }

    if (!found.count) [lines addObject:[NSString stringWithFormat:@"%@: no Lethe mod found (expected custom_* folders or .dll files)", url.lastPathComponent]];

    for (NSDictionary *mod in found.allValues) {
        NSString *name = mod[@"name"];
        if ([mod[@"errors"] count]) {
            [lines addObject:[NSString stringWithFormat:@"%@: broken JSON in %@", name, [mod[@"errors"] componentsJoinedByString:@", "]]];
            continue;
        }
        if (![mod[@"files"] count] && ![mod[@"source"] count]) {
            [lines addObject:[NSString stringWithFormat:@"%@: not supported yet (%@)", name,
                              [[mod[@"unsupported"] allObjects] componentsJoinedByString:@", "]]];
            continue;
        }

        NSDictionary *existing = nil;
        for (NSDictionary *candidate in [self mods]) {
            if ([candidate[@"name"] isEqualToString:name]) existing = candidate;
        }
        NSString *modID = existing[@"id"] ?: NSUUID.UUID.UUIDString;
        NSString *destination = [LMRoot() stringByAppendingPathComponent:modID];
        [fm removeItemAtPath:destination error:nil];

        NSMutableDictionary<NSString *, NSNumber *> *kinds = [NSMutableDictionary dictionary];
        BOOL copied = YES;
        for (NSDictionary *file in mod[@"files"]) {
            NSString *kind = file[@"kind"];
            NSString *folder = [destination stringByAppendingPathComponent:file[@"folder"]];
            NSString *stored = nil;
            if ([kind isEqualToString:kLMStoredMotions]) {
                NSString *relative = file[@"relative"] ?: [file[@"path"] lastPathComponent];
                folder = [destination stringByAppendingPathComponent:relative.stringByDeletingLastPathComponent];
                stored = relative.lastPathComponent;
            }
            [fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
            NSUInteger number = kinds[kind].unsignedIntegerValue;
            if (!stored) {
                stored = ([kind isEqualToString:kLMStoredSprites] || [kind isEqualToString:kLMStoredDlls])
                    ? [file[@"path"] lastPathComponent]
                    : [NSString stringWithFormat:@"%lu-%@", (unsigned long)number, [file[@"path"] lastPathComponent]];
            }
            NSString *target = [folder stringByAppendingPathComponent:stored];
            copied = [fm copyItemAtPath:file[@"path"] toPath:target error:nil] && copied;
            kinds[kind] = @(number + 1);
        }
        for (NSDictionary *file in mod[@"source"]) {
            NSString *stored = [[destination stringByAppendingPathComponent:kLMStoredSource] stringByAppendingPathComponent:file[@"relative"]];
            [fm createDirectoryAtPath:stored.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
            copied = [fm copyItemAtPath:file[@"path"] toPath:stored error:nil] && copied;
        }
        NSNumber *texts = kinds[kLMStoredLocale] ?: @0;
        [kinds removeObjectForKey:kLMStoredLocale];
        NSNumber *sprites = kinds[kLMStoredSprites] ?: @0;
        [kinds removeObjectForKey:kLMStoredSprites];
        NSNumber *dlls = kinds[kLMStoredDlls] ?: @0;
        [kinds removeObjectForKey:kLMStoredDlls];
        NSNumber *motions = kinds[kLMStoredMotions] ?: @0;
        [kinds removeObjectForKey:kLMStoredMotions];

        NSDictionary *info = @{@"name": name,
                               @"enabled": existing[@"enabled"] ?: @YES,
                               @"added": existing[@"added"] ?: NSDate.date,
                               @"kinds": kinds,
                               @"texts": texts,
                               @"sprites": sprites,
                               @"dlls": dlls,
                               @"motions": motions,
                               @"unsupported": [mod[@"unsupported"] allObjects]};
        if (!copied || ![info writeToFile:LMInfoPath(modID) atomically:YES]) {
            [fm removeItemAtPath:destination error:nil];
            [lines addObject:[NSString stringWithFormat:@"%@: could not be saved", name]];
            continue;
        }
        [lines addObject:[NSString stringWithFormat:@"%@: %@", name, existing ? @"updated" : @"imported"]];
    }

    if (accessing) [url stopAccessingSecurityScopedResource];
    [fm removeItemAtPath:temporary error:nil];
    LMChanged();
    return lines;
}

+ (void)setEnabled:(BOOL)enabled forModID:(NSString *)modID {
    NSMutableDictionary *info = [[NSDictionary dictionaryWithContentsOfFile:LMInfoPath(modID)] mutableCopy];
    if (!info) return;
    info[@"enabled"] = @(enabled);
    [info writeToFile:LMInfoPath(modID) atomically:YES];
    LMChanged();
}

+ (void)deleteModID:(NSString *)modID {
    if (!modID.length) return;
    [NSFileManager.defaultManager removeItemAtPath:[LMRoot() stringByAppendingPathComponent:modID] error:nil];
    LMChanged();
}

+ (NSString *)statusForMod:(NSDictionary *)mod {
    __block NSDictionary<NSString *, NSString *> *results = nil;
    __block BOOL pending = NO;
    __block BOOL signedIn = NO;
    dispatch_sync(LMQueue(), ^{
        results = gResults;
        pending = gSyncing;
        signedIn = gUserAuth != nil;
    });

    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    NSDictionary<NSString *, NSNumber *> *kinds = mod[@"kinds"];
    for (NSString *kind in [kinds.allKeys sortedArrayUsingSelector:@selector(compare:)]) {
        NSUInteger count = kinds[kind].unsignedIntegerValue;
        [lines addObject:[NSString stringWithFormat:@"%@ (%lu file%@)", kind, (unsigned long)count, count == 1 ? @"" : @"s"]];
        if (![mod[@"enabled"] boolValue]) continue;
        NSString *state = pending ? @"Uploading\u2026" : (results[kind] ?: (signedIn ? @"Not uploaded" : @"Uploads at sign-in"));
        [lines addObject:state];
        if ([kind isEqualToString:kLMUnlistedKind]) continue;
        BOOL served = NO;
        @synchronized (gServed) {
            served = [gServed containsObject:kind] ||
                     [gServed containsObject:[kind stringByReplacingOccurrencesOfString:@"_" withString:@"-"]];
        }
        [lines addObject:served ? @"Loaded by the game" : (gContentHooked ? @"Not read by the game yet" : @"Game loader not installed")];
    }
    NSUInteger texts = [mod[@"texts"] unsignedIntegerValue];
    if (texts) {
        [lines addObject:[NSString stringWithFormat:@"Text (%lu file%@)", (unsigned long)texts, texts == 1 ? @"" : @"s"]];
        NSNumber *applied = gTextApplied[mod[@"id"]];
        if ([mod[@"enabled"] boolValue]) {
            [lines addObject:applied ? [NSString stringWithFormat:@"%@ entries applied", applied] : @"Applies when the next screen loads"];
        }
    }
    NSUInteger sprites = [mod[@"sprites"] unsignedIntegerValue];
    if (sprites) {
        [lines addObject:[NSString stringWithFormat:@"Skill icons (%lu file%@)", (unsigned long)sprites, sprites == 1 ? @"" : @"s"]];
        if (!gSpriteHooked) [lines addObject:@"Run /patchbinary and relaunch to show skill icons"];
    }
    NSUInteger dlls = [mod[@"dlls"] unsignedIntegerValue];
    if (dlls) {
        [lines addObject:[NSString stringWithFormat:@"DLL mods (%lu file%@)", (unsigned long)dlls, dlls == 1 ? @"" : @"s"]];
        if ([mod[@"enabled"] boolValue]) {
            if ([LetheInterpLoader dllModsEnabled]) [lines addObjectsFromArray:[LetheInterpLoader dllStatusLinesForMod:mod]];
            else [lines addObject:@"Disabled in settings"];
        }
    }
    NSUInteger motions = [mod[@"motions"] unsignedIntegerValue];
    if (motions) {
        [lines addObject:[NSString stringWithFormat:@"Custom motions (%lu file%@)", (unsigned long)motions, motions == 1 ? @"" : @"s"]];
        if ([mod[@"enabled"] boolValue]) [lines addObject:@"Scanned at launch by motions"];
    }
    if ([mod[@"unsupported"] count]) {
        [lines addObject:[NSString stringWithFormat:@"Not loaded: %@", [mod[@"unsupported"] componentsJoinedByString:@", "]]];
    }
    return [lines componentsJoinedByString:@"\n"];
}

static BOOL gContentLoadingStarted;
static BOOL gContentLoadingPreparing;

+ (void)startContentLoading {
    zs_on_unity_ready(^{
        [LetheInterpLoader whenJitAcquired:^{
            if (gContentLoadingStarted || gContentLoadingPreparing) return;
            gContentLoadingPreparing = YES;
            [LetheInterpLoader prepareManagedRuntimeWithCompletion:^(BOOL ready) {
                gContentLoadingPreparing = NO;
                if (gContentLoadingStarted) return;
                gContentLoadingStarted = YES;
                [LetheMods contentLoadingReady];
            }];
        }];
    });
}

+ (void)contentLoadingReady {
    BOOL hasStaticLethe = [LetheInterpLoader staticAssemblyNamed:@"Merged"];
    BOOL hasStaticScripts = [LetheInterpLoader staticAssemblyNamed:@"ModularSkillScripts"];
    BOOL hasStaticMotions = [LetheInterpLoader staticAssemblyNamed:@"motions"];
    if (hasStaticLethe) {
        ZLog(@"[Lethe] static Lethe.dll loaded; native Lethe content hooks disabled");
    } else {
        LMHookStaticData();
    }
    if (hasStaticScripts) {
        ZLog(@"[Lethe] static ModularSkillScripts.dll loaded; native ModularSkillScripts port disabled");
    } else {
        zs_lethe_scripts_install();
    }
    if (hasStaticMotions) {
        ZLog(@"[Lethe] static motions.dll loaded; native motions port disabled");
    } else {
        zs_motions_install();
    }
    [LetheInterpLoader startDllLoading];
    if (!hasStaticLethe) {
        dispatch_async(dispatch_get_main_queue(), ^{
            LMStartTextWatch();
            LMInstallSpriteHooks();
        });
    }
}

+ (void)initialize {
    if (self != LetheMods.class) return;
    gContent = [NSMutableDictionary dictionary];
    gServed = [NSMutableSet set];
    gTextApplied = [NSMutableDictionary dictionary];
    gTextObjects = [NSMutableDictionary dictionary];
    gTextMissingLists = [NSMutableSet set];
    gSprites = [NSMutableDictionary dictionary];
    gSpritesShown = [NSMutableSet set];
}

+ (void)syncWithUserAuth:(NSDictionary *)userAuth completion:(dispatch_block_t)completion {
    dispatch_async(LMQueue(), ^{
        gUserAuth = [userAuth copy];
        if (!gSyncing && gSyncedGeneration == gGeneration && [gSyncedAuthCode isEqual:userAuth[@"authCode"]]) {
            completion();
            return;
        }
        [gWaiting addObject:[completion copy]];
        if (!gSyncing) LMStartSync();
    });
}

@end
