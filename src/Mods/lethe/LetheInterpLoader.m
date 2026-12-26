#import "LetheInterpLoader.h"
#import "Lethe.dll.h"
#import "Mods.h"
#import "IL2CppIntrospection.h"
#import "ZsilHostBridge.h"
#import "ZsilDetour.h"
#import "ZsilJit.h"
#import "ZsilMonoHost.h"
#import "jit/ZSJitHelper.h"
#import "zsil_hook.h"
#import "zsil_internal.h"
#import "ZTweakLog.h"

#import <CommonCrypto/CommonDigest.h>
#import <dlfcn.h>
#import <mach-o/dyld.h>
#import <mach-o/getsect.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static NSString * const kDllFolder = @"dlls";
static NSString * const kDllModsEnabledKey = @"ZSDllModsEnabled";
static NSString * const kMTCustomScriptsEnabledKey = @"ZSMTCustomScriptsEnabled";
static NSString * const kAutoEnableJitKey = @"ZSJitAutoEnable";
static NSString * const kMTCustomScriptsName = @"MTCustomScripts";
static NSString * const kDllUpdateBase = @"https://api.lethelc.site/";
static NSString * const kRuntimeFolder = @"LetheInterp/runtime";

NSNotificationName const ZSJitDidChangeNotification = @"ZSJitDidChange";

static ZsilVm *gVm;
static NSMutableArray<NSValue *> *gAssemblies;
static NSMutableArray<NSValue *> *gMonoAssemblies;
static BOOL gStaticDllsLoaded;
static BOOL gMonoStarted;
static int gMonoState;
static int gBootstrapState;
static int gBootstrapResult;
static void *gBootstrapAssembly;
static BOOL gManagedRuntimePreparing;
static NSMutableArray<void (^)(BOOL)> *gManagedRuntimeWaiters;
static NSString *gLastJitMessage;
static BOOL gHelperEnableInFlight;
static volatile BOOL gHelperEnableFailed;
static volatile BOOL gHelperEnableFinished;
static NSString *gHelperEnableMessage;
static BOOL gDebuggerWaitRunning;
static NSMutableArray<void (^)(BOOL)> *gDebuggerWaiters;

static NSString *LMStaticDir(void) {
    NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    return documents ? [documents stringByAppendingPathComponent:@"LetheStatic"] : nil;
}

static NSString *LMJitLogPath(void) {
    NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    return documents ? [documents stringByAppendingPathComponent:@"LetheInterp/jit.log"] : nil;
}

static void LMAppendJitLog(NSString *line) {
    if (line.length == 0) return;
    NSString *path = LMJitLogPath();
    if (!path) return;
    static NSLock *lock;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{ lock = [NSLock new]; });
    [lock lock];
    NSFileManager *fm = NSFileManager.defaultManager;
    [fm createDirectoryAtPath:[path stringByDeletingLastPathComponent] withIntermediateDirectories:YES attributes:nil error:nil];
    NSString *text = [NSString stringWithFormat:@"%@ %@\n", [NSDate date], line];
    NSData *data = [text dataUsingEncoding:NSUTF8StringEncoding];
    if ([fm fileExistsAtPath:path]) {
        NSFileHandle *handle = [NSFileHandle fileHandleForWritingAtPath:path];
        if (handle) {
            [handle seekToEndOfFile];
            [handle writeData:data];
            [handle closeFile];
        }
    } else {
        [data writeToFile:path atomically:YES];
    }
    [lock unlock];
}

static void LMJitLogger(int level, const char *message) {
    NSString *text = [NSString stringWithFormat:@"[Zsil:%d] %s", level, message ? message : ""];
    ZLog(@"[LetheInterp] %@", text);
    LMAppendJitLog([@"[LetheInterp] " stringByAppendingString:text]);
}

static void LMMonoLogger(int level, const char *message) {
    NSString *text = [NSString stringWithFormat:@"[mono:%d] %s", level, message ? message : ""];
    ZLog(@"[LetheInterp] %@", text);
    LMAppendJitLog([@"[LetheInterp] " stringByAppendingString:text]);
}

static NSString *LMHeader(NSDictionary *headers, NSString *name) {
    for (NSString *key in headers) {
        if ([key caseInsensitiveCompare:name] != NSOrderedSame) continue;
        id value = headers[key];
        return [value isKindOfClass:NSString.class] ? value : nil;
    }
    return nil;
}

static NSString *LMTrimETag(NSString *etag) {
    if (![etag isKindOfClass:NSString.class]) return @"";
    return [[etag stringByTrimmingCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"\"W/"]] lowercaseString];
}

static NSString *LMMD5HexOfData(NSData *data) {
    if (!data) return nil;
    unsigned char digest[CC_MD5_DIGEST_LENGTH];
    CC_MD5(data.bytes, (CC_LONG)data.length, digest);
    NSMutableString *hex = [NSMutableString stringWithCapacity:CC_MD5_DIGEST_LENGTH * 2];
    for (int i = 0; i < CC_MD5_DIGEST_LENGTH; i++) [hex appendFormat:@"%02x", digest[i]];
    return hex;
}

static NSString *LMMD5HexOfFile(NSString *path) {
    NSData *data = [NSData dataWithContentsOfFile:path options:NSDataReadingMappedIfSafe error:nil];
    return LMMD5HexOfData(data);
}

@implementation LetheInterpLoader

+ (BOOL)dllModsEnabled {
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    if ([defaults objectForKey:kDllModsEnabledKey] == nil) return YES;
    return [defaults boolForKey:kDllModsEnabledKey];
}

