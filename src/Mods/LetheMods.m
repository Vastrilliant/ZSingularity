#import "LetheMods.h"
#import "Mods.h"
#import "ZTweakLog.h"

NSNotificationName const ZSLetheModsDidChangeNotification = @"ZSLetheModsDidChange";

static NSString * const kLMUploadBase = @"https://api.lethelc.site/custom/upload/";
static NSString * const kLMDataFolder = @"custom_limbus_data";
static NSString * const kLMUnlistedKind = @"mirror-dungeon-common-data";
static const NSTimeInterval kLMUploadTimeout = 10;

static NSUInteger gGeneration = 1;
static NSUInteger gSyncedGeneration;
static NSString *gSyncedAuthCode;
static NSDictionary *gUserAuth;
static BOOL gSyncing;
static NSMutableArray<dispatch_block_t> *gWaiting;
static NSDictionary<NSString *, NSString *> *gResults;

static NSArray<NSString *> *LMKinds(void) {
    return @[@"mirrordungeon-theme-floor", @"personality", @"ego-gift-mirrordungeon",
             @"mirrordungeon-egogift-droppool", @"battle-mirrordungeon", kLMUnlistedKind];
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

    for (NSString *kind in LMKinds()) {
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

static void LMChanged(void) {
    dispatch_async(LMQueue(), ^{
        gGeneration++;
        if (gUserAuth && !gSyncing) LMStartSync();
        LMNotify();
    });
}

@implementation LetheMods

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
        NSString *kind = isData ? parts[index + 1] : nil;
        if (!kind || ![LMKinds() containsObject:kind]) {
            [mod[@"unsupported"] addObject:kind ?: parts[index]];
            continue;
        }
        if ([parts.lastObject.pathExtension caseInsensitiveCompare:@"json"] != NSOrderedSame) continue;

        id json = LMReadJSON(path);
        BOOL valid = [json isKindOfClass:NSDictionary.class] &&
                     ([kind isEqualToString:kLMUnlistedKind] || [json[@"list"] isKindOfClass:NSArray.class]);
        if (!valid) [mod[@"errors"] addObject:[NSString stringWithFormat:@"%@/%@", kind, parts.lastObject]];
        else [mod[@"files"] addObject:@{@"kind": kind, @"path": path}];
    }

    if (!found.count) [lines addObject:[NSString stringWithFormat:@"%@: no Lethe mod found", url.lastPathComponent]];

    for (NSDictionary *mod in found.allValues) {
        NSString *name = mod[@"name"];
        if ([mod[@"errors"] count]) {
            [lines addObject:[NSString stringWithFormat:@"%@: broken JSON in %@", name, [mod[@"errors"] componentsJoinedByString:@", "]]];
            continue;
        }
        if (![mod[@"files"] count]) {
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
            NSString *folder = [destination stringByAppendingPathComponent:kind];
            [fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
            NSUInteger number = kinds[kind].unsignedIntegerValue;
            NSString *target = [folder stringByAppendingPathComponent:
                                [NSString stringWithFormat:@"%lu-%@", (unsigned long)number, [file[@"path"] lastPathComponent]]];
            copied = [fm copyItemAtPath:file[@"path"] toPath:target error:nil] && copied;
            kinds[kind] = @(number + 1);
        }

        NSDictionary *info = @{@"name": name,
                               @"enabled": existing[@"enabled"] ?: @YES,
                               @"added": existing[@"added"] ?: NSDate.date,
                               @"kinds": kinds,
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
    }
    if ([mod[@"unsupported"] count]) {
        [lines addObject:[NSString stringWithFormat:@"Not loaded: %@", [mod[@"unsupported"] componentsJoinedByString:@", "]]];
    }
    return [lines componentsJoinedByString:@"\n"];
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
