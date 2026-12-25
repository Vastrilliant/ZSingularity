#import "LetheRedirect.h"
#import "ZTweakLog.h"
#import "Engine.h"
#import "Hook.h"
#import "IL2CppIntrospection.h"

#import <objc/runtime.h>

static NSString * const kLetheSettingsSection = @"network";
static NSString * const kLetheLoggingKey = @"letheRequestLogging";
static NSString * const kLetheModeKey = @"letheMode";
static NSString * const kLetheServerHost = @"api.lethelc.site";
static const NSUInteger kLetheMaxBodyLog = 1500;

static BOOL gLetheLogging;
static BOOL gLetheMode;
static IMP gOrigData;
static IMP gOrigDataCompletion;
static IMP gOrigUploadData;
static IMP gOrigUploadFile;
static IMP gOrigUploadStream;
static NSMutableSet<NSString *> *gDecryptedPaths;

static BOOL LRContainsAny(NSString *value, NSArray<NSString *> *needles) {
    NSString *lower = value.lowercaseString;
    for (NSString *needle in needles) {
        if ([lower containsString:needle]) return YES;
    }
    return NO;
}

static id LRRedact(id value) {
    if ([value isKindOfClass:NSDictionary.class]) {
        NSMutableDictionary *result = [NSMutableDictionary dictionary];
        for (NSString *key in (NSDictionary *)value) {
            BOOL secret = LRContainsAny(key, @[@"auth", @"token", @"ticket", @"session", @"password", @"secret", @"uid",
                                               @"userid", @"publicid", @"steam", @"device", @"account", @"email", @"code"]);
            result[key] = secret ? @"<redacted>" : LRRedact(((NSDictionary *)value)[key]);
        }
        return result;
    }
    if ([value isKindOfClass:NSArray.class]) {
        NSMutableArray *result = [NSMutableArray array];
        for (id item in (NSArray *)value) [result addObject:LRRedact(item)];
        return result;
    }
    return value;
}

static BOOL LRHostIsUnder(NSString *host, NSString *domain) {
    return [host isEqualToString:domain] || [host hasSuffix:[@"." stringByAppendingString:domain]];
}

static BOOL LRIsAPIHost(NSString *host) {
    return LRHostIsUnder(host, @"limbuscompanyapi.com") || LRHostIsUnder(host, @"limbuscompanyapi-2.com");
}

static BOOL LRIsAssetRequest(NSURLRequest *request) {
    NSString *method = request.HTTPMethod.uppercaseString ?: @"GET";
    return LRHostIsUnder(request.URL.host.lowercaseString ?: @"", @"limbuscompanycdn.org") &&
           ([method isEqualToString:@"GET"] || [method isEqualToString:@"HEAD"]) &&
           !request.HTTPBody && !request.HTTPBodyStream;
}

static BOOL LRIsOfficialRequest(NSURLRequest *request) {
    NSString *host = request.URL.host.lowercaseString ?: @"";
    return LRContainsAny(host, @[@"limbus", @"projectmoon"]) && !LRIsAssetRequest(request);
}

static NSURLRequest *LRRoute(NSURLRequest *request, BOOL *blocked) {
    if (blocked) *blocked = NO;
    if (!gLetheMode || ![request isKindOfClass:NSURLRequest.class] || !LRIsOfficialRequest(request)) return request;

    NSString *host = request.URL.host.lowercaseString;
    NSString *path = request.URL.path ?: @"";
    BOOL drop = !LRIsAPIHost(host) ||
                [path.lowercaseString containsString:@"/login/signinas"] ||
                [request valueForHTTPHeaderField:@"Content-Encrypted"] != nil;

    NSMutableURLRequest *routed = [request mutableCopy];
    if (drop) {
        routed.URL = [NSURL URLWithString:@"https://blocked.invalid/"];
        routed.allHTTPHeaderFields = @{};
        routed.HTTPBody = nil;
        if (blocked) *blocked = YES;
    } else {
        NSURLComponents *components = [NSURLComponents componentsWithURL:request.URL resolvingAgainstBaseURL:YES];
        components.scheme = @"https";
        components.host = kLetheServerHost;
        components.port = nil;
        routed.URL = components.URL;
        [routed setValue:nil forHTTPHeaderField:@"Host"];
    }
    ZLog(@"[Lethe] %@ %@%@", drop ? @"blocked" : @"redirected", host, path);
    return routed;
}

