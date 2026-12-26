#include "zsil_shims.h"
#include "zsil_hook.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ZsilPlatformLogFn gPlatformLog;

#define ZSIL_MAX_PENDING_HOOKS 64
static ZsilPendingHook gPendingHooks[ZSIL_MAX_PENDING_HOOKS];
static int gPendingHookCount;

static void shim_pending_add(ZsilVm *vm, const char *label, const char *typeSpec, const char *methodName, int argCount, void *methodInfo, void *function) {
    if (!vm || !methodInfo || !function) return;
    for (int i = 0; i < gPendingHookCount; i++) {
        if (gPendingHooks[i].methodInfo == methodInfo) return;
    }
    if (gPendingHookCount >= ZSIL_MAX_PENDING_HOOKS) return;
    ZsilPendingHook *p = &gPendingHooks[gPendingHookCount++];
    p->label = zsil_arena_strdup(vm, label ? label : "?");
    p->typeSpec = zsil_arena_strdup(vm, typeSpec ? typeSpec : "");
    p->methodName = zsil_arena_strdup(vm, methodName ? methodName : "");
    p->argCount = argCount;
    p->methodInfo = methodInfo;
    p->function = function;
}

int zsil_pending_hook_count(void) {
    return gPendingHookCount;
}

int zsil_pending_hook_at(int index, ZsilPendingHook *out) {
    if (index < 0 || index >= gPendingHookCount || !out) return ZSIL_ERR_ARG;
    *out = gPendingHooks[index];
    return ZSIL_OK;
}

void zsil_shims_set_logger(ZsilPlatformLogFn fn) {
    gPlatformLog = fn;
}

void zsil_shims_log(int level, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (gPlatformLog) {
        gPlatformLog(level, buf);
    } else {
        fprintf(stderr, "[LetheInterp] %s\n", buf);
    }
}

static ZsilStatus shim_ret_null(ZsilValue *outRet) {
    if (!outRet) return ZSIL_OK;
    memset(outRet, 0, sizeof(*outRet));
    outRet->kind = ZSIL_V_OBJ;
    return ZSIL_OK;
}

static ZsilStatus shim_ret_i4(ZsilValue *outRet, int32_t value) {
    if (!outRet) return ZSIL_OK;
    memset(outRet, 0, sizeof(*outRet));
    outRet->kind = ZSIL_V_I4;
    outRet->v.i = value;
    outRet->size = 4;
    return ZSIL_OK;
}

static char *shim_dup_text(const char *text) {
    if (!text) text = "";
    size_t len = strlen(text);
    char *copy = (char *)malloc(len + 1);
    if (copy) memcpy(copy, text, len + 1);
    return copy;
}

static char *shim_value_text(ZsilVm *vm, const ZsilValue *v) {
    if (!v || zsil_is_null(v)) return shim_dup_text("null");
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *o = (ZsilManagedObject *)v->v.p;
        if (o->kind == ZSIL_MOBJ_STRING) return zsil_string_to_utf8(vm, v);
    }
    if (v->kind == ZSIL_V_HOST && v->v.p) {
        ZsilClass *cls = zsil_class_of_value(vm, v);
        if (cls && cls->typeName && strcmp(cls->typeName, "String") == 0) return zsil_string_to_utf8(vm, v);
        char buf[256];
        snprintf(buf, sizeof(buf), "<%s>", cls && cls->typeName ? cls->typeName : "object");
        return shim_dup_text(buf);
    }
    char buf[128];
    if (v->kind == ZSIL_V_I4 || v->kind == ZSIL_V_I8) snprintf(buf, sizeof(buf), "%lld", (long long)zsil_value_as_i64(v));
    else if (v->kind == ZSIL_V_R4 || v->kind == ZSIL_V_R8) snprintf(buf, sizeof(buf), "%g", zsil_value_as_double(v));
    else if (v->kind == ZSIL_V_TYPEHANDLE) snprintf(buf, sizeof(buf), "<type %s>", v->v.p && ((ZsilClass *)v->v.p)->typeName ? ((ZsilClass *)v->v.p)->typeName : "?");
    else snprintf(buf, sizeof(buf), "<value>");
    return shim_dup_text(buf);
}

