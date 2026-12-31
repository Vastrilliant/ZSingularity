#import "LetheInterpLoader.h"
#import "Lethe.dll.h"
#import "LetheAuth.h"
#import "ZsilJitScript.h"
#import "Mods.h"
#import "IL2CppIntrospection.h"
#import "ZsilHostBridge.h"
#import "ZsilDetour.h"
#import "ZsilJit.h"
#import "ZsilMonoHost.h"
#import "zsil_hook.h"
#import "zsil_internal.h"
#import "ZTweakLog.h"
#import "UIInternal.h"
#import "Chrome.h"
#import "Engine.h"

#import <UIKit/UIKit.h>
#import <CommonCrypto/CommonDigest.h>
#import <pthread.h>
#import <dlfcn.h>
#import <mach-o/dyld.h>
#import <mach-o/getsect.h>
#import <mach/mach.h>
#import <os/proc.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static NSString * const kDllFolder = @"dlls";
static NSString * const kDllModsEnabledKey = @"ZSDllModsEnabled";
static NSString * const kMTCustomScriptsEnabledKey = @"ZSMTCustomScriptsEnabled";
static NSString * const kMTCustomScriptsName = @"MTCustomScripts";
static NSMutableDictionary<NSString *, NSString *> *gDllStatus;
static NSString * const kDllUpdateBase = @"https://api.lethelc.site/";
static NSString * const kRuntimeFolder = @"LetheInterp/runtime";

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
static BOOL gJitCheckStarted;
static BOOL gJitPromptDismissed;
static NSMutableArray<dispatch_block_t> *gJitWaiters;
static UIAlertController *gJitPrompt;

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

static void LMLogMainThread(thread_act_t thread) {
    arm_thread_state64_t state;
    mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(thread, ARM_THREAD_STATE64, (thread_state_t)&state, &count) != KERN_SUCCESS) return;
    uintptr_t addresses[2] = { (uintptr_t)state.__pc, (uintptr_t)state.__lr };
    NSMutableString *line = [NSMutableString stringWithString:@"[hang] main thread"];
    for (int i = 0; i < 2; i++) {
        Dl_info info;
        memset(&info, 0, sizeof(info));
        if (dladdr((const void *)addresses[i], &info) && info.dli_fname) {
            [line appendFormat:@" %s=%s+0x%lx(%s)", i ? "lr" : "pc", strrchr(info.dli_fname, '/') ? strrchr(info.dli_fname, '/') + 1 : info.dli_fname,
             (unsigned long)(addresses[i] - (uintptr_t)info.dli_fbase), info.dli_sname ? info.dli_sname : "?"];
        } else {
            [line appendFormat:@" %s=0x%lx", i ? "lr" : "pc", (unsigned long)addresses[i]];
        }
    }
    unsigned long handled = 0, unhandled = 0;
    uint32_t insn = 0;
    zsil_jit_fault_stats(&handled, &unhandled, &insn);
    [line appendFormat:@" faults handled=%lu unhandled=%lu insn=0x%08x traced=%d", handled, unhandled, insn, zsil_jit_is_traced()];
    LMAppendJitLog(line);
}

static void LMLogThreadStack(thread_act_t thread, mach_msg_type_number_t index) {
    arm_thread_state64_t state;
    mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(thread, ARM_THREAD_STATE64, (thread_state_t)&state, &count) != KERN_SUCCESS) return;
    char name[64] = { 0 };
    pthread_t pthread = pthread_from_mach_thread_np(thread);
    if (pthread) pthread_getname_np(pthread, name, sizeof(name));
    NSMutableString *line = [NSMutableString stringWithFormat:@"[hang] thread %u \"%s\":", (unsigned)index, name];
    uintptr_t address = (uintptr_t)state.__pc;
    uintptr_t link = (uintptr_t)state.__lr;
    uintptr_t frame = (uintptr_t)state.__fp;
    for (int depth = 0; depth < 32 && address; depth++) {
        Dl_info info;
        memset(&info, 0, sizeof(info));
        if (dladdr((const void *)address, &info) && info.dli_fname) {
            const char *image = strrchr(info.dli_fname, '/') ? strrchr(info.dli_fname, '/') + 1 : info.dli_fname;
            [line appendFormat:@" %s+0x%lx(%s)", image, (unsigned long)(address - (uintptr_t)info.dli_fbase), info.dli_sname ? info.dli_sname : "?"];
        } else {
            [line appendFormat:@" 0x%lx", (unsigned long)address];
        }
        if (depth == 0) {
            address = link & 0x0000000FFFFFFFFFULL;
            continue;
        }
        uintptr_t record[2] = { 0, 0 };
        vm_size_t read = 0;
        if (!frame || vm_read_overwrite(mach_task_self(), (vm_address_t)frame, sizeof(record), (vm_address_t)record, &read) != KERN_SUCCESS || read != sizeof(record)) break;
        frame = record[0];
        address = record[1] & 0x0000000FFFFFFFFFULL;
    }
    LMAppendJitLog(line);
}

