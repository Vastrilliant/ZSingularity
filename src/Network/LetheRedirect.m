#import "LetheRedirect.h"
#import "LetheAuth.h"
#import "Lethe.dll.h"
#import "LetheInterpLoader.h"
#import "ZTweakLog.h"
#import "Engine.h"
#import "Hook.h"
#import "IL2CppIntrospection.h"

#import <objc/runtime.h>
#import <dlfcn.h>

static NSString * const kLetheSettingsSection = @"network";
static NSString * const kLetheLoggingKey = @"letheRequestLogging";
static NSString * const kLetheModeKey = @"letheMode";
static NSString * const kLetheServerHost = @"api.lethelc.site";
static NSString * const kLetheMarkerHost = @"zs-lethe.invalid";
static NSString * const kLetheOutgoingKey = @"ZSLetheOutgoing";
static NSString * const kLetheManagedKey = @"ZSLetheManaged";
static const NSUInteger kLetheMaxBodyLog = 1500;

static BOOL gLetheLogging;
static BOOL gLetheMode;
static IMP gOrigData;
static IMP gOrigDataCompletion;
static IMP gOrigUploadData;
static IMP gOrigUploadFile;
static IMP gOrigUploadStream;
static IMP gOrigSession;
static IMP gOrigSessionDelegate;
static IMP gOrigReceive;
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

static BOOL LRIsManagedLetheRequest(NSURLRequest *request) {
    NSString *path = request.URL.path.lowercaseString ?: @"";
    return [request.URL.host.lowercaseString isEqualToString:kLetheServerHost] &&
           ![NSURLProtocol propertyForKey:kLetheOutgoingKey inRequest:request] &&
           ([path hasPrefix:@"/login/"] || [path hasPrefix:@"/api/"]) &&
           ![path isEqualToString:@"/login/signinassteam"];
}

static NSURLRequest *LRRoute(NSURLRequest *request, BOOL *blocked) {
    if (blocked) *blocked = NO;
    if (!gLetheMode || ![request isKindOfClass:NSURLRequest.class]) return request;
    BOOL managed = LRIsManagedLetheRequest(request);
    if (!managed && !LRIsOfficialRequest(request)) return request;

    NSString *host = request.URL.host.lowercaseString;
    NSString *path = request.URL.path ?: @"";
    BOOL drop = !managed && !LRIsAPIHost(host);

    NSMutableURLRequest *routed = [request mutableCopy];
    if (drop) {
        routed.URL = [NSURL URLWithString:@"https://blocked.invalid/"];
        routed.allHTTPHeaderFields = @{};
        routed.HTTPBody = nil;
        if (blocked) *blocked = YES;
    } else {
        NSURLComponents *components = [NSURLComponents componentsWithURL:request.URL resolvingAgainstBaseURL:YES];
        components.scheme = @"https";
        components.host = kLetheMarkerHost;
        components.port = nil;
        routed.URL = components.URL;
        [routed setValue:nil forHTTPHeaderField:@"Host"];
        if (managed) [NSURLProtocol setProperty:@YES forKey:kLetheManagedKey inRequest:routed];
    }
    ZLog(@"[Lethe] %@ %@%@", drop ? @"blocked" : @"routed", host, path);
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

static void LRReceive(id self, SEL _cmd, NSURLSession *session, NSURLSessionDataTask *task, NSData *data) {
    NSURL *url = task.currentRequest.URL;
    if (gLetheLogging && [url.host.lowercaseString containsString:@"limbuscompanyapi"] && [url.path hasSuffix:@"/CheckClientVersion"]) {
        NSString *timestamp = [(NSHTTPURLResponse *)task.response valueForHTTPHeaderField:@"content-encrypted"];
        NSString *raw = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
        ZLog(@"[Lethe] official reply %lu bytes, encrypted=%@, raw=%@", (unsigned long)data.length, timestamp,
             raw ?: [data base64EncodedStringWithOptions:0]);
        if (timestamp && raw) {
            NSString *base64 = [raw stringByTrimmingCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"\" \r\n"]];
            dispatch_async(dispatch_get_main_queue(), ^{
                NSData *plain = LRDecrypt(base64, timestamp.longLongValue);
                NSString *text = plain ? [[NSString alloc] initWithData:plain encoding:NSUTF8StringEncoding] : nil;
                ZLog(@"[Lethe] official reply decrypted: %@", text ?: (plain ? [plain base64EncodedStringWithOptions:0] : @"failed"));
            });
        }
    }
    ((void (*)(id, SEL, NSURLSession *, NSURLSessionDataTask *, NSData *))gOrigReceive)(self, _cmd, session, task, data);
}