+ (void)setDllModsEnabled:(BOOL)enabled {
    [NSUserDefaults.standardUserDefaults setBool:enabled forKey:kDllModsEnabledKey];
}

+ (BOOL)mTCustomScriptsEnabled {
    return [NSUserDefaults.standardUserDefaults boolForKey:kMTCustomScriptsEnabledKey];
}

+ (void)setMTCustomScriptsEnabled:(BOOL)enabled {
    [NSUserDefaults.standardUserDefaults setBool:enabled forKey:kMTCustomScriptsEnabledKey];
}

+ (BOOL)jitAcquired {
    return zsil_jit_is_acquired() != 0;
}

+ (BOOL)jitAutoEnable {
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    if ([defaults objectForKey:kAutoEnableJitKey] == nil) return YES;
    return [defaults boolForKey:kAutoEnableJitKey];
}

+ (void)setJitAutoEnable:(BOOL)enabled {
    [NSUserDefaults.standardUserDefaults setBool:enabled forKey:kAutoEnableJitKey];
}

+ (void)installJitLoggers {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        zsil_jit_set_logger(LMJitLogger);
        zsil_detour_set_logger(LMJitLogger);
    });
}

+ (BOOL)acquireJit {
    [self installJitLoggers];
    if (zsil_jit_is_acquired()) return YES;
    if (!zsil_jit_acquire()) {
        ZLog(@"[LetheInterp] JIT not acquired: %s", zsil_jit_last_error());
        return NO;
    }
    gLastJitMessage = nil;
    ZLog(@"[LetheInterp] JIT acquired");
    [NSNotificationCenter.defaultCenter postNotificationName:ZSJitDidChangeNotification object:nil];
    return YES;
}

+ (void)finishDebuggerWait:(BOOL)acquired {
    gDebuggerWaitRunning = NO;
    NSArray<void (^)(BOOL)> *waiters = [gDebuggerWaiters copy];
    [gDebuggerWaiters removeAllObjects];
    for (void (^waiter)(BOOL) in waiters) waiter(acquired);
}

+ (void)waitForDebuggerAndAcquireWithCompletion:(void (^)(BOOL))completion {
    if (!gDebuggerWaiters) gDebuggerWaiters = [NSMutableArray array];
    [gDebuggerWaiters addObject:[completion copy]];
    if (gDebuggerWaitRunning) return;
    gDebuggerWaitRunning = YES;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSTimeInterval deadline = [NSDate timeIntervalSinceReferenceDate] + 90.0;
        BOOL acquired = NO;
        BOOL helperFailed = NO;
        BOOL sawAttached = NO;
        NSDate *lastAttempt = nil;
        NSTimeInterval lastLog = 0;
        while ([NSDate timeIntervalSinceReferenceDate] < deadline) {
            if (zsil_jit_is_acquired()) {
                acquired = YES;
                break;
            }
            if (gHelperEnableFailed) {
                helperFailed = YES;
                break;
            }
            if (gHelperEnableFinished) {
                break;
            }
            BOOL debugged = zsil_jit_is_debugged() != 0;
            BOOL traced = debugged && zsil_jit_is_traced() != 0;
            if (traced) {
                if (!sawAttached) {
                    sawAttached = YES;
                    ZLog(@"[LetheInterp] debugger attached (CS_DEBUGGED=1, P_TRACED=1)");
                    usleep(500 * 1000);
                    continue;
                }
                if (!lastAttempt || -[lastAttempt timeIntervalSinceNow] >= 1.0) {
                    lastAttempt = [NSDate date];
                    if (zsil_jit_acquire()) {
                        acquired = YES;
                        break;
                    }
                }
            }
            NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
            if (now - lastLog >= 5.0) {
                lastLog = now;
                ZLog(@"[LetheInterp] waiting for debugger (CS_DEBUGGED=%d P_TRACED=%d)", debugged ? 1 : 0, traced ? 1 : 0);
            }
            usleep(250 * 1000);
        }
        if (acquired) {
            gLastJitMessage = nil;
            ZLog(@"[LetheInterp] JIT acquired; keeping the debugger attached");
            [NSNotificationCenter.defaultCenter postNotificationName:ZSJitDidChangeNotification object:nil];
        } else {
            NSString *reason = nil;
            if (sawAttached) zsil_jit_detach();
            if (helperFailed) reason = gHelperEnableMessage ?: @"JIT helper failed";
            else if (gHelperEnableFinished) reason = [NSString stringWithFormat:@"JIT helper finished without acquiring JIT: %s", zsil_jit_last_error()];
            else if (!zsil_jit_is_debugged()) reason = @"the debugger did not attach within 90 seconds";
            else if (!zsil_jit_is_traced()) reason = @"CS_DEBUGGED is set but no debugger is attached";
            else reason = [NSString stringWithFormat:@"%s", zsil_jit_last_error()];
            gLastJitMessage = reason;
            ZLog(@"[LetheInterp] JIT not acquired: %@", reason);
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            [self finishDebuggerWait:acquired];
        });
    });
}

