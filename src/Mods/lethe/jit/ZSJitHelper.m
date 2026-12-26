#import "ZSJitHelper.h"
#import "ZTweakLog.h"
#import "UIInternal.h"
#import "UISettings.h"

#import <Security/Security.h>
#import <UIKit/UIKit.h>
#import <arpa/inet.h>
#import <dlfcn.h>
#import <errno.h>
#import <fcntl.h>
#import <ifaddrs.h>
#import <mach-o/dyld.h>
#import <mach-o/getsect.h>
#import <netinet/in.h>
#import <objc/message.h>
#import <poll.h>
#import <stdint.h>
#import <string.h>
#import <sys/socket.h>
#import <sys/time.h>
#import <unistd.h>

#include <dns_sd.h>

NSNotificationName const ZSJitPairingDidChangeNotification = @"ZSJitPairingDidChange";

static NSString * const kKeychainService = @"ZSJitPairing";
static NSString * const kKeychainAccount = @"rppairing";
static NSString * const kRequestKey = @"zsjit-request";
static NSString * const kResponseKey = @"zsjit-response";

@interface NSExtension : NSObject
@property (nonatomic, strong, readwrite) NSArray *preferredLanguages;
+ (instancetype)extensionWithIdentifier:(NSString *)identifier error:(NSError **)error;
- (void)beginExtensionRequestWithInputItems:(NSArray *)items completion:(void (^)(NSUUID *))callback;
- (int)pidForRequestIdentifier:(NSUUID *)identifier;
- (void)setRequestCompletionBlock:(void (^)(NSUUID *uuid, NSArray *items))block;
- (void)setRequestCancellationBlock:(void (^)(NSUUID *uuid, NSError *error))block;
- (void)setRequestInterruptionBlock:(void (^)(NSUUID *uuid))block;
@end

@interface ZSJitPortDiscovery : NSObject <NSNetServiceBrowserDelegate, NSNetServiceDelegate>
@property (nonatomic, strong) NSNetServiceBrowser *browser;
@property (nonatomic, strong) NSMutableArray<NSNetService *> *services;
@property (nonatomic, strong) NSMutableArray<NSNumber *> *ports;
@property (nonatomic, copy) NSString *deviceAddress;
@property (nonatomic, copy) void (^completion)(NSArray<NSNumber *> *ports);
@property (nonatomic, assign) BOOL finished;
- (void)startWithDeviceAddress:(NSString *)address timeout:(NSTimeInterval)timeout completion:(void (^)(NSArray<NSNumber *> *ports))completion;
@end

@implementation ZSJitPortDiscovery

- (void)startWithDeviceAddress:(NSString *)address timeout:(NSTimeInterval)timeout completion:(void (^)(NSArray<NSNumber *> *))completion {
    self.deviceAddress = address;
    self.completion = completion;
    self.services = [NSMutableArray array];
    self.ports = [NSMutableArray array];
    self.browser = [NSNetServiceBrowser new];
    self.browser.delegate = self;
    [self.browser searchForServicesOfType:@"_remotepairing._tcp." inDomain:@"local."];
    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(timeout * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [weakSelf finish];
    });
}

- (void)netServiceBrowser:(NSNetServiceBrowser *)browser didFindService:(NSNetService *)service moreComing:(BOOL)moreComing {
    if (self.finished) return;
    [self.services addObject:service];
    service.delegate = self;
    [service resolveWithTimeout:2.0];
}

- (void)netServiceBrowser:(NSNetServiceBrowser *)browser didNotSearch:(NSDictionary<NSString *, NSNumber *> *)errorDict {
    ZLog(@"[ZSJitHelper] RemotePairing Bonjour browse failed: %@", errorDict);
    [self finish];
}

- (void)netServiceDidResolveAddress:(NSNetService *)sender {
    if (self.finished) return;
    NSInteger port = sender.port;
    if (port <= 0 || port > 65535) return;
    NSNumber *number = @((uint16_t)port);
    BOOL preferred = self.deviceAddress.length > 0 && [self service:sender containsAddress:self.deviceAddress];
    if (preferred) {
        [self.ports removeObject:number];
        [self.ports insertObject:number atIndex:0];
    } else if (![self.ports containsObject:number]) {
        [self.ports addObject:number];
    }
}

- (BOOL)service:(NSNetService *)service containsAddress:(NSString *)address {
    for (NSData *data in service.addresses) {
        if (![data isKindOfClass:NSData.class] || data.length < sizeof(struct sockaddr)) continue;
        const struct sockaddr *sa = (const struct sockaddr *)data.bytes;
        if (sa->sa_family != AF_INET) continue;
        const struct sockaddr_in *sin = (const struct sockaddr_in *)data.bytes;
        char text[INET_ADDRSTRLEN] = {0};
        if (inet_ntop(AF_INET, &sin->sin_addr, text, sizeof(text)) && strcmp(text, address.UTF8String) == 0) return YES;
    }
    return NO;
}