static void LRWatchReplies(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        BOOL ok = zs_hook_swizzle_instance(NSClassFromString(@"UnityWebRequestDelegate"),
                                           @selector(URLSession:dataTask:didReceiveData:), (IMP)LRReceive, &gOrigReceive);
        ZLog(@"[Lethe] reply logging installed=%d", ok);
    });
}

static void *LRSingleton(void *klass, const char *getter) {
    const void *method = klass ? [IL2CppBridge methodOnClass:klass name:getter argCount:0] : NULL;
    if (!method) return NULL;
    void *exception = NULL;
    void *instance = [IL2CppBridge invokeMethod:method onInstance:NULL args:NULL outException:&exception];
    return exception ? NULL : instance;
}

static void LRProbeLoginState(NSInteger remaining, NSString *previous) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        void *selectorClass = [IL2CppBridge classNamed:"ServerSelector" inNamespace:"ServerConfig" assemblyContains:"Assembly-CSharp"];
        void *managerClass = [IL2CppBridge classNamed:"LoginInfoManager" inNamespace:"" assemblyContains:"Assembly-CSharp"];
        void *selector = LRSingleton(selectorClass, "get_Instance");
        void *manager = LRSingleton(managerClass, "get_Instance");
        void *server = selector ? *(void **)((uint8_t *)selector + 0x28) : NULL;
        int32_t state = selector ? *(int32_t *)((uint8_t *)selector + 0x38) : -1;
        void *userAuth = manager ? *(void **)((uint8_t *)manager + 0x20) : NULL;
        int32_t account = manager ? *(int32_t *)((uint8_t *)manager + 0x28) : -1;
        NSString *current = [NSString stringWithFormat:@"selectedServer=%p selectorState=%d manager=%p userAuth=%p accountType=%d",
                             server, state, manager, userAuth, account];
        if (![current isEqualToString:previous]) ZLog(@"[Lethe] probe: %@", current);
        if (remaining > 1) LRProbeLoginState(remaining - 1, current);
    });
}

