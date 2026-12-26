#include "zsil_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint16_t zsil_rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

uint32_t zsil_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint64_t zsil_rd64(const uint8_t *p) {
    return (uint64_t)zsil_rd32(p) | ((uint64_t)zsil_rd32(p + 4) << 32);
}

float zsil_rdfloat(const uint8_t *p) {
    uint32_t bits = zsil_rd32(p);
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

double zsil_rddouble(const uint8_t *p) {
    uint64_t bits = zsil_rd64(p);
    double d;
    memcpy(&d, &bits, sizeof(d));
    return d;
}

void zsil_wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

void zsil_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void zsil_wr64(uint8_t *p, uint64_t v) {
    zsil_wr32(p, (uint32_t)v);
    zsil_wr32(p + 4, (uint32_t)(v >> 32));
}

void zsil_wrfloat(uint8_t *p, float v) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof(bits));
    zsil_wr32(p, bits);
}

void zsil_wrdouble(uint8_t *p, double v) {
    uint64_t bits;
    memcpy(&bits, &v, sizeof(bits));
    zsil_wr64(p, bits);
}

void zsil_set_error(ZsilVm *vm, const char *fmt, ...) {
    if (!vm) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(vm->error, sizeof(vm->error), fmt, ap);
    va_end(ap);
}

void zsil_log(ZsilVm *vm, int level, const char *fmt, ...) {
    if (!vm || !vm->host.log) return;
    char buffer[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);
    vm->host.log(vm->host.user, level, buffer);
}

void *zsil_arena_alloc(ZsilVm *vm, size_t size) {
    if (!vm || size == 0) return NULL;
    size = (size + 15u) & ~(size_t)15u;
    ZsilArenaBlock *block = vm->arena;
    if (!block || block->used + size > block->cap) {
        size_t cap = size > 65536 ? size : 65536;
        block = (ZsilArenaBlock *)calloc(1, sizeof(ZsilArenaBlock) + cap);
        if (!block) return NULL;
        block->cap = cap;
        block->next = vm->arena;
        vm->arena = block;
    }
    void *p = block->data + block->used;
    block->used += size;
    memset(p, 0, size);
    return p;
}

char *zsil_arena_strdup(ZsilVm *vm, const char *text) {
    if (!text) return NULL;
    size_t len = strlen(text);
    char *copy = (char *)zsil_arena_alloc(vm, len + 1);
    if (copy) memcpy(copy, text, len + 1);
    return copy;
}

char *zsil_arena_strndup(ZsilVm *vm, const char *text, size_t len) {
    if (!text) return NULL;
    char *copy = (char *)zsil_arena_alloc(vm, len + 1);
    if (copy) {
        memcpy(copy, text, len);
        copy[len] = 0;
    }
    return copy;
}

static ZsilType *new_type(ZsilVm *vm, uint8_t et) {
    ZsilType *t = (ZsilType *)zsil_arena_alloc(vm, sizeof(ZsilType));
    if (t) t->et = et;
    return t;
}

static ZsilStatus parse_type_inner(ZsilVm *vm, ZsilSig *sig, ZsilType **outType, int depth);

static ZsilStatus skip_method_sig(ZsilVm *vm, ZsilSig *sig) {
    uint8_t cc = zsil_sig_u8(sig);
    if (cc & 0x10) (void)zsil_sig_compressed(sig);
    uint32_t count = zsil_sig_compressed(sig);
    if (zsil_parse_type(vm, sig, NULL) != ZSIL_OK) return ZSIL_ERR_FORMAT;
    for (uint32_t i = 0; i < count; i++) {
        if (zsil_parse_type(vm, sig, NULL) != ZSIL_OK) return ZSIL_ERR_FORMAT;
    }
    return sig->error ? ZSIL_ERR_FORMAT : ZSIL_OK;
}

