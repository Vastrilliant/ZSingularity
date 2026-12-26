#import "ZsilHostBridge.h"
#import "IL2CppIntrospection.h"
#import "ZTweakLog.h"
#import "zsil_internal.h"
#import "zsil_shims.h"

#import <stdlib.h>
#import <stdio.h>
#import <string.h>

typedef struct {
    ZsilVm *vm;
} ZsilIl2CppCtx;

static ZsilIl2CppCtx gCtx;

static void hs_set_i4(ZsilValue *out, int32_t v) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_I4;
    out->v.i = v;
    out->size = 4;
}

static void hs_set_i8(ZsilValue *out, int64_t v) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_I8;
    out->v.i = v;
    out->size = 8;
}

static void hs_set_r4(ZsilValue *out, float v) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_R4;
    out->v.f = v;
    out->size = 4;
}

static void hs_set_r8(ZsilValue *out, double v) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_R8;
    out->v.d = v;
    out->size = 8;
}

static void hs_set_host(ZsilValue *out, void *obj) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_HOST;
    out->v.p = obj;
    out->size = 8;
}

static void hs_set_vt(ZsilVm *vm, ZsilValue *out, const void *data, uint32_t size) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_VT;
    out->size = size;
    if (size <= sizeof(out->inlineData)) {
        memcpy(out->inlineData, data, size);
    } else {
        void *copy = zsil_arena_alloc(vm, size ? size : 1);
        if (copy) memcpy(copy, data, size);
        out->aux = copy;
    }
}

static int hs_is_ref_et(int32_t et) {
    switch (et) {
        case 0x0E: case 0x12: case 0x14: case 0x15: case 0x1C: case 0x1D: case 0x1B: case 0x0F:
            return 1;
        default:
            return 0;
    }
}

static void hs_read_prim(int32_t et, const void *src, ZsilValue *out) {
    switch (et) {
        case 0x02: { uint8_t v; memcpy(&v, src, 1); hs_set_i4(out, v != 0); break; }
        case 0x03: { uint16_t v; memcpy(&v, src, 2); hs_set_i4(out, v); break; }
        case 0x04: { int8_t v; memcpy(&v, src, 1); hs_set_i4(out, v); break; }
        case 0x05: { uint8_t v; memcpy(&v, src, 1); hs_set_i4(out, v); break; }
        case 0x06: { int16_t v; memcpy(&v, src, 2); hs_set_i4(out, v); break; }
        case 0x07: { uint16_t v; memcpy(&v, src, 2); hs_set_i4(out, v); break; }
        case 0x08: { int32_t v; memcpy(&v, src, 4); hs_set_i4(out, v); break; }
        case 0x09: { uint32_t v; memcpy(&v, src, 4); hs_set_i4(out, (int32_t)v); break; }
        case 0x0A: { int64_t v; memcpy(&v, src, 8); hs_set_i8(out, v); break; }
        case 0x0B: { uint64_t v; memcpy(&v, src, 8); hs_set_i8(out, (int64_t)v); break; }
        case 0x0C: { float v; memcpy(&v, src, 4); hs_set_r4(out, v); break; }
        case 0x0D: { double v; memcpy(&v, src, 8); hs_set_r8(out, v); break; }
        case 0x18: case 0x19: { int64_t v; memcpy(&v, src, 8); hs_set_i8(out, v); break; }
        default: { void *p; memcpy(&p, src, sizeof(void *)); hs_set_host(out, p); break; }
    }
}

static void hs_write_prim(int32_t et, void *dest, const ZsilValue *val) {
    switch (et) {
        case 0x02: { uint8_t v = (uint8_t)(zsil_value_as_i64(val) != 0); memcpy(dest, &v, 1); break; }
        case 0x03: { uint16_t v = (uint16_t)zsil_value_as_i64(val); memcpy(dest, &v, 2); break; }
        case 0x04: { int8_t v = (int8_t)zsil_value_as_i64(val); memcpy(dest, &v, 1); break; }
        case 0x05: { uint8_t v = (uint8_t)zsil_value_as_i64(val); memcpy(dest, &v, 1); break; }
        case 0x06: { int16_t v = (int16_t)zsil_value_as_i64(val); memcpy(dest, &v, 2); break; }
        case 0x07: { uint16_t v = (uint16_t)zsil_value_as_i64(val); memcpy(dest, &v, 2); break; }
        case 0x08: { int32_t v = (int32_t)zsil_value_as_i64(val); memcpy(dest, &v, 4); break; }
        case 0x09: { uint32_t v = (uint32_t)zsil_value_as_i64(val); memcpy(dest, &v, 4); break; }
        case 0x0A: { int64_t v = zsil_value_as_i64(val); memcpy(dest, &v, 8); break; }
        case 0x0B: { uint64_t v = (uint64_t)zsil_value_as_i64(val); memcpy(dest, &v, 8); break; }
        case 0x0C: { float v = (float)zsil_value_as_double(val); memcpy(dest, &v, 4); break; }
        case 0x0D: { double v = zsil_value_as_double(val); memcpy(dest, &v, 8); break; }
        case 0x18: case 0x19: { int64_t v = zsil_value_as_i64(val); memcpy(dest, &v, 8); break; }
        default: { void *p = NULL; if (val->kind == ZSIL_V_OBJ || val->kind == ZSIL_V_HOST || val->kind == ZSIL_V_FNPTR || val->kind == ZSIL_V_TYPEHANDLE) p = val->v.p; memcpy(dest, &p, sizeof(void *)); break; }
    }
}