static NSData *LRDecrypt(NSString *base64, int64_t timestamp) {
    void *requesterClass = [IL2CppBridge classNamed:"HttpApiRequester" inNamespace:"Server" assemblyContains:"Assembly-CSharp"];
    void *cipherClass = [IL2CppBridge classNamed:"HBPMLPAEDOF" inNamespace:"" assemblyContains:"Assembly-CSharp"];
    void *convertClass = [IL2CppBridge classNamed:"Convert" inNamespace:"System" assemblyContains:"mscorlib"];
    if (!requesterClass || !cipherClass || !convertClass) {
        ZLog(@"[Lethe] decrypt: class lookup failed (requester=%p cipher=%p convert=%p)", requesterClass, cipherClass, convertClass);
        return nil;
    }

    const void *getInstance = [IL2CppBridge methodOnClass:requesterClass name:"get_Instance" argCount:0];
    const void *decrypt = [IL2CppBridge methodOnClass:cipherClass name:"BCJMIJGJHCN" argCount:2];
    const void *fromBase64 = [IL2CppBridge methodOnClass:convertClass name:"FromBase64String" argCount:1];
    int32_t cipherOffset = [IL2CppBridge fieldOffsetOnClass:requesterClass name:"OGGDFANNNFP"];
    if (!getInstance || !decrypt || !fromBase64 || cipherOffset < 0) {
        ZLog(@"[Lethe] decrypt: member lookup failed (instance=%p decrypt=%p base64=%p offset=%d)", getInstance, decrypt, fromBase64, cipherOffset);
        return nil;
    }

    void *exception = NULL;
    void *requester = [IL2CppBridge invokeMethod:getInstance onInstance:NULL args:NULL outException:&exception];
    if (!requester || exception) return nil;
    void *cipher = *(void **)((uint8_t *)requester + cipherOffset);
    if (!cipher) {
        ZLog(@"[Lethe] decrypt: cipher object is null");
        return nil;
    }

    void *encodedArgs[] = { [IL2CppBridge il2CppStringFromNSString:base64] };
    void *encrypted = [IL2CppBridge invokeMethod:fromBase64 onInstance:NULL args:encodedArgs outException:&exception];
    if (!encrypted || exception) return nil;

    void *decryptArgs[] = { encrypted, &timestamp };
    void *plain = [IL2CppBridge invokeMethod:decrypt onInstance:cipher args:decryptArgs outException:&exception];
    if (!plain || exception) return nil;

    uintptr_t length = *(uintptr_t *)((uint8_t *)plain + 0x18);
    return [NSData dataWithBytes:(uint8_t *)plain + 0x20 length:length];
}

static void LRLogDecrypted(NSString *path, NSData *body, NSString *timestamp) {
    NSString *base64 = [[NSString alloc] initWithData:body encoding:NSUTF8StringEncoding];
    if (!base64.length) {
        ZLog(@"[Lethe] %@: body is not Base64 text", path);
        return;
    }

    dispatch_async(dispatch_get_main_queue(), ^{
        if ([gDecryptedPaths containsObject:path]) return;

        NSData *plain = LRDecrypt(base64, timestamp.longLongValue);
        if (!plain) {
            ZLog(@"[Lethe] %@: decrypt failed", path);
            return;
        }

        id json = [NSJSONSerialization JSONObjectWithData:plain options:0 error:nil];
        if (!json) {
            ZLog(@"[Lethe] %@: decrypted %lu bytes, not JSON", path, (unsigned long)plain.length);
            return;
        }

        NSData *redacted = [NSJSONSerialization dataWithJSONObject:LRRedact(json) options:0 error:nil];
        NSString *text = [[NSString alloc] initWithData:redacted encoding:NSUTF8StringEncoding];
        if (text.length > kLetheMaxBodyLog) text = [text substringToIndex:kLetheMaxBodyLog];
        [gDecryptedPaths addObject:path];
        ZLog(@"[Lethe] %@: decrypted JSON %@", path, text);
    });
}

