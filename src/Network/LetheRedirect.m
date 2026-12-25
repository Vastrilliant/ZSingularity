#import "LetheRedirect.h"
#import "ZTweakLog.h"
#import "Engine.h"
#import "Hook.h"
#import "IL2CppIntrospection.h"

#import <objc/runtime.h>

static NSString * const kLetheSettingsSection = @"network";
static NSString * const kLetheLoggingKey = @"letheRequestLogging";
static const NSUInteger kLetheMaxBodyLog = 1500;

static BOOL gLetheLogging;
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
    return ((id (*)(id, SEL, NSURLRequest *))gOrigData)(self, _cmd, request);
}

static id LRDataCompletion(id self, SEL _cmd, NSURLRequest *request, id completion) {
    LRLogRequest(@"data+completion", request, nil);
    return ((id (*)(id, SEL, NSURLRequest *, id))gOrigDataCompletion)(self, _cmd, request, completion);
}

static id LRUploadData(id self, SEL _cmd, NSURLRequest *request, NSData *data) {
    LRLogRequest(@"upload:fromData", request, data);
    return ((id (*)(id, SEL, NSURLRequest *, NSData *))gOrigUploadData)(self, _cmd, request, data);
}

static id LRUploadFile(id self, SEL _cmd, NSURLRequest *request, NSURL *file) {
    LRLogRequest(@"upload:fromFile", request, nil);
    return ((id (*)(id, SEL, NSURLRequest *, NSURL *))gOrigUploadFile)(self, _cmd, request, file);
}

static id LRUploadStream(id self, SEL _cmd, NSURLRequest *request) {
    LRLogRequest(@"upload:streamed", request, nil);
    return ((id (*)(id, SEL, NSURLRequest *))gOrigUploadStream)(self, _cmd, request);
}

static void LRInstall(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        gDecryptedPaths = [NSMutableSet set];
        NSURLSession *probe = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.defaultSessionConfiguration];
        Class cls = object_getClass(probe);
        zs_hook_swizzle_instance(cls, @selector(dataTaskWithRequest:), (IMP)LRData, &gOrigData);
        zs_hook_swizzle_instance(cls, @selector(dataTaskWithRequest:completionHandler:), (IMP)LRDataCompletion, &gOrigDataCompletion);
        zs_hook_swizzle_instance(cls, @selector(uploadTaskWithRequest:fromData:), (IMP)LRUploadData, &gOrigUploadData);
        zs_hook_swizzle_instance(cls, @selector(uploadTaskWithRequest:fromFile:), (IMP)LRUploadFile, &gOrigUploadFile);
        zs_hook_swizzle_instance(cls, @selector(uploadTaskWithStreamedRequest:), (IMP)LRUploadStream, &gOrigUploadStream);
        [probe invalidateAndCancel];
        ZLog(@"[Lethe] request logging installed on %@", NSStringFromClass(cls));
    });
}

@implementation LetheRedirect

+ (BOOL)isLoggingEnabled {
    return [zs_settings_section(kLetheSettingsSection)[kLetheLoggingKey] boolValue];
}

+ (void)setLoggingEnabled:(BOOL)enabled {
    NSMutableDictionary *section = [zs_settings_section(kLetheSettingsSection) mutableCopy] ?: [NSMutableDictionary new];
    section[kLetheLoggingKey] = @(enabled);
    zs_write_settings_section(kLetheSettingsSection, section);
    gLetheLogging = enabled;
    if (enabled) LRInstall();
}

@end

__attribute__((constructor)) static void LRBootstrap(void) {
    @autoreleasepool {
        gLetheLogging = [LetheRedirect isLoggingEnabled];
        if (gLetheLogging) LRInstall();
    }
}