ZsilStatus zsil_parse_type(ZsilVm *vm, ZsilSig *sig, ZsilType **outType) {
    ZsilType *t = NULL;
    ZsilStatus status = parse_type_inner(vm, sig, &t, 0);
    if (status == ZSIL_OK && outType) *outType = t;
    return status;
}

static ZsilStatus parse_type_inner(ZsilVm *vm, ZsilSig *sig, ZsilType **outType, int depth) {
    if (!sig || depth > 32) return ZSIL_ERR_FORMAT;
    ZsilType *t = NULL;
    for (;;) {
        if (sig->error || sig->pos >= sig->size) return ZSIL_ERR_FORMAT;
        uint8_t et = sig->data[sig->pos];
        if (et == 0x1F || et == 0x20) {
            sig->pos++;
            if (sig->size - sig->pos < 4) {
                sig->error = true;
                return ZSIL_ERR_FORMAT;
            }
            sig->pos += 4;
            continue;
        }
        if (et == 0x45) {
            sig->pos++;
            continue;
        }
        break;
    }
    uint8_t et = zsil_sig_u8(sig);
    if (sig->error) return ZSIL_ERR_FORMAT;
    switch (et) {
        case 0x01:
        case 0x02:
        case 0x03:
        case 0x04:
        case 0x05:
        case 0x06:
        case 0x07:
        case 0x08:
        case 0x09:
        case 0x0A:
        case 0x0B:
        case 0x0C:
        case 0x0D:
        case 0x0E:
        case 0x16:
        case 0x18:
        case 0x19:
        case 0x1C:
            t = new_type(vm, et);
            break;
        case 0x0F:
        case 0x10:
        case 0x1D: {
            t = new_type(vm, et);
            if (!t) return ZSIL_ERR_MEMORY;
            ZsilType *elem = NULL;
            ZsilStatus st = parse_type_inner(vm, sig, &elem, depth + 1);
            if (st != ZSIL_OK) return st;
            t->elem = elem;
            break;
        }
        case 0x11:
        case 0x12:
            t = new_type(vm, et);
            if (!t) return ZSIL_ERR_MEMORY;
            t->token = zsil_sig_token(sig);
            break;
        case 0x13:
        case 0x1E:
            t = new_type(vm, et);
            if (!t) return ZSIL_ERR_MEMORY;
            t->paramIndex = zsil_sig_compressed(sig);
            break;
        case 0x14: {
            t = new_type(vm, et);
            if (!t) return ZSIL_ERR_MEMORY;
            t->rank = zsil_sig_compressed(sig);
            uint32_t numSizes = zsil_sig_compressed(sig);
            t->sizeCount = numSizes;
            if (numSizes) {
                t->sizes = (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * numSizes);
                if (!t->sizes) return ZSIL_ERR_MEMORY;
                for (uint32_t i = 0; i < numSizes; i++) t->sizes[i] = zsil_sig_compressed(sig);
            }
            uint32_t numLo = zsil_sig_compressed(sig);
            if (numLo) {
                t->loBounds = (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * numLo);
                if (!t->loBounds) return ZSIL_ERR_MEMORY;
                for (uint32_t i = 0; i < numLo; i++) t->loBounds[i] = zsil_sig_compressed(sig);
            }
            ZsilType *elem = NULL;
            ZsilStatus st = parse_type_inner(vm, sig, &elem, depth + 1);
            if (st != ZSIL_OK) return st;
            t->elem = elem;
            break;
        }
        case ZSIL_RT_GENERICINST: {
            t = new_type(vm, ZSIL_RT_GENERICINST);
            if (!t) return ZSIL_ERR_MEMORY;
            uint8_t kind = zsil_sig_u8(sig);
            if (kind != 0x11 && kind != 0x12) return ZSIL_ERR_FORMAT;
            t->genericDef = new_type(vm, kind);
            if (!t->genericDef) return ZSIL_ERR_MEMORY;
            t->genericDef->token = zsil_sig_token(sig);
            t->argCount = zsil_sig_compressed(sig);
            if (t->argCount > 64) return ZSIL_ERR_FORMAT;
            if (t->argCount) {
                t->args = (ZsilType **)zsil_arena_alloc(vm, sizeof(ZsilType *) * t->argCount);
                if (!t->args) return ZSIL_ERR_MEMORY;
                for (uint32_t i = 0; i < t->argCount; i++) {
                    ZsilStatus st = parse_type_inner(vm, sig, &t->args[i], depth + 1);
                    if (st != ZSIL_OK) return st;
                }
            }
            break;
        }
        case 0x1B:
            t = new_type(vm, 0x1B);
            if (!t) return ZSIL_ERR_MEMORY;
            if (skip_method_sig(vm, sig) != ZSIL_OK) return ZSIL_ERR_FORMAT;
            break;
        case 0x21:
            t = new_type(vm, 0x18);
            break;
        default:
            return ZSIL_ERR_UNSUPPORTED;
    }
    if (!t) return ZSIL_ERR_MEMORY;
    if (sig->error) return ZSIL_ERR_FORMAT;
    *outType = t;
    return ZSIL_OK;
}