static ZsilClass *shim_class(ZsilVm *vm, const char *ns, const char *name) {
    if (!vm) return NULL;
    return zsil_find_external_class(vm, "", ns, name, NULL);
}

static ZsilPathResolverFn gPathResolver;

void zsil_shims_set_path_resolver(ZsilPathResolverFn fn) {
    gPathResolver = fn;
}

static const char *shim_bepinex_path(const char *property) {
    if (gPathResolver) return gPathResolver(property);
    if (strcmp(property, "PluginPath") == 0) return "/tmp";
    if (strcmp(property, "ConfigPath") == 0) return "/tmp/Config";
    if (strcmp(property, "CachePath") == 0) return "/tmp/Cache";
    if (strcmp(property, "BepInExRootPath") == 0) return "/tmp";
    if (strcmp(property, "GameRootPath") == 0) return "";
    if (strcmp(property, "ProcessPath") == 0) return "";
    if (strcmp(property, "ManagedPath") == 0) return "";
    return NULL;
}

static ZsilClass *shim_resolve_type_spec(ZsilVm *vm, const char *spec) {
    if (!vm || !spec || !spec[0]) return NULL;
    char full[384];
    const char *comma = strchr(spec, ',');
    size_t fullLen = comma ? (size_t)(comma - spec) : strlen(spec);
    if (fullLen >= sizeof(full)) fullLen = sizeof(full) - 1;
    memcpy(full, spec, fullLen);
    full[fullLen] = 0;
    while (fullLen > 0 && (full[fullLen - 1] == ' ' || full[fullLen - 1] == '\t')) full[--fullLen] = 0;
    char *start = full;
    while (*start == ' ' || *start == '\t') start++;
    char ns[256];
    char nm[384];
    const char *dot = strrchr(start, '.');
    if (dot) {
        size_t nl = (size_t)(dot - start);
        if (nl >= sizeof(ns)) nl = sizeof(ns) - 1;
        memcpy(ns, start, nl);
        ns[nl] = 0;
        snprintf(nm, sizeof(nm), "%s", dot + 1);
    } else {
        ns[0] = 0;
        snprintf(nm, sizeof(nm), "%s", start);
    }
    char asmBuf[192];
    asmBuf[0] = 0;
    if (comma) {
        const char *a = comma + 1;
        while (*a == ' ' || *a == '\t') a++;
        const char *e = a;
        while (*e && *e != ',') e++;
        size_t al = (size_t)(e - a);
        if (al >= sizeof(asmBuf)) al = sizeof(asmBuf) - 1;
        memcpy(asmBuf, a, al);
        asmBuf[al] = 0;
        while (al > 0 && (asmBuf[al - 1] == ' ' || asmBuf[al - 1] == '\t')) asmBuf[--al] = 0;
    }
    for (ZsilAssembly *a = vm->assemblies; a; a = a->next) {
        ZsilClass *c = NULL;
        if (zsil_vm_find_type(a, ns, nm, &c) == ZSIL_OK && c) return c;
    }
    if (vm->hasHost && vm->host.resolve_type) {
        ZsilHostTypeName hn;
        hn.assembly = asmBuf;
        hn.namespaze = ns;
        hn.name = nm;
        hn.enclosingHostClass = NULL;
        void *handle = NULL;
        if (vm->host.resolve_type(vm->host.user, &hn, &handle) == ZSIL_OK && handle) {
            return zsil_intern_host_class(vm, handle);
        }
    }
    return zsil_find_external_class(vm, asmBuf, ns, nm, NULL);
}

/* ---- custom attribute decoding ---- */