static void LRLogRequest(NSString *creator, NSURLRequest *request, NSData *uploadData) {
    if (!gLetheLogging || ![request isKindOfClass:NSURLRequest.class]) return;

    NSURL *url = request.URL;
    NSString *host = url.host.lowercaseString ?: @"";
    if ([url.path hasSuffix:@"/serverinfos.json"]) {
        ZLog(@"[Lethe] %@ %@ %@%@", creator, request.HTTPMethod, host, url.path);
        LRProbeLoginState(90, nil);
    }
    if (LRContainsAny(host, @[@"github"])) return;
    if ([host containsString:@"limbuscompanyapi"]) LRWatchReplies();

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

static NSData *LRStreamData(NSInputStream *stream) {
    if (!stream) return nil;
    NSMutableData *data = [NSMutableData data];
    uint8_t buffer[4096];
    [stream open];
    NSInteger length;
    while ((length = [stream read:buffer maxLength:sizeof(buffer)]) > 0) [data appendBytes:buffer length:length];
    [stream close];
    return length < 0 ? nil : data;
}

static NSData *LRDecryptBody(NSData *body, NSString *timestamp) {
    NSString *base64 = [[NSString alloc] initWithData:body encoding:NSUTF8StringEncoding];
    if (!base64.length) return nil;
    __block NSData *plain = nil;
    dispatch_sync(dispatch_get_main_queue(), ^{
        plain = LRDecrypt(base64, timestamp.longLongValue);
    });
    return plain;
}

static BOOL LRHasTokenKey(id value) {
    if ([value isKindOfClass:NSDictionary.class]) {
        for (NSString *key in (NSDictionary *)value) {
            if ([key.lowercaseString containsString:@"token"] || LRHasTokenKey(((NSDictionary *)value)[key])) return YES;
        }
    } else if ([value isKindOfClass:NSArray.class]) {
        for (id item in (NSArray *)value) {
            if (LRHasTokenKey(item)) return YES;
        }
    }
    return NO;
}

static NSData *LRSteamLogin(NSDictionary *packet) {
    NSData *token = [[LetheAuth token] dataUsingEncoding:NSUTF8StringEncoding];
    NSDictionary *original = packet[@"parameters"];
    if (!token.length || ![original isKindOfClass:NSDictionary.class]) return nil;

    const uint8_t *bytes = token.bytes;
    NSMutableString *hex = [NSMutableString stringWithCapacity:token.length * 2];
    for (NSUInteger i = 0; i < token.length; i++) [hex appendFormat:@"%02x", bytes[i]];

    NSMutableDictionary *parameters = [NSMutableDictionary dictionaryWithObject:hex forKey:@"steamToken"];
    for (NSString *key in @[@"version", @"deviceModel", @"deviceLanguage"]) {
        if (original[key]) parameters[key] = original[key];
    }
    return [NSJSONSerialization dataWithJSONObject:@{@"parameters": parameters} options:0 error:nil];
}

static NSNumber *LRPacketIDOfClass(void *klass) {
    const void *getter = klass ? [IL2CppBridge methodOnClass:klass name:"get_PacketId" argCount:0] : NULL;
    void *instance = getter ? [IL2CppBridge newObjectForClass:klass] : NULL;
    if (!instance) return nil;
    void *exception = NULL;
    void *boxed = [IL2CppBridge invokeMethod:getter onInstance:instance args:NULL outException:&exception];
    return boxed && !exception ? @(*(int64_t *)((uint8_t *)boxed + 0x10)) : nil;
}

static NSDictionary<NSNumber *, NSNumber *> *LRBuildPacketIDs(void) {
    if (![IL2CppBridge resolveSymbols]) return nil;
    void *(*domainGet)(void) = dlsym(RTLD_DEFAULT, "il2cpp_domain_get");
    void **(*getAssemblies)(void *, size_t *) = dlsym(RTLD_DEFAULT, "il2cpp_domain_get_assemblies");
    void *(*getImage)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_assembly_get_image");
    const char *(*imageName)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_name");
    size_t (*classCount)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_class_count");
    void *(*classAt)(void *, size_t) = dlsym(RTLD_DEFAULT, "il2cpp_image_get_class");
    const char *(*className)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_class_get_name");
    void *(*classParent)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_class_get_parent");
    void *(*classType)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_class_get_type");
    char *(*typeName)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_type_get_name");
    void (*release)(void *) = dlsym(RTLD_DEFAULT, "il2cpp_free");
    if (!domainGet || !getAssemblies || !getImage || !imageName || !classCount || !classAt || !className || !classParent || !classType || !typeName) {
        ZLog(@"[Lethe] packet IDs: il2cpp symbols missing");
        return nil;
    }

    size_t assemblyCount = 0;
    void **assemblies = getAssemblies(domainGet(), &assemblyCount);
    NSMutableDictionary<NSString *, NSValue *> *classes = [NSMutableDictionary dictionary];
    NSMutableArray<NSArray<NSString *> *> *schemas = [NSMutableArray array];
    for (size_t i = 0; i < assemblyCount; i++) {
        void *image = getImage(assemblies[i]);
        if (!strstr(imageName(image), "Assembly-CSharp")) continue;
        size_t count = classCount(image);
        for (size_t j = 0; j < count; j++) {
            void *klass = classAt(image, j);
            classes[@(className(klass))] = [NSValue valueWithPointer:klass];
            void *parent = classParent(klass);
            if (!parent || strncmp(className(parent), "BOKKFJBBMAN", 11) != 0) continue;
            char *name = typeName(classType(parent));
            if (!name) continue;
            NSArray<NSString *> *parts = [@(name) componentsSeparatedByCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"<,> "]];
            if (release) release(name);
            NSArray<NSString *> *filled = [parts filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"length > 0"]];
            if (filled.count == 3) [schemas addObject:@[filled[1], filled[2]]];
        }
    }

    NSMutableDictionary<NSNumber *, NSNumber *> *ids = [NSMutableDictionary dictionary];
    for (NSArray<NSString *> *schema in schemas) {
        NSNumber *request = LRPacketIDOfClass(classes[[schema[0] componentsSeparatedByString:@"."].lastObject].pointerValue);
        NSNumber *response = LRPacketIDOfClass(classes[[schema[1] componentsSeparatedByString:@"."].lastObject].pointerValue);
        if (!request || !response) continue;
        if (ids[request] && ![ids[request] isEqual:response]) ZLog(@"[Lethe] packet IDs: request %@ is ambiguous", request);
        ids[request] = response;
    }
    ZLog(@"[Lethe] packet IDs: %lu schemas, %lu mapped", (unsigned long)schemas.count, (unsigned long)ids.count);
    return ids;
}