ZsilStatus zsil_parse_field_sig(ZsilVm *vm, ZsilBlob blob, ZsilType **outType) {
    ZsilSig sig;
    zsil_sig_init(&sig, blob);
    uint8_t cc = zsil_sig_u8(&sig);
    if (cc != 0x06) return ZSIL_ERR_FORMAT;
    return zsil_parse_type(vm, &sig, outType);
}

ZsilStatus zsil_parse_method_sig(ZsilVm *vm, ZsilBlob blob, ZsilType **outReturn, ZsilType ***outParams, int *outParamCount, int *outHasThis, int *outGenericArity) {
    ZsilSig sig;
    zsil_sig_init(&sig, blob);
    uint8_t cc = zsil_sig_u8(&sig);
    if (sig.error) return ZSIL_ERR_FORMAT;
    int hasThis = (cc & 0x20) != 0;
    int genericArity = 0;
    if (cc & 0x10) genericArity = (int)zsil_sig_compressed(&sig);
    uint32_t count = zsil_sig_compressed(&sig);
    if (sig.error || count > 256) return ZSIL_ERR_FORMAT;
    ZsilType *ret = NULL;
    ZsilStatus st = zsil_parse_type(vm, &sig, &ret);
    if (st != ZSIL_OK) return st;
    ZsilType **params = NULL;
    if (count) {
        params = (ZsilType **)zsil_arena_alloc(vm, sizeof(ZsilType *) * count);
        if (!params) return ZSIL_ERR_MEMORY;
        for (uint32_t i = 0; i < count; i++) {
            for (;;) {
                if (sig.pos >= sig.size) return ZSIL_ERR_FORMAT;
                if (sig.data[sig.pos] == 0x41) {
                    sig.pos++;
                    continue;
                }
                break;
            }
            st = zsil_parse_type(vm, &sig, &params[i]);
            if (st != ZSIL_OK) return st;
        }
    }
    if (outReturn) *outReturn = ret;
    if (outParams) *outParams = params;
    if (outParamCount) *outParamCount = (int)count;
    if (outHasThis) *outHasThis = hasThis;
    if (outGenericArity) *outGenericArity = genericArity;
    return ZSIL_OK;
}

ZsilStatus zsil_parse_local_sig(ZsilVm *vm, ZsilBlob blob, ZsilType ***outTypes, int *outCount) {
    ZsilSig sig;
    zsil_sig_init(&sig, blob);
    uint8_t cc = zsil_sig_u8(&sig);
    if (cc != 0x07) return ZSIL_ERR_FORMAT;
    uint32_t count = zsil_sig_compressed(&sig);
    if (sig.error || count > 4096) return ZSIL_ERR_FORMAT;
    ZsilType **types = NULL;
    if (count) {
        types = (ZsilType **)zsil_arena_alloc(vm, sizeof(ZsilType *) * count);
        if (!types) return ZSIL_ERR_MEMORY;
        for (uint32_t i = 0; i < count; i++) {
            ZsilStatus st = zsil_parse_type(vm, &sig, &types[i]);
            if (st != ZSIL_OK) return st;
        }
    }
    *outTypes = types;
    *outCount = (int)count;
    return ZSIL_OK;
}