- (void)finish {
    if (self.finished) return;
    self.finished = YES;
    [self.browser stop];
    for (NSNetService *service in self.services) [service stop];
    [self.services removeAllObjects];
    void (^completion)(NSArray<NSNumber *> *) = self.completion;
    self.completion = nil;
    if (completion) completion([self.ports copy]);
}

@end

typedef struct MadeiraRPPairing MadeiraRPPairing;
typedef void (*MadeiraRPPairingPinCallback)(const char *pin, void *context);

static MadeiraRPPairing *(*gRPPairingNew)(const char *name, char **error);
static uint16_t (*gRPPairingPort)(const MadeiraRPPairing *session);
static const char *(*gRPPairingServiceName)(const MadeiraRPPairing *session);
static size_t (*gRPPairingTxtCount)(const MadeiraRPPairing *session);
static const char *(*gRPPairingTxtKey)(const MadeiraRPPairing *session, size_t index);
static const char *(*gRPPairingTxtValue)(const MadeiraRPPairing *session, size_t index);
static int32_t (*gRPPairingAccept)(const MadeiraRPPairing *session, MadeiraRPPairingPinCallback pin_callback, void *pin_context, uint8_t **out_plist, size_t *out_len, char **out_device_name, char **error);
static void (*gRPPairingCancel)(const MadeiraRPPairing *session);
static void (*gRPPairingFree)(MadeiraRPPairing *session);
static void (*gRPPairingBytesFree)(uint8_t *bytes, size_t len);
static void (*gRPPairingStringFree)(char *string);

static DNSServiceErrorType (*gDNSServiceRegister)(DNSServiceRef *, DNSServiceFlags, uint32_t, const char *, const char *, const char *, const char *, uint16_t, uint16_t, const void *, DNSServiceRegisterReply, void *);
static DNSServiceErrorType (*gDNSServiceSetDispatchQueue)(DNSServiceRef, dispatch_queue_t);
static void (*gDNSServiceRefDeallocate)(DNSServiceRef);
static void (*gTXTRecordCreate)(TXTRecordRef *, uint16_t, void *);
static DNSServiceErrorType (*gTXTRecordSetValue)(TXTRecordRef *, const char *, uint8_t, const void *);
static uint16_t (*gTXTRecordGetLength)(const TXTRecordRef *);
static const void *(*gTXTRecordGetBytesPtr)(const TXTRecordRef *);
static void (*gTXTRecordDeallocate)(TXTRecordRef *);

static MadeiraRPPairing *gPairingSession;
static DNSServiceRef gPairingRegistration;
static BOOL gPairingActive;
static NSString *gPairingPin;
static UIBackgroundTaskIdentifier gPairingBackgroundTask;
static BOOL gHasPairingBackgroundTask;
static BOOL gPairingKeepAliveStarted;
static NSString *gPairingFailureReason;

static NSString * const kDeviceAddressDefaultsKey = @"ZSJitDeviceAddress";
static NSString * const kDefaultDeviceAddress = @"10.7.0.1";
static const uint16_t kLocalDevVPNPort = 62078;

static NSString *ZSJitInterfaceNameForAddress(struct in_addr address) {
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0 || !list) return nil;
    NSString *name = nil;
    for (struct ifaddrs *cur = list; cur; cur = cur->ifa_next) {
        if (!cur->ifa_addr || cur->ifa_addr->sa_family != AF_INET) continue;
        struct sockaddr_in *sin = (struct sockaddr_in *)cur->ifa_addr;
        if (sin->sin_addr.s_addr == address.s_addr) {
            name = [NSString stringWithUTF8String:cur->ifa_name];
            break;
        }
    }
    freeifaddrs(list);
    return name;
}

static BOOL ZSJitRouteToTarget(NSString *targetAddress, NSString **outInterface, NSString **outAddress) {
    if (targetAddress.length == 0) return NO;
    struct sockaddr_in target;
    memset(&target, 0, sizeof(target));
    target.sin_len = sizeof(target);
    target.sin_family = AF_INET;
    target.sin_port = htons(kLocalDevVPNPort);
    if (inet_pton(AF_INET, targetAddress.UTF8String, &target.sin_addr) != 1) return NO;
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return NO;
    BOOL ok = NO;
    if (connect(fd, (struct sockaddr *)&target, sizeof(target)) == 0) {
        struct sockaddr_in local;
        socklen_t len = sizeof(local);
        memset(&local, 0, sizeof(local));
        if (getsockname(fd, (struct sockaddr *)&local, &len) == 0) {
            char text[INET_ADDRSTRLEN] = {0};
            if (inet_ntop(AF_INET, &local.sin_addr, text, sizeof(text))) {
                if (outInterface) *outInterface = ZSJitInterfaceNameForAddress(local.sin_addr) ?: @"?";
                if (outAddress) *outAddress = [NSString stringWithUTF8String:text];
                ok = YES;
            }
        }
    }
    close(fd);
    return ok;
}