+ (void)startHelperEnableAndWaitWithCompletion:(void (^)(BOOL))completion {
    if (gHelperEnableInFlight) {
        ZLog(@"[LetheInterp] JIT helper request is already in flight; waiting for the existing request");
        [self waitForDebuggerAndAcquireWithCompletion:completion];
        return;
    }
    gHelperEnableInFlight = YES;
    gHelperEnableFailed = NO;
    gHelperEnableFinished = NO;
    gHelperEnableMessage = nil;
    gLastJitMessage = @"waiting for the debugger to attach";
    [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
    ZLog(@"[LetheInterp] asking the JIT helper to attach the debugger");
    [ZSJitHelper enableJitWithCompletion:^(BOOL success, NSString *message) {
        gHelperEnableInFlight = NO;
        gHelperEnableFailed = !success;
        gHelperEnableFinished = YES;
        gHelperEnableMessage = [message copy];
        if (success) ZLog(@"[LetheInterp] JIT helper request finished: %@", message ?: @"");
        else ZLog(@"[LetheInterp] JIT helper failed: %@", message ?: @"unknown error");
    }];
    [self waitForDebuggerAndAcquireWithCompletion:completion];
}

+ (void)enableJitThroughHelperWithCompletion:(void (^)(BOOL))completion {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *detail = nil;
        ZSJitLoopbackStatus vpn = [ZSJitHelper loopbackVPNStatusWithDetail:&detail];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (vpn == ZSJitLoopbackStatusMissing) {
                NSString *message = [NSString stringWithFormat:@"LocalDevVPN is not connected or not routing %@ (%@). Connect LocalDevVPN and try again.", [ZSJitHelper deviceAddress], detail ?: @"unreachable"];
                gLastJitMessage = message;
                ZLog(@"[LetheInterp] %@", message);
                [NSNotificationCenter.defaultCenter postNotificationName:ZSJitPairingDidChangeNotification object:nil];
                completion(NO);
                return;
            }
            if (vpn == ZSJitLoopbackStatusBlocked) {
                ZLog(@"[LetheInterp] LocalDevVPN route is present but the TCP probe failed (%@); continuing to enable JIT through the helper", detail ?: @"unknown");
            }
            gLastJitMessage = nil;
            [self startHelperEnableAndWaitWithCompletion:completion];
        });
    });
}

+ (void)acquireJitWithCompletion:(void (^)(BOOL))completion {
    if (!completion) return;
    [self installJitLoggers];
    if (zsil_jit_is_acquired()) {
        completion(YES);
        return;
    }
    if (![ZSJitHelper helperAvailable]) {
        ZLog(@"[LetheInterp] JIT helper extension is not installed");
        completion([self acquireJit]);
        return;
    }
    if ([ZSJitHelper hasPairing]) {
        [self enableJitThroughHelperWithCompletion:completion];
        return;
    }
    if (![ZSJitHelper pairingAvailable]) {
        ZLog(@"[LetheInterp] JIT pairing is unavailable and no pairing data is stored");
        completion([self acquireJit]);
        return;
    }
    ZLog(@"[LetheInterp] JIT pairing requested");
    [ZSJitHelper beginPairingWithCompletion:^(BOOL success, NSString *message) {
        if (!success) {
            ZLog(@"[LetheInterp] JIT pairing failed: %@", message ?: @"unknown error");
            completion(NO);
            return;
        }
        [self enableJitThroughHelperWithCompletion:completion];
    }];
}

+ (void)startJitIfNeeded {
    if (zsil_jit_is_acquired()) return;
    if (![self jitAutoEnable]) {
        ZLog(@"[LetheInterp] JIT auto-enable is off; waiting for Enable JIT");
        return;
    }
    [self acquireJitWithCompletion:^(BOOL acquired) {
        ZLog(@"[LetheInterp] startup JIT acquisition %@", acquired ? @"succeeded" : @"failed");
    }];
}

+ (NSString *)jitLastError {
    if (gLastJitMessage.length > 0) return gLastJitMessage;
    const char *error = zsil_jit_last_error();
    return (error && error[0]) ? [NSString stringWithUTF8String:error] : @"";
}

+ (void)clearJitMessage {
    gLastJitMessage = nil;
}

+ (NSString *)modsRoot {
    NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    return [support stringByAppendingPathComponent:@"ZSLethe/Mods"];
}