ZsilRtType *zsil_rt_intern(ZsilVm *vm, uint8_t kind, ZsilClass *cls, ZsilRtType *elem, uint32_t paramIndex) {
    for (ZsilRtType *rt = vm->rtTypes; rt; rt = rt->next) {
        if (rt->kind == kind && rt->cls == cls && rt->elem == elem && rt->paramIndex == paramIndex) return rt;
    }
    ZsilRtType *rt = (ZsilRtType *)zsil_arena_alloc(vm, sizeof(ZsilRtType));
    if (!rt) return NULL;
    rt->kind = kind;
    rt->cls = cls;
    rt->elem = elem;
    rt->paramIndex = paramIndex;
    rt->size = 8;
    if (kind == 0x01) rt->size = 0;
    else if (kind == 0x02 || kind == 0x04 || kind == 0x05) rt->size = 1;
    else if (kind == 0x03 || kind == 0x06 || kind == 0x07) rt->size = 2;
    else if (kind == 0x08 || kind == 0x09 || kind == 0x0C) rt->size = 4;
    else if (kind == 0x0A || kind == 0x0B || kind == 0x0D) rt->size = 8;
    else if (kind == 0x0E || kind == 0x1C || kind == 0x12 || kind == 0x14 || kind == 0x1D || kind == 0x0F || kind == 0x10 || kind == 0x1B) rt->size = 8;
    rt->next = vm->rtTypes;
    vm->rtTypes = rt;
    return rt;
}

ZsilRtType *zsil_rt_primitive(ZsilVm *vm, uint8_t et) {
    return zsil_rt_intern(vm, et, NULL, NULL, 0);
}

ZsilRtType *zsil_rt_byref(ZsilVm *vm, ZsilRtType *target) {
    return zsil_rt_intern(vm, ZSIL_RT_BYREF, NULL, target, 0);
}

int zsil_rt_is_void(const ZsilRtType *rt) {
    return !rt || rt->kind == 0x01;
}

int zsil_rt_is_ref(const ZsilRtType *rt) {
    if (!rt) return 0;
    switch (rt->kind) {
        case 0x0E: case 0x1C: case 0x12: case 0x14: case 0x1D: return 1;
        default: return 0;
    }
}

int zsil_rt_is_host_value(const ZsilVm *vm, const ZsilRtType *rt) {
    if (!vm || !vm->hasHost || !rt) return 0;
    switch (rt->kind) {
        case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:
        case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
        case 0x0E: case 0x0F: case 0x18: case 0x19: case 0x1B: case 0x1C:
            return 1;
        case 0x12: case 0x14: case 0x1D:
            return rt->cls && rt->cls->kind == ZSIL_CLASS_HOST;
        case ZSIL_RT_VALUETYPE:
            return rt->cls && rt->cls->kind == ZSIL_CLASS_HOST;
        default:
            return 0;
    }
}

int zsil_rt_value_kind(const ZsilVm *vm, const ZsilRtType *rt) {
    if (!rt) return ZSIL_V_I4;
    switch (rt->kind) {
        case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09:
            return ZSIL_V_I4;
        case 0x0A: case 0x0B: case 0x18: case 0x19: case 0x0F:
            return ZSIL_V_I8;
        case 0x0C: return ZSIL_V_R4;
        case 0x0D: return ZSIL_V_R8;
        case 0x1B: return ZSIL_V_FNPTR;
        case ZSIL_RT_BYREF: return ZSIL_V_BYREF;
        case ZSIL_RT_VALUETYPE: return ZSIL_V_VT;
        case 0x0E: case 0x1C: case 0x12: case 0x14: case 0x1D:
            return zsil_rt_is_host_value(vm, rt) ? ZSIL_V_HOST : ZSIL_V_OBJ;
        default:
            return ZSIL_V_I8;
    }
}