static NSNumber *LRResponsePacketID(NSNumber *requestID) {
    if (![requestID isKindOfClass:NSNumber.class]) return nil;
    __block NSNumber *responseID = nil;
    dispatch_sync(dispatch_get_main_queue(), ^{
        static NSDictionary<NSNumber *, NSNumber *> *ids;
        if (!ids.count) ids = LRBuildPacketIDs();
        responseID = ids[requestID];
    });
    ZLog(@"[Lethe] packet ID %@ -> %@", requestID, responseID ?: @"unknown");
    return responseID;
}

static NSData *LRMatchPacketID(NSData *data, NSNumber *packetID) {
    NSString *text = [[NSString alloc] initWithData:data ?: [NSData data] encoding:NSUTF8StringEncoding];
    if (![packetID isKindOfClass:NSNumber.class] || !text.length) return data;
    NSRegularExpression *pattern = [NSRegularExpression regularExpressionWithPattern:@"\"packetId\"\\s*:\\s*\\d+" options:0 error:nil];
    NSString *replacement = [NSString stringWithFormat:@"\"packetId\":%lld", packetID.longLongValue];
    return [[pattern stringByReplacingMatchesInString:text options:0 range:NSMakeRange(0, text.length) withTemplate:replacement]
            dataUsingEncoding:NSUTF8StringEncoding];
}

@interface LRProtocol : NSURLProtocol
@property (nonatomic, strong) NSURLSessionDataTask *task;
@property (atomic, assign) BOOL stopped;
@end

@implementation LRProtocol

+ (BOOL)canInitWithRequest:(NSURLRequest *)request {
    return [request.URL.host isEqualToString:kLetheMarkerHost];
}

+ (NSURLRequest *)canonicalRequestForRequest:(NSURLRequest *)request {
    return request;
}

- (void)fail:(NSString *)reason {
    ZLog(@"[Lethe] %@ failed: %@", self.request.URL.path, reason);
    [self.client URLProtocol:self didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorCannotConnectToHost userInfo:nil]];
}

- (void)startLoading {
    if ([LetheInterpLoader jitAcquired]) {
        [self forwardRequest];
        return;
    }
    ZLog(@"[Lethe] holding %@ until JIT is enabled", self.request.URL.path);
    CFRunLoopRef loop = (CFRunLoopRef)CFRetain(CFRunLoopGetCurrent());
    [LetheInterpLoader whenJitAcquired:^{
        CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{
            if (!self.stopped) [self forwardRequest];
        });
        CFRunLoopWakeUp(loop);
        CFRelease(loop);
    }];
}