static void LMLogAllThreads(void) {
    thread_act_array_t threads = NULL;
    mach_msg_type_number_t total = 0;
    if (task_threads(mach_task_self(), &threads, &total) != KERN_SUCCESS) return;
    thread_act_t self = mach_thread_self();
    for (mach_msg_type_number_t i = 0; i < total; i++) {
        if (threads[i] != self) LMLogThreadStack(threads[i], i);
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    mach_port_deallocate(mach_task_self(), self);
    vm_deallocate(mach_task_self(), (vm_address_t)threads, total * sizeof(thread_act_t));
}

static void LMStartHangWatch(void) {
    thread_act_t mainThread = mach_thread_self();
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        dispatch_semaphore_t pong = dispatch_semaphore_create(0);
        int reports = 0;
        while (reports < 5) {
            sleep(2);
            dispatch_async(dispatch_get_main_queue(), ^{ dispatch_semaphore_signal(pong); });
            if (dispatch_semaphore_wait(pong, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)) == 0) continue;
            do {
                reports++;
                LMLogMainThread(mainThread);
                if (reports == 1) LMLogAllThreads();
            } while (dispatch_semaphore_wait(pong, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) != 0 && reports < 5);
        }
    });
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

static void LMRunOnAttachedThread(dispatch_block_t work) {
    void *(*domainGet)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "il2cpp_domain_get");
    void *(*attach)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "il2cpp_thread_attach");
    void (*detach)(void *) = (void (*)(void *))dlsym(RTLD_DEFAULT, "il2cpp_thread_detach");
    void *il2cppThread = domainGet && attach && detach ? attach(domainGet()) : NULL;
    void *monoThread = zsil_mono_attach_thread();
    if (monoThread) work();
    zsil_mono_detach_thread(monoThread);
    if (il2cppThread) detach(il2cppThread);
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

+ (void)installJitLoggers {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        zsil_jit_set_logger(LMJitLogger);
        zsil_detour_set_logger(LMJitLogger);
    });
}

+ (void)startJitCheck {
    if (gJitCheckStarted) return;
    gJitCheckStarted = YES;
    [self installJitLoggers];
    if (zsil_jit_acquire()) {
        [self finishJitCheck];
        return;
    }
    [self recordJitFailure];
    [self scheduleJitPoll];
}

+ (void)scheduleJitPoll {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        [self pollJit];
    });
}

+ (void)pollJit {
    if (zsil_jit_acquire()) {
        [self finishJitCheck];
        return;
    }
    [self recordJitFailure];
    if (!gJitPromptDismissed && !gJitPrompt.viewIfLoaded.window) [self presentJitPrompt];
    [self scheduleJitPoll];
}

+ (void)recordJitFailure {
    NSString *reason = [NSString stringWithUTF8String:zsil_jit_last_error()];
    if (![reason isEqualToString:gLastJitMessage]) ZLog(@"[LetheInterp] JIT not acquired: %@", reason);
    gLastJitMessage = reason;
}

+ (void)finishJitCheck {
    gLastJitMessage = nil;
    zsil_jit_detach();
    LMStartHangWatch();
    ZLog(@"[LetheInterp] JIT acquired");
    [gJitPrompt.presentingViewController dismissViewControllerAnimated:YES completion:nil];
    gJitPrompt = nil;
    NSArray<dispatch_block_t> *waiters = [gJitWaiters copy];
    gJitWaiters = nil;
    for (dispatch_block_t waiter in waiters) waiter();
}

+ (void)whenJitAcquired:(dispatch_block_t)block {
    dispatch_block_t copy = [block copy];
    dispatch_async(dispatch_get_main_queue(), ^{
        if (zsil_jit_is_acquired()) {
            copy();
            return;
        }
        if (!gJitWaiters) gJitWaiters = [NSMutableArray array];
        [gJitWaiters addObject:copy];
    });
}

+ (void)showJitPrompt {
    if (zsil_jit_is_acquired()) return;
    gJitPromptDismissed = NO;
    if (!gJitPrompt.viewIfLoaded.window) [self presentJitPrompt];
}