uint32_t zsil_rt_storage_size(ZsilRtType *rt) {
    if (!rt) return 8;
    if (rt->kind == ZSIL_RT_VALUETYPE) return rt->size;
    if (zsil_rt_is_ref(rt) || rt->kind == ZSIL_RT_BYREF || rt->kind == 0x0F || rt->kind == 0x1B) return 8;
    return rt->size ? rt->size : 8;
}

uint8_t zsil_builtin_prim_et(ZsilBuiltinId id) {
    switch (id) {
        case ZSIL_BUILTIN_BOOLEAN: return 0x02;
        case ZSIL_BUILTIN_CHAR: return 0x03;
        case ZSIL_BUILTIN_SBYTE: return 0x04;
        case ZSIL_BUILTIN_BYTE: return 0x05;
        case ZSIL_BUILTIN_INT16: return 0x06;
        case ZSIL_BUILTIN_UINT16: return 0x07;
        case ZSIL_BUILTIN_INT32: return 0x08;
        case ZSIL_BUILTIN_UINT32: return 0x09;
        case ZSIL_BUILTIN_INT64: return 0x0A;
        case ZSIL_BUILTIN_UINT64: return 0x0B;
        case ZSIL_BUILTIN_SINGLE: return 0x0C;
        case ZSIL_BUILTIN_DOUBLE: return 0x0D;
        case ZSIL_BUILTIN_INTPTR: return 0x18;
        case ZSIL_BUILTIN_UINTPTR: return 0x19;
        default: return 0;
    }
}

ZsilRtType *zsil_rt_szarray(ZsilVm *vm, ZsilRtType *elem) {
    ZsilRtType *existing = NULL;
    for (ZsilRtType *rt = vm->rtTypes; rt; rt = rt->next) {
        if (rt->kind == 0x1D && rt->elem == elem) return rt;
    }
    ZsilClass *arrayCls = NULL;
    ZsilRtType *arrRt = NULL;
    if (!vm->hasHost || !zsil_rt_is_host_value(vm, elem)) {
        arrayCls = zsil_array_class(vm, elem, 1, &arrRt);
        if (arrayCls) return arrRt;
        return NULL;
    }
    void *elemHandle = NULL;
    if (!zsil_rt_host_class_for_arg(vm, elem, &elemHandle)) return NULL;
    void *arrayHandle = NULL;
    if (vm->host.resolve_array_class && vm->host.resolve_array_class(vm->host.user, elemHandle, 1, &arrayHandle) == ZSIL_OK && arrayHandle) {
        ZsilClass *hostArray = zsil_intern_host_class(vm, arrayHandle);
        if (hostArray) {
            hostArray->isArray = 1;
            hostArray->isHostArray = 1;
            hostArray->arrayRank = 1;
            hostArray->arrayElem = elem;
            existing = zsil_rt_intern(vm, 0x1D, hostArray, elem, 0);
            return existing;
        }
    }
    (void)arrayCls;
    (void)arrRt;
    return NULL;
}

static ZsilClass *class_canonical(ZsilVm *vm, ZsilBuiltinId id, const char *ns, const char *name) {
    return zsil_canonical_class(vm, id, ns, name);
}