typedef struct {
    char fullTypeName[384];
    char methodName[128];
    int argCount;
    int hasType;
    int hasMethod;
} HarmonyTarget;

static int ca_read_compressed(const uint8_t **p, const uint8_t *end, uint32_t *out) {
    if (*p >= end) return 0;
    const uint8_t *q = *p;
    uint8_t b = q[0];
    if ((b & 0x80) == 0) {
        *out = b;
        *p = q + 1;
        return 1;
    }
    if ((b & 0xC0) == 0x80) {
        if (q + 2 > end) return 0;
        *out = ((uint32_t)(b & 0x3F) << 8) | q[1];
        *p = q + 2;
        return 1;
    }
    if ((b & 0xE0) == 0xC0) {
        if (q + 4 > end) return 0;
        *out = ((uint32_t)(b & 0x1F) << 24) | ((uint32_t)q[1] << 16) | ((uint32_t)q[2] << 8) | q[3];
        *p = q + 4;
        return 1;
    }
    return 0;
}

static int ca_read_ser_string(const uint8_t **p, const uint8_t *end, char *out, size_t cap) {
    if (*p >= end) return 0;
    if (**p == 0xFF) {
        (*p)++;
        out[0] = 0;
        return 1;
    }
    uint32_t len = 0;
    if (!ca_read_compressed(p, end, &len)) return 0;
    if ((size_t)(end - *p) < len) return 0;
    size_t n = len < cap - 1 ? len : cap - 1;
    memcpy(out, *p, n);
    out[n] = 0;
    *p += len;
    return 1;
}

static const ZsilMeta *gScanMeta;
static ZsilAssembly *gScanAssembly;

static const char *ca_attribute_type_name(uint32_t caRid, char *buf, size_t cap) {
    const ZsilMeta *m = gScanMeta;
    uint32_t coded = zsil_meta_col_u32(m, ZSIL_T_CUSTOMATTRIBUTE, caRid, 1);
    uint16_t table = 0;
    uint32_t rid = 0;
    if (zsil_decode_coded(coded, ZSIL_CI_CUSTOMATTRIBUTETYPE, &table, &rid) != ZSIL_OK) return NULL;
    const char *ns = NULL;
    const char *nm = NULL;
    if (table == ZSIL_T_MEMBERREF) {
        uint32_t parent = zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 0);
        uint16_t ptable = 0;
        uint32_t prid = 0;
        if (zsil_decode_coded(parent, ZSIL_CI_MEMBERREFPARENT, &ptable, &prid) != ZSIL_OK) return NULL;
        if (ptable == ZSIL_T_TYPEREF) {
            ns = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEREF, prid, 2));
            nm = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEREF, prid, 1));
        } else if (ptable == ZSIL_T_TYPEDEF) {
            ns = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, prid, 2));
            nm = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, prid, 1));
        } else {
            return NULL;
        }
    } else if (table == ZSIL_T_METHODDEF) {
        uint32_t ownerRid = gScanAssembly && gScanAssembly->methodOwnerTypeDef ? gScanAssembly->methodOwnerTypeDef[rid] : 0;
        if (ownerRid == 0) return NULL;
        ns = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, ownerRid, 2));
        nm = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, ownerRid, 1));
    } else {
        return NULL;
    }
    if (!nm) return NULL;
    if (ns && ns[0]) snprintf(buf, cap, "%s.%s", ns, nm);
    else snprintf(buf, cap, "%s", nm);
    return buf;
}