+ (NSArray<NSString *> *)dllPathsInMod:(NSDictionary *)mod {
    NSString *folder = [[self modsRoot] stringByAppendingPathComponent:mod[@"id"] ?: @""];
    folder = [folder stringByAppendingPathComponent:kDllFolder];
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray<NSString *> *names = [[fm contentsOfDirectoryAtPath:folder error:nil]
                                 sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
    NSMutableArray<NSString *> *paths = [NSMutableArray array];
    for (NSString *name in names) {
        if ([name.pathExtension caseInsensitiveCompare:@"dll"] != NSOrderedSame) continue;
        [paths addObject:[folder stringByAppendingPathComponent:name]];
    }
    return paths;
}

+ (BOOL)type:(ZsilClass *)cls descendsFrom:(NSString *)baseName {
    const char *base = baseName.UTF8String;
    for (ZsilClass *c = zsil_class_parent(cls); c; c = zsil_class_parent(c)) {
        const char *name = zsil_class_name(c);
        if (name && base && strcmp(name, base) == 0) return YES;
    }
    return NO;
}

+ (void)report:(ZsilVm *)vm label:(NSString *)label status:(ZsilStatus)status thrown:(ZsilValue *)thrown {
    if (status == ZSIL_OK) return;
    if (status == ZSIL_ERR_THROWN && thrown) {
        const char *type = zsil_exception_type_name(thrown);
        const char *reason = zsil_exception_message(thrown);
        ZLog(@"[LetheInterp] %@: threw %s(%s)", label, type ? type : "?", reason ? reason : "");
        return;
    }
    const char *message = vm->error[0] ? vm->error : "";
    ZLog(@"[LetheInterp] %@: status %d %s", label, (int)status, message);
}

+ (void)invokeEntry:(NSString *)entry onClass:(ZsilClass *)cls vm:(ZsilVm *)vm hasThis:(BOOL)hasThis {
    ZsilMethod *method = NULL;
    if (zsil_class_find_method(cls, entry.UTF8String, 0, &method) != ZSIL_OK || !method) return;
    ZsilValue out, thrown;
    memset(&out, 0, sizeof(out));
    memset(&thrown, 0, sizeof(thrown));
    ZsilStatus status;
    NSString *label = [NSString stringWithFormat:@"%s.%s", zsil_class_name(cls), entry.UTF8String];
    ZLog(@"[LetheInterp] running %@", label);
    if (hasThis) {
        ZsilValue instance;
        memset(&instance, 0, sizeof(instance));
        status = zsil_vm_new_object(vm, cls, &instance);
        if (status != ZSIL_OK) {
            [self report:vm label:label status:status thrown:NULL];
            return;
        }
        status = zsil_vm_invoke(vm, method, &instance, NULL, 0, &out, &thrown);
    } else {
        status = zsil_vm_invoke(vm, method, NULL, NULL, 0, &out, &thrown);
    }
    [self report:vm label:label status:status thrown:&thrown];
}

+ (void)runEntryPointsInAssembly:(ZsilAssembly *)assembly vm:(ZsilVm *)vm {
    uint32_t typeCount = zsil_assembly_type_count(assembly);
    for (uint32_t i = 0; i < typeCount; i++) {
        ZsilClass *cls = zsil_assembly_type_at(assembly, i);
        if (!cls) continue;
        ZsilMethod **methods = NULL;
        uint32_t methodCount = 0;
        if (zsil_class_get_methods(cls, &methods, &methodCount) != ZSIL_OK) continue;
        BOOL plugin = [self type:cls descendsFrom:@"BasePlugin"] || [self type:cls descendsFrom:@"BaseUnityPlugin"];
        const char *typeName = zsil_class_name(cls);
        BOOL entryType = typeName && (strcmp(typeName, "Main") == 0 || strcmp(typeName, "Plugin") == 0 ||
                                      strcmp(typeName, "EntryPoint") == 0 || strstr(typeName, "Plugin") != NULL);
        for (uint32_t m = 0; m < methodCount; m++) {
            ZsilMethod *method = methods[m];
            if (!method) continue;
            const char *name = zsil_method_name(method);
            if (!name) continue;
            BOOL isLoad = strcmp(name, "Load") == 0;
            BOOL isEntry = isLoad || strcmp(name, "Main") == 0 || strcmp(name, "Init") == 0 || strcmp(name, "Initialize") == 0;
            if (!isEntry) continue;
            if (zsil_method_param_count(method) != 0) continue;
            ZsilMethodInst *inst = zsil_method_inst_for(method, 0);
            if (!inst) continue;
            BOOL hasThis = zsil_method_inst_has_this(inst);
            if (hasThis) {
                if (!plugin || !isLoad) continue;
            } else if (!entryType && !plugin) {
                continue;
            }
            [self invokeEntry:[NSString stringWithUTF8String:name] onClass:cls vm:vm hasThis:hasThis];
        }
    }
}

+ (void)runMonoEntryPoints:(void *)assembly {
    ZsilMonoEntry *entries = NULL;
    int count = 0;
    int status = zsil_mono_find_entries(assembly, &entries, &count);
    const char *asmName = zsil_mono_assembly_name(assembly);
    if (status != ZSIL_MONO_OK) {
        ZLog(@"[LetheInterp] %s: could not list entry points: status %d %s", asmName ? asmName : "?", status, zsil_mono_last_error());
        return;
    }
    for (int i = 0; i < count; i++) {
        NSString *label = [NSString stringWithFormat:@"%s.%s", entries[i].typeName, entries[i].methodName];
        ZLog(@"[LetheInterp] running %@", label);
        int ist = zsil_mono_invoke_entry(assembly, &entries[i]);
        if (ist != ZSIL_MONO_OK) {
            ZLog(@"[LetheInterp] %@: status %d %s", label, ist, zsil_mono_last_error());
        }
    }
    zsil_mono_free_entries(entries);
}

+ (ZsilVm *)sharedVm {
    if (gVm) return gVm;
    gVm = zsil_vm_create(NULL);
    if (!gVm) return NULL;
    gVm->stepBudget = 200000000ULL;
    ZsilInstallIl2CppHost(gVm);
    gAssemblies = [NSMutableArray array];
    return gVm;
}

+ (BOOL)hasLoadedAssemblyNamed:(const char *)name {
    if (!name || !gAssemblies) return NO;
    for (NSValue *box in gAssemblies) {
        const char *loaded = zsil_assembly_name((ZsilAssembly *)box.pointerValue);
        if (loaded && strcmp(loaded, name) == 0) return YES;
    }
    return NO;
}

+ (BOOL)hasMonoAssemblyNamed:(const char *)name {
    if (!name) return NO;
    for (NSValue *box in gMonoAssemblies) {
        const char *loaded = zsil_mono_assembly_name(box.pointerValue);
        if (loaded && strcmp(loaded, name) == 0) return YES;
    }
    return zsil_mono_has_loaded_assembly(name) != 0;
}

+ (NSArray<NSString *> *)staticDllPaths {
    NSMutableArray<NSString *> *paths = [NSMutableArray array];
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *dir = LMStaticDir();
    if (!dir) return paths;
    NSArray<NSString *> *names = [[fm contentsOfDirectoryAtPath:dir error:nil]
                                   sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
    for (NSString *name in names) {
        if ([name.pathExtension caseInsensitiveCompare:@"dll"] != NSOrderedSame) continue;
        [paths addObject:[dir stringByAppendingPathComponent:name]];
    }
    ZLog(@"[LetheInterp] LetheStatic directory: %@ (%lu dll(s))", dir, (unsigned long)paths.count);
    return paths;
}

+ (void)prepareLethePaths {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    if (!support) return;
    NSString *link = [support stringByAppendingPathComponent:@"Lethe"];
    if ([fm fileExistsAtPath:link]) return;
    [fm createSymbolicLinkAtPath:link withDestinationPath:[support stringByAppendingPathComponent:@"ZSLethe"] error:nil];
}

+ (NSString *)runtimeDir {
    NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    return documents ? [documents stringByAppendingPathComponent:kRuntimeFolder] : nil;
}

+ (BOOL)prepareEmbeddedRuntime {
    NSString *runtimeDir = [self runtimeDir];
    if (!runtimeDir) return NO;
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *coreLib = [runtimeDir stringByAppendingPathComponent:@"System.Private.CoreLib.dll"];
    Dl_info info;
    unsigned long size = 0;
    uint8_t *bytes = NULL;
    if (dladdr((const void *)&LMMonoLogger, &info) != 0 && info.dli_fbase) {
        bytes = getsectiondata((const struct mach_header_64 *)info.dli_fbase, "__DATA", "__zsbcl", &size);
    }
    if (!bytes || size == 0) {
        if ([fm fileExistsAtPath:coreLib]) return YES;
        ZLog(@"[LetheInterp] embedded managed runtime section is missing");
        return NO;
    }
    NSString *marker = [runtimeDir stringByAppendingPathComponent:@".zsbcl-size"];
    NSString *existing = [NSString stringWithContentsOfFile:marker encoding:NSUTF8StringEncoding error:nil];
    NSString *current = [NSString stringWithFormat:@"%lu", size];
    if (existing && [existing isEqualToString:current] && [fm fileExistsAtPath:coreLib]) return YES;

    [fm removeItemAtPath:runtimeDir error:nil];
    if (![fm createDirectoryAtPath:runtimeDir withIntermediateDirectories:YES attributes:nil error:nil]) return NO;
    NSString *zipPath = [[runtimeDir stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"runtime.zip"];
    NSData *sectionData = [NSData dataWithBytesNoCopy:bytes length:size freeWhenDone:NO];
    if (![sectionData writeToFile:zipPath atomically:YES]) {
        ZLog(@"[LetheInterp] could not write managed runtime archive");
        return NO;
    }
    NSError *error = nil;
    BOOL ok = [LunartiqueModArchive extractAllEntriesOfZipAtURL:[NSURL fileURLWithPath:zipPath]
                                                toDirectoryURL:[NSURL fileURLWithPath:runtimeDir isDirectory:YES]
                                                           error:&error];
    [fm removeItemAtPath:zipPath error:nil];
    if (!ok) {
        ZLog(@"[LetheInterp] could not extract managed runtime: %@", error.localizedDescription ?: @"unknown error");
        return NO;
    }
    [current writeToFile:marker atomically:YES encoding:NSUTF8StringEncoding error:nil];
    return YES;
}

+ (BOOL)startMonoIfAvailable {
    if (gMonoStarted) return YES;
    if (gMonoState != 0) return NO;
    gMonoState = -1;
    zsil_mono_set_logger(LMMonoLogger);
    if (![self prepareEmbeddedRuntime]) {
        ZLog(@"[LetheInterp] managed runtime files unavailable; falling back to the IL interpreter");
        return NO;
    }
    NSString *runtimeDir = [self runtimeDir];
    int status = zsil_mono_start(runtimeDir.UTF8String);
    if (status != ZSIL_MONO_OK) {
        ZLog(@"[LetheInterp] Mono runtime failed to start: status %d %s", status, zsil_mono_last_error());
        return NO;
    }
    gMonoStarted = YES;
    gMonoState = 1;
    return YES;
}

+ (NSString *)gameBinaryPath {
    return [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Frameworks/UnityFramework.framework/UnityFramework"];
}

+ (NSString *)metadataPath {
    return [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Data/Managed/Metadata/global-metadata.dat"];
}

+ (NSString *)unityVersionString {
    static NSString *version;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        void *appClass = [IL2CppBridge classNamed:"Application" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
        const void *method = appClass ? [IL2CppBridge methodOnClass:appClass name:"get_unityVersion" argCount:0] : NULL;
        void *result = method ? [IL2CppBridge invokeMethod:method onInstance:NULL args:NULL outException:NULL] : NULL;
        NSString *text = result ? [IL2CppBridge nsStringFromIl2CppString:result] : nil;
        version = text.length > 0 ? text : @"6000.3.0f1";
    });
    return version;
}

+ (BOOL)runManagedBootstrap {
    if (gBootstrapState != 0) return gBootstrapState > 0;
    gBootstrapState = -1;
    NSString *runtimeDir = [self runtimeDir];
    NSString *bootstrapPath = [runtimeDir stringByAppendingPathComponent:@"ZsilBootstrap.dll"];
    if (![NSFileManager.defaultManager fileExistsAtPath:bootstrapPath]) {
        ZLog(@"[LetheInterp] ZsilBootstrap.dll is not in the managed runtime");
        return NO;
    }
    NSString *interopDir = [runtimeDir.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"interop"];
    NSString *gameBinary = [self gameBinaryPath];
    NSString *metadata = [self metadataPath];
    NSString *unityVersion = [self unityVersionString];
    ZLog(@"[LetheInterp] managed bootstrap starting (Unity %@)", unityVersion);
    setenv("ZSIL_GAME_BINARY", gameBinary.UTF8String, 1);
    setenv("ZSIL_GLOBAL_METADATA", metadata.UTF8String, 1);
    setenv("ZSIL_UNITY_VERSION", unityVersion.UTF8String, 1);
    setenv("ZSIL_INTEROP_DIR", interopDir.UTF8String, 1);
    setenv("ZSIL_RUNTIME_DIR", runtimeDir.UTF8String, 1);
    setenv("ZSIL_STATIC_DIR", (LMStaticDir() ?: @"").UTF8String, 1);
    setenv("ZSIL_EXECUTABLE_PATH", (NSBundle.mainBundle.executablePath ?: @"").UTF8String, 1);
    void *bootstrap = zsil_mono_load_assembly(bootstrapPath.UTF8String);
    if (!bootstrap) {
        ZLog(@"[LetheInterp] could not load ZsilBootstrap: %s", zsil_mono_last_error());
        return NO;
    }
    gBootstrapAssembly = bootstrap;
    NSString *logPath = LMJitLogPath();
    if (logPath) setenv("ZSIL_LOG_PATH", logPath.UTF8String, 1);
    int32_t result = -1;
    int status = zsil_mono_invoke_named_int(bootstrap, "ZsilBootstrap", "Bootstrap", "Run", &result);
    if (status != ZSIL_MONO_OK) {
        ZLog(@"[LetheInterp] managed bootstrap failed: status %d %s", status, zsil_mono_last_error());
        return NO;
    }
    gBootstrapResult = result;
    if (result != 0 && result != 2) {
        ZLog(@"[LetheInterp] managed bootstrap returned %d", result);
        return NO;
    }
    gBootstrapState = 1;
    ZLog(@"[LetheInterp] managed bootstrap finished (result %d)", result);
    return YES;
}

+ (BOOL)executeBepInExPlugins {
    if (!gBootstrapAssembly) return NO;
    int32_t result = -1;
    int status = zsil_mono_invoke_named_int(gBootstrapAssembly, "ZsilBootstrap", "Bootstrap", "ExecuteBepInExPlugins", &result);
    if (status != ZSIL_MONO_OK || result != 0) {
        ZLog(@"[LetheInterp] BepInEx chainloader failed: status %d result %d %s", status, result, zsil_mono_last_error());
        return NO;
    }
    return YES;
}

+ (void)prepareManagedRuntimeWithCompletion:(void (^)(BOOL ready))completion {
    if (!completion) return;
    if (!zsil_jit_is_acquired()) {
        ZLog(@"[LetheInterp] JIT not acquired; managed runtime is paused");
        completion(NO);
        return;
    }
    if (gStaticDllsLoaded) {
        completion(YES);
        return;
    }
    if (!gManagedRuntimeWaiters) gManagedRuntimeWaiters = [NSMutableArray array];
    [gManagedRuntimeWaiters addObject:[completion copy]];
    if (gManagedRuntimePreparing) return;
    gManagedRuntimePreparing = YES;
    dispatch_async(dispatch_get_main_queue(), ^{
        BOOL mono = [self startMonoIfAvailable];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            if (mono) [self runManagedBootstrap];
            dispatch_async(dispatch_get_main_queue(), ^{
                BOOL ready = [self loadStaticDlls];
                gManagedRuntimePreparing = NO;
                NSArray<void (^)(BOOL)> *waiters = [gManagedRuntimeWaiters copy];
                [gManagedRuntimeWaiters removeAllObjects];
                for (void (^waiter)(BOOL) in waiters) waiter(ready);
            });
        });
    });
}

+ (BOOL)loadStaticDlls {
    if (gStaticDllsLoaded) return YES;
    if (!zsil_jit_is_acquired()) {
        ZLog(@"[LetheInterp] JIT not acquired; managed DLLs are paused");
        return NO;
    }
    gStaticDllsLoaded = YES;
    [self prepareLethePaths];
    NSArray<NSString *> *paths = [self staticDllPaths];
    if ([self startMonoIfAvailable]) {
        gMonoAssemblies = [NSMutableArray array];
        [self runManagedBootstrap];
        if (gBootstrapResult == 0 && [self executeBepInExPlugins]) {
            ZLog(@"[LetheInterp] BepInEx chainloader loaded LetheStatic");
            return YES;
        }
        for (NSString *path in paths) {
            void *assembly = zsil_mono_load_assembly(path.UTF8String);
            if (!assembly) {
                ZLog(@"[LetheInterp] static %@: load failed: %s", path.lastPathComponent, zsil_mono_last_error());
                continue;
            }
            const char *name = zsil_mono_assembly_name(assembly);
            [gMonoAssemblies addObject:[NSValue valueWithPointer:assembly]];
            ZLog(@"[LetheInterp] loaded static %s (%@) with Mono", name ? name : "?", path.lastPathComponent);
        }
        return YES;
    }
    ZsilVm *vm = [self sharedVm];
    if (!vm) {
        ZLog(@"[LetheInterp] could not create VM");
        return NO;
    }
    for (NSString *path in paths) {
        ZsilAssembly *assembly = NULL;
        ZsilStatus status = zsil_vm_load_assembly(vm, path.UTF8String, &assembly);
        if (status != ZSIL_OK || !assembly) {
            ZLog(@"[LetheInterp] static %@: load failed %d %s", path.lastPathComponent, (int)status, vm->error);
            continue;
        }
        const char *name = zsil_assembly_name(assembly);
        [gAssemblies addObject:[NSValue valueWithPointer:assembly]];
        ZLog(@"[LetheInterp] loaded static %s (%@)", name ? name : "?", path.lastPathComponent);
    }
    return YES;
}

+ (BOOL)staticAssemblyNamed:(NSString *)name {
    if (name.length == 0) return NO;
    [self loadStaticDlls];
    const char *cname = name.UTF8String;
    if ([self hasMonoAssemblyNamed:cname]) return YES;
    return [self hasLoadedAssemblyNamed:cname];
}

+ (void)startDllLoading {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (![self dllModsEnabled]) {
            ZLog(@"[LetheInterp] DLL mod loading disabled");
            return;
        }
        if (!zsil_jit_is_acquired()) {
            ZLog(@"[LetheInterp] JIT not acquired; nothing will run until JIT is enabled");
            return;
        }
        [self loadStaticDlls];
        BOOL mono = gMonoStarted;
        if (mono) {
            ZLog(@"[LetheInterp] using Mono JIT runtime %s", zsil_mono_version());
        } else {
            if (![self sharedVm]) {
                ZLog(@"[LetheInterp] could not create VM");
                return;
            }
            ZLog(@"[LetheInterp] using IL interpreter");
        }
        for (NSDictionary *mod in [LetheMods mods]) {
            if (![mod[@"enabled"] boolValue]) continue;
            for (NSString *path in [self dllPathsInMod:mod]) {
                if ([path.lastPathComponent containsString:kMTCustomScriptsName] && ![self mTCustomScriptsEnabled]) {
                    ZLog(@"[LetheInterp] skipping %@ (MTCustomScripts toggle off)", path.lastPathComponent);
                    continue;
                }
                if (mono) {
                    void *assembly = zsil_mono_load_assembly(path.UTF8String);
                    if (!assembly) {
                        ZLog(@"[LetheInterp] %@: load failed: %s", path.lastPathComponent, zsil_mono_last_error());
                        continue;
                    }
                    const char *name = zsil_mono_assembly_name(assembly);
                    [gMonoAssemblies addObject:[NSValue valueWithPointer:assembly]];
                    ZLog(@"[LetheInterp] loaded %s (%@)", name ? name : "?", mod[@"name"] ?: @"?");
                } else {
                    ZsilAssembly *assembly = NULL;
                    ZsilStatus status = zsil_vm_load_assembly(gVm, path.UTF8String, &assembly);
                    if (status != ZSIL_OK || !assembly) {
                        ZLog(@"[LetheInterp] %@: load failed %d %s", path.lastPathComponent, (int)status, gVm->error);
                        continue;
                    }
                    const char *name = zsil_assembly_name(assembly);
                    if (name && [self hasLoadedAssemblyNamed:name]) {
                        ZLog(@"[LetheInterp] %@: duplicate assembly %s, using the latest copy", path.lastPathComponent, name);
                    }
                    [gAssemblies addObject:[NSValue valueWithPointer:assembly]];
                    ZLog(@"[LetheInterp] loaded %s (%@)", name ? name : "?", mod[@"name"] ?: @"?");
                }
            }
        }
        if (mono) {
            NSArray<NSValue *> *assemblies = [gMonoAssemblies copy];
            for (NSValue *box in assemblies) [self runMonoEntryPoints:box.pointerValue];
        } else {
            NSArray<NSValue *> *assemblies = [gAssemblies copy];
            for (NSValue *box in assemblies) [self runEntryPointsInAssembly:(ZsilAssembly *)box.pointerValue vm:gVm];
        }
    });
}