static NSString *ZSJitConnectFailure(NSString *target, NSString *iface, NSString *address, int code) {
    if (code == EPERM) {
        return [NSString stringWithFormat:@"connecting to %@ via %@ %@ was blocked (Operation not permitted); on iOS 26.4+ LocalDevVPN's IPs must be inside your Wi-Fi subnet", target, iface, address];
    }
    return [NSString stringWithFormat:@"connect failed via %@: %s", iface, strerror(code)];
}

static void ZSJitDNSServiceRegisterReply(DNSServiceRef sdRef, DNSServiceFlags flags, DNSServiceErrorType errorCode,
                                          const char *name, const char *regtype, const char *domain, void *context) {
    (void)sdRef;
    (void)flags;
    (void)name;
    (void)regtype;
    (void)domain;
    (void)context;
    if (errorCode != 0) {
        ZLog(@"[ZSJitHelper] Bonjour registration error: %d", (int)errorCode);
    }
}

static dispatch_queue_t ZSJitDnsQueue(void) {
    static dispatch_queue_t queue;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        queue = dispatch_queue_create("com.zsingularity.jit.dnssd", DISPATCH_QUEUE_SERIAL);
    });
    return queue;
}

static void ZSJitStartPairingKeepAlive(void) {
    if (!gHasPairingBackgroundTask) {
        gPairingBackgroundTask = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"ZSJitPairing" expirationHandler:^{
            if (gHasPairingBackgroundTask) {
                [UIApplication.sharedApplication endBackgroundTask:gPairingBackgroundTask];
                gHasPairingBackgroundTask = NO;
            }
        }];
        gHasPairingBackgroundTask = gPairingBackgroundTask != UIBackgroundTaskInvalid;
    }
    if (gPairingKeepAliveStarted) return;
    UserInterface *ui = [UserInterface shared];
    if (ui.keepAliveEnabled) return;
    [ui toggleKeepAliveTapped];
    gPairingKeepAliveStarted = YES;
    ZLog(@"[ZSJitHelper] pairing keepalive enabled");
}

static void ZSJitStopPairingKeepAlive(void) {
    if (gHasPairingBackgroundTask) {
        [UIApplication.sharedApplication endBackgroundTask:gPairingBackgroundTask];
        gHasPairingBackgroundTask = NO;
    }
    if (!gPairingKeepAliveStarted) return;
    gPairingKeepAliveStarted = NO;
    UserInterface *ui = [UserInterface shared];
    if (ui.keepAliveEnabled) [ui toggleKeepAliveTapped];
    ZLog(@"[ZSJitHelper] pairing keepalive disabled");
}

static void ZSJitScriptAnchor(void) {
}

static void ZSLoadRPPairing(void) {
    if (gRPPairingNew) return;
    gRPPairingNew = (__typeof__(gRPPairingNew))dlsym(RTLD_DEFAULT, "madeira_rppairing_new");
    gRPPairingPort = (__typeof__(gRPPairingPort))dlsym(RTLD_DEFAULT, "madeira_rppairing_port");
    gRPPairingServiceName = (__typeof__(gRPPairingServiceName))dlsym(RTLD_DEFAULT, "madeira_rppairing_service_name");
    gRPPairingTxtCount = (__typeof__(gRPPairingTxtCount))dlsym(RTLD_DEFAULT, "madeira_rppairing_txt_count");
    gRPPairingTxtKey = (__typeof__(gRPPairingTxtKey))dlsym(RTLD_DEFAULT, "madeira_rppairing_txt_key");
    gRPPairingTxtValue = (__typeof__(gRPPairingTxtValue))dlsym(RTLD_DEFAULT, "madeira_rppairing_txt_value");
    gRPPairingAccept = (__typeof__(gRPPairingAccept))dlsym(RTLD_DEFAULT, "madeira_rppairing_accept");
    gRPPairingCancel = (__typeof__(gRPPairingCancel))dlsym(RTLD_DEFAULT, "madeira_rppairing_cancel");
    gRPPairingFree = (__typeof__(gRPPairingFree))dlsym(RTLD_DEFAULT, "madeira_rppairing_free");
    gRPPairingBytesFree = (__typeof__(gRPPairingBytesFree))dlsym(RTLD_DEFAULT, "madeira_rppairing_bytes_free");
    gRPPairingStringFree = (__typeof__(gRPPairingStringFree))dlsym(RTLD_DEFAULT, "madeira_rppairing_string_free");
}