- (void)forwardRequest {
    NSString *path = self.request.URL.path;
    NSData *body = self.request.HTTPBody ?: LRStreamData(self.request.HTTPBodyStream);
    NSString *timestamp = [self.request valueForHTTPHeaderField:@"Content-Encrypted"];

    if (timestamp) {
        body = LRDecryptBody(body, timestamp);
        if (!body) return [self fail:@"could not decrypt"];
    }

    NSString *lower = path.lowercaseString;
    NSNumber *packetID = nil;
    NSDictionary *userAuth = nil;
    if (body.length) {
        NSDictionary *packet = [NSJSONSerialization JSONObjectWithData:body options:0 error:nil];
        if (![packet isKindOfClass:NSDictionary.class]) return [self fail:@"body is not a JSON object"];
        packetID = packet[@"packetId"];
        NSDictionary *auth = packet[@"userAuth"];
        if (![NSURLProtocol propertyForKey:kLetheManagedKey inRequest:self.request] &&
            [auth isKindOfClass:NSDictionary.class] && [auth[@"authCode"] isKindOfClass:NSString.class] && [auth[@"authCode"] length]) {
            userAuth = auth;
        }
        if ([lower hasSuffix:@"/login/signinasgoogle"] || [lower hasSuffix:@"/login/signinasapple"] || [lower hasSuffix:@"/login/signinasguest"] || [lower hasSuffix:@"/login/signinasnewguest"]) {
            body = LRSteamLogin(packet);
            if (!body) return [self fail:@"no valid Lethe token, run /lethelogin"];
            path = @"/login/SignInAsSteam";
        } else if ([lower containsString:@"/login/signinas"] || LRHasTokenKey(packet)) {
            return [self fail:@"request carries credentials"];
        }
    }

    NSURLComponents *components = [NSURLComponents componentsWithURL:self.request.URL resolvingAgainstBaseURL:YES];
    components.host = kLetheServerHost;
    components.path = path;
    NSMutableURLRequest *outgoing = [NSMutableURLRequest requestWithURL:components.URL];
    outgoing.HTTPMethod = self.request.HTTPMethod;
    outgoing.HTTPBody = body;
    if (body.length) [outgoing setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    [NSURLProtocol setProperty:@YES forKey:kLetheOutgoingKey inRequest:outgoing];

    NSNumber *responseID = LRResponsePacketID(packetID);
    CFRunLoopRef loop = (CFRunLoopRef)CFRetain(CFRunLoopGetCurrent());
    self.task = [NSURLSession.sharedSession dataTaskWithRequest:outgoing completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{
            if (self.task.state == NSURLSessionTaskStateCanceling) return;
            if (error) {
                if (error.code == NSURLErrorCancelled) return;
                [self fail:error.localizedDescription];
                return;
            }
            NSInteger status = ((NSHTTPURLResponse *)response).statusCode;
            ZLog(@"[Lethe] %@ -> %ld (%lu bytes)", path, (long)status, (unsigned long)data.length);
            id answer = data.length ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
            NSData *safe = answer ? [NSJSONSerialization dataWithJSONObject:LRRedact(answer) options:0 error:nil] : nil;
            NSString *text = [[NSString alloc] initWithData:safe ?: [NSData data] encoding:NSUTF8StringEncoding];
            ZLog(@"[Lethe] %@ reply %@", path, safe ? [text substringToIndex:MIN(text.length, kLetheMaxBodyLog)] : @"not JSON");
            NSData *patched = LRMatchPacketID(data, responseID);
            NSHTTPURLResponse *reply = [[NSHTTPURLResponse alloc] initWithURL:self.request.URL statusCode:status HTTPVersion:@"HTTP/1.1"
                headerFields:@{@"Content-Type": response.MIMEType ?: @"application/json",
                               @"Content-Length": @(patched.length).stringValue}];
            [self.client URLProtocol:self didReceiveResponse:reply cacheStoragePolicy:NSURLCacheStorageNotAllowed];
            [self.client URLProtocol:self didLoadData:patched ?: [NSData data]];
            [self.client URLProtocolDidFinishLoading:self];
        });
        CFRunLoopWakeUp(loop);
        CFRelease(loop);
    }];
    NSURLSessionDataTask *task = self.task;
    if (userAuth) {
        [LetheMods syncWithUserAuth:userAuth completion:^{ [task resume]; }];
    } else {
        [task resume];
    }
}

- (void)stopLoading {
    self.stopped = YES;
    [self.task cancel];
}

@end

static NSURLSessionConfiguration *LRConfigure(NSURLSessionConfiguration *configuration) {
    if (!gLetheMode) return configuration;
    NSURLSessionConfiguration *copy = [configuration copy];
    copy.protocolClasses = [@[LRProtocol.class] arrayByAddingObjectsFromArray:copy.protocolClasses ?: @[]];
    return copy;
}

static id LRSession(id self, SEL _cmd, NSURLSessionConfiguration *configuration) {
    return ((id (*)(id, SEL, NSURLSessionConfiguration *))gOrigSession)(self, _cmd, LRConfigure(configuration));
}

static id LRSessionDelegate(id self, SEL _cmd, NSURLSessionConfiguration *configuration, id delegate, NSOperationQueue *queue) {
    return ((id (*)(id, SEL, NSURLSessionConfiguration *, id, NSOperationQueue *))gOrigSessionDelegate)(self, _cmd, LRConfigure(configuration), delegate, queue);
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
        Class sessionMeta = object_getClass(NSURLSession.class);
        zs_hook_swizzle_instance(sessionMeta, @selector(sessionWithConfiguration:), (IMP)LRSession, &gOrigSession);
        zs_hook_swizzle_instance(sessionMeta, @selector(sessionWithConfiguration:delegate:delegateQueue:), (IMP)LRSessionDelegate, &gOrigSessionDelegate);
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
        if (gLetheMode) [LetheInterpLoader startJitCheck];
        if (gLetheLogging || gLetheMode) LRInstall();
        if (gLetheMode) {
            [LetheMods startContentLoading];
            NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
            ZLog(@"[Lethe] Documents: %@", [[NSFileManager.defaultManager contentsOfDirectoryAtPath:documents error:nil] componentsJoinedByString:@", "]);
        }
    }
}