+ (void)presentJitPrompt {
    UIViewController *presenter = zs_key_window().rootViewController;
    while (presenter.presentedViewController && !presenter.presentedViewController.isBeingDismissed) {
        presenter = presenter.presentedViewController;
    }
    if (!presenter) return;
    NSString *message = @"Lethe is paused until JIT is enabled. Use StikDebug or any other JIT activation tool; Lethe continues on its own once JIT is detected.\n\nOn iOS 26 TXM devices, use StikDebug's universal.js script.";
    if (zsil_jit_is_debugged() && !zsil_jit_is_traced()) {
        message = @"JIT is enabled, but no script is running, so this device cannot use it. In StikDebug, assign universal.js to this app and enable JIT again, or tap Open StikDebug.";
    }
    if (getenv("LC_HOME_PATH")) {
        message = [message stringByAppendingString:@"\n\nIn LiveContainer, turn on \u201cUse LiveContainer's Bundle ID\u201d before using Open StikDebug."];
    }
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"Enable JIT"
                                                                   message:message
                                                            preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Open StikDebug" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        gJitPromptDismissed = YES;
        [self openStikDebug];
    }]];
    [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleCancel handler:^(UIAlertAction *action) {
        gJitPromptDismissed = YES;
    }]];
    gJitPrompt = alert;
    [presenter presentViewController:alert animated:YES completion:nil];
}

+ (void)openStikDebug {
    NSURLComponents *components = [NSURLComponents new];
    components.scheme = @"stikdebug";
    components.host = @"enable-jit";
    components.queryItems = @[
        [NSURLQueryItem queryItemWithName:@"bundle-id" value:NSBundle.mainBundle.bundleIdentifier],
        [NSURLQueryItem queryItemWithName:@"pid" value:@(getpid()).stringValue],
        [NSURLQueryItem queryItemWithName:@"script-data" value:kZsilJitScriptBase64],
    ];
    [UIApplication.sharedApplication openURL:components.URL options:@{} completionHandler:^(BOOL success) {
        if (success) return;
        ZLog(@"[LetheInterp] could not open StikDebug");
        gJitPromptDismissed = NO;
    }];
}

+ (NSString *)jitLastError {
    return gLastJitMessage ?: @"";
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

+ (void)setStatus:(NSString *)status forDll:(NSString *)path {
    @synchronized (self) {
        if (!gDllStatus) gDllStatus = [NSMutableDictionary dictionary];
        gDllStatus[path] = status;
    }
    ZLog(@"[LetheInterp] DLL mod %@: %@", path.lastPathComponent, status);
}

+ (NSArray<NSString *> *)dllStatusLinesForMod:(NSDictionary *)mod {
    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    for (NSString *path in [self dllPathsInMod:mod]) {
        NSString *status = nil;
        @synchronized (self) {
            status = gDllStatus[path];
        }
        [lines addObject:[NSString stringWithFormat:@"%@: %@", path.lastPathComponent, status ?: @"not loaded this launch"]];
    }
    return lines;
}

+ (BOOL)isMTCustomScripts:(NSString *)path {
    return [path.lastPathComponent rangeOfString:kMTCustomScriptsName options:NSCaseInsensitiveSearch].location != NSNotFound;
}

+ (NSString *)runMonoEntryPoints:(void *)assembly {
    ZsilMonoEntry *entries = NULL;
    int count = 0;
    int status = zsil_mono_find_entries(assembly, &entries, &count);
    const char *asmName = zsil_mono_assembly_name(assembly);
    if (status != ZSIL_MONO_OK) {
        ZLog(@"[LetheInterp] %s: could not list entry points: status %d %s", asmName ? asmName : "?", status, zsil_mono_last_error());
        return @"loaded, but its entry points could not be listed";
    }
    NSString *result = count ? @"loaded and started" : @"loaded, no entry point found";
    for (int i = 0; i < count; i++) {
        NSString *label = [NSString stringWithFormat:@"%s.%s", entries[i].typeName, entries[i].methodName];
        ZLog(@"[LetheInterp] running %@", label);
        int ist = zsil_mono_invoke_entry(assembly, &entries[i]);
        if (ist != ZSIL_MONO_OK) {
            ZLog(@"[LetheInterp] %@: status %d %s", label, ist, zsil_mono_last_error());
            result = [NSString stringWithFormat:@"loaded, but %@ failed", label];
        }
    }
    zsil_mono_free_entries(entries);
    return result;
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
    NSString *letheToken = [LetheAuth token];
    if (letheToken.length) setenv("LETHE_TOKEN", letheToken.UTF8String, 1);
    setenv("MONO_DEBUG", "explicit-null-checks", 1);
    setenv("MONO_THREADS_SUSPEND", "preemptive", 1);
    setenv("MONO_GC_PARAMS", "soft-heap-limit=768m", 1);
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

+ (BOOL)prepareBootstrapAssembly {
    if (gBootstrapAssembly) return YES;
    NSString *runtimeDir = [self runtimeDir];
    NSString *bootstrapPath = [runtimeDir stringByAppendingPathComponent:@"ZsilBootstrap.dll"];
    if (![NSFileManager.defaultManager fileExistsAtPath:bootstrapPath]) {
        ZLog(@"[LetheInterp] ZsilBootstrap.dll is not in the managed runtime");
        return NO;
    }
    NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    NSString *interopDir = [documents stringByAppendingPathComponent:@"Interop"];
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
    return YES;
}

+ (int)invokeBootstrap:(const char *)method {
    int32_t result = -1;
    int status = zsil_mono_invoke_named_int(gBootstrapAssembly, "ZsilBootstrap", "Bootstrap", method, &result);
    if (status != ZSIL_MONO_OK) {
        ZLog(@"[LetheInterp] Bootstrap.%s failed: status %d %s", method, status, zsil_mono_last_error());
        return -1;
    }
    return result;
}

+ (BOOL)runManagedBootstrap {
    if (gBootstrapState != 0) return gBootstrapState > 0;
    gBootstrapState = -1;
    if (![self prepareBootstrapAssembly]) return NO;
    int32_t result = -1;
    int status = zsil_mono_invoke_named_int(gBootstrapAssembly, "ZsilBootstrap", "Bootstrap", "Run", &result);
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
    dispatch_block_t finish = ^{
        BOOL ready = [self loadStaticDlls];
        gManagedRuntimePreparing = NO;
        NSArray<void (^)(BOOL)> *waiters = [gManagedRuntimeWaiters copy];
        [gManagedRuntimeWaiters removeAllObjects];
        for (void (^waiter)(BOOL) in waiters) waiter(ready);
    };
    dispatch_async(dispatch_get_main_queue(), ^{
        BOOL mono = [self startMonoIfAvailable];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            __block BOOL needsInterop = NO;
            if (mono) {
                LMRunOnAttachedThread(^{
                    needsInterop = [self prepareBootstrapAssembly] && [self invokeBootstrap:"NeedsInterop"] == 1;
                    if (!needsInterop) [self runManagedBootstrap];
                });
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                if (needsInterop) {
                    [self offerInteropGenerationThen:finish];
                } else {
                    finish();
                }
            });
        });
    });
}

