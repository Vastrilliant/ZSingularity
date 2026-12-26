#import "LetheInterpLoader.h"
#import "Lethe.dll.h"
#import "ZsilHostBridge.h"
#import "zsil_hook.h"
#import "zsil_internal.h"
#import "ZTweakLog.h"

#include <string.h>

static NSString * const kDllFolder = @"dlls";
static NSString * const kDllModsEnabledKey = @"ZSDllModsEnabled";
static NSString * const kMTCustomScriptsEnabledKey = @"ZSMTCustomScriptsEnabled";
static NSString * const kMTCustomScriptsName = @"MTCustomScripts";

static ZsilVm *gVm;
static NSMutableArray<NSValue *> *gAssemblies;
static BOOL gStaticDllsLoaded;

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
    if (!name) return NO;
    for (NSValue *box in gAssemblies) {
        const char *loaded = zsil_assembly_name((ZsilAssembly *)box.pointerValue);
        if (loaded && strcmp(loaded, name) == 0) return YES;
    }
    return NO;
}

+ (NSArray<NSString *> *)staticDllPaths {
    NSMutableArray<NSString *> *paths = [NSMutableArray array];
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    if (!documents) return paths;
    NSString *dir = [documents stringByAppendingPathComponent:@"LetheStatic"];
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

+ (BOOL)loadStaticDlls {
    if (gStaticDllsLoaded) return YES;
    gStaticDllsLoaded = YES;
    [self prepareLethePaths];
    ZsilVm *vm = [self sharedVm];
    if (!vm) {
        ZLog(@"[LetheInterp] could not create VM");
        return NO;
    }
    for (NSString *path in [self staticDllPaths]) {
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
    return [self hasLoadedAssemblyNamed:name.UTF8String];
}

+ (void)startDllLoading {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (![self dllModsEnabled]) {
            ZLog(@"[LetheInterp] DLL mod loading disabled");
            return;
        }
        ZsilVm *vm = [self sharedVm];
        if (!vm) {
            ZLog(@"[LetheInterp] could not create VM");
            return;
        }
        [self loadStaticDlls];
        for (NSDictionary *mod in [LetheMods mods]) {
            if (![mod[@"enabled"] boolValue]) continue;
            for (NSString *path in [self dllPathsInMod:mod]) {
                if ([path.lastPathComponent containsString:kMTCustomScriptsName] && ![self mTCustomScriptsEnabled]) {
                    ZLog(@"[LetheInterp] skipping %@ (MTCustomScripts toggle off)", path.lastPathComponent);
                    continue;
                }
                ZsilAssembly *assembly = NULL;
                ZsilStatus status = zsil_vm_load_assembly(vm, path.UTF8String, &assembly);
                if (status != ZSIL_OK || !assembly) {
                    ZLog(@"[LetheInterp] %@: load failed %d %s", path.lastPathComponent, (int)status, vm->error);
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
        NSArray<NSValue *> *assemblies = [gAssemblies copy];
        for (NSValue *box in assemblies) {
            [self runEntryPointsInAssembly:(ZsilAssembly *)box.pointerValue vm:vm];
        }
    });
}

@end