static int ca_ctor_param_types(ZsilVm *vm, uint32_t caRid, ZsilType ***outParams, int *outCount) {
    const ZsilMeta *m = gScanMeta;
    uint32_t coded = zsil_meta_col_u32(m, ZSIL_T_CUSTOMATTRIBUTE, caRid, 1);
    uint16_t table = 0;
    uint32_t rid = 0;
    *outParams = NULL;
    *outCount = 0;
    if (zsil_decode_coded(coded, ZSIL_CI_CUSTOMATTRIBUTETYPE, &table, &rid) != ZSIL_OK) return 0;
    ZsilBlob sig;
    if (table == ZSIL_T_MEMBERREF) {
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_MEMBERREF)) return 0;
        sig = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 2));
    } else if (table == ZSIL_T_METHODDEF) {
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_METHODDEF)) return 0;
        sig = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_METHODDEF, rid, 4));
    } else {
        return 0;
    }
    ZsilType *ret = NULL;
    ZsilType **params = NULL;
    int pc = 0, hasThis = 0, gen = 0;
    if (zsil_parse_method_sig(vm, sig, &ret, &params, &pc, &hasThis, &gen) != ZSIL_OK) return 0;
    *outParams = params;
    *outCount = pc;
    return 1;
}

static void harmony_split_type_spec(HarmonyTarget *target, const char *spec) {
    snprintf(target->fullTypeName, sizeof(target->fullTypeName), "%s", spec);
    target->hasType = 1;
}

static void harmony_decode_patch(ZsilVm *vm, uint32_t caRid, HarmonyTarget *target) {
    const ZsilMeta *m = gScanMeta;
    ZsilBlob blob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_CUSTOMATTRIBUTE, caRid, 2));
    if (!blob.data || blob.size < 2) return;
    ZsilType **paramTypes = NULL;
    int paramCount = 0;
    ca_ctor_param_types(vm, caRid, &paramTypes, &paramCount);
    const uint8_t *p = blob.data;
    const uint8_t *end = blob.data + blob.size;
    if (p[0] != 0x01 || p[1] != 0x00) return;
    p += 2;
    for (int i = 0; i < paramCount && p < end; i++) {
        uint8_t et = paramTypes && paramTypes[i] ? paramTypes[i]->et : 0;
        if (et == 0x12) {
            char spec[384];
            if (!ca_read_ser_string(&p, end, spec, sizeof(spec))) return;
            if (spec[0]) harmony_split_type_spec(target, spec);
        } else if (et == 0x0E) {
            char text[128];
            if (!ca_read_ser_string(&p, end, text, sizeof(text))) return;
            if (!target->hasMethod && text[0]) {
                snprintf(target->methodName, sizeof(target->methodName), "%s", text);
                target->hasMethod = 1;
            }
        } else if (et == 0x1D) {
            if ((size_t)(end - p) < 4) return;
            uint32_t count = 0;
            memcpy(&count, p, 4);
            p += 4;
            if (count > 64) return;
            for (uint32_t k = 0; k < count; k++) {
                char spec[384];
                if (!ca_read_ser_string(&p, end, spec, sizeof(spec))) return;
            }
            target->argCount = (int)count;
        } else if (et == 0x08) {
            if ((size_t)(end - p) < 4) return;
            p += 4;
        } else if (et == 0x02) {
            if (p >= end) return;
            p += 1;
        } else {
            return;
        }
    }
}

typedef struct {
    char fullTypeName[384];
    char methodName[128];
    int argCount;
    ZsilMethod *prefixes[ZSIL_HOOK_MAX_PATCHES];
    int prefixCount;
    ZsilMethod *postfixes[ZSIL_HOOK_MAX_PATCHES];
    int postfixCount;
} HarmonyGroup;