static void LRLogRequest(NSString *creator, NSURLRequest *request, NSData *uploadData) {
    if (!gLetheLogging || ![request isKindOfClass:NSURLRequest.class]) return;

    NSURL *url = request.URL;
    NSString *host = url.host.lowercaseString ?: @"";
    if (LRContainsAny(host, @[@"github"])) return;

    NSMutableArray<NSString *> *headers = [NSMutableArray array];
    NSString *timestamp = nil;
    for (NSString *name in request.allHTTPHeaderFields) {
        NSString *value = request.allHTTPHeaderFields[name];
        NSString *lower = name.lowercaseString;
        if ([lower isEqualToString:@"content-encrypted"]) timestamp = value;
        BOOL safe = [@[@"content-type", @"content-length", @"content-encrypted", @"request-id", @"request-uuid"] containsObject:lower];
        [headers addObject:[NSString stringWithFormat:@"%@=%@", name, safe ? value : @"<redacted>"]];
    }

    NSData *body = uploadData ?: request.HTTPBody;
    NSString *bodyNote = body ? [NSString stringWithFormat:@"%lu bytes", (unsigned long)body.length]
                              : (request.HTTPBodyStream ? @"stream" : @"none");

    ZLog(@"[Lethe] %@ %@ %@://%@%@ headers[%@] body=%@", creator, request.HTTPMethod, url.scheme, host, url.path,
         [headers componentsJoinedByString:@", "], bodyNote);

    if (!timestamp || !body.length || ![host containsString:@"limbuscompanyapi"]) return;
    if (LRContainsAny(url.path, @[@"login", @"signin", @"auth"])) return;
    LRLogDecrypted(url.path, body, timestamp);
}

static id LRData(id self, SEL _cmd, NSURLRequest *request) {
    LRLogRequest(@"data", request, nil);
    return ((id (*)(id, SEL, NSURLRequest *))gOrigData)(self, _cmd, LRRoute(request, NULL));
}

static id LRDataCompletion(id self, SEL _cmd, NSURLRequest *request, id completion) {
    LRLogRequest(@"data+completion", request, nil);
    return ((id (*)(id, SEL, NSURLRequest *, id))gOrigDataCompletion)(self, _cmd, LRRoute(request, NULL), completion);
}

static id LRUploadData(id self, SEL _cmd, NSURLRequest *request, NSData *data) {
    LRLogRequest(@"upload:fromData", request, data);
    BOOL blocked = NO;
    NSURLRequest *routed = LRRoute(request, &blocked);
    return ((id (*)(id, SEL, NSURLRequest *, NSData *))gOrigUploadData)(self, _cmd, routed, blocked ? [NSData data] : data);
}

static id LRUploadFile(id self, SEL _cmd, NSURLRequest *request, NSURL *file) {
    LRLogRequest(@"upload:fromFile", request, nil);
    BOOL blocked = NO;
    NSURLRequest *routed = LRRoute(request, &blocked);
    if (blocked) {
        return ((id (*)(id, SEL, NSURLRequest *, NSData *))gOrigUploadData)(self, @selector(uploadTaskWithRequest:fromData:), routed, [NSData data]);
    }
    return ((id (*)(id, SEL, NSURLRequest *, NSURL *))gOrigUploadFile)(self, _cmd, routed, file);
}

static id LRUploadStream(id self, SEL _cmd, NSURLRequest *request) {
    LRLogRequest(@"upload:streamed", request, nil);
    return ((id (*)(id, SEL, NSURLRequest *))gOrigUploadStream)(self, _cmd, LRRoute(request, NULL));
}

static void LRGateTaskClass(Class cls, NSMutableSet<NSValue *> *gated) {
    Method method = class_getInstanceMethod(cls, @selector(resume));
    if (!method) return;
    NSValue *key = [NSValue valueWithPointer:method];
    if ([gated containsObject:key]) return;
    [gated addObject:key];

    IMP original = method_getImplementation(method);
    method_setImplementation(method, imp_implementationWithBlock(^(NSURLSessionTask *task) {
        NSURLRequest *request = task.currentRequest;
        if (gLetheMode && request && LRIsOfficialRequest(request)) {
            ZLog(@"[Lethe] cancelled %@%@", request.URL.host, request.URL.path);
            [task cancel];
        }
        ((void (*)(id, SEL))original)(task, @selector(resume));
    }));
}