+ (NSArray<NSString *> *)updateDllNames {
    return @[@"Lethe.dll", @"ModularSkillScripts.dll", @"motions.dll"];
}

+ (void)probeRemoteDll:(NSString *)name completion:(void (^)(NSDictionary *info, NSString *error))completion {
    NSURL *url = [NSURL URLWithString:[kDllUpdateBase stringByAppendingString:name]];
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:url];
    request.timeoutInterval = 30;
    [request setValue:@"bytes=0-0" forHTTPHeaderField:@"Range"];
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error) {
            completion(nil, error.localizedDescription ?: @"network error");
            return;
        }
        NSHTTPURLResponse *http = [response isKindOfClass:NSHTTPURLResponse.class] ? (NSHTTPURLResponse *)response : nil;
        if (!http) {
            completion(nil, @"no HTTP response");
            return;
        }
        if (http.statusCode != 200 && http.statusCode != 206) {
            completion(nil, [NSString stringWithFormat:@"HTTP %ld for %@", (long)http.statusCode, name]);
            return;
        }
        NSDictionary *headers = http.allHeaderFields;
        uint64_t total = 0;
        NSString *range = LMHeader(headers, @"Content-Range");
        NSRange slash = [range rangeOfString:@"/" options:NSBackwardsSearch];
        if (slash.location != NSNotFound) total = (uint64_t)[[range substringFromIndex:slash.location + 1] longLongValue];
        if (total == 0) total = http.expectedContentLength > 0 ? (uint64_t)http.expectedContentLength : (uint64_t)data.length;
        NSString *etag = LMTrimETag(LMHeader(headers, @"ETag"));
        completion(@{@"size": @(total), @"etag": etag, @"lastModified": LMHeader(headers, @"Last-Modified") ?: @""}, nil);
    }] resume];
}