static ZsilStatus hs_resolve_type(void *user, const ZsilHostTypeName *name, void **outHandle) {
    (void)user;
    if (!name || !name->name || !outHandle) return ZSIL_ERR_ARG;
    *outHandle = NULL;
    const char *ns = name->namespaze ? name->namespaze : "";
    char nsBuf[256];
    if (strncmp(ns, "Il2CppSystem", 13) == 0) {
        snprintf(nsBuf, sizeof(nsBuf), "System%s", ns + 13);
        ns = nsBuf;
    }
    if (name->enclosingHostClass) {
        void *nested = [IL2CppBridge nestedClassOfClass:name->enclosingHostClass name:name->name];
        if (!nested) return ZSIL_ERR_NOT_FOUND;
        *outHandle = nested;
        return ZSIL_OK;
    }
    const char *assembly = name->assembly ? name->assembly : "";
    void *klass = NULL;
    if (assembly[0]) {
        const char *sub = assembly;
        if (strstr(assembly, "System.Private.CoreLib") || strstr(assembly, "System.Runtime") ||
            strstr(assembly, "Il2Cppmscorlib") || strstr(assembly, "Il2CppSystem")) sub = "mscorlib";
        klass = [IL2CppBridge classNamed:name->name inNamespace:ns assemblyContains:sub];
    }
    if (!klass) klass = [IL2CppBridge classNamed:name->name inNamespace:ns assemblyContains:""];
    if (!klass) return ZSIL_ERR_NOT_FOUND;
    *outHandle = klass;
    return ZSIL_OK;
}

static ZsilStatus hs_inflate_type(void *user, void *genericDefHandle, void **argHandles, int argCount, void **outHandle) {
    (void)user;
    if (!outHandle) return ZSIL_ERR_ARG;
    *outHandle = [IL2CppBridge inflateGenericClass:genericDefHandle withClasses:argHandles count:argCount];
    return *outHandle ? ZSIL_OK : ZSIL_ERR_NOT_FOUND;
}

static ZsilStatus hs_resolve_array_class(void *user, void *elementHandle, int rank, void **outHandle) {
    (void)user;
    if (!outHandle) return ZSIL_ERR_ARG;
    *outHandle = [IL2CppBridge arrayClassForElement:elementHandle rank:rank];
    return *outHandle ? ZSIL_OK : ZSIL_ERR_NOT_FOUND;
}

static ZsilStatus hs_class_info(void *user, void *classHandle, int *isValueType, int *isEnum, int *isInterface, uint32_t *valueSize, void **parentHandle) {
    (void)user;
    if (!classHandle) return ZSIL_ERR_ARG;
    if (isValueType) *isValueType = [IL2CppBridge classIsValueType:classHandle] ? 1 : 0;
    if (isEnum) *isEnum = [IL2CppBridge classIsEnum:classHandle] ? 1 : 0;
    if (isInterface) *isInterface = [IL2CppBridge classIsInterface:classHandle] ? 1 : 0;
    if (valueSize) *valueSize = [IL2CppBridge valueSizeOfClass:classHandle];
    if (parentHandle) *parentHandle = [IL2CppBridge parentOfClass:classHandle];
    return ZSIL_OK;
}

static int hs_class_is_assignable(void *user, void *sourceHandle, void *targetHandle) {
    (void)user;
    return [IL2CppBridge class:sourceHandle isAssignableTo:targetHandle] ? 1 : 0;
}

static ZsilStatus hs_resolve_field(void *user, void *classHandle, const char *name, void **outHandle) {
    (void)user;
    if (!classHandle || !name || !outHandle) return ZSIL_ERR_ARG;
    *outHandle = [IL2CppBridge fieldNamed:name onClass:classHandle];
    return *outHandle ? ZSIL_OK : ZSIL_ERR_NOT_FOUND;
}

static int hs_field_is_static(void *user, void *fieldHandle) {
    (void)user;
    uint32_t flags = fieldHandle ? [IL2CppBridge flagsOfField:fieldHandle] : 0;
    return (flags & 0x0010) != 0;
}