+ (UIViewController *)idlePresenter {
    UIViewController *presenter = zs_key_window().rootViewController;
    while (presenter.presentedViewController) {
        if (presenter.presentedViewController.isBeingDismissed) return nil;
        presenter = presenter.presentedViewController;
    }
    return presenter;
}

+ (void)presentWhenIdle:(UIAlertController *)alert {
    UIViewController *presenter = [self idlePresenter];
    if (!presenter) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [self presentWhenIdle:alert];
        });
        return;
    }
    [presenter presentViewController:alert animated:YES completion:nil];
}

+ (void)offerInteropGenerationThen:(dispatch_block_t)finish {
    NSString *message = [NSString stringWithFormat:@"Lethe needs to build IL2CPP interop files for this game version. The game is paused while this runs, which can take several minutes. Keep the app open.\n\nAvailable memory: %llu MB", (unsigned long long)(os_proc_available_memory() >> 20)];
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"Generate Interop?"
                                                                   message:message
                                                            preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Not Now" style:UIAlertActionStyleCancel handler:^(UIAlertAction *action) {
        gBootstrapState = -1;
        finish();
    }]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Generate" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        [self generateInteropThen:finish];
    }]];
    [self presentWhenIdle:alert];
}

+ (void)generateInteropThen:(dispatch_block_t)finish {
    BOOL idleTimerWasDisabled = UIApplication.sharedApplication.idleTimerDisabled;
    UIApplication.sharedApplication.idleTimerDisabled = YES;
    [[ZSMetalTabs shared] setPauseOverlayVisible:YES subtitle:@"Generating IL2CPP interop"];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        zs_set_unity_app_paused(YES);
        NSTimer *keepPaused = [NSTimer scheduledTimerWithTimeInterval:1.0 repeats:YES block:^(NSTimer *timer) {
            if (UIApplication.sharedApplication.applicationState == UIApplicationStateActive) zs_set_unity_app_paused(YES);
        }];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            __block int result = -1;
            LMRunOnAttachedThread(^{
                result = [self invokeBootstrap:"Generate"];
            });
            dispatch_async(dispatch_get_main_queue(), ^{
                [keepPaused invalidate];
                UIApplication.sharedApplication.idleTimerDisabled = idleTimerWasDisabled;
                [[ZSMetalTabs shared] setPauseOverlayVisible:NO];
                zs_set_unity_app_paused(NO);
                gBootstrapState = -1;
                [self presentInteropResult:result == 0];
                finish();
            });
        });
    });
}

