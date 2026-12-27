#include "ZsilMonoHost.h"

#include <mono/jit/jit.h>
#include <mono/metadata/appdomain.h>
#include <mono/metadata/assembly.h>
#include <mono/metadata/blob.h>
#include <mono/metadata/class.h>
#include <mono/metadata/image.h>
#include <mono/metadata/loader.h>
#include <mono/metadata/metadata.h>
#include <mono/metadata/object.h>
#include <mono/metadata/threads.h>
#include <mono/metadata/tokentype.h>
#include <mono/utils/mono-dl-fallback.h>
#include <mono/utils/mono-publib.h>

#if defined(__APPLE__)
#include "ZsilJit.h"
#include <dlfcn.h>
#include <mach/mach.h>
#include <sys/mman.h>
#endif

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static MonoDomain *gDomain;
static int gStarted;
static char gError[1024];
static char gVersion[256];
static ZsilMonoLogFn gLogger;

static void mono_set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(gError, sizeof(gError), fmt, ap);
    va_end(ap);
}

static void mono_log(int level, const char *fmt, ...) {
    if (!gLogger) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    gLogger(level, buf);
}

#if defined(__APPLE__)
static void *mono_dl_fallback_load(const char *name, int flags, char **err, void *user_data) {
    (void)name;
    (void)flags;
    (void)err;
    (void)user_data;
    return (void *)1;
}

static void *mono_dl_fallback_symbol(void *handle, const char *name, char **err, void *user_data) {
    (void)handle;
    (void)err;
    (void)user_data;
    return dlsym(RTLD_DEFAULT, name);
}

typedef const void *(*ZsilPInvokeOverrideFn)(const char *libraryName, const char *entrypointName);
extern void mono_loader_install_pinvoke_override(ZsilPInvokeOverrideFn fn);
extern int mono_mprotect(void *addr, size_t length, int flags);
extern kern_return_t mach_vm_protect(vm_map_t task, uint64_t address, uint64_t size, boolean_t setMaximum, vm_prot_t protection);

static int keeps_pool_protection(const char *caller, uint64_t address, uint64_t length, int prot) {
    static unsigned logged;
    int owned = zsil_jit_owns_range((const void *)(uintptr_t)address, (size_t)length);
    if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 64) {
        mono_log(1, "%s(0x%llx, %llu, %d) %s", caller, (unsigned long long)address,
                 (unsigned long long)length, prot, owned ? "ignored for JIT pool" : "passed through");
    }
    if (!owned && (prot & VM_PROT_EXECUTE)) zsil_jit_mirror_exec((const void *)(uintptr_t)address, (size_t)length);
    return owned;
}

static int override_mprotect(void *addr, size_t length, int prot) {
    if (keeps_pool_protection("mprotect", (uint64_t)(uintptr_t)addr, length, prot)) return 0;
    return mprotect(addr, length, prot);
}

static int override_mono_mprotect(void *addr, size_t length, int flags) {
    if (keeps_pool_protection("mono_mprotect", (uint64_t)(uintptr_t)addr, length, flags)) return 0;
    return mono_mprotect(addr, length, flags);
}

static kern_return_t override_vm_protect(vm_map_t task, vm_address_t address, vm_size_t size, boolean_t setMaximum, vm_prot_t protection) {
    if (task == mach_task_self() && keeps_pool_protection("vm_protect", address, size, protection)) return KERN_SUCCESS;
    return vm_protect(task, address, size, setMaximum, protection);
}

static kern_return_t override_mach_vm_protect(vm_map_t task, uint64_t address, uint64_t size, boolean_t setMaximum, vm_prot_t protection) {
    if (task == mach_task_self() && keeps_pool_protection("mach_vm_protect", address, size, protection)) return KERN_SUCCESS;
    return mach_vm_protect(task, address, size, setMaximum, protection);
}

static const void *mono_pinvoke_override(const char *libraryName, const char *entrypointName) {
    (void)libraryName;
    if (!entrypointName) return NULL;
    if (strcmp(entrypointName, "mprotect") == 0) return (const void *)override_mprotect;
    if (strcmp(entrypointName, "mono_mprotect") == 0) return (const void *)override_mono_mprotect;
    if (strcmp(entrypointName, "vm_protect") == 0) return (const void *)override_vm_protect;
    if (strcmp(entrypointName, "mach_vm_protect") == 0) return (const void *)override_mach_vm_protect;
    return NULL;
}
#endif

void zsil_mono_set_logger(ZsilMonoLogFn fn) {
    gLogger = fn;
}

void zsil_mono_log_message(const char *message) {
    mono_log(1, "%s", message ? message : "");
}