static ZsilStatus hs_field_read(void *fieldHandle, void *obj, const void *vtData, ZsilValue *out) {
    if (!fieldHandle || !out) return ZSIL_ERR_ARG;
    int32_t et = [IL2CppBridge typeEnumOfField:fieldHandle];
    uint32_t size = 8;
    if (et == 0x11) {
        const void *ft = [IL2CppBridge typeOfField:fieldHandle];
        void *cls = ft ? [IL2CppBridge classFromType:ft] : NULL;
        size = cls ? [IL2CppBridge valueSizeOfClass:cls] : 8;
        if (!size) size = 8;
    }
    uint8_t stackBuf[64];
    void *buf = size <= sizeof(stackBuf) ? stackBuf : calloc(1, size);
    if (!buf) return ZSIL_ERR_MEMORY;
    memset(buf, 0, size);
    BOOL ok = NO;
    if ([IL2CppBridge flagsOfField:fieldHandle] & 0x0010) {
        ok = [IL2CppBridge copyStaticFieldValue:fieldHandle toBuffer:buf];
    } else if (obj) {
        ok = [IL2CppBridge copyInstanceFieldValue:fieldHandle onInstance:obj toBuffer:buf];
    } else if (vtData) {
        int32_t offset = [IL2CppBridge offsetOfField:fieldHandle];
        if (offset >= 0) {
            memcpy(buf, (const uint8_t *)vtData + offset, size);
            ok = YES;
        }
    }
    if (ok) hs_read_prim(et, buf, out);
    if (buf != stackBuf) free(buf);
    return ok ? ZSIL_OK : ZSIL_ERR_NOT_FOUND;
}

static ZsilStatus hs_field_write(void *fieldHandle, void *obj, void *vtData, const ZsilValue *in) {
    if (!fieldHandle || !in) return ZSIL_ERR_ARG;
    int32_t et = [IL2CppBridge typeEnumOfField:fieldHandle];
    uint32_t size = 8;
    if (et == 0x11) {
        const void *ft = [IL2CppBridge typeOfField:fieldHandle];
        void *cls = ft ? [IL2CppBridge classFromType:ft] : NULL;
        size = cls ? [IL2CppBridge valueSizeOfClass:cls] : 8;
        if (!size) size = 8;
    }
    uint8_t stackBuf[64];
    void *buf = size <= sizeof(stackBuf) ? stackBuf : calloc(1, size);
    if (!buf) return ZSIL_ERR_MEMORY;
    memset(buf, 0, size);
    if (et == 0x11 && in->kind == ZSIL_V_VT) {
        uint32_t n = in->size < size ? in->size : size;
        memcpy(buf, zsil_value_vt_data(in), n);
    } else {
        hs_write_prim(et, buf, in);
    }
    if ([IL2CppBridge flagsOfField:fieldHandle] & 0x0010) {
        [IL2CppBridge setStaticFieldValue:fieldHandle fromBuffer:buf];
    } else if (obj) {
        [IL2CppBridge setInstanceFieldValue:fieldHandle onInstance:obj fromBuffer:buf];
    } else if (vtData) {
        int32_t offset = [IL2CppBridge offsetOfField:fieldHandle];
        if (offset >= 0) {
            memcpy((uint8_t *)vtData + offset, buf, size);
        } else {
            if (buf != stackBuf) free(buf);
            return ZSIL_ERR_NOT_FOUND;
        }
    } else {
        if (buf != stackBuf) free(buf);
        return ZSIL_ERR_NOT_FOUND;
    }
    if (buf != stackBuf) free(buf);
    return ZSIL_OK;
}

static ZsilStatus hs_field_get(void *user, void *fieldHandle, void *obj, const void *vtData, ZsilValue *out) {
    (void)user;
    return hs_field_read(fieldHandle, obj, vtData, out);
}

static ZsilStatus hs_field_set(void *user, void *fieldHandle, void *obj, void *vtData, const ZsilValue *in) {
    (void)user;
    return hs_field_write(fieldHandle, obj, vtData, in);
}

typedef struct {
    void *field;
    int isSetter;
    int32_t et;
    uint32_t size;
} ZsilFieldAccessor;

static ZsilFieldAccessor gFieldAccessors[512];
static int gFieldAccessorCount;