static void ZSLoadDnsSd(void) {
    if (gDNSServiceRegister) return;
    gDNSServiceRegister = (__typeof__(gDNSServiceRegister))dlsym(RTLD_DEFAULT, "DNSServiceRegister");
    gDNSServiceSetDispatchQueue = (__typeof__(gDNSServiceSetDispatchQueue))dlsym(RTLD_DEFAULT, "DNSServiceSetDispatchQueue");
    gDNSServiceRefDeallocate = (__typeof__(gDNSServiceRefDeallocate))dlsym(RTLD_DEFAULT, "DNSServiceRefDeallocate");
    gTXTRecordCreate = (__typeof__(gTXTRecordCreate))dlsym(RTLD_DEFAULT, "TXTRecordCreate");
    gTXTRecordSetValue = (__typeof__(gTXTRecordSetValue))dlsym(RTLD_DEFAULT, "TXTRecordSetValue");
    gTXTRecordGetLength = (__typeof__(gTXTRecordGetLength))dlsym(RTLD_DEFAULT, "TXTRecordGetLength");
    gTXTRecordGetBytesPtr = (__typeof__(gTXTRecordGetBytesPtr))dlsym(RTLD_DEFAULT, "TXTRecordGetBytesPtr");
    gTXTRecordDeallocate = (__typeof__(gTXTRecordDeallocate))dlsym(RTLD_DEFAULT, "TXTRecordDeallocate");
}