static void LRInstall(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        gDecryptedPaths = [NSMutableSet set];
        NSURLSession *probe = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration];
        Class cls = object_getClass(probe);
        zs_hook_swizzle_instance(cls, @selector(dataTaskWithRequest:), (IMP)LRData, &gOrigData);
        zs_hook_swizzle_instance(cls, @selector(dataTaskWithRequest:completionHandler:), (IMP)LRDataCompletion, &gOrigDataCompletion);
        zs_hook_swizzle_instance(cls, @selector(uploadTaskWithRequest:fromData:), (IMP)LRUploadData, &gOrigUploadData);
        zs_hook_swizzle_instance(cls, @selector(uploadTaskWithRequest:fromFile:), (IMP)LRUploadFile, &gOrigUploadFile);
        zs_hook_swizzle_instance(cls, @selector(uploadTaskWithStreamedRequest:), (IMP)LRUploadStream, &gOrigUploadStream);

        NSURL *url = [NSURL URLWithString:@"https://blocked.invalid/"];
        NSURLSessionTask *data = [probe dataTaskWithURL:url];
        NSURLSessionTask *upload = [probe uploadTaskWithStreamedRequest:[NSURLRequest requestWithURL:url]];
        NSURLSessionTask *download = [probe downloadTaskWithURL:url];
        NSMutableSet<NSValue *> *gated = [NSMutableSet set];
        for (NSURLSessionTask *task in @[data, upload, download]) LRGateTaskClass(object_getClass(task), gated);
        [probe invalidateAndCancel];
        ZLog(@"[Lethe] hooks installed on %@ (mode=%d logging=%d)", NSStringFromClass(cls), gLetheMode, gLetheLogging);
    });
}

static NSURL *LRProfileURL(NSString *name) {
    NSURL *support = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *directory = [support URLByAppendingPathComponent:@"ZSLethe" isDirectory:YES];
    [NSFileManager.defaultManager createDirectoryAtURL:directory withIntermediateDirectories:YES attributes:nil error:nil];
    return [directory URLByAppendingPathComponent:name];
}

static BOOL LRApplyProfile(BOOL requested) {
    NSURL *officialURL = LRProfileURL(@"official.plist");
    NSURL *letheURL = LRProfileURL(@"lethe.plist");
    BOOL active = [NSFileManager.defaultManager fileExistsAtPath:officialURL.path];
    if (requested == active) return active;

    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    NSString *domain = NSBundle.mainBundle.bundleIdentifier;
    NSDictionary *current = [defaults persistentDomainForName:domain] ?: @{};
    NSError *error = nil;

    if (requested) {
        if (![current writeToURL:officialURL error:&error]) {
            ZLog(@"[Lethe] backup failed, mode stays off: %@", error);
            return NO;
        }
        [defaults setPersistentDomain:[NSDictionary dictionaryWithContentsOfURL:letheURL] ?: current forName:domain];
    } else {
        NSDictionary *official = [NSDictionary dictionaryWithContentsOfURL:officialURL];
        if (!official || ![current writeToURL:letheURL error:&error]) {
            ZLog(@"[Lethe] restore failed, mode stays on: %@", error);
            return YES;
        }
        [defaults setPersistentDomain:official forName:domain];
    }
    [defaults synchronize];
    if (!requested) [NSFileManager.defaultManager removeItemAtURL:officialURL error:nil];
    return requested;
}

static BOOL LRSetting(NSString *key) {
    return [zs_settings_section(kLetheSettingsSection)[key] boolValue];
}

static void LRStoreSetting(NSString *key, BOOL value) {
    NSMutableDictionary *section = [zs_settings_section(kLetheSettingsSection) mutableCopy] ?: [NSMutableDictionary new];
    section[key] = @(value);
    zs_write_settings_section(kLetheSettingsSection, section);
}

@implementation LetheRedirect

+ (BOOL)isLoggingEnabled {
    return LRSetting(kLetheLoggingKey);
}

+ (void)setLoggingEnabled:(BOOL)enabled {
    LRStoreSetting(kLetheLoggingKey, enabled);
    gLetheLogging = enabled;
    if (enabled) LRInstall();
}

+ (BOOL)isModeRequested {
    return LRSetting(kLetheModeKey);
}

+ (void)setModeRequested:(BOOL)requested {
    LRStoreSetting(kLetheModeKey, requested);
}

+ (BOOL)isModeActive {
    return gLetheMode;
}

@end

__attribute__((constructor)) static void LRBootstrap(void) {
    @autoreleasepool {
        gLetheLogging = [LetheRedirect isLoggingEnabled];
        gLetheMode = LRApplyProfile([LetheRedirect isModeRequested]);
        if (gLetheLogging || gLetheMode) LRInstall();
        if (gLetheMode) {
            NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
            ZLog(@"[Lethe] Documents: %@", [[NSFileManager.defaultManager contentsOfDirectoryAtPath:documents error:nil] componentsJoinedByString:@", "]);
        }
    }
}