static ZsilFieldAccessor *hs_field_accessor(void *classHandle, const char *name) {
    int isSetter;
    if (strncmp(name, "get_", 4) == 0) isSetter = 0;
    else if (strncmp(name, "set_", 4) == 0) isSetter = 1;
    else return NULL;
    void *field = [IL2CppBridge fieldNamed:name + 4 onClass:classHandle];
    if (!field) return NULL;
    for (int i = 0; i < gFieldAccessorCount; i++) {
        if (gFieldAccessors[i].field == field && gFieldAccessors[i].isSetter == isSetter) return &gFieldAccessors[i];
    }
    if (gFieldAccessorCount >= 512) return NULL;
    ZsilFieldAccessor *acc = &gFieldAccessors[gFieldAccessorCount++];
    acc->field = field;
    acc->isSetter = isSetter;
    int32_t et = [IL2CppBridge typeEnumOfField:field];
    acc->et = et;
    uint32_t size = 8;
    if (et == 0x11 || et == 0x15) {
        const void *ft = [IL2CppBridge typeOfField:field];
        void *cls = ft ? [IL2CppBridge classFromType:ft] : NULL;
        size = cls ? [IL2CppBridge valueSizeOfClass:cls] : 8;
        if (!size) size = 8;
    } else if (et == 0x02 || et == 0x04 || et == 0x05) size = 1;
    else if (et == 0x03 || et == 0x06 || et == 0x07) size = 2;
    else if (et == 0x08 || et == 0x09 || et == 0x0C) size = 4;
    acc->size = size;
    return acc;
}

static int hs_is_field_accessor(void *handle) {
    uintptr_t h = (uintptr_t)handle;
    uintptr_t lo = (uintptr_t)&gFieldAccessors[0];
    uintptr_t hi = (uintptr_t)&gFieldAccessors[512];
    return h >= lo && h < hi;
}

static ZsilStatus hs_invoke_field_accessor(ZsilFieldAccessor *acc, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    uint8_t buf[64];
    if (acc->size > sizeof(buf)) return ZSIL_ERR_UNSUPPORTED;
    memset(buf, 0, sizeof(buf));
    if (acc->isSetter) {
        if (argc < 1) return ZSIL_ERR_ARG;
        if (acc->et == 0x11 || acc->et == 0x15) {
            if (args[0].kind == ZSIL_V_VT) {
                uint32_t n = args[0].size < acc->size ? args[0].size : acc->size;
                memcpy(buf, zsil_value_vt_data(&args[0]), n);
            } else if (args[0].kind == ZSIL_V_OBJ && args[0].v.p) {
                ZsilManagedObject *mo = (ZsilManagedObject *)args[0].v.p;
                if (mo->kind != ZSIL_MOBJ_OBJECT) return ZSIL_ERR_FORMAT;
                memcpy(buf, mo->data, acc->size);
            } else {
                return ZSIL_ERR_FORMAT;
            }
        } else {
            hs_write_prim(acc->et, buf, &args[0]);
        }
    }
    void *obj = NULL;
    if (thisVal && !zsil_is_null(thisVal)) {
        if (thisVal->kind == ZSIL_V_HOST || thisVal->kind == ZSIL_V_OBJ || thisVal->kind == ZSIL_V_FNPTR) obj = thisVal->v.p;
        else if (thisVal->kind == ZSIL_V_BYREF && thisVal->v.p) memcpy(&obj, thisVal->v.p, sizeof(void *));
        else if (thisVal->kind == ZSIL_V_VT) obj = zsil_value_vt_data((ZsilValue *)thisVal);
    }
    if ([IL2CppBridge flagsOfField:acc->field] & 0x0010) {
        if (acc->isSetter) [IL2CppBridge setStaticFieldValue:acc->field fromBuffer:buf];
        else [IL2CppBridge copyStaticFieldValue:acc->field toBuffer:buf];
    } else {
        if (!obj) return ZSIL_ERR_FORMAT;
        if (acc->isSetter) [IL2CppBridge setInstanceFieldValue:acc->field onInstance:obj fromBuffer:buf];
        else [IL2CppBridge copyInstanceFieldValue:acc->field onInstance:obj toBuffer:buf];
    }
    if (!acc->isSetter && outRet) {
        if (acc->et == 0x11 || acc->et == 0x15) {
            memset(outRet, 0, sizeof(*outRet));
            outRet->kind = ZSIL_V_VT;
            outRet->size = acc->size;
            if (acc->size <= sizeof(outRet->inlineData)) memcpy(outRet->inlineData, buf, acc->size);
            else return ZSIL_ERR_UNSUPPORTED;
        } else {
            hs_read_prim(acc->et, buf, outRet);
        }
    }
    return ZSIL_OK;
}