static ZsilClass *fallback_builtin_class(ZsilVm *vm, const char *namespaze, const char *name) {
    const char *ns = namespaze ? namespaze : "";
    for (ZsilClass *c = vm->classes; c; c = c->next) {
        if (c->kind == ZSIL_CLASS_BUILTIN && c->builtinId == 0 && c->typeName && c->typeNamespace &&
            strcmp(c->typeName, name) == 0 && strcmp(c->typeNamespace, ns) == 0) {
            return c;
        }
    }
    ZsilClass *cls = (ZsilClass *)zsil_arena_alloc(vm, sizeof(ZsilClass));
    if (!cls) return NULL;
    cls->vm = vm;
    cls->kind = ZSIL_CLASS_BUILTIN;
    cls->builtinId = 0;
    cls->typeName = zsil_arena_strdup(vm, name);
    cls->typeNamespace = zsil_arena_strdup(vm, ns);
    size_t nlen = strlen(ns), tlen = strlen(name);
    char *full = (char *)zsil_arena_alloc(vm, nlen + tlen + 2);
    if (full) {
        if (nlen) {
            memcpy(full, ns, nlen);
            full[nlen] = '.';
            memcpy(full + nlen + 1, name, tlen + 1);
        } else {
            memcpy(full, name, tlen + 1);
        }
        cls->fullName = full;
    } else {
        cls->fullName = cls->typeName;
    }
    cls->flags = 0x100001;
    cls->infoState = 2;
    cls->layoutState = 2;
    cls->methodsLoaded = 1;
    cls->interfacesLoaded = 1;
    zsil_class_register(vm, cls);
    int isExc = tlen >= 9 && strcmp(name + tlen - 9, "Exception") == 0;
    cls->parent = isExc ? class_canonical(vm, ZSIL_BUILTIN_EXCEPTION, "System", "Exception")
                        : class_canonical(vm, ZSIL_BUILTIN_OBJECT, "System", "Object");
    return cls;
}

ZsilClass *zsil_find_external_class(ZsilVm *vm, const char *assembly, const char *namespaze, const char *name, ZsilStatus *outStatus) {
    if (!vm || !name) return NULL;
    if (vm->hasHost && vm->host.resolve_type) {
        ZsilHostTypeName hn;
        hn.assembly = assembly ? assembly : "";
        hn.namespaze = namespaze ? namespaze : "";
        hn.name = name;
        hn.enclosingHostClass = NULL;
        void *handle = NULL;
        ZsilStatus st = vm->host.resolve_type(vm->host.user, &hn, &handle);
        if (st == ZSIL_OK && handle) {
            if (outStatus) *outStatus = ZSIL_OK;
            return zsil_intern_host_class(vm, handle);
        }
    }
    if (namespaze && strcmp(namespaze, "System") == 0) {
        ZsilClass *cls = NULL;
        if (strcmp(name, "Object") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_OBJECT, "System", "Object");
        else if (strcmp(name, "ValueType") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_VALUE_TYPE, "System", "ValueType");
        else if (strcmp(name, "Enum") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_ENUM, "System", "Enum");
        else if (strcmp(name, "String") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_STRING, "System", "String");
        else if (strcmp(name, "Array") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_ARRAY, "System", "Array");
        else if (strcmp(name, "Delegate") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_DELEGATE, "System", "Delegate");
        else if (strcmp(name, "MulticastDelegate") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_MULTICAST_DELEGATE, "System", "MulticastDelegate");
        else if (strcmp(name, "Type") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_TYPE, "System", "Type");
        else if (strcmp(name, "RuntimeTypeHandle") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE, "System", "RuntimeTypeHandle");
        else if (strcmp(name, "Exception") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_EXCEPTION, "System", "Exception");
        else if (strcmp(name, "SystemException") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_SYSTEM_EXCEPTION, "System", "SystemException");
        else if (strcmp(name, "Attribute") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_ATTRIBUTE, "System", "Attribute");
        else if (strcmp(name, "Boolean") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_BOOLEAN, "System", "Boolean");
        else if (strcmp(name, "Char") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_CHAR, "System", "Char");
        else if (strcmp(name, "SByte") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_SBYTE, "System", "SByte");
        else if (strcmp(name, "Byte") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_BYTE, "System", "Byte");
        else if (strcmp(name, "Int16") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_INT16, "System", "Int16");
        else if (strcmp(name, "UInt16") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_UINT16, "System", "UInt16");
        else if (strcmp(name, "Int32") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_INT32, "System", "Int32");
        else if (strcmp(name, "UInt32") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_UINT32, "System", "UInt32");
        else if (strcmp(name, "Int64") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_INT64, "System", "Int64");
        else if (strcmp(name, "UInt64") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_UINT64, "System", "UInt64");
        else if (strcmp(name, "Single") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_SINGLE, "System", "Single");
        else if (strcmp(name, "Double") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_DOUBLE, "System", "Double");
        else if (strcmp(name, "IntPtr") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_INTPTR, "System", "IntPtr");
        else if (strcmp(name, "UIntPtr") == 0) cls = class_canonical(vm, ZSIL_BUILTIN_UINTPTR, "System", "UIntPtr");
        if (!cls) {
            cls = fallback_builtin_class(vm, "System", name);
        }
        if (cls) {
            if (outStatus) *outStatus = ZSIL_OK;
            return cls;
        }
    }
    {
        ZsilClass *cls = fallback_builtin_class(vm, namespaze ? namespaze : "", name);
        if (cls) {
            if (outStatus) *outStatus = ZSIL_OK;
            return cls;
        }
    }
    if (outStatus) *outStatus = ZSIL_ERR_NOT_FOUND;
    return NULL;
}