static HarmonyGroup *group_for(HarmonyGroup **groups, int *count, int *cap, const HarmonyTarget *target) {
    for (int i = 0; i < *count; i++) {
        if (strcmp((*groups)[i].fullTypeName, target->fullTypeName) == 0 &&
            strcmp((*groups)[i].methodName, target->methodName) == 0) {
            if ((*groups)[i].argCount < 0 && target->argCount >= 0) (*groups)[i].argCount = target->argCount;
            return &(*groups)[i];
        }
    }
    if (*count >= *cap) {
        int newCap = *cap ? *cap * 2 : 8;
        HarmonyGroup *grown = (HarmonyGroup *)realloc(*groups, sizeof(HarmonyGroup) * (size_t)newCap);
        if (!grown) return NULL;
        *groups = grown;
        *cap = newCap;
    }
    HarmonyGroup *g = &(*groups)[(*count)++];
    memset(g, 0, sizeof(*g));
    snprintf(g->fullTypeName, sizeof(g->fullTypeName), "%s", target->fullTypeName);
    snprintf(g->methodName, sizeof(g->methodName), "%s", target->methodName);
    g->argCount = target->argCount;
    return g;
}

static void harmony_scan_assembly(ZsilVm *vm, ZsilAssembly *assembly, HarmonyGroup **groups, int *groupCount, int *groupCap) {
    const ZsilMeta *m = &assembly->meta;
    uint32_t caRows = zsil_meta_rows(m, ZSIL_T_CUSTOMATTRIBUTE);
    if (caRows == 0) return;
    gScanMeta = m;
    gScanAssembly = assembly;
    uint32_t typeCount = zsil_assembly_type_count(assembly);
    for (uint32_t rid = 1; rid <= typeCount; rid++) {
        ZsilClass *cls = zsil_assembly_open_class(vm, assembly, rid);
        if (!cls || !zsil_class_ensure_methods(vm, cls)) continue;
        HarmonyTarget typeTarget;
        memset(&typeTarget, 0, sizeof(typeTarget));
        typeTarget.argCount = -1;
        for (uint32_t r = 1; r <= caRows; r++) {
            uint32_t parent = zsil_meta_col_u32(m, ZSIL_T_CUSTOMATTRIBUTE, r, 0);
            uint16_t ptable = 0;
            uint32_t prid = 0;
            if (zsil_decode_coded(parent, ZSIL_CI_HASCUSTOMATTRIBUTE, &ptable, &prid) != ZSIL_OK) continue;
            if (ptable != ZSIL_T_TYPEDEF || prid != rid) continue;
            char attrName[256];
            const char *an = ca_attribute_type_name(r, attrName, sizeof(attrName));
            if (!an) continue;
            if (strcmp(an, "HarmonyLib.HarmonyPatch") == 0) harmony_decode_patch(vm, r, &typeTarget);
        }
        for (uint32_t mi = 0; mi < cls->methodCount; mi++) {
            ZsilMethod *method = cls->methods[mi];
            if (!method || !method->def) continue;
            uint32_t mrid = method->def->rid;
            HarmonyTarget target = typeTarget;
            int isPrefix = 0, isPostfix = 0;
            for (uint32_t r = 1; r <= caRows; r++) {
                uint32_t parent = zsil_meta_col_u32(m, ZSIL_T_CUSTOMATTRIBUTE, r, 0);
                uint16_t ptable = 0;
                uint32_t prid = 0;
                if (zsil_decode_coded(parent, ZSIL_CI_HASCUSTOMATTRIBUTE, &ptable, &prid) != ZSIL_OK) continue;
                if (ptable != ZSIL_T_METHODDEF || prid != mrid) continue;
                char attrName[256];
                const char *an = ca_attribute_type_name(r, attrName, sizeof(attrName));
                if (!an) continue;
                if (strcmp(an, "HarmonyLib.HarmonyPrefix") == 0) isPrefix = 1;
                else if (strcmp(an, "HarmonyLib.HarmonyPostfix") == 0) isPostfix = 1;
                else if (strcmp(an, "HarmonyLib.HarmonyPatch") == 0) harmony_decode_patch(vm, r, &target);
            }
            if (!isPrefix && !isPostfix) continue;
            if (!target.hasType || !target.hasMethod) {
                zsil_shims_log(2, "Harmony patch %s.%s has no resolved target", cls->typeName ? cls->typeName : "?", method->name ? method->name : "?");
                continue;
            }
            HarmonyGroup *g = group_for(groups, groupCount, groupCap, &target);
            if (!g) continue;
            if (isPrefix && g->prefixCount < ZSIL_HOOK_MAX_PATCHES) g->prefixes[g->prefixCount++] = method;
            if (isPostfix && g->postfixCount < ZSIL_HOOK_MAX_PATCHES) g->postfixes[g->postfixCount++] = method;
        }
    }
}