static ZsilStatus hs_resolve_method(void *user, void *classHandle, const char *name, const ZsilHostSig *sig, void **outHandle) {
    (void)user;
    if (!classHandle || !name || !outHandle) return ZSIL_ERR_ARG;
    *outHandle = NULL;
    if (sig && sig->genericArity > 0) return ZSIL_ERR_NOT_FOUND;
    int wantParams = sig ? sig->paramCount : 0;
    void *iter = NULL;
    void *method;
    while ((method = (void *)[IL2CppBridge nextMethodOnClass:classHandle iterator:&iter])) {
        const char *mname = [IL2CppBridge nameOfMethod:method];
        if (!mname || strcmp(mname, name) != 0) continue;
        if ((int)[IL2CppBridge paramCountOfMethod:method] != wantParams) continue;
        BOOL match = YES;
        for (int i = 0; sig && i < wantParams; i++) {
            const void *pt = [IL2CppBridge paramTypeForMethod:method index:(uint32_t)i];
            if (!pt) { match = NO; break; }
            int32_t pet = [IL2CppBridge typeEnumOfType:pt];
            int32_t want = sig->params[i].et;
            if (sig->params[i].byref) {
                if (pet != 0x10) { match = NO; break; }
                continue;
            }
            if (pet != want) { match = NO; break; }
            if ((want == 0x11 || want == 0x12) && sig->params[i].hostClass) {
                void *pc = [IL2CppBridge classFromType:pt];
                if (pc != sig->params[i].hostClass) {
                    if (!pc || ![IL2CppBridge class:pc isAssignableTo:sig->params[i].hostClass]) { match = NO; break; }
                }
            }
        }
        if (!match) continue;
        *outHandle = method;
        return ZSIL_OK;
    }
    ZsilFieldAccessor *accessor = hs_field_accessor(classHandle, name);
    if (accessor) {
        *outHandle = accessor;
        return ZSIL_OK;
    }
    return ZSIL_ERR_NOT_FOUND;
}

static ZsilStatus hs_invoke_method(void *user, void *methodHandle, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilValue *outThrown) {
    (void)user;
    if (!methodHandle) return ZSIL_ERR_ARG;
    if (hs_is_field_accessor(methodHandle)) {
        return hs_invoke_field_accessor((ZsilFieldAccessor *)methodHandle, thisVal, args, argc, outRet);
    }
    if (argc > 32) return ZSIL_ERR_UNSUPPORTED;
    uint8_t storage[32][16];
    void *params[32];
    memset(storage, 0, sizeof(storage));
    memset(params, 0, sizeof(params));
    for (int i = 0; i < argc; i++) {
        const void *pt = [IL2CppBridge paramTypeForMethod:methodHandle index:(uint32_t)i];
        if (!pt) return ZSIL_ERR_FORMAT;
        int32_t et = [IL2CppBridge typeEnumOfType:pt];
        if (et == 0x10) {
            if (args[i].kind == ZSIL_V_BYREF && args[i].v.p) {
                params[i] = args[i].v.p;
            } else if (args[i].kind == ZSIL_V_VT) {
                params[i] = zsil_value_vt_data(&args[i]);
            } else if (args[i].kind == ZSIL_V_OBJ && args[i].v.p) {
                ZsilManagedObject *mo = (ZsilManagedObject *)args[i].v.p;
                if (mo->kind != ZSIL_MOBJ_OBJECT) return ZSIL_ERR_FORMAT;
                params[i] = mo->data;
            } else {
                switch (args[i].kind) {
                    case ZSIL_V_R4: { float v = args[i].v.f; memcpy(storage[i], &v, 4); break; }
                    case ZSIL_V_R8: { double v = args[i].v.d; memcpy(storage[i], &v, 8); break; }
                    case ZSIL_V_I4: { int32_t v = (int32_t)args[i].v.i; memcpy(storage[i], &v, 4); break; }
                    case ZSIL_V_OBJ:
                    case ZSIL_V_HOST:
                    case ZSIL_V_FNPTR: { void *p = args[i].v.p; memcpy(storage[i], &p, 8); break; }
                    default: { int64_t v = args[i].v.i; memcpy(storage[i], &v, 8); break; }
                }
                params[i] = storage[i];
            }
            continue;
        }
        if (et == 0x11) {
            void *cls = [IL2CppBridge classFromType:pt];
            uint32_t size = cls ? [IL2CppBridge valueSizeOfClass:cls] : 8;
            if (!size) size = 8;
            const void *data = NULL;
            if (args[i].kind == ZSIL_V_VT) data = zsil_value_vt_data(&args[i]);
            else if (args[i].kind == ZSIL_V_OBJ && args[i].v.p) {
                ZsilManagedObject *mo = (ZsilManagedObject *)args[i].v.p;
                if (mo->kind == ZSIL_MOBJ_OBJECT) data = mo->data;
            } else if (args[i].kind == ZSIL_V_HOST && args[i].v.p) {
                data = [IL2CppBridge unboxObject:args[i].v.p];
            }
            if (!data) return ZSIL_ERR_FORMAT;
            params[i] = (void *)data;
            continue;
        }
        if (hs_is_ref_et(et)) {
            void *p = NULL;
            if (args[i].kind == ZSIL_V_OBJ || args[i].kind == ZSIL_V_HOST || args[i].kind == ZSIL_V_FNPTR || args[i].kind == ZSIL_V_TYPEHANDLE) p = args[i].v.p;
            memcpy(storage[i], &p, sizeof(void *));
            params[i] = storage[i];
            continue;
        }
        hs_write_prim(et, storage[i], &args[i]);
        params[i] = storage[i];
    }
    void *obj = NULL;
    if (thisVal && !zsil_is_null(thisVal)) {
        switch (thisVal->kind) {
            case ZSIL_V_HOST: case ZSIL_V_OBJ: case ZSIL_V_FNPTR: obj = thisVal->v.p; break;
            case ZSIL_V_VT: obj = zsil_value_vt_data((ZsilValue *)thisVal); break;
            case ZSIL_V_BYREF: obj = thisVal->v.p; break;
            default: obj = (void *)(intptr_t)zsil_value_as_i64(thisVal); break;
        }
    }
    void *exc = NULL;
    void *ret = [IL2CppBridge invokeMethod:methodHandle onInstance:obj args:params outException:&exc];
    if (exc) {
        NSString *reason = nil;
        void *excCls = [IL2CppBridge classOfInstance:exc];
        const void *getMessage = excCls ? [IL2CppBridge methodOnClass:excCls name:"get_Message" argCount:0] : NULL;
        if (getMessage) {
            void *msgObj = [IL2CppBridge invokeMethod:getMessage onInstance:exc args:NULL outException:NULL];
            reason = msgObj ? [IL2CppBridge nsStringFromIl2CppString:msgObj] : nil;
        }
        if (!reason) {
            const void *toStringM = excCls ? [IL2CppBridge methodOnClass:excCls name:"ToString" argCount:0] : NULL;
            void *textObj = toStringM ? [IL2CppBridge invokeMethod:toStringM onInstance:exc args:NULL outException:NULL] : NULL;
            reason = textObj ? [IL2CppBridge nsStringFromIl2CppString:textObj] : @"managed exception";
        }
        ZsilValue thrown;
        memset(&thrown, 0, sizeof(thrown));
        if (zsil_new_exception_object(gCtx.vm, NULL, "System.Exception", reason.UTF8String, &thrown) == ZSIL_OK && outThrown) {
            *outThrown = thrown;
        }
        return ZSIL_ERR_THROWN;
    }
    if (!outRet) return ZSIL_OK;
    const void *retType = [IL2CppBridge returnTypeForMethod:methodHandle];
    int32_t et = retType ? [IL2CppBridge typeEnumOfType:retType] : 0x01;
    memset(outRet, 0, sizeof(*outRet));
    if (et == 0x01) return ZSIL_OK;
    if (hs_is_ref_et(et)) {
        hs_set_host(outRet, ret);
        return ZSIL_OK;
    }
    void *data = ret;
    if ((et == 0x11 || (et >= 0x02 && et <= 0x0D) || et == 0x18 || et == 0x19) && ret) {
        data = [IL2CppBridge unboxObject:ret];
    }
    if (!data) return ZSIL_OK;
    if (et == 0x11) {
        void *cls = [IL2CppBridge classFromType:retType];
        uint32_t size = cls ? [IL2CppBridge valueSizeOfClass:cls] : 8;
        if (!size) size = 8;
        hs_set_vt(gCtx.vm, outRet, data, size);
        return ZSIL_OK;
    }
    hs_read_prim(et, data, outRet);
    return ZSIL_OK;
}