+ (void)checkForDllUpdatesWithCompletion:(ZSLetheDllUpdateCompletion)completion {
    if (!completion) return;
    NSArray<NSString *> *names = [self updateDllNames];
    NSString *dir = LMStaticDir();
    NSMutableArray<NSDictionary *> *results = [NSMutableArray array];
    NSLock *lock = [NSLock new];
    __block NSString *firstError = nil;
    dispatch_group_t group = dispatch_group_create();
    for (NSString *name in names) {
        dispatch_group_enter(group);
        [self probeRemoteDll:name completion:^(NSDictionary *info, NSString *error) {
            NSMutableDictionary *entry = [NSMutableDictionary dictionary];
            entry[@"name"] = name;
            NSString *localPath = dir ? [dir stringByAppendingPathComponent:name] : @"";
            NSDictionary *attrs = localPath.length ? [NSFileManager.defaultManager attributesOfItemAtPath:localPath error:nil] : nil;
            uint64_t localSize = attrs ? [attrs[NSFileSize] unsignedLongLongValue] : 0;
            entry[@"localPath"] = localPath;
            entry[@"localSize"] = @(localSize);
            entry[@"installed"] = @(localSize > 0);
            if (info) {
                entry[@"remoteSize"] = info[@"size"];
                entry[@"etag"] = info[@"etag"];
                NSString *localHash = localSize > 0 ? LMMD5HexOfFile(localPath) : nil;
                entry[@"localHash"] = localHash ?: @"";
                entry[@"needsUpdate"] = @(!(localHash.length > 0 && [localHash isEqualToString:info[@"etag"]]));
            } else {
                entry[@"error"] = error ?: @"unknown error";
            }
            [lock lock];
            [results addObject:entry];
            if (error && !firstError) firstError = error;
            [lock unlock];
            dispatch_group_leave(group);
        }];
    }
    dispatch_group_notify(group, dispatch_get_main_queue(), ^{
        NSArray<NSDictionary *> *sorted = [results sortedArrayUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) {
            return [a[@"name"] compare:b[@"name"]];
        }];
        completion(sorted, firstError);
    });
}