const char *zsil_mono_last_error(void) {
    return gError;
}

const char *zsil_mono_version(void) {
    return gVersion;
}

int zsil_mono_is_started(void) {
    return gStarted;
}

int zsil_mono_start(const char *assembliesDir) {
    if (gStarted) return ZSIL_MONO_OK;
    if (!assembliesDir || !assembliesDir[0]) {
        mono_set_error("no managed assemblies directory");
        return ZSIL_MONO_ERR_ARG;
    }
    gError[0] = 0;
#if defined(__APPLE__)
    mono_dl_fallback_register(mono_dl_fallback_load, mono_dl_fallback_symbol, NULL, NULL);
    mono_loader_install_pinvoke_override(mono_pinvoke_override);
#endif
    mono_set_assemblies_path(assembliesDir);
    gDomain = mono_jit_init_version("LimbusCompany", "v4.0.30319");
    if (!gDomain) {
        mono_set_error("mono_jit_init_version failed");
        return ZSIL_MONO_ERR_LOAD;
    }
    char *info = mono_get_runtime_build_info();
    if (info) {
        snprintf(gVersion, sizeof(gVersion), "%s", info);
        mono_free(info);
    }
    gStarted = 1;
    mono_log(1, "Mono runtime started: %s (assemblies: %s)", gVersion[0] ? gVersion : "unknown", assembliesDir);
    return ZSIL_MONO_OK;
}

void *zsil_mono_attach_thread(void) {
    if (!gStarted || !gDomain) return NULL;
    return mono_thread_attach(gDomain);
}

void zsil_mono_detach_thread(void *thread) {
    if (thread) mono_thread_detach((MonoThread *)thread);
}

void zsil_mono_shutdown(void) {
    if (!gStarted || !gDomain) return;
    mono_jit_cleanup(gDomain);
    gDomain = NULL;
    gStarted = 0;
}

void *zsil_mono_load_assembly(const char *path) {
    gError[0] = 0;
    if (!path || !path[0]) {
        mono_set_error("empty assembly path");
        return NULL;
    }
    if (!gStarted) {
        mono_set_error("mono runtime is not started");
        return NULL;
    }
    MonoAssembly *assembly = mono_domain_assembly_open(gDomain, path);
    if (!assembly) {
        mono_set_error("mono_domain_assembly_open failed for %s", path);
        return NULL;
    }
    return assembly;
}

const char *zsil_mono_assembly_name(void *assembly) {
    if (!assembly) return NULL;
    MonoImage *image = mono_assembly_get_image((MonoAssembly *)assembly);
    return image ? mono_image_get_name(image) : NULL;
}

typedef struct {
    const char *name;
    MonoAssembly *found;
} ZsilMonoAssemblySearch;

static void zsil_mono_search_assembly(void *data, void *user_data) {
    ZsilMonoAssemblySearch *search = (ZsilMonoAssemblySearch *)user_data;
    if (!data || search->found) return;
    MonoImage *image = mono_assembly_get_image((MonoAssembly *)data);
    const char *asmName = image ? mono_image_get_name(image) : NULL;
    if (asmName && strcmp(asmName, search->name) == 0) search->found = (MonoAssembly *)data;
}

void *zsil_mono_find_assembly(const char *name) {
    if (!name || !gStarted) return NULL;
    ZsilMonoAssemblySearch search;
    search.name = name;
    search.found = NULL;
    mono_assembly_foreach(zsil_mono_search_assembly, &search);
    return search.found;
}

int zsil_mono_has_loaded_assembly(const char *name) {
    return zsil_mono_find_assembly(name) != NULL ? 1 : 0;
}

static MonoClass *find_class(MonoImage *image, const char *namespaze, const char *typeName) {
    if (!image || !typeName) return NULL;
    const char *ns = namespaze ? namespaze : "";
    MonoClass *klass = mono_class_from_name(image, ns, typeName);
    if (klass) return klass;
    int rows = mono_image_get_table_rows(image, MONO_TABLE_TYPEDEF);
    for (int rid = 1; rid <= rows; rid++) {
        MonoClass *candidate = mono_class_get(image, MONO_TOKEN_TYPE_DEF | (uint32_t)rid);
        if (!candidate) continue;
        const char *cname = mono_class_get_name(candidate);
        if (!cname || strcmp(cname, typeName) != 0) continue;
        const char *cns = mono_class_get_namespace(candidate);
        if (!cns) cns = "";
        if (strcmp(cns, ns) == 0) return candidate;
    }
    return NULL;
}