static ZsilStatus hs_new_object(void *user, void *classHandle, ZsilValue *out) {
    (void)user;
    if (!classHandle || !out) return ZSIL_ERR_ARG;
    void *obj = [IL2CppBridge newObjectForClass:classHandle];
    if (!obj) return ZSIL_ERR_MEMORY;
    hs_set_host(out, obj);
    return ZSIL_OK;
}

static ZsilStatus hs_object_class(void *user, void *obj, void **outClassHandle) {
    (void)user;
    if (!outClassHandle) return ZSIL_ERR_ARG;
    *outClassHandle = [IL2CppBridge classOfInstance:obj];
    return *outClassHandle ? ZSIL_OK : ZSIL_ERR_NOT_FOUND;
}

static ZsilStatus hs_box(void *user, void *classHandle, const void *data, ZsilValue *out) {
    (void)user;
    if (!classHandle || !data || !out) return ZSIL_ERR_ARG;
    void *obj = [IL2CppBridge boxValue:(void *)data forClass:classHandle];
    if (!obj) return ZSIL_ERR_MEMORY;
    hs_set_host(out, obj);
    return ZSIL_OK;
}

static ZsilStatus hs_unbox(void *user, void *obj, void **outData) {
    (void)user;
    if (!obj || !outData) return ZSIL_ERR_ARG;
    *outData = [IL2CppBridge unboxObject:obj];
    return *outData ? ZSIL_OK : ZSIL_ERR_FORMAT;
}