+ (void)downloadDllNamed:(NSString *)name completion:(void (^)(NSString *installedPath, NSString *etag, NSString *error))completion {
    NSURL *url = [NSURL URLWithString:[kDllUpdateBase stringByAppendingString:name]];
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:url];
    request.timeoutInterval = 120;
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error) {
            completion(nil, nil, error.localizedDescription ?: @"network error");
            return;
        }
        NSHTTPURLResponse *http = [response isKindOfClass:NSHTTPURLResponse.class] ? (NSHTTPURLResponse *)response : nil;
        if (!http || http.statusCode != 200) {
            completion(nil, nil, [NSString stringWithFormat:@"HTTP %ld for %@", (long)(http ? http.statusCode : 0), name]);
            return;
        }
        NSString *etag = LMTrimETag(LMHeader(http.allHeaderFields, @"ETag"));
        if (data.length == 0) {
            completion(nil, nil, [NSString stringWithFormat:@"empty response for %@", name]);
            return;
        }
        if (etag.length == 32) {
            NSString *hash = LMMD5HexOfData(data);
            if (![hash isEqualToString:etag]) {
                completion(nil, nil, [NSString stringWithFormat:@"%@ failed verification", name]);
                return;
            }
        }
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *dir = LMStaticDir();
        if (!dir) {
            completion(nil, nil, @"no documents directory");
            return;
        }
        [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSString *target = [dir stringByAppendingPathComponent:name];
        NSString *tmp = [target stringByAppendingString:@".download"];
        if (![data writeToFile:tmp atomically:YES]) {
            completion(nil, nil, [NSString stringWithFormat:@"could not write %@", name]);
            return;
        }
        [fm removeItemAtPath:target error:nil];
        NSError *moveError = nil;
        if (![fm moveItemAtPath:tmp toPath:target error:&moveError]) {
            completion(nil, nil, moveError.localizedDescription ?: [NSString stringWithFormat:@"could not replace %@", name]);
            return;
        }
        completion(target, etag, nil);
    }] resume];
}