ZsilClass *zsil_canonical_class(ZsilVm *vm, ZsilBuiltinId id, const char *namespaze, const char *name) {
    if (id > 0 && id < 32 && vm->builtin[id]) return vm->builtin[id];
    ZsilClass *cls = NULL;
    if (vm->hasHost && vm->host.resolve_type) {
        ZsilHostTypeName hn;
        hn.assembly = "mscorlib";
        hn.namespaze = namespaze;
        hn.name = name;
        hn.enclosingHostClass = NULL;
        void *handle = NULL;
        if (vm->host.resolve_type(vm->host.user, &hn, &handle) == ZSIL_OK && handle) {
            cls = zsil_intern_host_class(vm, handle);
        }
    }
    if (!cls) cls = zsil_builtin_class(vm, id);
    if (cls) {
        if (id > 0 && id < 32) {
            if (id == ZSIL_BUILTIN_OBJECT) { vm->objectClass = cls; cls->isValueType = 0; }
            else if (id == ZSIL_BUILTIN_VALUE_TYPE) vm->valueTypeClass = cls;
            else if (id == ZSIL_BUILTIN_ENUM) vm->enumClass = cls;
            else if (id == ZSIL_BUILTIN_STRING) vm->stringClass = cls;
            else if (id == ZSIL_BUILTIN_ARRAY) vm->arrayClass = cls;
            else if (id == ZSIL_BUILTIN_DELEGATE) vm->delegateClass = cls;
            else if (id == ZSIL_BUILTIN_MULTICAST_DELEGATE) vm->multicastDelegateClass = cls;
            else if (id == ZSIL_BUILTIN_TYPE) vm->typeClass = cls;
            else if (id == ZSIL_BUILTIN_EXCEPTION) vm->exceptionClass = cls;
            vm->builtin[id] = cls;
        }
    }
    return cls;
}