static ZsilStatus hs_type_object(void *user, void *classHandle, ZsilValue *out) {
    (void)user;
    if (!classHandle || !out) return ZSIL_ERR_ARG;
    memset(out, 0, sizeof(*out));
    for (ZsilClass *c = gCtx.vm ? gCtx.vm->classes : NULL; c; c = c->next) {
        if (c->kind == ZSIL_CLASS_HOST && c->hostHandle == classHandle) {
            out->kind = ZSIL_V_TYPEHANDLE;
            out->v.p = c;
            out->size = 8;
            return ZSIL_OK;
        }
    }
    void *typeObj = [IL2CppBridge reflectionTypeForClass:classHandle];
    hs_set_host(out, typeObj);
    return ZSIL_OK;
}

static ZsilStatus hs_new_array(void *user, void *arrayClassHandle, uint32_t length, ZsilValue *out) {
    (void)user;
    if (!arrayClassHandle || !out) return ZSIL_ERR_ARG;
    void *arr = [IL2CppBridge newArrayForClass:arrayClassHandle length:length];
    if (!arr) return ZSIL_ERR_MEMORY;
    hs_set_host(out, arr);
    return ZSIL_OK;
}

static ZsilStatus hs_array_length(void *user, const ZsilValue *array, uint32_t *outLength) {
    (void)user;
    if (!array || !outLength) return ZSIL_ERR_ARG;
    if (array->kind != ZSIL_V_HOST || !array->v.p) return ZSIL_ERR_FORMAT;
    *outLength = [IL2CppBridge lengthOfArray:array->v.p];
    return ZSIL_OK;
}

static ZsilStatus hs_array_element_address(void *user, const ZsilValue *array, uint32_t index, void **outAddress) {
    (void)user;
    if (!array || !outAddress) return ZSIL_ERR_ARG;
    if (array->kind != ZSIL_V_HOST || !array->v.p) return ZSIL_ERR_FORMAT;
    void *arrCls = [IL2CppBridge classOfInstance:array->v.p];
    void *elemCls = arrCls ? [IL2CppBridge elementClassOfArrayClass:arrCls] : NULL;
    uint32_t size = elemCls ? [IL2CppBridge valueSizeOfClass:elemCls] : 0;
    if (index >= [IL2CppBridge lengthOfArray:array->v.p]) return ZSIL_ERR_ARG;
    *outAddress = [IL2CppBridge elementAddressOfArray:array->v.p index:index elementSize:size];
    return *outAddress ? ZSIL_OK : ZSIL_ERR_FORMAT;
}

static ZsilStatus hs_string_new(void *user, const uint16_t *chars, uint32_t length, ZsilValue *out) {
    (void)user;
    if (!out) return ZSIL_ERR_ARG;
    void *str = [IL2CppBridge il2CppStringFromUTF16:chars length:length];
    if (!str) return ZSIL_ERR_MEMORY;
    hs_set_host(out, str);
    return ZSIL_OK;
}

static uint32_t hs_string_length(void *user, void *obj) {
    (void)user;
    return obj ? [IL2CppBridge lengthOfIl2CppString:obj] : 0;
}

static const uint16_t *hs_string_chars(void *user, void *obj) {
    (void)user;
    if (!obj) return NULL;
    return [IL2CppBridge stringCharsOfIl2CppString:obj];
}

static const char *hs_class_name(void *user, void *classHandle) {
    (void)user;
    if (!classHandle) return NULL;
    static char nameBuf[256];
    const char *name = [IL2CppBridge nameOfClass:classHandle];
    if (!name) return NULL;
    strncpy(nameBuf, name, sizeof(nameBuf) - 1);
    nameBuf[sizeof(nameBuf) - 1] = 0;
    return nameBuf;
}

static void hs_log(void *user, int level, const char *message) {
    (void)user;
    ZLog(@"[Zsil:%d] %s", level, message ? message : "");
}

static void hs_plugin_log(int level, const char *message) {
    (void)level;
    ZLog(@"[LetheInterp] %s", message ? message : "");
}

static NSString *gLastBepInExPath;

static const char *hs_bepinex_path(const char *property) {
    if (!property) return NULL;
    NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    if (!support) support = NSTemporaryDirectory();
    NSString *value = nil;
    if (strcmp(property, "PluginPath") == 0) value = support;
    else if (strcmp(property, "ConfigPath") == 0) value = [support stringByAppendingPathComponent:@"ZSLethe/Config"];
    else if (strcmp(property, "CachePath") == 0) value = [support stringByAppendingPathComponent:@"ZSLethe/Cache"];
    else if (strcmp(property, "GameRootPath") == 0) value = NSBundle.mainBundle.bundlePath;
    else if (strcmp(property, "ProcessPath") == 0) value = NSBundle.mainBundle.executablePath;
    else if (strcmp(property, "ManagedPath") == 0) value = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Data/Managed"];
    else if (strcmp(property, "BepInExRootPath") == 0) value = support;
    gLastBepInExPath = value;
    return value ? value.UTF8String : NULL;
}