+ (void)installDllUpdatesWithCompletion:(void (^)(BOOL, NSString *))completion {
    if (!completion) return;
    NSArray<NSString *> *names = [self updateDllNames];
    NSMutableArray<NSString *> *done = [NSMutableArray array];
    NSMutableArray<NSString *> *errors = [NSMutableArray array];
    NSLock *lock = [NSLock new];
    dispatch_group_t group = dispatch_group_create();
    for (NSString *name in names) {
        dispatch_group_enter(group);
        [self downloadDllNamed:name completion:^(NSString *installedPath, NSString *etag, NSString *error) {
            [lock lock];
            if (error) [errors addObject:[NSString stringWithFormat:@"%@: %@", name, error]];
            else if (installedPath) [done addObject:name];
            [lock unlock];
            dispatch_group_leave(group);
        }];
    }
    dispatch_group_notify(group, dispatch_get_main_queue(), ^{
        if (errors.count) {
            NSString *message = [errors componentsJoinedByString:@"\n"];
            if (done.count) message = [[NSString stringWithFormat:@"Updated %@. ", [done componentsJoinedByString:@", "]] stringByAppendingString:message];
            completion(done.count > 0, message);
        } else {
            completion(YES, [NSString stringWithFormat:@"Updated %@. Restart the game to use the new files.", [done componentsJoinedByString:@", "]]);
        }
    });
}

@end