ZsilClass *zsil_rt_boxed_class(ZsilVm *vm, ZsilRtType *rt) {
    if (!rt) return NULL;
    if (rt->boxedClass) return rt->boxedClass;
    ZsilClass *cls = NULL;
    switch (rt->kind) {
        case 0x0E: cls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String"); break;
        case 0x1C: cls = zsil_canonical_class(vm, ZSIL_BUILTIN_OBJECT, "System", "Object"); break;
        case 0x12: cls = rt->cls; break;
        case ZSIL_RT_VALUETYPE: cls = rt->cls; break;
        case 0x02: cls = zsil_find_external_class(vm, "mscorlib", "System", "Boolean", NULL); break;
        case 0x03: cls = zsil_find_external_class(vm, "mscorlib", "System", "Char", NULL); break;
        case 0x04: cls = zsil_find_external_class(vm, "mscorlib", "System", "SByte", NULL); break;
        case 0x05: cls = zsil_find_external_class(vm, "mscorlib", "System", "Byte", NULL); break;
        case 0x06: cls = zsil_find_external_class(vm, "mscorlib", "System", "Int16", NULL); break;
        case 0x07: cls = zsil_find_external_class(vm, "mscorlib", "System", "UInt16", NULL); break;
        case 0x08: cls = zsil_find_external_class(vm, "mscorlib", "System", "Int32", NULL); break;
        case 0x09: cls = zsil_find_external_class(vm, "mscorlib", "System", "UInt32", NULL); break;
        case 0x0A: cls = zsil_find_external_class(vm, "mscorlib", "System", "Int64", NULL); break;
        case 0x0B: cls = zsil_find_external_class(vm, "mscorlib", "System", "UInt64", NULL); break;
        case 0x0C: cls = zsil_find_external_class(vm, "mscorlib", "System", "Single", NULL); break;
        case 0x0D: cls = zsil_find_external_class(vm, "mscorlib", "System", "Double", NULL); break;
        case 0x18: cls = zsil_find_external_class(vm, "mscorlib", "System", "IntPtr", NULL); break;
        case 0x19: cls = zsil_find_external_class(vm, "mscorlib", "System", "UIntPtr", NULL); break;
        default: break;
    }
    rt->boxedClass = cls;
    return cls;
}

ZsilClass *zsil_rt_host_class_for_arg(ZsilVm *vm, ZsilRtType *rt, void **outHandle) {
    ZsilClass *cls = NULL;
    if (rt->kind == 0x0F) {
        cls = zsil_find_external_class(vm, "mscorlib", "System", "IntPtr", NULL);
    } else if (rt->kind == 0x0E || rt->kind == 0x1C || rt->kind == 0x12 || rt->kind == 0x14 || rt->kind == 0x1D || rt->kind == ZSIL_RT_VALUETYPE || rt->kind == 0x1B) {
        cls = rt->cls ? rt->cls : zsil_rt_boxed_class(vm, rt);
    } else {
        cls = zsil_rt_boxed_class(vm, rt);
    }
    if (!cls || cls->kind != ZSIL_CLASS_HOST) return NULL;
    if (outHandle) *outHandle = cls->hostHandle;
    return cls;
}

ZsilRtType *zsil_rt_for_class(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return NULL;
    if (zsil_class_ensure_info(vm, cls) != ZSIL_OK) return NULL;
    ZsilBuiltinId primId = ZSIL_BUILTIN_NONE;
    if (cls->kind == ZSIL_CLASS_BUILTIN) {
        primId = (ZsilBuiltinId)cls->builtinId;
    } else {
        for (int id = 1; id < ZSIL_BUILTIN_COUNT; id++) {
            if (vm->builtin[id] == cls) { primId = (ZsilBuiltinId)id; break; }
        }
    }
    if (primId != ZSIL_BUILTIN_NONE) {
        uint8_t et = zsil_builtin_prim_et(primId);
        if (et) return zsil_rt_primitive(vm, et);
    }
    uint8_t kind = cls->isValueType ? ZSIL_RT_VALUETYPE : 0x12;
    if (cls->isEnum) kind = ZSIL_RT_VALUETYPE;
    ZsilClass *strCls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
    if (cls == strCls) kind = 0x0E;
    ZsilClass *objCls = zsil_canonical_class(vm, ZSIL_BUILTIN_OBJECT, "System", "Object");
    if (cls == objCls) kind = 0x1C;
    for (ZsilRtType *rt = vm->rtTypes; rt; rt = rt->next) {
        if (rt->kind == kind && rt->cls == cls) return rt;
    }
    uint32_t size = 8;
    if (cls->isValueType) {
        size = zsil_class_size(vm, cls);
        if (!size) size = 8;
    }
    ZsilRtType *rt = zsil_rt_intern(vm, kind, cls, NULL, 0);
    if (rt && cls->isValueType) rt->size = size;
    return rt;
}