static ZsilStatus hs_find_method(void *user, void *classHandle, const char *name, int paramCount, void **outHandle) {
    (void)user;
    if (!classHandle || !name || !outHandle) return ZSIL_ERR_ARG;
    *outHandle = [IL2CppBridge methodInClass:classHandle name:name paramCount:paramCount];
    return *outHandle ? ZSIL_OK : ZSIL_ERR_NOT_FOUND;
}

static ZsilStatus hs_describe_method(void *user, void *methodHandle, ZsilHostMethodInfo *outInfo) {
    (void)user;
    if (!methodHandle || !outInfo) return ZSIL_ERR_ARG;
    memset(outInfo, 0, sizeof(*outInfo));
    uint32_t flags = [IL2CppBridge flagsOfMethod:methodHandle];
    outInfo->hasThis = (flags & 0x0010) == 0 ? 1 : 0;
    int pc = (int)[IL2CppBridge paramCountOfMethod:methodHandle];
    if (pc > 24) return ZSIL_ERR_UNSUPPORTED;
    outInfo->paramCount = pc;
    const void *retType = [IL2CppBridge returnTypeForMethod:methodHandle];
    outInfo->returnEt = retType ? (uint8_t)[IL2CppBridge typeEnumOfType:retType] : 0x01;
    for (int i = 0; i < pc; i++) {
        const void *pt = [IL2CppBridge paramTypeForMethod:methodHandle index:(uint32_t)i];
        if (!pt) return ZSIL_ERR_FORMAT;
        int32_t et = [IL2CppBridge typeEnumOfType:pt];
        BOOL byref = [IL2CppBridge isByRefType:pt];
        if (et == 0x10 || et == 0x0F) {
            const void *elem = [IL2CppBridge elementTypeOfType:pt];
            et = elem ? [IL2CppBridge typeEnumOfType:elem] : 0x1C;
            byref = YES;
        }
        outInfo->params[i].et = (uint8_t)et;
        outInfo->params[i].byref = byref ? 1 : 0;
        outInfo->params[i].name = [IL2CppBridge nameOfParamOfMethod:methodHandle index:(uint32_t)i];
    }
    return ZSIL_OK;
}

static int hs_patch_vtable(void *user, void *baseClassHandle, void *methodHandle, void *replacement, void **outOriginal) {
    (void)user;
    if (!baseClassHandle || !methodHandle || !replacement) return 0;
    int patched = [IL2CppBridge patchVtableOfClass:baseClassHandle method:methodHandle replacement:replacement];
    if (patched > 0 && outOriginal) *outOriginal = [IL2CppBridge nativeFunctionPointerForMethod:methodHandle];
    return patched;
}

BOOL ZsilInstallIl2CppHost(ZsilVm *vm) {
    if (!vm) return NO;
    if (![IL2CppBridge resolveSymbols]) {
        ZLog(@"[LetheInterp] IL2CPP host unavailable: il2cpp symbol resolution failed");
        return NO;
    }
    gCtx.vm = vm;
    ZsilHost host;
    memset(&host, 0, sizeof(host));
    host.user = &gCtx;
    host.log = hs_log;
    host.resolve_type = hs_resolve_type;
    host.inflate_type = hs_inflate_type;
    host.resolve_array_class = hs_resolve_array_class;
    host.host_class_info = hs_class_info;
    host.class_is_assignable = hs_class_is_assignable;
    host.resolve_field = hs_resolve_field;
    host.field_is_static = hs_field_is_static;
    host.field_get = hs_field_get;
    host.field_set = hs_field_set;
    host.resolve_method = hs_resolve_method;
    host.invoke_method = hs_invoke_method;
    host.new_object = hs_new_object;
    host.object_class = hs_object_class;
    host.box = hs_box;
    host.unbox = hs_unbox;
    host.type_object = hs_type_object;
    host.new_array = hs_new_array;
    host.array_length = hs_array_length;
    host.array_element_address = hs_array_element_address;
    host.string_new = hs_string_new;
    host.string_length = hs_string_length;
    host.string_chars = hs_string_chars;
    host.class_name = hs_class_name;
    host.find_method = hs_find_method;
    host.describe_method = hs_describe_method;
    host.patch_vtable = hs_patch_vtable;
    vm->host = host;
    vm->hasHost = 1;
    zsil_shims_set_logger(hs_plugin_log);
    zsil_shims_set_path_resolver(hs_bepinex_path);
    ZLog(@"[LetheInterp] IL2CPP host installed");
    return YES;
}