static void shim_short_type_name(const char *spec, char *out, size_t cap) {
    const char *comma = spec ? strchr(spec, ',') : NULL;
    size_t len = comma ? (size_t)(comma - spec) : (spec ? strlen(spec) : 0);
    if (len >= cap) len = cap - 1;
    if (spec && len > 0) memcpy(out, spec, len);
    out[spec ? len : 0] = 0;
}

int zsil_harmony_patch_all(ZsilVm *vm) {
    if (!vm) return 0;
    HarmonyGroup *groups = NULL;
    int groupCount = 0;
    int groupCap = 0;
    for (ZsilAssembly *a = zsil_vm_first_assembly(vm); a; a = zsil_vm_next_assembly(a)) {
        harmony_scan_assembly(vm, a, &groups, &groupCount, &groupCap);
    }
    int patched = 0;
    for (int i = 0; i < groupCount; i++) {
        HarmonyGroup *g = &groups[i];
        char shortType[384];
        shim_short_type_name(g->fullTypeName, shortType, sizeof(shortType));
        ZsilClass *targetCls = shim_resolve_type_spec(vm, g->fullTypeName);
        if (!targetCls || targetCls->kind != ZSIL_CLASS_HOST) {
            zsil_shims_log(2, "Harmony target type %s is not available in IL2CPP", shortType);
            continue;
        }
        if (!vm->host.find_method) {
            zsil_shims_log(2, "Harmony cannot look up methods on %s", shortType);
            continue;
        }
        char label[512];
        snprintf(label, sizeof(label), "%s.%s", shortType, g->methodName);
        void *methodHandle = NULL;
        ZsilStatus fst = vm->host.find_method(vm->host.user, targetCls->hostHandle, g->methodName, g->argCount, &methodHandle);
        if (fst != ZSIL_OK || !methodHandle) {
            char alt[256];
            snprintf(alt, sizeof(alt), "get_%s", g->methodName);
            fst = vm->host.find_method(vm->host.user, targetCls->hostHandle, alt, -1, &methodHandle);
        }
        if (fst != ZSIL_OK || !methodHandle) {
            char alt[256];
            snprintf(alt, sizeof(alt), "set_%s", g->methodName);
            fst = vm->host.find_method(vm->host.user, targetCls->hostHandle, alt, -1, &methodHandle);
        }
        if (fst != ZSIL_OK || !methodHandle) {
            zsil_shims_log(2, "Harmony target method %s/%d not found", label, g->argCount);
            continue;
        }
        if (zsil_hook_is_patched(methodHandle)) {
            zsil_hook_add_patches(methodHandle, g->prefixes, g->prefixCount, g->postfixes, g->postfixCount);
            continue;
        }
        void *function = *(void **)methodHandle;
        if (zsil_hook_install(vm, methodHandle, targetCls->hostHandle, label, g->prefixes, g->prefixCount, g->postfixes, g->postfixCount)) {
            patched++;
            zsil_shims_log(1, "Harmony patched %s (%d prefix, %d postfix)", label, g->prefixCount, g->postfixCount);
        } else {
            zsil_shims_log(2, "Harmony could not patch %s", label);
        }
        if (!zsil_hook_uses_site(methodHandle)) {
            shim_pending_add(vm, label, g->fullTypeName, g->methodName, g->argCount, methodHandle, function);
        }
    }
    if (gPendingHookCount > 0) {
        zsil_shims_log(1, "Run /patchbinary and relaunch to enable direct-call hooks for %d Harmony target(s)", gPendingHookCount);
    }
    free(groups);
    return patched;
}