static int class_descends_from(MonoClass *klass, const char *baseName) {
    for (MonoClass *c = klass ? mono_class_get_parent(klass) : NULL; c; c = mono_class_get_parent(c)) {
        const char *name = mono_class_get_name(c);
        if (name && strcmp(name, baseName) == 0) return 1;
    }
    return 0;
}

int zsil_mono_has_type(void *assembly, const char *namespaze, const char *typeName) {
    if (!assembly || !typeName || !gStarted) return 0;
    MonoImage *image = mono_assembly_get_image((MonoAssembly *)assembly);
    return find_class(image, namespaze, typeName) != NULL;
}

int zsil_mono_class_descends_from(void *assembly, const char *namespaze, const char *typeName, const char *baseName) {
    if (!assembly || !typeName || !baseName || !gStarted) return 0;
    MonoImage *image = mono_assembly_get_image((MonoAssembly *)assembly);
    MonoClass *klass = find_class(image, namespaze, typeName);
    return klass ? class_descends_from(klass, baseName) : 0;
}

int zsil_mono_find_entries(void *assembly, ZsilMonoEntry **outEntries, int *outCount) {
    if (outEntries) *outEntries = NULL;
    if (outCount) *outCount = 0;
    if (!assembly || !outEntries || !outCount) return ZSIL_MONO_ERR_ARG;
    gError[0] = 0;
    if (!gStarted) {
        mono_set_error("mono runtime is not started");
        return ZSIL_MONO_ERR_NOT_STARTED;
    }
    MonoImage *image = mono_assembly_get_image((MonoAssembly *)assembly);
    if (!image) {
        mono_set_error("assembly has no image");
        return ZSIL_MONO_ERR_LOAD;
    }
    int rows = mono_image_get_table_rows(image, MONO_TABLE_TYPEDEF);
    ZsilMonoEntry *entries = NULL;
    int count = 0;
    int cap = 0;
    for (int rid = 1; rid <= rows; rid++) {
        MonoClass *klass = mono_class_get(image, MONO_TOKEN_TYPE_DEF | (uint32_t)rid);
        if (!klass) continue;
        const char *name = mono_class_get_name(klass);
        const char *ns = mono_class_get_namespace(klass);
        if (!name || strcmp(name, "<Module>") == 0) continue;
        int plugin = class_descends_from(klass, "BasePlugin") || class_descends_from(klass, "BaseUnityPlugin");
        int entryType = strcmp(name, "Main") == 0 || strcmp(name, "Plugin") == 0 ||
                        strcmp(name, "EntryPoint") == 0 || strstr(name, "Plugin") != NULL;
        void *iter = NULL;
        MonoMethod *method;
        while ((method = mono_class_get_methods(klass, &iter))) {
            const char *mname = mono_method_get_name(method);
            if (!mname) continue;
            int isLoad = strcmp(mname, "Load") == 0;
            int isEntry = isLoad || strcmp(mname, "Main") == 0 || strcmp(mname, "Init") == 0 || strcmp(mname, "Initialize") == 0;
            if (!isEntry) continue;
            MonoMethodSignature *sig = mono_method_signature(method);
            if (!sig || mono_signature_get_param_count(sig) != 0) continue;
            uint32_t flags = mono_method_get_flags(method, NULL);
            int hasThis = (flags & 0x0010) == 0;
            if (hasThis) {
                if (!plugin || !isLoad) continue;
            } else if (!entryType && !plugin) {
                continue;
            }
            if (count >= cap) {
                int ncap = cap ? cap * 2 : 8;
                ZsilMonoEntry *grown = (ZsilMonoEntry *)realloc(entries, sizeof(ZsilMonoEntry) * (size_t)ncap);
                if (!grown) {
                    free(entries);
                    mono_set_error("out of memory listing entry points");
                    return ZSIL_MONO_ERR_MEMORY;
                }
                entries = grown;
                cap = ncap;
            }
            entries[count].namespaze = ns ? ns : "";
            entries[count].typeName = name;
            entries[count].methodName = mname;
            entries[count].hasThis = hasThis;
            count++;
        }
    }
    *outEntries = entries;
    *outCount = count;
    return ZSIL_MONO_OK;
}

void zsil_mono_free_entries(ZsilMonoEntry *entries) {
    free(entries);
}