+ (void)presentInteropResult:(BOOL)success {
    NSString *title = success ? @"Interop Generated" : @"Interop Generation Failed";
    NSString *message = success ? @"Restart the game to load Lethe." : @"See LetheInterp/jit.log for details. You can try again on the next launch.";
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:title
                                                                   message:message
                                                            preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:success ? @"Later" : @"OK" style:UIAlertActionStyleCancel handler:nil]];
    if (success) {
        [alert addAction:[UIAlertAction actionWithTitle:@"Close Game" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
            exit(0);
        }]];
    }
    [self presentWhenIdle:alert];
}

+ (BOOL)loadStaticDlls {
    if (gStaticDllsLoaded) return YES;
    if (!zsil_jit_is_acquired()) {
        ZLog(@"[LetheInterp] JIT not acquired; managed DLLs are paused");
        return NO;
    }
    gStaticDllsLoaded = YES;
    [self prepareLethePaths];
    [LetheMods linkStaticMods];
    NSArray<NSString *> *paths = [self staticDllPaths];
    if ([self startMonoIfAvailable]) {
        gMonoAssemblies = [NSMutableArray array];
        if (![self runManagedBootstrap]) {
            ZLog(@"[LetheInterp] managed bootstrap failed; LetheStatic was not loaded");
            return NO;
        }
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
        if (mono && gBootstrapState <= 0) {
            ZLog(@"[LetheInterp] managed bootstrap failed; DLL mods were not loaded");
            return;
        }
        if (mono) {
            ZLog(@"[LetheInterp] using Mono JIT runtime %s", zsil_mono_version());
        } else {
            if (![self sharedVm]) {
                ZLog(@"[LetheInterp] could not create VM");
                return;
            }
            ZLog(@"[LetheInterp] using IL interpreter");
        }
        NSMutableArray<NSString *> *first = [NSMutableArray array];
        NSMutableArray<NSString *> *rest = [NSMutableArray array];
        for (NSDictionary *mod in [LetheMods mods]) {
            if (![mod[@"enabled"] boolValue]) continue;
            for (NSString *path in [self dllPathsInMod:mod]) {
                [([self isMTCustomScripts:path] ? first : rest) addObject:path];
            }
        }
        ZLog(@"[LetheInterp] %lu DLL mod file(s) in enabled mods, MTCustomScripts %@",
             (unsigned long)(first.count + rest.count), first.count ? @"present" : @"not present");
        NSMutableArray<NSString *> *loadedPaths = [NSMutableArray array];
        NSMutableArray<NSValue *> *loaded = [NSMutableArray array];
        for (NSString *path in [first arrayByAddingObjectsFromArray:rest]) {
            if ([self isMTCustomScripts:path] && ![self mTCustomScriptsEnabled]) {
                [self setStatus:@"skipped, Run MTCustomScripts is off" forDll:path];
                continue;
            }
            if (mono) {
                void *assembly = zsil_mono_load_assembly(path.UTF8String);
                if (!assembly) {
                    [self setStatus:[NSString stringWithFormat:@"load failed: %s", zsil_mono_last_error()] forDll:path];
                    continue;
                }
                NSValue *box = [NSValue valueWithPointer:assembly];
                [gMonoAssemblies addObject:box];
                [loaded addObject:box];
                [loadedPaths addObject:path];
            } else {
                ZsilAssembly *assembly = NULL;
                ZsilStatus status = zsil_vm_load_assembly(gVm, path.UTF8String, &assembly);
                if (status != ZSIL_OK || !assembly) {
                    [self setStatus:[NSString stringWithFormat:@"load failed: %d %s", (int)status, gVm->error] forDll:path];
                    continue;
                }
                [gAssemblies addObject:[NSValue valueWithPointer:assembly]];
                [self setStatus:@"loaded" forDll:path];
            }
        }
        if (mono) {
            for (NSValue *box in [gMonoAssemblies copy]) {
                if (![loaded containsObject:box]) [self runMonoEntryPoints:box.pointerValue];
            }
            for (NSUInteger i = 0; i < loaded.count; i++) {
                [self setStatus:[self runMonoEntryPoints:loaded[i].pointerValue] forDll:loadedPaths[i]];
            }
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