int zsil_shim_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilStatus *outStatus) {
    if (!vm || !inst || !inst->method || !inst->method->owner) return 0;
    ZsilClass *owner = inst->method->owner;
    const char *tn = owner->typeName ? owner->typeName : "";
    const char *name = inst->method->name ? inst->method->name : "";
    if (outStatus) *outStatus = ZSIL_OK;

    if ((strcmp(tn, "Assembly") == 0) && (strcmp(name, "GetExecutingAssembly") == 0 || strcmp(name, "GetCallingAssembly") == 0)) {
        if (outStatus) *outStatus = shim_ret_null(outRet);
        return 1;
    }

    if (owner->kind == ZSIL_CLASS_BUILTIN && owner->builtinId == 0) {
        if (strcmp(tn, "Il2CppObjectBase") == 0) {
            if (strcmp(name, "get_Pointer") == 0) {
                uint64_t pointer = 0;
                if (thisVal && thisVal->v.p) pointer = (uint64_t)(uintptr_t)thisVal->v.p;
                if (outRet) {
                    memset(outRet, 0, sizeof(*outRet));
                    outRet->kind = ZSIL_V_VT;
                    outRet->size = 8;
                    memcpy(outRet->inlineData, &pointer, 8);
                }
                return 1;
            }
            if (strcmp(name, "TryCast") == 0 || strcmp(name, "Cast") == 0) {
                if (outRet && thisVal) *outRet = *thisVal;
                return 1;
            }
            return 1;
        }
        if (strcmp(tn, "Il2CppType") == 0) {
            if (strcmp(name, "Of") == 0 && inst->methodArgCount >= 1 && inst->methodArgs[0]) {
                ZsilClass *cls = inst->methodArgs[0]->cls;
                if (!cls) cls = zsil_rt_boxed_class(vm, inst->methodArgs[0]);
                if (cls) return zsil_builtin_type_object(vm, cls, outRet);
            }
            return 1;
        }
        if (strcmp(tn, "Paths") == 0) {
            if (strncmp(name, "get_", 4) == 0) {
                const char *value = shim_bepinex_path(name + 4);
                if (value) {
                    ZsilValue text;
                    if (zsil_new_string_utf8(vm, value, &text) == ZSIL_OK) {
                        if (outRet) *outRet = text;
                        return 1;
                    }
                }
            }
            return 1;
        }
        if (strcmp(tn, "BasePlugin") == 0 || strcmp(tn, "BaseUnityPlugin") == 0) {
            if (strcmp(name, ".ctor") == 0) return 1;
            if (strcmp(name, "get_Log") == 0) {
                ZsilClass *logCls = shim_class(vm, "BepInEx.Logging", "ManualLogSource");
                if (!logCls) { if (outStatus) *outStatus = ZSIL_ERR_NOT_FOUND; return 1; }
                if (outStatus) *outStatus = zsil_new_managed_object(vm, logCls, outRet);
                return 1;
            }
            if (strcmp(name, "get_Config") == 0 || strcmp(name, "get_Logger") == 0) {
                if (outStatus) *outStatus = shim_ret_null(outRet);
                return 1;
            }
            zsil_set_error(vm, "BepInEx method %s.%s is not supported", tn, name);
            if (outStatus) *outStatus = ZSIL_ERR_UNSUPPORTED;
            return 1;
        }
        if (strcmp(tn, "ManualLogSource") == 0) {
            if (strcmp(name, ".ctor") == 0) return 1;
            const char *level = NULL;
            if (strcmp(name, "LogInfo") == 0) level = "Info";
            else if (strcmp(name, "LogWarning") == 0) level = "Warning";
            else if (strcmp(name, "LogError") == 0) level = "Error";
            else if (strcmp(name, "LogFatal") == 0) level = "Fatal";
            else if (strcmp(name, "LogDebug") == 0) level = "Debug";
            else if (strcmp(name, "LogMessage") == 0) level = "Message";
            else if (strcmp(name, "Log") == 0) level = "Log";
            if (level) {
                const ZsilValue *val = argc >= 1 ? &args[argc - 1] : NULL;
                char *text = shim_value_text(vm, val);
                zsil_shims_log(1, "[%s] %s", level, text ? text : "");
                free(text);
                return 1;
            }
            zsil_set_error(vm, "BepInEx method ManualLogSource.%s is not supported", name);
            if (outStatus) *outStatus = ZSIL_ERR_UNSUPPORTED;
            return 1;
        }
        if (strcmp(tn, "Harmony") == 0) {
            if (strcmp(name, ".ctor") == 0) return 1;
            if (strcmp(name, "PatchAll") == 0) {
                zsil_harmony_patch_all(vm);
                return 1;
            }
            if (strcmp(name, "UnpatchAll") == 0 || strcmp(name, "UnpatchSelf") == 0) return 1;
            if (strcmp(name, "GetPatchedMethods") == 0) {
                ZsilClass *open = shim_class(vm, "System.Collections.Generic", "IEnumerable`1");
                ZsilClass *mb = shim_class(vm, "System.Reflection", "MethodBase");
                ZsilClass *instCls = NULL;
                if (open && mb) {
                    ZsilRtType *argRt = zsil_rt_for_class(vm, mb);
                    ZsilRtType *argArr[1] = { argRt };
                    instCls = argRt ? zsil_class_instantiate(vm, open, argArr, 1) : NULL;
                }
                if (!instCls) {
                    if (outStatus) *outStatus = shim_ret_null(outRet);
                    return 1;
                }
                if (outStatus) *outStatus = zsil_new_managed_object(vm, instCls, outRet);
                return 1;
            }
            zsil_set_error(vm, "Harmony method %s is not supported", name);
            if (outStatus) *outStatus = ZSIL_ERR_UNSUPPORTED;
            return 1;
        }
        if (strcmp(tn, "IEnumerable`1") == 0) {
            if (strcmp(name, "GetEnumerator") == 0) {
                if (outRet && thisVal) *outRet = *thisVal;
                return 1;
            }
        }
        if (strcmp(tn, "IEnumerator`1") == 0 || strcmp(tn, "IEnumerable") == 0 || strcmp(tn, "IEnumerator") == 0) {
            if (strcmp(name, "MoveNext") == 0) {
                if (outStatus) *outStatus = shim_ret_i4(outRet, 0);
                return 1;
            }
            if (strcmp(name, "get_Current") == 0) {
                if (outStatus) *outStatus = shim_ret_null(outRet);
                return 1;
            }
            if (strcmp(name, "Dispose") == 0 || strcmp(name, "Reset") == 0) return 1;
            if (strcmp(name, "GetEnumerator") == 0) {
                if (outRet && thisVal) *outRet = *thisVal;
                return 1;
            }
        }
        if (strcmp(name, "Dispose") == 0) return 1;
        return 0;
    }

    if (owner->kind == ZSIL_CLASS_HOST) {
        if (thisVal && thisVal->kind == ZSIL_V_OBJ && thisVal->v.p) {
            if (strcmp(name, "Dispose") == 0 || strcmp(name, "Reset") == 0) return 1;
            if (strcmp(name, "MoveNext") == 0) {
                if (outStatus) *outStatus = shim_ret_i4(outRet, 0);
                return 1;
            }
            if (strcmp(name, "get_Current") == 0) {
                if (outStatus) *outStatus = shim_ret_null(outRet);
                return 1;
            }
            if (strcmp(name, "GetEnumerator") == 0) {
                if (outRet) *outRet = *thisVal;
                return 1;
            }
        }
        return 0;
    }
    return 0;
}