static void set_exception_error(MonoObject *exc) {
    MonoClass *klass = exc ? mono_object_get_class(exc) : NULL;
    const char *ns = klass ? mono_class_get_namespace(klass) : NULL;
    const char *name = klass ? mono_class_get_name(klass) : NULL;
    MonoObject *inner = NULL;
    MonoString *text = exc ? mono_object_to_string(exc, &inner) : NULL;
    char *utf8 = text ? mono_string_to_utf8(text) : NULL;
    char prefix[384];
    if (ns && ns[0]) {
        snprintf(prefix, sizeof(prefix), "%s.%s", ns, name ? name : "Exception");
    } else {
        snprintf(prefix, sizeof(prefix), "%s", name ? name : "Exception");
    }
    char message[1536];
    snprintf(message, sizeof(message), "%s", utf8 ? utf8 : "");
    for (char *p = message; *p; p++) {
        if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
    }
    if (strncmp(message, prefix, strlen(prefix)) == 0) {
        mono_set_error("%s", message);
    } else {
        mono_set_error("%s: %s", prefix, message);
    }
    if (utf8) mono_free(utf8);
}

static int invoke_method(MonoClass *klass, const char *methodName, const char *typeLabel, int32_t *outResult) {
    gError[0] = 0;
    if (!klass) {
        mono_set_error("type %s not found", typeLabel ? typeLabel : "?");
        return ZSIL_MONO_ERR_TYPE;
    }
    MonoMethod *method = mono_class_get_method_from_name(klass, methodName, 0);
    if (!method) {
        mono_set_error("method %s.%s/0 not found", typeLabel ? typeLabel : "?", methodName ? methodName : "?");
        return ZSIL_MONO_ERR_METHOD;
    }
    uint32_t flags = mono_method_get_flags(method, NULL);
    int isStatic = (flags & 0x0010) != 0;
    MonoObject *instance = NULL;
    if (!isStatic) {
        instance = mono_object_new(gDomain, klass);
        if (!instance) {
            mono_set_error("could not allocate %s", typeLabel ? typeLabel : "?");
            return ZSIL_MONO_ERR_MEMORY;
        }
        MonoMethod *ctor = mono_class_get_method_from_name(klass, ".ctor", 0);
        if (ctor) {
            MonoObject *ctorExc = NULL;
            mono_runtime_invoke(ctor, instance, NULL, &ctorExc);
            if (ctorExc) {
                set_exception_error(ctorExc);
                return ZSIL_MONO_ERR_THROWN;
            }
        }
    }
    MonoObject *exc = NULL;
    MonoObject *result = mono_runtime_invoke(method, instance, NULL, &exc);
    if (exc) {
        set_exception_error(exc);
        return ZSIL_MONO_ERR_THROWN;
    }
    if (outResult) {
        int32_t value = 0;
        MonoMethodSignature *sig = mono_method_signature(method);
        MonoType *retType = sig ? mono_signature_get_return_type(sig) : NULL;
        if (result && retType && mono_type_get_type(retType) == MONO_TYPE_I4) {
            void *data = mono_object_unbox(result);
            if (data) memcpy(&value, data, sizeof(value));
        }
        *outResult = value;
    }
    return ZSIL_MONO_OK;
}

int zsil_mono_invoke_entry(void *assembly, const ZsilMonoEntry *entry) {
    if (!assembly || !entry || !entry->typeName || !entry->methodName) return ZSIL_MONO_ERR_ARG;
    if (!gStarted) {
        mono_set_error("mono runtime is not started");
        return ZSIL_MONO_ERR_NOT_STARTED;
    }
    MonoImage *image = mono_assembly_get_image((MonoAssembly *)assembly);
    MonoClass *klass = find_class(image, entry->namespaze, entry->typeName);
    char label[512];
    snprintf(label, sizeof(label), "%s.%s", entry->typeName, entry->methodName);
    return invoke_method(klass, entry->methodName, label, NULL);
}

int zsil_mono_invoke_named_int(void *assembly, const char *namespaze, const char *typeName, const char *methodName, int32_t *outResult) {
    if (!assembly || !typeName || !methodName) return ZSIL_MONO_ERR_ARG;
    if (!gStarted) {
        mono_set_error("mono runtime is not started");
        return ZSIL_MONO_ERR_NOT_STARTED;
    }
    MonoImage *image = mono_assembly_get_image((MonoAssembly *)assembly);
    MonoClass *klass = find_class(image, namespaze, typeName);
    char label[512];
    if (namespaze && namespaze[0]) snprintf(label, sizeof(label), "%s.%s", namespaze, typeName);
    else snprintf(label, sizeof(label), "%s", typeName);
    return invoke_method(klass, methodName, label, outResult);
}

int zsil_mono_invoke_named(void *assembly, const char *namespaze, const char *typeName, const char *methodName) {
    return zsil_mono_invoke_named_int(assembly, namespaze, typeName, methodName, NULL);
}