static void ZSJitPinCallback(const char *pin, void *context) {
    (void)context;
    if (!pin) return;
    NSString *code = [NSString stringWithUTF8String:pin];
    dispatch_async(dispatch_get_main_queue(), ^{
        gPairingPin = code;
        ZLog(@"[ZSJitHelper] pairing code: %@", code);
        [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
    });
}

@implementation ZSJitHelper

+ (NSArray<NSString *> *)discoveredHelperBundleIdentifiers {
    NSMutableArray<NSBundle *> *hosts = [NSMutableArray array];
    SEL liveContainerSelector = NSSelectorFromString(@"lcMainBundle");
    if ([NSUserDefaults respondsToSelector:liveContainerSelector]) {
        id liveContainerBundle = ((id (*)(id, SEL))objc_msgSend)(NSUserDefaults.class, liveContainerSelector);
        if ([liveContainerBundle isKindOfClass:NSBundle.class] && liveContainerBundle != NSBundle.mainBundle) {
            [hosts addObject:liveContainerBundle];
        }
    }
    [hosts addObject:NSBundle.mainBundle];
    NSMutableArray<NSString *> *found = [NSMutableArray array];
    for (NSBundle *host in hosts) {
        NSURL *plugIns = host.builtInPlugInsURL;
        NSArray<NSURL *> *contents = plugIns
            ? [NSFileManager.defaultManager contentsOfDirectoryAtURL:plugIns includingPropertiesForKeys:nil options:0 error:nil]
            : nil;
        for (NSURL *url in contents) {
            if (![url.pathExtension isEqualToString:@"appex"]) continue;
            NSBundle *bundle = [NSBundle bundleWithURL:url];
            NSString *principal = bundle.infoDictionary[@"NSExtension"][@"NSExtensionPrincipalClass"];
            NSString *bundleID = bundle.bundleIdentifier;
            if ([principal isEqualToString:@"ZSJitHelperHandler"] && bundleID.length > 0 && ![found containsObject:bundleID]) {
                [found addObject:bundleID];
            }
        }
    }
    return found;
}

+ (NSArray<NSString *> *)helperBundleIdentifiers {
    NSMutableArray<NSString *> *found = [[self discoveredHelperBundleIdentifiers] mutableCopy];
    NSMutableArray<NSBundle *> *hosts = [NSMutableArray array];
    SEL liveContainerSelector = NSSelectorFromString(@"lcMainBundle");
    if ([NSUserDefaults respondsToSelector:liveContainerSelector]) {
        id liveContainerBundle = ((id (*)(id, SEL))objc_msgSend)(NSUserDefaults.class, liveContainerSelector);
        if ([liveContainerBundle isKindOfClass:NSBundle.class] && liveContainerBundle != NSBundle.mainBundle) {
            [hosts addObject:liveContainerBundle];
        }
    }
    [hosts addObject:NSBundle.mainBundle];
    for (NSBundle *host in hosts) {
        NSString *hostID = host.bundleIdentifier;
        if (hostID.length == 0) continue;
        NSString *derived = [hostID stringByAppendingString:@".ZSJitHelper"];
        if (![found containsObject:derived]) [found addObject:derived];
    }
    return found;
}

+ (BOOL)helperAvailable {
    return [self discoveredHelperBundleIdentifiers].count > 0;
}

+ (BOOL)pairingAvailable {
    ZSLoadRPPairing();
    return gRPPairingNew != NULL && gRPPairingAccept != NULL;
}

+ (NSDictionary *)keychainQuery {
    return @{(__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
             (__bridge id)kSecAttrService: kKeychainService,
             (__bridge id)kSecAttrAccount: kKeychainAccount};
}

+ (NSData *)pairingData {
    NSMutableDictionary *query = [[self keychainQuery] mutableCopy];
    query[(__bridge id)kSecReturnData] = @YES;
    query[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
    CFTypeRef result = NULL;
    OSStatus status = SecItemCopyMatching((__bridge CFDictionaryRef)query, &result);
    if (status != errSecSuccess || !result) return nil;
    NSData *data = (__bridge_transfer NSData *)result;
    return data.length > 0 ? data : nil;
}

+ (BOOL)hasPairing {
    return [self pairingData] != nil;
}

+ (BOOL)storePairingData:(NSData *)data {
    if (data.length == 0) return NO;
    NSDictionary *query = [self keychainQuery];
    SecItemDelete((__bridge CFDictionaryRef)query);
    NSMutableDictionary *add = [query mutableCopy];
    add[(__bridge id)kSecValueData] = data;
    add[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly;
    OSStatus status = SecItemAdd((__bridge CFDictionaryRef)add, NULL);
    if (status != errSecSuccess) {
        ZLog(@"[ZSJitHelper] could not store pairing data: %d", (int)status);
        return NO;
    }
    [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
    return YES;
}

+ (void)clearPairing {
    SecItemDelete((__bridge CFDictionaryRef)[self keychainQuery]);
    [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
}

+ (BOOL)pairingInProgress {
    return gPairingActive;
}

+ (NSString *)pairingPin {
    return gPairingPin;
}

+ (NSString *)deviceAddress {
    NSString *stored = [NSUserDefaults.standardUserDefaults stringForKey:kDeviceAddressDefaultsKey];
    return [self isValidIPv4Address:stored] ? stored : kDefaultDeviceAddress;
}

+ (void)setDeviceAddress:(NSString *)address {
    NSString *trimmed = [address stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    if ([self isValidIPv4Address:trimmed]) [defaults setObject:trimmed forKey:kDeviceAddressDefaultsKey];
    else [defaults removeObjectForKey:kDeviceAddressDefaultsKey];
    [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
}

+ (BOOL)isValidIPv4Address:(NSString *)address {
    if (![address isKindOfClass:NSString.class] || address.length == 0) return NO;
    struct in_addr parsed;
    return inet_pton(AF_INET, address.UTF8String, &parsed) == 1;
}

+ (ZSJitLoopbackStatus)loopbackVPNStatusWithDetail:(NSString * _Nullable * _Nullable)outDetail {
    if (outDetail) *outDetail = nil;
    NSString *targetAddress = [self deviceAddress];
    NSString *iface = nil;
    NSString *address = nil;
    if (!ZSJitRouteToTarget(targetAddress, &iface, &address)) {
        if (outDetail) *outDetail = [NSString stringWithFormat:@"no route to %@", targetAddress];
        return ZSJitLoopbackStatusMissing;
    }
    BOOL isVPN = [iface hasPrefix:@"utun"] || [iface hasPrefix:@"ipsec"] || [iface hasPrefix:@"ppp"];
    if (!isVPN) {
        if (outDetail) *outDetail = [NSString stringWithFormat:@"routed via %@ %@, not a VPN", iface, address];
        return ZSJitLoopbackStatusMissing;
    }
    struct sockaddr_in target;
    memset(&target, 0, sizeof(target));
    target.sin_len = sizeof(target);
    target.sin_family = AF_INET;
    target.sin_port = htons(kLocalDevVPNPort);
    inet_pton(AF_INET, targetAddress.UTF8String, &target.sin_addr);
    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        if (outDetail) *outDetail = @"could not open a socket";
        return ZSJitLoopbackStatusBlocked;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(fd, (struct sockaddr *)&target, sizeof(target));
    BOOL connected = rc == 0;
    NSString *failure = nil;
    if (!connected && errno == EINPROGRESS) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        int ready = poll(&pfd, 1, 400);
        if (ready > 0) {
            int err = 0;
            socklen_t len = sizeof(err);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
            connected = err == 0;
            if (!connected) failure = ZSJitConnectFailure(targetAddress, iface, address, err);
        } else if (ready == 0) {
            failure = [NSString stringWithFormat:@"timed out connecting to %@ via %@ %@", targetAddress, iface, address];
        } else {
            failure = ZSJitConnectFailure(targetAddress, iface, address, errno);
        }
    } else if (!connected) {
        failure = ZSJitConnectFailure(targetAddress, iface, address, errno);
    }
    close(fd);
    if (connected) {
        if (outDetail) *outDetail = [NSString stringWithFormat:@"connected to %@ via %@ %@", targetAddress, iface, address];
        return ZSJitLoopbackStatusReachable;
    }
    if (outDetail) *outDetail = failure ?: @"LocalDevVPN did not answer";
    return ZSJitLoopbackStatusBlocked;
}

+ (BOOL)loopbackVPNPresentWithDetail:(NSString * _Nullable * _Nullable)outDetail {
    return [self loopbackVPNStatusWithDetail:outDetail] != ZSJitLoopbackStatusMissing;
}

+ (BOOL)isValidPairingData:(NSData *)data {
    if (data.length == 0) return NO;
    id plist = [NSPropertyListSerialization propertyListWithData:data options:NSPropertyListImmutable format:NULL error:nil];
    if (![plist isKindOfClass:NSDictionary.class]) return NO;
    NSDictionary *dictionary = plist;
    NSData *publicKey = dictionary[@"public_key"];
    NSData *privateKey = dictionary[@"private_key"];
    NSString *identifier = dictionary[@"identifier"];
    return [publicKey isKindOfClass:NSData.class] && publicKey.length == 32 &&
           [privateKey isKindOfClass:NSData.class] && privateKey.length == 32 &&
           [identifier isKindOfClass:NSString.class] && identifier.length > 0;
}

+ (BOOL)importPairingData:(NSData *)data error:(NSString * _Nullable * _Nullable)outError {
    if (![self isValidPairingData:data]) {
        if (outError) *outError = @"That is not a valid RPPairing file.";
        return NO;
    }
    if (![self storePairingData:data]) {
        if (outError) *outError = @"The pairing file could not be saved.";
        return NO;
    }
    ZLog(@"[ZSJitHelper] imported pairing file (%lu bytes)", (unsigned long)data.length);
    return YES;
}

+ (NSData *)jitScriptData {
    Dl_info info;
    unsigned long size = 0;
    uint8_t *bytes = NULL;
    if (dladdr((const void *)&ZSJitScriptAnchor, &info) != 0 && info.dli_fbase) {
        bytes = getsectiondata((const struct mach_header_64 *)info.dli_fbase, "__DATA", "__zsjit", &size);
    }
    if (!bytes || size == 0) return nil;
    return [NSData dataWithBytes:bytes length:size];
}

+ (void)sendRequest:(NSDictionary *)request completion:(void (^)(NSDictionary *response, NSString *error))completion {
    NSArray<NSString *> *identifiers = [self helperBundleIdentifiers];
    if (identifiers.count == 0) {
        completion(nil, @"JIT helper extension is not installed.");
        return;
    }
    NSData *payload = [NSJSONSerialization dataWithJSONObject:request options:0 error:nil];
    if (!payload) {
        completion(nil, @"Could not encode the JIT request.");
        return;
    }
    NSExtension *extension = nil;
    NSError *extensionError = nil;
    for (NSString *identifier in identifiers) {
        extension = [NSExtension extensionWithIdentifier:identifier error:&extensionError];
        if (extension) break;
    }
    if (!extension) {
        completion(nil, extensionError.localizedDescription ?: @"Could not load the JIT helper extension.");
        return;
    }
    extension.preferredLanguages = @[];
    NSExtensionItem *item = [NSExtensionItem new];
    item.userInfo = @{kRequestKey: payload};
    __block BOOL finished = NO;
    __block NSExtension *strongExtension = extension;
    void (^finish)(NSDictionary *, NSString *) = ^(NSDictionary *response, NSString *message) {
        if (finished) return;
        finished = YES;
        strongExtension = nil;
        completion(response, message);
    };
    [extension setRequestCompletionBlock:^(NSUUID *uuid, NSArray *items) {
        NSData *data = [(NSExtensionItem *)items.firstObject userInfo][kResponseKey];
        if (![data isKindOfClass:NSData.class]) {
            finish(nil, @"JIT helper finished without a response.");
            return;
        }
        id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
        if (![json isKindOfClass:NSDictionary.class]) {
            finish(nil, @"JIT helper returned an invalid response.");
            return;
        }
        NSDictionary *response = json;
        BOOL success = [response[@"success"] boolValue];
        NSString *message = [response[@"message"] isKindOfClass:NSString.class] ? response[@"message"] : nil;
        if (success) finish(response, nil);
        else finish(nil, message ?: @"JIT helper failed.");
    }];
    [extension setRequestCancellationBlock:^(NSUUID *uuid, NSError *cancelError) {
        finish(nil, cancelError.localizedDescription ?: @"JIT helper request was cancelled.");
    }];
    [extension setRequestInterruptionBlock:^(NSUUID *uuid) {
        finish(nil, @"JIT helper stopped unexpectedly.");
    }];
    [extension beginExtensionRequestWithInputItems:@[item] completion:^(NSUUID *uuid) {
        if (!uuid) {
            finish(nil, @"JIT helper did not start.");
            return;
        }
        ZLog(@"[ZSJitHelper] helper request started (pid %d)", [extension pidForRequestIdentifier:uuid]);
    }];
}

+ (void)sendEnableRequestWithPorts:(NSArray<NSNumber *> *)rsdPorts completion:(void (^)(BOOL success, NSString *message))completion {
    NSData *script = [self jitScriptData];
    if (script.length == 0) {
        completion(NO, @"The embedded JIT script is missing.");
        return;
    }
    NSData *pairing = [self pairingData];
    if (pairing.length == 0) {
        completion(NO, @"No pairing data is stored. Pair with this device first.");
        return;
    }
    NSMutableDictionary *request = [NSMutableDictionary dictionary];
    request[@"operation"] = @"enable";
    request[@"targetPID"] = @(getpid());
    request[@"pairingData"] = [pairing base64EncodedStringWithOptions:0];
    request[@"scriptBase64"] = [script base64EncodedStringWithOptions:0];
    request[@"deviceAddress"] = [self deviceAddress];
    if (rsdPorts.count > 0) request[@"rsdPorts"] = rsdPorts;
    NSString *portsText = rsdPorts.count > 0 ? [rsdPorts componentsJoinedByString:@","] : @"auto";
    ZLog(@"[ZSJitHelper] requesting JIT enable for pid %d via %@ (ports %@)", getpid(), [self deviceAddress], portsText);
    [self sendRequest:request completion:^(NSDictionary *response, NSString *error) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (error) {
                ZLog(@"[ZSJitHelper] enable failed: %@", error);
                completion(NO, error);
            } else {
                ZLog(@"[ZSJitHelper] enable finished: %@", response[@"message"] ?: @"");
                completion(YES, response[@"message"] ?: @"");
            }
        });
    }];
}

+ (void)enableJitWithCompletion:(void (^)(BOOL success, NSString *message))completion {
    if (!completion) return;
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    NSInteger manualPort = [defaults integerForKey:@"ZSJitRsdPort"];
    if (manualPort > 0 && manualPort <= 65535) {
        [self sendEnableRequestWithPorts:@[@((uint16_t)manualPort)] completion:completion];
        return;
    }
    ZSJitPortDiscovery *discovery = [ZSJitPortDiscovery new];
    __block ZSJitPortDiscovery *keepAlive = discovery;
    dispatch_async(dispatch_get_main_queue(), ^{
        [discovery startWithDeviceAddress:[self deviceAddress] timeout:2.0 completion:^(NSArray<NSNumber *> *ports) {
            (void)keepAlive;
            keepAlive = nil;
            if (ports.count > 0) {
                ZLog(@"[ZSJitHelper] RemotePairing Bonjour candidates: %@", [ports componentsJoinedByString:@", "]);
            } else {
                ZLog(@"[ZSJitHelper] no RemotePairing Bonjour candidates; the helper will resolve the port");
            }
            [self sendEnableRequestWithPorts:ports completion:completion];
        }];
    });
}

+ (BOOL)advertiseSession:(MadeiraRPPairing *)session {
    ZSLoadDnsSd();
    if (!gDNSServiceRegister || !gTXTRecordCreate || !gTXTRecordSetValue || !gTXTRecordGetLength || !gTXTRecordGetBytesPtr || !gTXTRecordDeallocate) {
        ZLog(@"[ZSJitHelper] Bonjour APIs are not available");
        return NO;
    }
    TXTRecordRef txt;
    gTXTRecordCreate(&txt, 0, NULL);
    size_t count = gRPPairingTxtCount ? gRPPairingTxtCount(session) : 0;
    for (size_t i = 0; i < count; i++) {
        const char *key = gRPPairingTxtKey ? gRPPairingTxtKey(session, i) : NULL;
        const char *value = gRPPairingTxtValue ? gRPPairingTxtValue(session, i) : NULL;
        if (!key || !value) continue;
        size_t len = strlen(value);
        if (len > 255) len = 255;
        gTXTRecordSetValue(&txt, key, (uint8_t)len, value);
    }
    const char *name = gRPPairingServiceName ? gRPPairingServiceName(session) : "ZSingularity";
    uint16_t port = gRPPairingPort ? gRPPairingPort(session) : 0;
    DNSServiceRef ref = NULL;
    DNSServiceErrorType err = gDNSServiceRegister(&ref, 0, 0, name, "_remotepairing-pairable-host._tcp", NULL, NULL,
                                                   htons(port), gTXTRecordGetLength(&txt), gTXTRecordGetBytesPtr(&txt),
                                                   ZSJitDNSServiceRegisterReply, NULL);
    gTXTRecordDeallocate(&txt);
    if (err != 0 || !ref) {
        if (err == kDNSServiceErr_PolicyDenied) {
            gPairingFailureReason = @"Local Network access is denied. Allow Local Network for this app in Settings > Privacy & Security > Local Network, then try again.";
        } else {
            gPairingFailureReason = [NSString stringWithFormat:@"Bonjour registration failed (error %d). Check Local Network permission and Wi-Fi.", (int)err];
        }
        ZLog(@"[ZSJitHelper] DNSServiceRegister failed: %d", (int)err);
        return NO;
    }
    if (gDNSServiceSetDispatchQueue) gDNSServiceSetDispatchQueue(ref, ZSJitDnsQueue());
    gPairingRegistration = ref;
    return YES;
}

+ (void)stopAdvertising {
    if (gPairingRegistration && gDNSServiceRefDeallocate) gDNSServiceRefDeallocate(gPairingRegistration);
    gPairingRegistration = NULL;
}

+ (void)beginPairingWithCompletion:(void (^)(BOOL success, NSString *message))completion {
    if (!completion) return;
    ZSLoadRPPairing();
    if (!gRPPairingNew || !gRPPairingAccept) {
        completion(NO, @"On-device pairing is not available in this build.");
        return;
    }
    if (gPairingActive) {
        completion(NO, @"Pairing is already in progress.");
        return;
    }
    gPairingActive = YES;
    gPairingPin = nil;
    gPairingFailureReason = nil;
    char *error = NULL;
    MadeiraRPPairing *session = gRPPairingNew("ZSingularity", &error);
    if (!session) {
        NSString *message = error ? [NSString stringWithUTF8String:error] : @"Could not open the pairing port.";
        if (error && gRPPairingStringFree) gRPPairingStringFree(error);
        gPairingActive = NO;
        completion(NO, message);
        return;
    }
    gPairingSession = session;
    if (![self advertiseSession:session]) {
        if (gRPPairingFree) gRPPairingFree(session);
        gPairingSession = NULL;
        gPairingActive = NO;
        completion(NO, gPairingFailureReason ?: @"Could not announce this device for pairing.");
        return;
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(300 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (gPairingActive && gPairingSession == session) {
            ZLog(@"[ZSJitHelper] pairing timed out");
            [self cancelPairing];
        }
    });
    ZSJitStartPairingKeepAlive();
    ZLog(@"[ZSJitHelper] pairing started; open Settings > Privacy & Security > Developer Mode and pair with ZSingularity");
    [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        uint8_t *bytes = NULL;
        size_t length = 0;
        char *device = NULL;
        char *failure = NULL;
        int32_t status = gRPPairingAccept(session, ZSJitPinCallback, NULL, &bytes, &length, &device, &failure);
        NSData *data = (status == 0 && bytes && length > 0) ? [NSData dataWithBytes:bytes length:length] : nil;
        if (gRPPairingBytesFree) gRPPairingBytesFree(bytes, length);
        NSString *deviceName = device ? [NSString stringWithUTF8String:device] : nil;
        if (device && gRPPairingStringFree) gRPPairingStringFree(device);
        NSString *message = failure ? [NSString stringWithUTF8String:failure] : nil;
        if (failure && gRPPairingStringFree) gRPPairingStringFree(failure);
        dispatch_async(dispatch_get_main_queue(), ^{
            [self stopAdvertising];
            ZSJitStopPairingKeepAlive();
            if (gRPPairingFree) gRPPairingFree(session);
            gPairingSession = NULL;
            gPairingActive = NO;
            gPairingPin = nil;
            BOOL ok = NO;
            NSString *result = nil;
            if (status == 0 && data.length > 0) {
                ok = [self storePairingData:data];
                result = ok ? [NSString stringWithFormat:@"Paired with %@.", deviceName ?: @"this device"]
                            : @"Pairing finished but the pairing file could not be saved.";
            } else if (status == 2) {
                result = @"Pairing was cancelled.";
            } else {
                result = message.length > 0 ? message : @"Pairing failed.";
            }
            ZLog(@"[ZSJitHelper] pairing finished: status=%d %@", status, result);
            [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
            completion(ok, result);
        });
    });
}

+ (void)cancelPairing {
    if (gPairingSession && gRPPairingCancel) gRPPairingCancel(gPairingSession);
}

@end
