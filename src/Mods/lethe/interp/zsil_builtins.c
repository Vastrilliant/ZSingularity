#include "zsil_internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BI_HANDLED (*outHandled = 1)

typedef enum {
    BI_CAT_UNKNOWN = 0,
    BI_CAT_OBJECT,
    BI_CAT_STRING,
    BI_CAT_ARRAY,
    BI_CAT_TYPE,
    BI_CAT_EXCEPTION,
    BI_CAT_ENUM,
    BI_CAT_DELEGATE,
    BI_CAT_PRIM,
    BI_CAT_MATH,
    BI_CAT_CONVERT,
    BI_CAT_CONSOLE,
    BI_CAT_STRINGBUILDER,
    BI_CAT_LIST,
    BI_CAT_DICTIONARY,
    BI_CAT_RUNTIMETYPEHANDLE,
} BiCategory;

struct BiSbState;
static struct BiSbState *bi_sb_get(ZsilVm *vm, const ZsilValue *thisVal, int create);
static ZsilStatus bi_sb_to_string(ZsilVm *vm, struct BiSbState *sb, ZsilValue *out);

static ZsilStatus bi_ret_i4(ZsilValue *outRet, int32_t value) {
    if (!outRet) return ZSIL_OK;
    memset(outRet, 0, sizeof(*outRet));
    outRet->kind = ZSIL_V_I4;
    outRet->v.i = value;
    outRet->size = 4;
    return ZSIL_OK;
}

static ZsilStatus bi_ret_i8(ZsilValue *outRet, int64_t value) {
    if (!outRet) return ZSIL_OK;
    memset(outRet, 0, sizeof(*outRet));
    outRet->kind = ZSIL_V_I8;
    outRet->v.i = value;
    outRet->size = 8;
    return ZSIL_OK;
}

static ZsilStatus bi_ret_r4(ZsilValue *outRet, float value) {
    if (!outRet) return ZSIL_OK;
    memset(outRet, 0, sizeof(*outRet));
    outRet->kind = ZSIL_V_R4;
    outRet->v.f = value;
    outRet->size = 4;
    return ZSIL_OK;
}

static ZsilStatus bi_ret_r8(ZsilValue *outRet, double value) {
    if (!outRet) return ZSIL_OK;
    memset(outRet, 0, sizeof(*outRet));
    outRet->kind = ZSIL_V_R8;
    outRet->v.d = value;
    outRet->size = 8;
    return ZSIL_OK;
}

static ZsilStatus bi_ret_obj(ZsilValue *outRet, const ZsilValue *value) {
    if (!outRet) return ZSIL_OK;
    *outRet = *value;
    return ZSIL_OK;
}

static ZsilStatus bi_ret_null(ZsilValue *outRet) {
    if (!outRet) return ZSIL_OK;
    memset(outRet, 0, sizeof(*outRet));
    outRet->kind = ZSIL_V_OBJ;
    return ZSIL_OK;
}

static int bi_str_is_null(const ZsilValue *v) {
    return !v || zsil_is_null(v);
}

static uint32_t bi_str_len(ZsilVm *vm, const ZsilValue *v) {
    if (bi_str_is_null(v)) return 0;
    return zsil_string_length(vm, v);
}

static const uint16_t *bi_str_data(ZsilVm *vm, const ZsilValue *v) {
    if (bi_str_is_null(v)) return NULL;
    return zsil_string_chars(vm, v);
}

static int bi_is_string_value(ZsilVm *vm, const ZsilValue *v) {
    if (bi_str_is_null(v)) return 0;
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *o = (ZsilManagedObject *)v->v.p;
        if (o->kind == ZSIL_MOBJ_STRING) return 1;
        return o->cls && o->cls->builtinId == ZSIL_BUILTIN_STRING;
    }
    if (v->kind == ZSIL_V_HOST) {
        ZsilClass *cls = zsil_class_of_value(vm, v);
        if (!cls) return 0;
        if (cls->builtinId == ZSIL_BUILTIN_STRING) return 1;
        return cls->typeName && strcmp(cls->typeName, "String") == 0;
    }
    return 0;
}

static ZsilStatus bi_make_string_utf16(ZsilVm *vm, const uint16_t *chars, uint32_t len, ZsilValue *out) {
    return zsil_new_string_utf16(vm, chars, len, out);
}

static ZsilStatus bi_make_string_utf8(ZsilVm *vm, const char *text, ZsilValue *out) {
    return zsil_new_string_utf8(vm, text ? text : "", out);
}

static ZsilStatus bi_ret_string_utf8(ZsilVm *vm, ZsilValue *outRet, const char *text) {
    if (!outRet) return ZSIL_OK;
    return bi_make_string_utf8(vm, text, outRet);
}

static int bi_str_eq(ZsilVm *vm, const ZsilValue *a, const ZsilValue *b) {
    int an = bi_str_is_null(a), bn = bi_str_is_null(b);
    if (an && bn) return 1;
    if (an || bn) return 0;
    uint32_t alen = bi_str_len(vm, a), blen = bi_str_len(vm, b);
    if (alen != blen) return 0;
    const uint16_t *ac = bi_str_data(vm, a), *bc = bi_str_data(vm, b);
    if (!ac || !bc) return a->v.p == b->v.p;
    if (alen == 0) return 1;
    return memcmp(ac, bc, (size_t)alen * sizeof(uint16_t)) == 0;
}

static int bi_str_cmp(ZsilVm *vm, const ZsilValue *a, const ZsilValue *b) {
    int an = bi_str_is_null(a), bn = bi_str_is_null(b);
    if (an && bn) return 0;
    if (an) return -1;
    if (bn) return 1;
    uint32_t alen = bi_str_len(vm, a), blen = bi_str_len(vm, b);
    const uint16_t *ac = bi_str_data(vm, a), *bc = bi_str_data(vm, b);
    uint32_t n = alen < blen ? alen : blen;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t x = ac ? ac[i] : 0, y = bc ? bc[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    if (alen == blen) return 0;
    return alen < blen ? -1 : 1;
}

static uint32_t bi_str_hash(ZsilVm *vm, const ZsilValue *v) {
    if (bi_str_is_null(v)) return 0;
    uint32_t len = bi_str_len(vm, v);
    const uint16_t *c = bi_str_data(vm, v);
    if (!c) return 0;
    uint32_t h = 5381;
    for (uint32_t i = 0; i < len; i++) h = ((h << 5) + h) ^ (uint32_t)c[i];
    return h;
}

static uint8_t bi_prim_et_for_builtin(ZsilBuiltinId id) {
    return zsil_builtin_prim_et(id);
}

static ZsilBuiltinId bi_builtin_of_class(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return ZSIL_BUILTIN_NONE;
    if (cls->kind == ZSIL_CLASS_BUILTIN && cls->builtinId != 0) return cls->builtinId;
    if (vm) {
        for (int id = 1; id < ZSIL_BUILTIN_COUNT; id++) {
            if (vm->builtin[id] == cls) return (ZsilBuiltinId)id;
        }
    }
    return ZSIL_BUILTIN_NONE;
}

static ZsilRtType *bi_norm_rt(ZsilVm *vm, ZsilRtType *rt) {
    if (!rt) return NULL;
    if (rt->kind == ZSIL_RT_VALUETYPE && rt->cls && rt->cls->kind == ZSIL_CLASS_BUILTIN) {
        uint8_t et = bi_prim_et_for_builtin(rt->cls->builtinId);
        if (et) return zsil_rt_primitive(vm, et);
    }
    return rt;
}

static int bi_rt_is_ref(ZsilVm *vm, ZsilRtType *rt) {
    rt = bi_norm_rt(vm, rt);
    if (!rt) return 0;
    if (rt->kind == 0x0E || rt->kind == 0x12 || rt->kind == 0x1C || rt->kind == 0x1D || rt->kind == 0x14 || rt->kind == 0x0F || rt->kind == 0x1B) return 1;
    if (rt->kind == ZSIL_RT_VALUETYPE && rt->cls && !rt->cls->isValueType) return 1;
    return 0;
}

static int bi_class_is_exception(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return 0;
    if (cls->kind == ZSIL_CLASS_BUILTIN && (cls->builtinId == ZSIL_BUILTIN_EXCEPTION || cls->builtinId == ZSIL_BUILTIN_SYSTEM_EXCEPTION)) return 1;
    return zsil_class_is_subclass_of(vm, cls, "System", "Exception");
}

static BiCategory bi_category(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return BI_CAT_UNKNOWN;
    ZsilBuiltinId builtinId = bi_builtin_of_class(vm, cls);
    if (builtinId != ZSIL_BUILTIN_NONE) {
        switch (builtinId) {
            case ZSIL_BUILTIN_OBJECT: case ZSIL_BUILTIN_VALUE_TYPE: case ZSIL_BUILTIN_ATTRIBUTE: return BI_CAT_OBJECT;
            case ZSIL_BUILTIN_STRING: return BI_CAT_STRING;
            case ZSIL_BUILTIN_ARRAY: return BI_CAT_ARRAY;
            case ZSIL_BUILTIN_TYPE: return BI_CAT_TYPE;
            case ZSIL_BUILTIN_EXCEPTION: case ZSIL_BUILTIN_SYSTEM_EXCEPTION: return BI_CAT_EXCEPTION;
            case ZSIL_BUILTIN_ENUM: return BI_CAT_ENUM;
            case ZSIL_BUILTIN_DELEGATE: case ZSIL_BUILTIN_MULTICAST_DELEGATE: return BI_CAT_DELEGATE;
            case ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE: return BI_CAT_RUNTIMETYPEHANDLE;
            default:
                if (builtinId >= ZSIL_BUILTIN_BOOLEAN && builtinId <= ZSIL_BUILTIN_UINTPTR) return BI_CAT_PRIM;
                return BI_CAT_UNKNOWN;
        }
    }
    if (bi_class_is_exception(vm, cls)) return BI_CAT_EXCEPTION;
    if (cls->isEnum) return BI_CAT_ENUM;
    if (cls->isArray || cls->kind == ZSIL_CLASS_ARRAY) return BI_CAT_ARRAY;
    if (cls->isDelegate) return BI_CAT_DELEGATE;
    const char *ns = cls->typeNamespace ? cls->typeNamespace : "";
    const char *nm = cls->typeName ? cls->typeName : "";
    int sysNs = (ns[0] == 0 || strcmp(ns, "System") == 0);
    if (strcmp(nm, "Math") == 0 || strcmp(nm, "MathF") == 0) return BI_CAT_MATH;
    if (strcmp(nm, "Convert") == 0) return BI_CAT_CONVERT;
    if (strcmp(nm, "Console") == 0) return BI_CAT_CONSOLE;
    if (strcmp(nm, "StringBuilder") == 0) return BI_CAT_STRINGBUILDER;
    if (strcmp(nm, "List`1") == 0) return BI_CAT_LIST;
    if (strcmp(nm, "Dictionary`2") == 0) return BI_CAT_DICTIONARY;
    if (strcmp(nm, "Object") == 0 && sysNs) return BI_CAT_OBJECT;
    if (strcmp(nm, "String") == 0 && sysNs) return BI_CAT_STRING;
    if (strcmp(nm, "Array") == 0 && sysNs) return BI_CAT_ARRAY;
    if (strcmp(nm, "Type") == 0 && sysNs) return BI_CAT_TYPE;
    if ((strcmp(nm, "MemberInfo") == 0 || strcmp(nm, "RuntimeType") == 0) &&
        (sysNs || (strcmp(ns, "System.Reflection") == 0))) return BI_CAT_TYPE;
    if (strcmp(nm, "Enum") == 0 && sysNs) return BI_CAT_ENUM;
    return BI_CAT_UNKNOWN;
}

static int bi_this_is_null(const ZsilValue *thisVal) {
    return !thisVal || zsil_is_null(thisVal);
}

static ZsilStatus bi_throw_nre(ZsilVm *vm) {
    return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
}

static ZsilStatus bi_get_arg_rt(ZsilVm *vm, ZsilMethodInst *inst, int index, ZsilRtType **out) {
    *out = NULL;
    if (!inst || index < 0 || index >= inst->paramCount || !inst->paramTypes) return ZSIL_ERR_FORMAT;
    ZsilRtType *rt = inst->paramTypes[index];
    if (rt && rt->kind == ZSIL_RT_BYREF) rt = rt->elem ? rt->elem : NULL;
    *out = bi_norm_rt(vm, rt);
    return *out ? ZSIL_OK : ZSIL_ERR_FORMAT;
}

static int bi_param_is_szarray(ZsilVm *vm, ZsilMethodInst *inst, int index, ZsilRtType **outElem) {
    (void)vm;
    if (outElem) *outElem = NULL;
    if (!inst || index < 0 || index >= inst->paramCount || !inst->paramTypes) return 0;
    ZsilRtType *rt = inst->paramTypes[index];
    if (rt && rt->kind == ZSIL_RT_BYREF) rt = rt->elem;
    if (!rt || rt->kind != 0x1D) return 0;
    if (outElem) *outElem = rt->elem;
    return 1;
}

static ZsilStatus bi_number_to_string(ZsilVm *vm, const ZsilValue *v, char *buf, size_t cap) {
    (void)vm;
    switch (v->kind) {
        case ZSIL_V_I4:
            snprintf(buf, cap, "%d", (int32_t)v->v.i);
            return ZSIL_OK;
        case ZSIL_V_I8:
            snprintf(buf, cap, "%lld", (long long)v->v.i);
            return ZSIL_OK;
        case ZSIL_V_R4: {
            float f = v->v.f;
            if (isnan(f)) snprintf(buf, cap, "NaN");
            else if (isinf(f)) snprintf(buf, cap, f < 0 ? "-Infinity" : "Infinity");
            else snprintf(buf, cap, "%.7g", (double)f);
            return ZSIL_OK;
        }
        case ZSIL_V_R8: {
            double d = v->v.d;
            if (isnan(d)) snprintf(buf, cap, "NaN");
            else if (isinf(d)) snprintf(buf, cap, d < 0 ? "-Infinity" : "Infinity");
            else snprintf(buf, cap, "%.15g", d);
            return ZSIL_OK;
        }
        default:
            return ZSIL_ERR_UNSUPPORTED;
    }
}

static const char *bi_type_full_name(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return "System.Object";
    zsil_class_ensure_info(vm, cls);
    const char *full = cls->fullName;
    const char *ns = cls->typeNamespace ? cls->typeNamespace : "";
    if (full && full[0]) {
        if (full[0] == 'S' && strchr(full, '.') != NULL) return full;
        if (ns[0] == 0 || strchr(full, '.') != NULL || strchr(full, '/') != NULL) return full;
    }
    const char *nm = cls->typeName ? cls->typeName : "Object";
    size_t sl = strlen(ns), nl = strlen(nm);
    char *out = (char *)zsil_arena_alloc(vm, sl + nl + 2);
    if (!out) return full ? full : nm;
    if (sl) {
        memcpy(out, ns, sl);
        out[sl] = '.';
        memcpy(out + sl + 1, nm, nl + 1);
    } else {
        memcpy(out, nm, nl + 1);
    }
    return out;
}

static ZsilStatus bi_value_to_string(ZsilVm *vm, const ZsilValue *v, ZsilValue *out) {
    if (bi_str_is_null(v)) return bi_make_string_utf8(vm, "", out);
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)v->v.p;
        if (obj->kind == ZSIL_MOBJ_STRING) return zsil_new_string_utf16(vm, (const uint16_t *)obj->data, obj->length, out);
        if (obj->kind == ZSIL_MOBJ_TYPE) {
            ZsilTypeRecord *rec = (ZsilTypeRecord *)obj->data;
            return bi_make_string_utf8(vm, bi_type_full_name(vm, rec->cls), out);
        }
        if (obj->kind == ZSIL_MOBJ_EXCEPTION) return bi_make_string_utf8(vm, zsil_exception_message(v), out);
        if (obj->kind == ZSIL_MOBJ_OBJECT && obj->cls) {
            ZsilBuiltinId id = bi_builtin_of_class(vm, obj->cls);
            uint8_t et = bi_prim_et_for_builtin(id);
            if (et) {
                ZsilRtType *rt = zsil_rt_primitive(vm, et);
                ZsilValue inner;
                if (zsil_value_from_address(vm, rt, obj->data, &inner) == ZSIL_OK) {
                    if (et == 0x02) return bi_make_string_utf8(vm, inner.v.i ? "True" : "False", out);
                    char buf[96];
                    if (bi_number_to_string(vm, &inner, buf, sizeof(buf)) == ZSIL_OK) return bi_make_string_utf8(vm, buf, out);
                }
            }
            return bi_make_string_utf8(vm, bi_type_full_name(vm, obj->cls), out);
        }
    }
    if (v->kind == ZSIL_V_HOST) {
        if (bi_is_string_value(vm, v)) {
            return zsil_new_string_utf16(vm, bi_str_data(vm, v), bi_str_len(vm, v), out);
        }
        ZsilClass *cls = zsil_class_of_value(vm, v);
        if (cls) return bi_make_string_utf8(vm, bi_type_full_name(vm, cls), out);
        return bi_make_string_utf8(vm, "System.Object", out);
    }
    if (v->kind == ZSIL_V_BYREF || v->kind == ZSIL_V_VT) {
        ZsilClass *cls = zsil_class_of_value(vm, v);
        if (cls) return bi_make_string_utf8(vm, bi_type_full_name(vm, cls), out);
        return bi_make_string_utf8(vm, "", out);
    }
    if (v->kind == ZSIL_V_TYPEHANDLE) {
        return bi_make_string_utf8(vm, bi_type_full_name(vm, (ZsilClass *)v->v.p), out);
    }
    if (v->kind == ZSIL_V_FNPTR) return bi_make_string_utf8(vm, "System.IntPtr", out);
    char buf[128];
    if (bi_number_to_string(vm, v, buf, sizeof(buf)) == ZSIL_OK) return bi_make_string_utf8(vm, buf, out);
    return bi_make_string_utf8(vm, "", out);
}

static int bi_values_equal(ZsilVm *vm, const ZsilValue *a, const ZsilValue *b) {
    int an = zsil_is_null(a), bn = zsil_is_null(b);
    if (an && bn) return 1;
    if (an || bn) return 0;
    ZsilClass *sa = zsil_class_of_value(vm, a), *sb = zsil_class_of_value(vm, b);
    ZsilClass *strCls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
    if ((sa && sa == strCls) || (sb && sb == strCls)) return bi_str_eq(vm, a, b);
    if (sa && sb && sa == sb && a->kind == ZSIL_V_OBJ && a->v.p && b->kind == ZSIL_V_OBJ && b->v.p) {
        ZsilManagedObject *oa = (ZsilManagedObject *)a->v.p, *ob = (ZsilManagedObject *)b->v.p;
        if (oa->kind == ZSIL_MOBJ_TYPE && ob->kind == ZSIL_MOBJ_TYPE) {
            return ((ZsilTypeRecord *)oa->data)->cls == ((ZsilTypeRecord *)ob->data)->cls;
        }
        if (oa->kind == ZSIL_MOBJ_OBJECT && ob->kind == ZSIL_MOBJ_OBJECT) {
            ZsilBuiltinId id = bi_builtin_of_class(vm, oa->cls);
            uint8_t et = bi_prim_et_for_builtin(id);
            if (et) {
                ZsilRtType *rt = zsil_rt_primitive(vm, et);
                ZsilValue va, vb;
                if (zsil_value_from_address(vm, rt, oa->data, &va) == ZSIL_OK &&
                    zsil_value_from_address(vm, rt, ob->data, &vb) == ZSIL_OK) {
                    if (et >= 0x0C && et <= 0x0D) return zsil_value_as_double(&va) == zsil_value_as_double(&vb);
                    return zsil_value_as_i64(&va) == zsil_value_as_i64(&vb);
                }
            }
        }
    }
    if (a->kind == b->kind && (a->kind == ZSIL_V_I4 || a->kind == ZSIL_V_I8)) return a->v.i == b->v.i;
    if ((a->kind == ZSIL_V_R4 || a->kind == ZSIL_V_R8) && (b->kind == ZSIL_V_R4 || b->kind == ZSIL_V_R8)) return zsil_value_as_double(a) == zsil_value_as_double(b);
    if (a->kind == ZSIL_V_HOST && b->kind == ZSIL_V_HOST && vm->hasHost && vm->host.string_length && sa == strCls) return bi_str_eq(vm, a, b);
    return a->v.p == b->v.p;
}

static int bi_value_hash(ZsilVm *vm, const ZsilValue *v) {
    if (zsil_is_null(v)) return 0;
    if (bi_is_string_value(vm, v)) return (int)bi_str_hash(vm, v);
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)v->v.p;
        if (obj->kind == ZSIL_MOBJ_STRING) return (int)bi_str_hash(vm, v);
        if (obj->kind == ZSIL_MOBJ_OBJECT && obj->cls) {
            ZsilBuiltinId id = bi_builtin_of_class(vm, obj->cls);
            uint8_t et = bi_prim_et_for_builtin(id);
            if (et) {
                ZsilRtType *rt = zsil_rt_primitive(vm, et);
                ZsilValue inner;
                if (zsil_value_from_address(vm, rt, obj->data, &inner) == ZSIL_OK) {
                    if (inner.kind == ZSIL_V_I4) return (int)(uint32_t)inner.v.i;
                    if (inner.kind == ZSIL_V_I8) return (int)((uint64_t)inner.v.i ^ ((uint64_t)inner.v.i >> 32));
                    if (inner.kind == ZSIL_V_R4) { int32_t b; memcpy(&b, &inner.v.f, 4); return b; }
                    if (inner.kind == ZSIL_V_R8) { int64_t b; memcpy(&b, &inner.v.d, 8); return (int)((uint64_t)b ^ ((uint64_t)b >> 32)); }
                }
            }
        }
    }
    if (v->kind == ZSIL_V_I4) return (int)(uint32_t)v->v.i;
    if (v->kind == ZSIL_V_I8) return (int)((uint64_t)v->v.i ^ ((uint64_t)v->v.i >> 32));
    if (v->kind == ZSIL_V_R4) { int32_t b; memcpy(&b, &v->v.f, 4); return b; }
    if (v->kind == ZSIL_V_R8) { int64_t b; memcpy(&b, &v->v.d, 8); return (int)((uint64_t)b ^ ((uint64_t)b >> 32)); }
    return (int)(intptr_t)(v->v.p);
}

static ZsilStatus bi_source_value(ZsilVm *vm, ZsilRtType *rt, const ZsilValue *in, ZsilValue *out) {
    rt = bi_norm_rt(vm, rt);
    if (!rt) return ZSIL_ERR_FORMAT;
    if (in->kind == ZSIL_V_BYREF) {
        if (!in->v.p) return ZSIL_ERR_FORMAT;
        ZsilRtType *trt = in->aux ? (ZsilRtType *)in->aux : rt;
        trt = bi_norm_rt(vm, trt);
        return zsil_value_from_address(vm, trt, in->v.p, out);
    }
    if (!bi_rt_is_ref(vm, rt) && in->kind == ZSIL_V_OBJ && in->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)in->v.p;
        if (obj->kind == ZSIL_MOBJ_OBJECT) return zsil_value_from_address(vm, rt, obj->data, out);
    }
    if (!bi_rt_is_ref(vm, rt) && in->kind == ZSIL_V_HOST && in->v.p && vm->hasHost && vm->host.unbox) {
        void *data = NULL;
        ZsilStatus ust = vm->host.unbox(vm->host.user, in->v.p, &data);
        if (ust != ZSIL_OK || !data) return ZSIL_ERR_FORMAT;
        return zsil_value_from_address(vm, rt, data, out);
    }
    if (!bi_rt_is_ref(vm, rt) && (in->kind == ZSIL_V_VT || in->kind == ZSIL_V_BYREF)) {
        return zsil_value_from_address(vm, rt, in->v.p ? in->v.p : zsil_value_vt_data(in), out);
    }
    if (rt->kind == ZSIL_RT_VALUETYPE && in->kind == ZSIL_V_VT) {
        *out = *in;
        return ZSIL_OK;
    }
    *out = *in;
    return ZSIL_OK;
}

static ZsilStatus bi_box_value(ZsilVm *vm, ZsilRtType *rt, const ZsilValue *val, ZsilValue *out) {
    rt = bi_norm_rt(vm, rt);
    if (!rt) return ZSIL_ERR_FORMAT;
    if (bi_rt_is_ref(vm, rt)) {
        *out = *val;
        return ZSIL_OK;
    }
    ZsilClass *cls = (rt->kind == ZSIL_RT_VALUETYPE) ? rt->cls : zsil_rt_boxed_class(vm, rt);
    if (!cls) return ZSIL_ERR_FORMAT;
    if (cls->kind == ZSIL_CLASS_HOST) {
        if (!vm->hasHost || !vm->host.box) return ZSIL_ERR_HOST;
        uint32_t sz = zsil_rt_storage_size(rt);
        if (sz == 0) sz = 8;
        uint8_t stackBuf[64];
        uint8_t *buf = sz <= sizeof(stackBuf) ? stackBuf : (uint8_t *)zsil_arena_alloc(vm, sz);
        if (!buf) return ZSIL_ERR_MEMORY;
        memset(buf, 0, sz);
        ZsilStatus wst = zsil_value_to_address(vm, rt, val, buf);
        if (wst != ZSIL_OK) return wst;
        return vm->host.box(vm->host.user, cls->hostHandle, buf, out);
    }
    ZsilStatus st = zsil_new_managed_object(vm, cls, out);
    if (st != ZSIL_OK) return st;
    ZsilManagedObject *obj = (ZsilManagedObject *)out->v.p;
    ZsilValue norm;
    const ZsilValue *src = val;
    if (val->kind == ZSIL_V_BYREF) {
        st = bi_source_value(vm, rt, val, &norm);
        if (st != ZSIL_OK) return st;
        src = &norm;
    }
    return zsil_value_to_address(vm, rt, src, obj->data);
}

static ZsilStatus bi_array_set_raw(ZsilVm *vm, const ZsilValue *arr, ZsilRtType *elemRt, uint32_t index, const ZsilValue *val) {
    ZsilRtType *arrRt = zsil_rt_szarray(vm, elemRt);
    if (!arrRt) return ZSIL_ERR_FORMAT;
    uint32_t len = 0;
    if (!zsil_get_array_length(vm, arr, &len)) return ZSIL_ERR_FORMAT;
    if (index >= len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
    void *addr = NULL;
    ZsilStatus st = zsil_array_address(vm, arr, arrRt, index, &addr);
    if (st != ZSIL_OK) return st;
    if (!addr) return ZSIL_ERR_FORMAT;
    ZsilValue src;
    ZsilStatus sst = bi_source_value(vm, elemRt, val, &src);
    if (sst != ZSIL_OK) return sst;
    return zsil_value_to_address(vm, elemRt, &src, addr);
}

static ZsilStatus bi_array_get_raw(ZsilVm *vm, const ZsilValue *arr, ZsilRtType *elemRt, uint32_t index, ZsilValue *out) {
    ZsilRtType *arrRt = zsil_rt_szarray(vm, elemRt);
    if (!arrRt) return ZSIL_ERR_FORMAT;
    uint32_t len = 0;
    if (!zsil_get_array_length(vm, arr, &len)) return ZSIL_ERR_FORMAT;
    if (index >= len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
    void *addr = NULL;
    ZsilStatus st = zsil_array_address(vm, arr, arrRt, index, &addr);
    if (st != ZSIL_OK) return st;
    if (!addr) return ZSIL_ERR_FORMAT;
    return zsil_value_from_address(vm, elemRt, addr, out);
}

static ZsilStatus bi_array_new_filled(ZsilVm *vm, ZsilRtType *elemRt, uint32_t count, ZsilValue *out) {
    ZsilRtType *arrRt = zsil_rt_szarray(vm, elemRt);
    if (!arrRt || !arrRt->cls) return ZSIL_ERR_FORMAT;
    ZsilStatus st = zsil_new_managed_array(vm, arrRt->cls, count, out);
    if (st != ZSIL_OK) return st;
    return ZSIL_OK;
}

static ZsilClass *bi_type_of_value(ZsilVm *vm, const ZsilValue *v) {
    if (!v || zsil_is_null(v)) return NULL;
    ZsilClass *cls = zsil_class_of_value(vm, v);
    if (cls) return cls;
    if (v->kind == ZSIL_V_TYPEHANDLE) {
        cls = zsil_canonical_class(vm, ZSIL_BUILTIN_TYPE, "System", "Type");
        return cls;
    }
    ZsilRtType *rt = NULL;
    if (v->kind == ZSIL_V_BYREF && v->aux) rt = (ZsilRtType *)v->aux;
    if (!rt) {
        uint8_t et = 0;
        switch (v->kind) {
            case ZSIL_V_I4: et = 0x08; break;
            case ZSIL_V_I8: case ZSIL_V_FNPTR: et = 0x0A; break;
            case ZSIL_V_R4: et = 0x0C; break;
            case ZSIL_V_R8: et = 0x0D; break;
            case ZSIL_V_VT: et = 0x08; break;
            default: break;
        }
        if (et) rt = zsil_rt_primitive(vm, et);
    }
    if (rt && rt->kind == ZSIL_RT_BYREF) rt = rt->elem;
    if (!rt) return NULL;
    return zsil_rt_boxed_class(vm, rt);
}

static ZsilStatus bi_extract_type(ZsilVm *vm, const ZsilValue *v, ZsilClass **outCls) {
    (void)vm;
    *outCls = NULL;
    if (!v || zsil_is_null(v)) return ZSIL_OK;
    if (v->kind == ZSIL_V_TYPEHANDLE) {
        *outCls = (ZsilClass *)v->v.p;
        return ZSIL_OK;
    }
    if (v->kind == ZSIL_V_BYREF && v->v.p) {
        void *p = NULL;
        memcpy(&p, v->v.p, sizeof(void *));
        if (p) {
            *outCls = (ZsilClass *)p;
            return ZSIL_OK;
        }
    }
    if (v->kind == ZSIL_V_VT) {
        void *p = NULL;
        uint32_t sz = v->size < 8 ? v->size : 8;
        memcpy(&p, zsil_value_vt_data(v), sz);
        if (p) *outCls = (ZsilClass *)p;
        return ZSIL_OK;
    }
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)v->v.p;
        if (obj->kind == ZSIL_MOBJ_TYPE) {
            ZsilTypeRecord *rec = (ZsilTypeRecord *)obj->data;
            *outCls = rec->cls;
            return ZSIL_OK;
        }
    }
    if (v->kind == ZSIL_V_I8 || v->kind == ZSIL_V_I4) {
        *outCls = (ZsilClass *)(intptr_t)zsil_value_as_i64(v);
        return ZSIL_OK;
    }
    return ZSIL_ERR_FORMAT;
}

static ZsilStatus bi_common_object_method(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, int *done) {
    const char *name = inst->method->name ? inst->method->name : "";
    *done = 0;
    if (strcmp(name, "GetType") == 0 && argc == 0) {
        if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
        ZsilClass *cls = bi_type_of_value(vm, thisVal);
        if (!cls) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
        *done = 1;
        return zsil_builtin_type_object(vm, cls, outRet);
    }
    if (strcmp(name, "GetHashCode") == 0 && argc == 0) {
        if (bi_this_is_null(thisVal)) {
            if (inst->hasThis) return bi_throw_nre(vm);
            *done = 1;
            return bi_ret_i4(outRet, 0);
        }
        *done = 1;
        return bi_ret_i4(outRet, bi_value_hash(vm, thisVal));
    }
    if (strcmp(name, "Equals") == 0) {
        if (inst->hasThis && argc == 1) {
            if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
            *done = 1;
            return bi_ret_i4(outRet, bi_values_equal(vm, thisVal, &args[0]) ? 1 : 0);
        }
        if (!inst->hasThis && argc == 2) {
            *done = 1;
            return bi_ret_i4(outRet, bi_values_equal(vm, &args[0], &args[1]) ? 1 : 0);
        }
    }
    if (strcmp(name, "ReferenceEquals") == 0 && argc == 2) {
        int an = zsil_is_null(&args[0]), bn = zsil_is_null(&args[1]);
        int eq = (an && bn) ? 1 : (an || bn) ? 0 : (args[0].v.p == args[1].v.p);
        *done = 1;
        return bi_ret_i4(outRet, eq);
    }
    if (strcmp(name, "ToString") == 0 && argc == 0) {
        if (inst->hasThis && bi_this_is_null(thisVal)) return bi_throw_nre(vm);
        ZsilClass *runtimeCls = bi_type_of_value(vm, thisVal);
        if (runtimeCls && bi_category(vm, runtimeCls) == BI_CAT_STRINGBUILDER) {
            *done = 1;
            return bi_sb_to_string(vm, bi_sb_get(vm, thisVal, 0), outRet);
        }
        *done = 1;
        ZsilValue result;
        ZsilStatus st = bi_value_to_string(vm, thisVal, &result);
        if (st != ZSIL_OK) return st;
        return bi_ret_obj(outRet, &result);
    }
    if ((strcmp(name, "Finalize") == 0 || strcmp(name, "Dispose") == 0) && argc == 0) {
        *done = 1;
        return ZSIL_OK;
    }
    return ZSIL_OK;
}

static ZsilStatus bi_object_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) return ZSIL_OK;
    int done = 0;
    ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
    if (done || st != ZSIL_OK) return st;
    zsil_set_error(vm, "unsupported builtin method System.Object.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static ZsilStatus bi_type_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, "GetTypeFromHandle") == 0 && argc == 1) {
        ZsilClass *cls = NULL;
        ZsilStatus st = bi_extract_type(vm, &args[0], &cls);
        if (st != ZSIL_OK) return st;
        if (!cls) return bi_ret_null(outRet);
        return zsil_builtin_type_object(vm, cls, outRet);
    }
    if (strcmp(name, "op_Equality") == 0 && argc == 2) {
        ZsilClass *a = NULL, *b = NULL;
        bi_extract_type(vm, &args[0], &a);
        bi_extract_type(vm, &args[1], &b);
        return bi_ret_i4(outRet, a == b ? 1 : 0);
    }
    if (strcmp(name, "op_Inequality") == 0 && argc == 2) {
        ZsilClass *a = NULL, *b = NULL;
        bi_extract_type(vm, &args[0], &a);
        bi_extract_type(vm, &args[1], &b);
        return bi_ret_i4(outRet, a != b ? 1 : 0);
    }
    if (strcmp(name, "GetTypeFromHandle") != 0 && bi_this_is_null(thisVal) && inst->hasThis) return bi_throw_nre(vm);
    ZsilClass *cls = NULL;
    if (inst->hasThis) {
        ZsilStatus st = bi_extract_type(vm, thisVal, &cls);
        if (st != ZSIL_OK || !cls) return st != ZSIL_OK ? st : bi_ret_null(outRet);
    }
    if (strcmp(name, "get_Name") == 0) return bi_ret_string_utf8(vm, outRet, cls->typeName ? cls->typeName : "");
    if (strcmp(name, "get_FullName") == 0) return bi_ret_string_utf8(vm, outRet, bi_type_full_name(vm, cls));
    if (strcmp(name, "get_Namespace") == 0) {
        if (!cls->typeNamespace || !cls->typeNamespace[0]) return bi_ret_null(outRet);
        return bi_ret_string_utf8(vm, outRet, cls->typeNamespace);
    }
    if (strcmp(name, "get_BaseType") == 0) {
        ZsilClass *p = cls->parent;
        if (!p) return bi_ret_null(outRet);
        return zsil_builtin_type_object(vm, p, outRet);
    }
    if (strcmp(name, "get_IsArray") == 0 || strcmp(name, "get_IsSZArray") == 0) return bi_ret_i4(outRet, cls->isArray || cls->kind == ZSIL_CLASS_ARRAY ? 1 : 0);
    if (strcmp(name, "get_IsValueType") == 0) return bi_ret_i4(outRet, cls->isValueType ? 1 : 0);
    if (strcmp(name, "get_IsEnum") == 0) return bi_ret_i4(outRet, cls->isEnum ? 1 : 0);
    if (strcmp(name, "get_IsInterface") == 0) return bi_ret_i4(outRet, cls->isInterface ? 1 : 0);
    if (strcmp(name, "get_IsClass") == 0) return bi_ret_i4(outRet, (!cls->isValueType && !cls->isInterface) ? 1 : 0);
    if (strcmp(name, "get_IsPrimitive") == 0) {
        ZsilBuiltinId id = bi_builtin_of_class(vm, cls);
        return bi_ret_i4(outRet, (id >= ZSIL_BUILTIN_BOOLEAN && id <= ZSIL_BUILTIN_UINTPTR) ? 1 : 0);
    }
    if (strcmp(name, "get_IsGenericType") == 0) return bi_ret_i4(outRet, cls->genericDef != NULL ? 1 : 0);
    if (strcmp(name, "get_IsGenericTypeDefinition") == 0) return bi_ret_i4(outRet, cls->openGeneric ? 1 : 0);
    if (strcmp(name, "get_IsEnum") == 0) return bi_ret_i4(outRet, cls->isEnum ? 1 : 0);
    if (strcmp(name, "get_IsAbstract") == 0) return bi_ret_i4(outRet, (cls->flags & ZSIL_CLASS_ABSTRACT_FLAG) != 0 ? 1 : 0);
    if (strcmp(name, "get_IsSealed") == 0) return bi_ret_i4(outRet, (cls->flags & 0x0100) != 0 ? 1 : 0);
    if (strcmp(name, "get_IsPublic") == 0) return bi_ret_i4(outRet, (cls->flags & 0x0007) == 1 ? 1 : 0);
    if (strcmp(name, "IsAssignableFrom") == 0 && argc == 1) {
        ZsilClass *other = NULL;
        ZsilStatus st = bi_extract_type(vm, &args[0], &other);
        if (st != ZSIL_OK) return st;
        if (!other) return bi_ret_i4(outRet, 0);
        return bi_ret_i4(outRet, zsil_class_is_assignable(vm, other, cls) ? 1 : 0);
    }
    if (strcmp(name, "IsInstanceOfType") == 0 && argc == 1) {
        if (zsil_is_null(&args[0])) return bi_ret_i4(outRet, 0);
        ZsilClass *actual = bi_type_of_value(vm, &args[0]);
        if (!actual) return bi_ret_i4(outRet, 0);
        return bi_ret_i4(outRet, zsil_class_is_assignable(vm, actual, cls) ? 1 : 0);
    }
    if (strcmp(name, "GetElementType") == 0) {
        if (!cls->arrayElem) return bi_ret_null(outRet);
        if (cls->arrayElem->cls) return zsil_builtin_type_object(vm, cls->arrayElem->cls, outRet);
        ZsilClass *boxed = zsil_rt_boxed_class(vm, cls->arrayElem);
        if (!boxed) {
            cls->arrayElem->boxedClass = boxed;
        }
        if (!boxed) return bi_ret_null(outRet);
        return zsil_builtin_type_object(vm, boxed, outRet);
    }
    int done = 0;
    ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
    if (done || st != ZSIL_OK) return st;
    zsil_set_error(vm, "unsupported builtin method System.Type.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static ZsilStatus bi_exception_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) {
        if (!thisVal || thisVal->kind != ZSIL_V_OBJ || !thisVal->v.p) return ZSIL_ERR_FORMAT;
        if (argc >= 1 && !zsil_is_null(&args[0])) {
            ZsilRtType *rt = NULL;
            if (bi_get_arg_rt(vm, inst, 0, &rt) == ZSIL_OK && rt && rt->kind == 0x0E) {
                char *msg = zsil_string_to_utf8(vm, &args[0]);
                return zsil_set_exception_message(vm, thisVal, msg ? msg : "");
            }
        }
        return ZSIL_OK;
    }
    if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    if (strcmp(name, "get_Message") == 0) {
        const char *msg = zsil_exception_message(thisVal);
        return bi_ret_string_utf8(vm, outRet, msg ? msg : "");
    }
    if (strcmp(name, "get_StackTrace") == 0) return bi_ret_null(outRet);
    if (strcmp(name, "get_InnerException") == 0) return bi_ret_null(outRet);
    if (strcmp(name, "get_HResult") == 0) return bi_ret_i4(outRet, (int32_t)0x80131500u);
    if (strcmp(name, "ToString") == 0 && argc == 0) {
        const char *tn = zsil_exception_type_name(thisVal);
        const char *msg = zsil_exception_message(thisVal);
        if (msg && msg[0]) {
            size_t a = strlen(tn), b = strlen(msg);
            char *buf = (char *)zsil_arena_alloc(vm, a + b + 3);
            if (!buf) return ZSIL_ERR_MEMORY;
            memcpy(buf, tn, a);
            buf[a] = ':';
            buf[a + 1] = ' ';
            memcpy(buf + a + 2, msg, b + 1);
            return bi_ret_string_utf8(vm, outRet, buf);
        }
        return bi_ret_string_utf8(vm, outRet, tn);
    }
    int done = 0;
    ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
    if (done || st != ZSIL_OK) return st;
    zsil_set_error(vm, "unsupported builtin method Exception.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

typedef struct {
    uint16_t *data;
    uint32_t len;
    uint32_t cap;
    int failed;
} BiU16Buf;

static int bi_ub_reserve(BiU16Buf *b, uint32_t extra) {
    if (b->failed) return 0;
    if ((uint64_t)b->len + extra > 0x3FFFFFFFu) {
        b->failed = 1;
        return 0;
    }
    uint32_t need = b->len + extra;
    if (need <= b->cap) return 1;
    uint32_t ncap = b->cap ? b->cap : 32;
    while (ncap < need) {
        if (ncap > 0x1FFFFFFFu) {
            ncap = need;
            break;
        }
        ncap *= 2;
    }
    uint16_t *nb = (uint16_t *)realloc(b->data, (size_t)ncap * sizeof(uint16_t));
    if (!nb) {
        b->failed = 1;
        return 0;
    }
    b->data = nb;
    b->cap = ncap;
    return 1;
}

static void bi_ub_free(BiU16Buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static void bi_ub_append(BiU16Buf *b, const uint16_t *chars, uint32_t len) {
    if (len == 0) return;
    if (!bi_ub_reserve(b, len)) return;
    memcpy(b->data + b->len, chars, (size_t)len * sizeof(uint16_t));
    b->len += len;
}

static void bi_ub_append_ascii(BiU16Buf *b, const char *text) {
    if (!text) return;
    size_t n = strlen(text);
    if (!bi_ub_reserve(b, (uint32_t)n)) return;
    for (size_t i = 0; i < n; i++) b->data[b->len + i] = (uint16_t)(uint8_t)text[i];
    b->len += (uint32_t)n;
}

static ZsilStatus bi_ub_to_string(ZsilVm *vm, BiU16Buf *b, ZsilValue *out) {
    if (b->failed) return ZSIL_ERR_MEMORY;
    ZsilStatus st = zsil_new_string_utf16(vm, b->data, b->len, out);
    bi_ub_free(b);
    return st;
}

static uint16_t bi_fold_char(uint16_t c) {
    if (c >= 'A' && c <= 'Z') return (uint16_t)(c + 32);
    return c;
}

static int bi_str_find(ZsilVm *vm, uint32_t hlen, const uint16_t *h, uint32_t nlen, const uint16_t *n, uint32_t start, int ignoreCase) {
    (void)vm;
    if (nlen == 0) return start <= hlen ? (int)start : -1;
    if (start > hlen || nlen > hlen) return -1;
    for (uint32_t i = start; i + nlen <= hlen; i++) {
        uint32_t j = 0;
        for (; j < nlen; j++) {
            uint16_t a = h[i + j], b = n[j];
            if (a == b) continue;
            if (!ignoreCase || bi_fold_char(a) != bi_fold_char(b)) break;
        }
        if (j == nlen) return (int)i;
    }
    return -1;
}

static int bi_str_find_last(ZsilVm *vm, uint32_t hlen, const uint16_t *h, uint32_t nlen, const uint16_t *n, int start, int ignoreCase) {
    (void)vm;
    if (start < 0) start = 0;
    if ((uint32_t)start > hlen) start = (int)hlen;
    if (nlen == 0) return start;
    if (nlen > hlen) return -1;
    int maxi = (int)(hlen - nlen);
    if (start < maxi) maxi = start;
    for (int i = maxi; i >= 0; i--) {
        uint32_t j = 0;
        for (; j < nlen; j++) {
            uint16_t a = h[i + j], b = n[j];
            if (a == b) continue;
            if (!ignoreCase || bi_fold_char(a) != bi_fold_char(b)) break;
        }
        if (j == nlen) return i;
    }
    return -1;
}

static int bi_is_custom_num_spec(const char *s) {
    int hasDigit = 0;
    for (const char *p = s; *p; p++) {
        if (*p == '0' || *p == '#') hasDigit = 1;
        else if (*p != ',' && *p != '.') return 0;
    }
    return hasDigit;
}

static void bi_append_grouped_digits(BiU16Buf *out, const char *digits, int grouping) {
    int n = (int)strlen(digits);
    for (int i = 0; i < n; i++) {
        if (grouping && i > 0 && ((n - i) % 3) == 0) bi_ub_append_ascii(out, ",");
        uint16_t ch = (uint16_t)(uint8_t)digits[i];
        bi_ub_append(out, &ch, 1);
    }
}

static ZsilStatus bi_custom_num_format(const ZsilValue *val, const char *spec, BiU16Buf *out) {
    int fracDigits = 0, minInt = 0, grouping = 0, afterDot = 0;
    for (const char *p = spec; *p; p++) {
        if (*p == '.') { afterDot = 1; continue; }
        if (*p == ',') { if (!afterDot) grouping = 1; continue; }
        if (!afterDot) { if (*p == '0') minInt++; }
        else fracDigits++;
    }
    if (minInt == 0) minInt = 1;
    char digits[96];
    int neg = 0;
    if (val->kind == ZSIL_V_I4 || val->kind == ZSIL_V_I8) {
        int64_t iv = zsil_value_as_i64(val);
        uint64_t uv;
        if (iv < 0) { neg = 1; uv = (uint64_t)(-(iv + 1)) + 1; } else uv = (uint64_t)iv;
        snprintf(digits, sizeof(digits), "%llu", (unsigned long long)uv);
    } else {
        double dv = zsil_value_as_double(val);
        if (dv < 0) { neg = 1; dv = -dv; }
        snprintf(digits, sizeof(digits), "%.*f", fracDigits, dv);
    }
    char *dot = strchr(digits, '.');
    int ilen = dot ? (int)(dot - digits) : (int)strlen(digits);
    char ipart[96];
    int ip = 0;
    for (int i = ilen; i < minInt && ip < (int)sizeof(ipart) - 1; i++) ipart[ip++] = '0';
    if (ip + ilen > (int)sizeof(ipart) - 1) ilen = (int)sizeof(ipart) - 1 - ip;
    memcpy(ipart + ip, digits, (size_t)ilen);
    ip += ilen;
    ipart[ip] = 0;
    if (neg) bi_ub_append_ascii(out, "-");
    bi_append_grouped_digits(out, ipart, grouping);
    if (dot) bi_ub_append_ascii(out, dot);
    else if (fracDigits > 0) {
        bi_ub_append_ascii(out, ".");
        for (int i = 0; i < fracDigits; i++) bi_ub_append_ascii(out, "0");
    }
    return ZSIL_OK;
}

static ZsilStatus bi_format_value(ZsilVm *vm, const ZsilValue *val, const uint16_t *spec, uint32_t specLen, BiU16Buf *out) {
    char sbuf[24];
    uint32_t sn = specLen < sizeof(sbuf) - 1 ? specLen : (uint32_t)(sizeof(sbuf) - 1);
    for (uint32_t i = 0; i < sn; i++) sbuf[i] = (char)(spec[i] < 128 ? spec[i] : '?');
    sbuf[sn] = 0;
    if (sn == 0) {
        ZsilValue sv;
        ZsilStatus st = bi_value_to_string(vm, val, &sv);
        if (st != ZSIL_OK) return st;
        bi_ub_append(out, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
        return ZSIL_OK;
    }
    char kind = sbuf[0];
    int width = 0, prec = -1;
    const char *rest = sbuf + 1;
    if (*rest == 0) {
        if (kind == 'X' || kind == 'x') width = 0;
    }
    int digits = 0;
    while (*rest >= '0' && *rest <= '9') { digits = digits * 10 + (*rest - '0'); rest++; }
    if (*rest == '.') {
        rest++;
        prec = 0;
        while (*rest >= '0' && *rest <= '9') { prec = prec * 10 + (*rest - '0'); rest++; }
    }
    char buf[192];
    int isNum = val && (val->kind == ZSIL_V_I4 || val->kind == ZSIL_V_I8 || val->kind == ZSIL_V_R4 || val->kind == ZSIL_V_R8);
    ZsilValue unboxed;
    if (!isNum && val && val->kind == ZSIL_V_OBJ && val->v.p) {
        ZsilManagedObject *mo = (ZsilManagedObject *)val->v.p;
        if (mo->kind == ZSIL_MOBJ_OBJECT && mo->cls) {
            uint8_t et = bi_prim_et_for_builtin(bi_builtin_of_class(vm, mo->cls));
            if (et) {
                if (zsil_value_from_address(vm, zsil_rt_primitive(vm, et), mo->data, &unboxed) == ZSIL_OK) {
                    val = &unboxed;
                    isNum = 1;
                }
            }
        }
    }
    if (isNum && bi_is_custom_num_spec(sbuf)) return bi_custom_num_format(val, sbuf, out);
    if (isNum && (kind == 'X' || kind == 'x' || kind == 'D' || kind == 'd' || kind == 'B' || kind == 'b')) {
        if (val->kind == ZSIL_V_R4 || val->kind == ZSIL_V_R8) {
            ZsilValue sv;
            ZsilStatus st = bi_value_to_string(vm, val, &sv);
            if (st != ZSIL_OK) return st;
            bi_ub_append(out, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
            return ZSIL_OK;
        }
        unsigned long long uv = (val->kind == ZSIL_V_I4) ? (unsigned long long)(uint32_t)zsil_value_as_i64(val) : (unsigned long long)zsil_value_as_i64(val);
        if (kind == 'D' || kind == 'd') {
            if (width > 0) snprintf(buf, sizeof(buf), "%0*lld", width, (long long)zsil_value_as_i64(val));
            else snprintf(buf, sizeof(buf), "%lld", (long long)zsil_value_as_i64(val));
        } else if (kind == 'B' || kind == 'b') {
            char bits[80];
            int pos = 0;
            int started = 0;
            for (int bit = 63; bit >= 0; bit--) {
                int on = (uv >> bit) & 1ULL;
                if (on) started = 1;
                if (started || bit == 0) bits[pos++] = on ? '1' : '0';
            }
            bits[pos] = 0;
            snprintf(buf, sizeof(buf), "%s", bits);
        } else {
            if (digits > 0) snprintf(buf, sizeof(buf), kind == 'X' ? "%0*llX" : "%0*llx", digits, uv);
            else snprintf(buf, sizeof(buf), kind == 'X' ? "%llX" : "%llx", uv);
        }
        bi_ub_append_ascii(out, buf);
        return ZSIL_OK;
    }
    if (isNum && (kind == 'F' || kind == 'f' || kind == 'E' || kind == 'e' || kind == 'N' || kind == 'n' || kind == 'P' || kind == 'p' || kind == 'G' || kind == 'g' || kind == 'R' || kind == 'r')) {
        double d = zsil_value_as_double(val);
        if (kind == 'P' || kind == 'p') d *= 100.0;
        int p = prec >= 0 ? prec : ((kind == 'F' || kind == 'f' || kind == 'N' || kind == 'n' || kind == 'P' || kind == 'p') ? 2 : 6);
        char pf[16];
        if (kind == 'E' || kind == 'e') snprintf(pf, sizeof(pf), "%%.%d%c", p, kind);
        else if (kind == 'G' || kind == 'g' || kind == 'R' || kind == 'r') snprintf(pf, sizeof(pf), "%%.%dg", p);
        else snprintf(pf, sizeof(pf), "%%.%df", p);
        snprintf(buf, sizeof(buf), pf, d);
        bi_ub_append_ascii(out, buf);
        if (kind == 'P' || kind == 'p') bi_ub_append_ascii(out, " %");
        if (buf[0] == '-' && kind == 'P') {
        }
        return ZSIL_OK;
    }
    ZsilValue sv;
    ZsilStatus st = bi_value_to_string(vm, val, &sv);
    if (st != ZSIL_OK) return st;
    bi_ub_append(out, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
    return ZSIL_OK;
}

static ZsilStatus bi_string_format_impl(ZsilVm *vm, const ZsilValue *fmt, const ZsilValue *values, int valueCount, ZsilValue *out) {
    uint32_t flen = bi_str_len(vm, fmt);
    const uint16_t *fc = bi_str_data(vm, fmt);
    if (!fc) return zsil_throw_builtin(vm, "System.ArgumentNullException", "format");
    BiU16Buf b;
    memset(&b, 0, sizeof(b));
    uint32_t i = 0;
    while (i < flen) {
        uint16_t c = fc[i++];
        if (c == '{') {
            if (i < flen && fc[i] == '{') {
                i++;
                uint16_t cc = '{';
                bi_ub_append(&b, &cc, 1);
                continue;
            }
            int idx = 0, hasIdx = 0;
            while (i < flen && fc[i] >= '0' && fc[i] <= '9') {
                idx = idx * 10 + (fc[i] - '0');
                i++;
                hasIdx = 1;
            }
            if (!hasIdx) {
                bi_ub_free(&b);
                return zsil_throw_builtin(vm, "System.FormatException", "Input string was not in a correct format.");
            }
            int align = 0, negativeAlign = 0;
            if (i < flen && fc[i] == ',') {
                i++;
                while (i < flen && (fc[i] == ' ' || fc[i] == '\t')) i++;
                if (i < flen && fc[i] == '-') { negativeAlign = 1; i++; }
                while (i < flen && fc[i] >= '0' && fc[i] <= '9') { align = align * 10 + (fc[i] - '0'); i++; }
            }
            uint32_t specStart = 0, specLen = 0;
            if (i < flen && fc[i] == ':') {
                i++;
                specStart = i;
                while (i < flen && fc[i] != '}') i++;
                specLen = i - specStart;
            }
            if (i >= flen || fc[i] != '}') {
                bi_ub_free(&b);
                return zsil_throw_builtin(vm, "System.FormatException", "Input string was not in a correct format.");
            }
            i++;
            if (idx < 0 || idx >= valueCount) {
                bi_ub_free(&b);
                return zsil_throw_builtin(vm, "System.FormatException", "Index was out of range.");
            }
            BiU16Buf item;
            memset(&item, 0, sizeof(item));
            ZsilStatus st = bi_format_value(vm, &values[idx], fc + specStart, specLen, &item);
            if (st != ZSIL_OK) {
                bi_ub_free(&item);
                bi_ub_free(&b);
                return st;
            }
            if (item.len < (uint32_t)align) {
                uint32_t pad = (uint32_t)align - item.len;
                int leftAlign = negativeAlign;
                if (!leftAlign) {
                    for (uint32_t k = 0; k < pad; k++) {
                        uint16_t sp = ' ';
                        bi_ub_append(&b, &sp, 1);
                    }
                }
                bi_ub_append(&b, item.data, item.len);
                if (leftAlign) {
                    for (uint32_t k = 0; k < pad; k++) {
                        uint16_t sp = ' ';
                        bi_ub_append(&b, &sp, 1);
                    }
                }
            } else {
                bi_ub_append(&b, item.data, item.len);
            }
            bi_ub_free(&item);
        } else if (c == '}') {
            if (i < flen && fc[i] == '}') {
                i++;
                uint16_t cc = '}';
                bi_ub_append(&b, &cc, 1);
            } else {
                bi_ub_free(&b);
                return zsil_throw_builtin(vm, "System.FormatException", "Input string was not in a correct format.");
            }
        } else {
            bi_ub_append(&b, &c, 1);
        }
    }
    return bi_ub_to_string(vm, &b, out);
}

static ZsilStatus bi_string_ctor(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc) {
    if (!thisVal) return ZSIL_ERR_ARG;
    if (argc == 0) {
        ZsilValue empty;
        ZsilStatus st = bi_make_string_utf16(vm, NULL, 0, &empty);
        if (st == ZSIL_OK) *((ZsilValue *)thisVal) = empty;
        return st;
    }
    ZsilRtType *p0 = NULL;
    bi_get_arg_rt(vm, inst, 0, &p0);
    if (p0 && p0->kind == 0x1D) {
        if (zsil_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "value");
        if (args[0].kind != ZSIL_V_OBJ || !args[0].v.p) return ZSIL_ERR_HOST;
        ZsilManagedObject *arr = (ZsilManagedObject *)args[0].v.p;
        uint32_t start = 0, count = 0;
        if (argc >= 2) {
            start = (uint32_t)zsil_value_as_i64(&args[1]);
            count = (argc >= 3) ? (uint32_t)zsil_value_as_i64(&args[2]) : (arr->length > start ? arr->length - start : 0);
        } else {
            count = arr->length;
        }
        if (start > arr->length || count > arr->length - start) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        ZsilValue result;
        ZsilStatus st = zsil_new_string_utf16(vm, ((const uint16_t *)arr->data) + start, count, &result);
        if (st == ZSIL_OK) *((ZsilValue *)thisVal) = result;
        return st;
    }
    if (p0 && p0->kind == 0x03) {
        if (argc >= 2) {
            int64_t count = zsil_value_as_i64(&args[1]);
            if (count < 0) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "count");
            uint16_t ch = (uint16_t)zsil_value_as_i64(&args[0]);
            uint16_t *buf = (uint16_t *)zsil_arena_alloc(vm, (size_t)(count ? count : 1) * sizeof(uint16_t));
            if (!buf) return ZSIL_ERR_MEMORY;
            for (int64_t k = 0; k < count; k++) buf[k] = ch;
            ZsilValue result;
            ZsilStatus st = zsil_new_string_utf16(vm, buf, (uint32_t)count, &result);
            if (st == ZSIL_OK) *((ZsilValue *)thisVal) = result;
            return st;
        }
    }
    zsil_set_error(vm, "unsupported String..ctor overload");
    return ZSIL_ERR_UNSUPPORTED;
}

static ZsilStatus bi_string_concat(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *args, int argc, ZsilValue *outRet) {
    BiU16Buf b;
    memset(&b, 0, sizeof(b));
    ZsilRtType *arrElem = NULL;
    if (argc == 1 && bi_param_is_szarray(vm, inst, 0, &arrElem)) {
        if (!zsil_is_null(&args[0])) {
            ZsilValue arrv = args[0];
            ZsilClass *arrCls = zsil_class_of_value(vm, &arrv);
            ZsilRtType *elemRt = arrElem;
            if (!elemRt) elemRt = arrCls && arrCls->arrayElem ? arrCls->arrayElem : NULL;
            if (!elemRt) return ZSIL_ERR_FORMAT;
            uint32_t len = 0;
            if (zsil_get_array_length(vm, &arrv, &len)) {
                for (uint32_t i = 0; i < len; i++) {
                    ZsilValue ev;
                    ZsilStatus st = bi_array_get_raw(vm, &arrv, elemRt, i, &ev);
                    if (st != ZSIL_OK) {
                        bi_ub_free(&b);
                        return st;
                    }
                    if (zsil_is_null(&ev)) continue;
                    ZsilValue sv;
                    st = bi_value_to_string(vm, &ev, &sv);
                    if (st != ZSIL_OK) {
                        bi_ub_free(&b);
                        return st;
                    }
                    bi_ub_append(&b, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
                }
            }
        }
    } else {
        for (int i = 0; i < argc; i++) {
            if (zsil_is_null(&args[i])) continue;
            ZsilValue sv;
            ZsilStatus st = bi_value_to_string(vm, &args[i], &sv);
            if (st != ZSIL_OK) {
                bi_ub_free(&b);
                return st;
            }
            bi_ub_append(&b, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
        }
    }
    return bi_ub_to_string(vm, &b, outRet);
}

static ZsilStatus bi_string_join(ZsilVm *vm, const ZsilValue *sep, const ZsilValue *arr, ZsilRtType *elemRt, ZsilValue *outRet) {
    BiU16Buf b;
    memset(&b, 0, sizeof(b));
    uint32_t slen = bi_str_len(vm, sep);
    const uint16_t *sc = bi_str_data(vm, sep);
    if (!zsil_is_null(arr)) {
        uint32_t len = 0;
        if (zsil_get_array_length(vm, arr, &len)) {
            for (uint32_t i = 0; i < len; i++) {
                if (i > 0 && slen && sc) bi_ub_append(&b, sc, slen);
                ZsilValue ev;
                ZsilStatus st = bi_array_get_raw(vm, arr, elemRt, i, &ev);
                if (st != ZSIL_OK) {
                    bi_ub_free(&b);
                    return st;
                }
                if (zsil_is_null(&ev)) continue;
                ZsilValue sv;
                st = bi_value_to_string(vm, &ev, &sv);
                if (st != ZSIL_OK) {
                    bi_ub_free(&b);
                    return st;
                }
                bi_ub_append(&b, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
            }
        }
    }
    return bi_ub_to_string(vm, &b, outRet);
}

static ZsilStatus bi_trim(ZsilVm *vm, const ZsilValue *str, const uint16_t *chars, uint32_t charCount, int custom, int trimStart, int trimEnd, ZsilValue *out) {
    uint32_t len = bi_str_len(vm, str);
    const uint16_t *c = bi_str_data(vm, str);
    if (!c || len == 0) {
        ZsilValue empty;
        ZsilStatus st = bi_make_string_utf16(vm, NULL, 0, &empty);
        if (st == ZSIL_OK && out) *out = empty;
        return st;
    }
    uint32_t start = 0, end = len;
    if (trimStart) {
        while (start < end) {
            uint16_t ch = c[start];
            int match = 0;
            if (custom) {
                for (uint32_t k = 0; k < charCount; k++) if (chars[k] == ch) { match = 1; break; }
            } else {
                match = (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f');
            }
            if (!match) break;
            start++;
        }
    }
    if (trimEnd) {
        while (end > start) {
            uint16_t ch = c[end - 1];
            int match = 0;
            if (custom) {
                for (uint32_t k = 0; k < charCount; k++) if (chars[k] == ch) { match = 1; break; }
            } else {
                match = (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f');
            }
            if (!match) break;
            end--;
        }
    }
    return zsil_new_string_utf16(vm, c + start, end - start, out);
}

static ZsilStatus bi_string_split(ZsilVm *vm, const ZsilValue *str, ZsilValue *seps, int sepCount, int removeEmpty, ZsilValue *outRet) {
    uint32_t len = bi_str_len(vm, str);
    const uint16_t *c = bi_str_data(vm, str);
    uint32_t *offsets = NULL, *lens = NULL;
    uint32_t count = 0, cap = 0;
    uint32_t pos = 0;
    while (pos <= len) {
        uint32_t bestPos = len + 1, bestLen = 0;
        if (sepCount == 0) {
            for (uint32_t i = pos; i < len; i++) {
                uint16_t ch = c[i];
                if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f') {
                    bestPos = i;
                    bestLen = 1;
                    break;
                }
            }
        } else if (seps) {
            for (int s = 0; s < sepCount; s++) {
                uint32_t sl = bi_str_len(vm, &seps[s]);
                const uint16_t *sc = bi_str_data(vm, &seps[s]);
                if (sl == 0 || !sc) continue;
                int hit = bi_str_find(vm, len, c, sl, sc, pos, 0);
                if (hit >= 0 && (uint32_t)hit < bestPos) {
                    bestPos = (uint32_t)hit;
                    bestLen = sl;
                }
            }
        }
        uint32_t pieceEnd;
        if (bestPos > len) pieceEnd = len;
        else pieceEnd = bestPos;
        int empty = (pieceEnd == pos);
        int drop = removeEmpty && (empty || (sepCount == 0 && bestPos > len && pieceEnd == pos));
        if (!empty || !removeEmpty) {
            if (!(removeEmpty && empty)) {
                if (count == cap) {
                    uint32_t ncap = cap ? cap * 2 : 8;
                    uint32_t *no = (uint32_t *)realloc(offsets, (size_t)ncap * sizeof(uint32_t));
                    uint32_t *nl = (uint32_t *)realloc(lens, (size_t)ncap * sizeof(uint32_t));
                    if (!no || !nl) {
                        free(no ? no : offsets);
                        free(nl ? nl : lens);
                        return ZSIL_ERR_MEMORY;
                    }
                    offsets = no;
                    lens = nl;
                    cap = ncap;
                }
                offsets[count] = pos;
                lens[count] = pieceEnd - pos;
                count++;
            }
        }
        (void)drop;
        if (bestPos > len) break;
        pos = bestPos + bestLen;
        if (pos > len) pos = len;
    }
    ZsilClass *strCls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
    ZsilRtType *elemRt = zsil_rt_intern(vm, 0x0E, strCls, NULL, 0);
    ZsilValue arr;
    ZsilStatus st = bi_array_new_filled(vm, elemRt, count, &arr);
    if (st == ZSIL_OK) {
        for (uint32_t i = 0; i < count; i++) {
            ZsilValue sv;
            st = zsil_new_string_utf16(vm, c + offsets[i], lens[i], &sv);
            if (st != ZSIL_OK) break;
            st = bi_array_set_raw(vm, &arr, elemRt, i, &sv);
            if (st != ZSIL_OK) break;
        }
    }
    free(offsets);
    free(lens);
    if (st != ZSIL_OK) return st;
    if (outRet) *outRet = arr;
    return ZSIL_OK;
}

static int bi_param_is_string_comparison(ZsilVm *vm, ZsilMethodInst *inst, int idx) {
    if (!inst || idx < 0 || idx >= inst->paramCount) return 0;
    ZsilRtType *rt = inst->paramTypes[idx];
    if (rt && rt->kind == ZSIL_RT_BYREF) rt = rt->elem;
    if (!rt || !rt->cls) return 0;
    zsil_class_ensure_info(vm, rt->cls);
    return rt->cls->typeName && strcmp(rt->cls->typeName, "StringComparison") == 0;
}

static int bi_comparison_ignore_case(const ZsilValue *v) {
    if (!v) return 0;
    if (v->kind == ZSIL_V_I4 || v->kind == ZSIL_V_I8) {
        int64_t x = zsil_value_as_i64(v);
        return x == 1 || x == 3 || x == 5;
    }
    return 0;
}

static ZsilStatus bi_string_slice(ZsilVm *vm, const ZsilValue *str, int64_t start, int64_t count, ZsilValue *out) {
    uint32_t len = bi_str_len(vm, str);
    if (start < 0 || start > (int64_t)len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "startIndex");
    if (count < 0 || start + count > (int64_t)len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "length");
    const uint16_t *c = bi_str_data(vm, str);
    return zsil_new_string_utf16(vm, c ? c + start : NULL, (uint32_t)count, out);
}

static ZsilStatus bi_string_collect_format_args(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *args, int argc, ZsilValue **outVals, int *outCount) {
    *outVals = NULL;
    *outCount = 0;
    if (argc <= 1) return ZSIL_OK;
    ZsilRtType *elemRt = NULL;
    if (argc == 2 && bi_param_is_szarray(vm, inst, 1, &elemRt)) {
        if (zsil_is_null(&args[1])) return ZSIL_OK;
        ZsilClass *arrCls = zsil_class_of_value(vm, &args[1]);
        if (!elemRt) elemRt = arrCls && arrCls->arrayElem ? arrCls->arrayElem : NULL;
        if (!elemRt) return ZSIL_ERR_FORMAT;
        uint32_t len = 0;
        if (!zsil_get_array_length(vm, &args[1], &len)) return ZSIL_ERR_FORMAT;
        if (len == 0) return ZSIL_OK;
        ZsilValue *vals = (ZsilValue *)zsil_arena_alloc(vm, sizeof(ZsilValue) * len);
        if (!vals) return ZSIL_ERR_MEMORY;
        for (uint32_t i = 0; i < len; i++) {
            ZsilStatus st = bi_array_get_raw(vm, &args[1], elemRt, i, &vals[i]);
            if (st != ZSIL_OK) return st;
        }
        *outVals = vals;
        *outCount = (int)len;
        return ZSIL_OK;
    }
    ZsilValue *vals = (ZsilValue *)zsil_arena_alloc(vm, sizeof(ZsilValue) * (size_t)(argc - 1));
    if (!vals) return ZSIL_ERR_MEMORY;
    for (int i = 1; i < argc; i++) vals[i - 1] = args[i];
    *outVals = vals;
    *outCount = argc - 1;
    return ZSIL_OK;
}

static ZsilStatus bi_string_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) return bi_string_ctor(vm, inst, thisVal, args, argc);
    if (strcmp(name, "Concat") == 0) return bi_string_concat(vm, inst, args, argc, outRet);
    if (strcmp(name, "Join") == 0 && argc >= 2) {
        ZsilRtType *elemRt = NULL;
        bi_get_arg_rt(vm, inst, 1, &elemRt);
        ZsilRtType *arrElem = elemRt && elemRt->kind == 0x1D ? elemRt->elem : NULL;
        if (!arrElem && args[1].kind == ZSIL_V_OBJ && args[1].v.p) {
            ZsilManagedObject *mo = (ZsilManagedObject *)args[1].v.p;
            if (mo->kind == ZSIL_MOBJ_ARRAY && mo->cls) arrElem = mo->cls->arrayElem;
        }
        return bi_string_join(vm, &args[0], &args[1], arrElem, outRet);
    }
    if (strcmp(name, "Format") == 0 && argc >= 1) {
        ZsilValue *vals = NULL;
        int vc = 0;
        ZsilStatus st = bi_string_collect_format_args(vm, inst, args, argc, &vals, &vc);
        if (st != ZSIL_OK) return st;
        return bi_string_format_impl(vm, &args[0], vals, vc, outRet);
    }
    if (strcmp(name, "op_Equality") == 0 && argc == 2) return bi_ret_i4(outRet, bi_str_eq(vm, &args[0], &args[1]) ? 1 : 0);
    if (strcmp(name, "op_Inequality") == 0 && argc == 2) return bi_ret_i4(outRet, bi_str_eq(vm, &args[0], &args[1]) ? 0 : 1);
    if (strcmp(name, "IsNullOrEmpty") == 0 && argc == 1) {
        int empty = bi_str_is_null(&args[0]) || bi_str_len(vm, &args[0]) == 0;
        return bi_ret_i4(outRet, empty ? 1 : 0);
    }
    if (strcmp(name, "IsNullOrWhiteSpace") == 0 && argc == 1) {
        if (bi_str_is_null(&args[0])) return bi_ret_i4(outRet, 1);
        uint32_t len = bi_str_len(vm, &args[0]);
        const uint16_t *c = bi_str_data(vm, &args[0]);
        int ws = 1;
        for (uint32_t i = 0; i < len; i++) {
            uint16_t ch = c[i];
            if (!(ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f')) { ws = 0; break; }
        }
        return bi_ret_i4(outRet, ws);
    }
    if (strcmp(name, "Compare") == 0 && argc >= 2) {
        if (argc >= 3 && bi_comparison_ignore_case(&args[2])) {
            uint32_t al = bi_str_len(vm, &args[0]), bl = bi_str_len(vm, &args[1]);
            const uint16_t *ac = bi_str_data(vm, &args[0]), *bc = bi_str_data(vm, &args[1]);
            if (!ac) al = 0;
            if (!bc) bl = 0;
            uint32_t n = al < bl ? al : bl;
            for (uint32_t i = 0; i < n; i++) {
                uint16_t x = bi_fold_char(ac[i]), y = bi_fold_char(bc[i]);
                if (x != y) return bi_ret_i4(outRet, x < y ? -1 : 1);
            }
            return bi_ret_i4(outRet, al == bl ? 0 : (al < bl ? -1 : 1));
        }
        return bi_ret_i4(outRet, bi_str_cmp(vm, &args[0], &args[1]));
    }
    if (strcmp(name, "CompareOrdinal") == 0 && argc == 2) return bi_ret_i4(outRet, bi_str_cmp(vm, &args[0], &args[1]));
    if (strcmp(name, "Intern") == 0 && argc == 1) {
        if (bi_str_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "str");
        return bi_ret_obj(outRet, &args[0]);
    }
    if (strcmp(name, "IsInterned") == 0 && argc == 1) return bi_ret_obj(outRet, &args[0]);
    if (strcmp(name, "Equals") == 0) {
        if (!inst->hasThis && argc >= 2) {
            if (argc >= 3 && bi_comparison_ignore_case(&args[2])) {
                uint32_t al = bi_str_len(vm, &args[0]), bl = bi_str_len(vm, &args[1]);
                const uint16_t *ac = bi_str_data(vm, &args[0]), *bc = bi_str_data(vm, &args[1]);
                if (bi_str_is_null(&args[0]) && bi_str_is_null(&args[1])) return bi_ret_i4(outRet, 1);
                if (bi_str_is_null(&args[0]) || bi_str_is_null(&args[1]) || al != bl) return bi_ret_i4(outRet, 0);
                int eq = 1;
                for (uint32_t i = 0; i < al; i++) if (bi_fold_char(ac[i]) != bi_fold_char(bc[i])) { eq = 0; break; }
                return bi_ret_i4(outRet, eq);
            }
            return bi_ret_i4(outRet, bi_str_eq(vm, &args[0], &args[1]) ? 1 : 0);
        }
    }
    if (inst->hasThis && bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    if (strcmp(name, "Equals") == 0 && argc >= 1) {
        if (zsil_is_null(&args[0])) return bi_ret_i4(outRet, 0);
        ZsilClass *strCls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
        ZsilClass *ac = zsil_class_of_value(vm, &args[0]);
        if (ac && ac == strCls) {
            if (argc >= 2 && bi_comparison_ignore_case(&args[1])) {
                uint32_t al = bi_str_len(vm, thisVal), bl = bi_str_len(vm, &args[0]);
                if (al != bl) return bi_ret_i4(outRet, 0);
                const uint16_t *x = bi_str_data(vm, thisVal), *y = bi_str_data(vm, &args[0]);
                for (uint32_t i = 0; i < al; i++) if (bi_fold_char(x[i]) != bi_fold_char(y[i])) return bi_ret_i4(outRet, 0);
                return bi_ret_i4(outRet, 1);
            }
            return bi_ret_i4(outRet, bi_str_eq(vm, thisVal, &args[0]) ? 1 : 0);
        }
        ZsilRtType *p0 = NULL;
        if (bi_get_arg_rt(vm, inst, 0, &p0) == ZSIL_OK && p0 && p0->kind == 0x0E) return bi_ret_i4(outRet, 0);
        return bi_ret_i4(outRet, bi_values_equal(vm, thisVal, &args[0]) ? 1 : 0);
    }
    if (strcmp(name, "get_Length") == 0 && argc == 0) return bi_ret_i4(outRet, (int32_t)bi_str_len(vm, thisVal));
    if (strcmp(name, "get_Chars") == 0 && argc == 1) {
        int64_t idx = zsil_value_as_i64(&args[0]);
        uint32_t len = bi_str_len(vm, thisVal);
        if (idx < 0 || idx >= (int64_t)len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        const uint16_t *c = bi_str_data(vm, thisVal);
        return bi_ret_i4(outRet, c ? (int32_t)c[idx] : 0);
    }
    if (strcmp(name, "Substring") == 0 && argc >= 1) {
        int64_t start = zsil_value_as_i64(&args[0]);
        int64_t count = argc >= 2 ? zsil_value_as_i64(&args[1]) : (int64_t)bi_str_len(vm, thisVal) - start;
        ZsilValue res;
        ZsilStatus st = bi_string_slice(vm, thisVal, start, count, &res);
        if (st == ZSIL_OK) return bi_ret_obj(outRet, &res);
        return st;
    }
    if (strcmp(name, "Trim") == 0 || strcmp(name, "TrimStart") == 0 || strcmp(name, "TrimEnd") == 0 || strcmp(name, "TrimEntries") == 0) {
        int ts = strcmp(name, "TrimEnd") != 0;
        int te = strcmp(name, "TrimStart") != 0;
        const uint16_t *chars = NULL;
        uint32_t charCount = 0, *charStore = NULL;
        int custom = 0;
        if (argc >= 1 && !zsil_is_null(&args[0])) {
            ZsilRtType *p0 = NULL;
            bi_get_arg_rt(vm, inst, 0, &p0);
            if (p0 && p0->kind == 0x03) {
                uint16_t *one = (uint16_t *)zsil_arena_alloc(vm, sizeof(uint16_t));
                if (!one) return ZSIL_ERR_MEMORY;
                one[0] = (uint16_t)zsil_value_as_i64(&args[0]);
                chars = one;
                charCount = 1;
                custom = 1;
            } else {
                ZsilRtType *elemRt = p0 && p0->kind == 0x1D ? p0->elem : NULL;
                ZsilClass *arrCls = zsil_class_of_value(vm, &args[0]);
                if (!elemRt) elemRt = arrCls && arrCls->arrayElem ? arrCls->arrayElem : NULL;
                if (args[0].kind == ZSIL_V_OBJ && args[0].v.p && elemRt) {
                    ZsilManagedObject *arr = (ZsilManagedObject *)args[0].v.p;
                    if (arr->kind == ZSIL_MOBJ_ARRAY) {
                        uint32_t n = arr->length;
                        uint16_t *buf = (uint16_t *)zsil_arena_alloc(vm, sizeof(uint16_t) * (n ? n : 1));
                        if (!buf) return ZSIL_ERR_MEMORY;
                        for (uint32_t i = 0; i < n; i++) {
                            ZsilValue ev;
                            if (bi_array_get_raw(vm, &args[0], elemRt, i, &ev) == ZSIL_OK) buf[i] = (uint16_t)zsil_value_as_i64(&ev);
                        }
                        chars = buf;
                        charCount = n;
                        custom = 1;
                        (void)charStore;
                    }
                }
            }
        }
        ZsilValue res;
        ZsilStatus st = bi_trim(vm, thisVal, chars, charCount, custom, ts, te, &res);
        if (st == ZSIL_OK) return bi_ret_obj(outRet, &res);
        return st;
    }
    if ((strcmp(name, "ToLower") == 0 || strcmp(name, "ToLowerInvariant") == 0 || strcmp(name, "ToUpper") == 0 || strcmp(name, "ToUpperInvariant") == 0)) {
        int upper = name[2] == 'U';
        uint32_t len = bi_str_len(vm, thisVal);
        const uint16_t *c = bi_str_data(vm, thisVal);
        uint16_t *buf = (uint16_t *)zsil_arena_alloc(vm, sizeof(uint16_t) * (len ? len : 1));
        if (!buf) return ZSIL_ERR_MEMORY;
        for (uint32_t i = 0; i < len; i++) {
            uint16_t ch = c[i];
            if (upper) { if (ch >= 'a' && ch <= 'z') ch = (uint16_t)(ch - 32); }
            else { if (ch >= 'A' && ch <= 'Z') ch = (uint16_t)(ch + 32); }
            buf[i] = ch;
        }
        ZsilValue res;
        ZsilStatus st = zsil_new_string_utf16(vm, buf, len, &res);
        if (st == ZSIL_OK) return bi_ret_obj(outRet, &res);
        return st;
    }
    if (strcmp(name, "StartsWith") == 0 || strcmp(name, "EndsWith") == 0 || strcmp(name, "Contains") == 0) {
        uint32_t hlen = bi_str_len(vm, thisVal), nlen = bi_str_len(vm, &args[0]);
        const uint16_t *hc = bi_str_data(vm, thisVal), *nc = bi_str_data(vm, &args[0]);
        int ignoreCase = argc >= 2 && bi_comparison_ignore_case(&args[1]);
        int hit = -1;
        if (strcmp(name, "StartsWith") == 0) hit = (nlen <= hlen) ? bi_str_find(vm, hlen, hc, nlen, nc, 0, ignoreCase) : -1;
        else if (strcmp(name, "EndsWith") == 0) hit = (nlen <= hlen) ? bi_str_find(vm, hlen, hc, nlen, nc, hlen - nlen, ignoreCase) : -1;
        else {
            if (nlen == 0) hit = 1;
            else hit = bi_str_find(vm, hlen, hc, nlen, nc, 0, ignoreCase);
        }
        return bi_ret_i4(outRet, hit >= 0 ? 1 : 0);
    }
    if (strcmp(name, "IndexOf") == 0 || strcmp(name, "IndexOfAny") == 0 || strcmp(name, "LastIndexOf") == 0) {
        int isLast = strcmp(name, "LastIndexOf") == 0;
        uint32_t hlen = bi_str_len(vm, thisVal);
        const uint16_t *hc = bi_str_data(vm, thisVal);
        ZsilRtType *p0 = NULL;
        bi_get_arg_rt(vm, inst, 0, &p0);
        int ignoreCase = 0;
        int haveCount = 0;
        int64_t startIndex = isLast ? (int64_t)hlen : 0, count = -1;
        if (argc >= 2) {
            if (bi_param_is_string_comparison(vm, inst, 1)) ignoreCase = bi_comparison_ignore_case(&args[1]);
            else startIndex = zsil_value_as_i64(&args[1]);
        }
        if (argc >= 3) {
            if (bi_param_is_string_comparison(vm, inst, 2)) ignoreCase = bi_comparison_ignore_case(&args[2]);
            else if (p0 && p0->kind == 0x08) { startIndex = zsil_value_as_i64(&args[1]); count = zsil_value_as_i64(&args[2]); haveCount = 1; }
            else if (args[1].kind == ZSIL_V_I4) { startIndex = zsil_value_as_i64(&args[2]); }
            else {
                count = zsil_value_as_i64(&args[2]);
                haveCount = 1;
            }
        }
        if (startIndex < 0 || startIndex > (int64_t)hlen) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "startIndex");
        if (strcmp(name, "IndexOfAny") == 0) {
            ZsilRtType *elemRt = p0 && p0->kind == 0x1D ? p0->elem : NULL;
            ZsilClass *arrCls = zsil_class_of_value(vm, &args[0]);
            if (!elemRt) elemRt = arrCls && arrCls->arrayElem ? arrCls->arrayElem : NULL;
            uint32_t alen = 0;
            if (!elemRt || !zsil_get_array_length(vm, &args[0], &alen)) return bi_ret_i4(outRet, -1);
            uint16_t *targets = (uint16_t *)zsil_arena_alloc(vm, sizeof(uint16_t) * (alen ? alen : 1));
            if (!targets) return ZSIL_ERR_MEMORY;
            for (uint32_t i = 0; i < alen; i++) {
                ZsilValue ev;
                if (bi_array_get_raw(vm, &args[0], elemRt, i, &ev) != ZSIL_OK) return ZSIL_ERR_FORMAT;
                targets[i] = (uint16_t)zsil_value_as_i64(&ev);
            }
            int found = -1;
            if (isLast) {
                int maxi = (int)startIndex; if (maxi >= (int)hlen) maxi = (int)hlen - 1;
                for (int i = maxi; i >= 0 && found < 0; i--) for (uint32_t k = 0; k < alen; k++) if (hc[i] == targets[k]) { found = i; break; }
            } else {
                for (uint32_t i = (uint32_t)startIndex; i < hlen && found < 0; i++) for (uint32_t k = 0; k < alen; k++) if (hc[i] == targets[k]) { found = (int)i; break; }
            }
            return bi_ret_i4(outRet, found);
        }
        if (p0 && p0->kind == 0x03 && !bi_param_is_szarray(vm, inst, 0, NULL)) {
            uint16_t needle[1] = { (uint16_t)zsil_value_as_i64(&args[0]) };
            int found;
            if (isLast) found = bi_str_find_last(vm, hlen, hc, 1, needle, (int)startIndex, ignoreCase);
            else {
                uint32_t end = hlen;
                if (haveCount && count >= 0) end = (uint32_t)startIndex + (uint32_t)count;
                if (end > hlen) end = hlen;
                found = bi_str_find(vm, end, hc, 1, needle, (uint32_t)startIndex, ignoreCase);
            }
            return bi_ret_i4(outRet, found);
        }
        if (bi_str_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "value");
        uint32_t nlen = bi_str_len(vm, &args[0]);
        const uint16_t *nc = bi_str_data(vm, &args[0]);
        int found;
        if (isLast) {
            int st = (int)startIndex;
            if (haveCount && count >= 0 && startIndex + count < (int64_t)hlen) st = (int)(startIndex + count - 1);
            found = bi_str_find_last(vm, hlen, hc, nlen, nc, st, ignoreCase);
        } else if (haveCount && count >= 0) {
            uint32_t end = (uint32_t)startIndex + (uint32_t)count;
            if (end > hlen) end = hlen;
            found = (nlen == 0) ? (int)startIndex : bi_str_find(vm, end, hc, nlen, nc, (uint32_t)startIndex, ignoreCase);
            if (found >= 0 && (uint32_t)found + nlen > end) found = -1;
        } else {
            found = bi_str_find(vm, hlen, hc, nlen, nc, (uint32_t)startIndex, ignoreCase);
        }
        return bi_ret_i4(outRet, found);
    }
    if (strcmp(name, "Replace") == 0 && argc == 2) {
        ZsilRtType *p0 = NULL;
        bi_get_arg_rt(vm, inst, 0, &p0);
        uint32_t hlen = bi_str_len(vm, thisVal);
        const uint16_t *hc = bi_str_data(vm, thisVal);
        if (p0 && p0->kind == 0x03) {
            uint16_t oldc = (uint16_t)zsil_value_as_i64(&args[0]), newc = (uint16_t)zsil_value_as_i64(&args[1]);
            uint16_t *buf = (uint16_t *)zsil_arena_alloc(vm, sizeof(uint16_t) * (hlen ? hlen : 1));
            if (!buf) return ZSIL_ERR_MEMORY;
            for (uint32_t i = 0; i < hlen; i++) buf[i] = hc[i] == oldc ? newc : hc[i];
            ZsilValue res;
            ZsilStatus st = zsil_new_string_utf16(vm, buf, hlen, &res);
            if (st == ZSIL_OK) return bi_ret_obj(outRet, &res);
            return st;
        }
        if (bi_str_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "oldValue");
        uint32_t olen = bi_str_len(vm, &args[0]);
        if (olen == 0) return zsil_throw_builtin(vm, "System.ArgumentException", "String cannot be of zero length.");
        const uint16_t *oc = bi_str_data(vm, &args[0]);
        uint32_t nlen = bi_str_len(vm, &args[1]);
        const uint16_t *nc = bi_str_data(vm, &args[1]);
        BiU16Buf b;
        memset(&b, 0, sizeof(b));
        uint32_t i = 0;
        while (i < hlen) {
            int hit = bi_str_find(vm, hlen, hc, olen, oc, i, 0);
            if (hit < 0) {
                bi_ub_append(&b, hc + i, hlen - i);
                break;
            }
            bi_ub_append(&b, hc + i, (uint32_t)hit - i);
            if (nlen && nc) bi_ub_append(&b, nc, nlen);
            i = (uint32_t)hit + olen;
        }
        return bi_ub_to_string(vm, &b, outRet);
    }
    if (strcmp(name, "Split") == 0) {
        int options = 0;
        ZsilValue sepsLocal[64];
        int sepCount = 0;
        int whitespace = 0;
        ZsilRtType *firstRt = NULL;
        if (argc >= 1) bi_get_arg_rt(vm, inst, 0, &firstRt);
        if (argc >= 2) {
            int optIdx = -1;
            if (inst->paramCount >= 3 || bi_param_is_string_comparison(vm, inst, 1)) optIdx = 2;
            else {
                ZsilRtType *p1 = NULL;
                bi_get_arg_rt(vm, inst, 1, &p1);
                if (p1 && p1->kind == 0x08 && firstRt && (firstRt->kind == 0x1D || firstRt->kind == 0x03 || firstRt->kind == 0x0E) && argc == 2) optIdx = 1;
            }
            if (optIdx >= 0 && optIdx < argc) options = (int)zsil_value_as_i64(&args[optIdx]);
        }
        if (argc == 0) whitespace = 1;
        else if (firstRt && firstRt->kind == 0x03) {
            uint16_t ch = (uint16_t)zsil_value_as_i64(&args[0]);
            sepsLocal[sepCount++] = (ZsilValue){0};
            ZsilValue sv;
            ZsilStatus st = zsil_new_string_utf16(vm, &ch, 1, &sv);
            if (st != ZSIL_OK) return st;
            sepsLocal[0] = sv;
        } else if (firstRt && firstRt->kind == 0x0E) {
            if (bi_str_is_null(&args[0])) whitespace = 1;
            else sepsLocal[sepCount++] = args[0];
        } else if (firstRt && firstRt->kind == 0x1D) {
            if (zsil_is_null(&args[0])) whitespace = 1;
            else {
                ZsilRtType *elemRt = firstRt->elem;
                ZsilClass *arrCls = zsil_class_of_value(vm, &args[0]);
                uint32_t len = 0;
                if (!zsil_get_array_length(vm, &args[0], &len)) return ZSIL_ERR_FORMAT;
                if (len == 0) whitespace = 1;
                for (uint32_t i = 0; i < len && sepCount < 64; i++) {
                    ZsilValue ev;
                    ZsilStatus st = bi_array_get_raw(vm, &args[0], elemRt, i, &ev);
                    if (st != ZSIL_OK) return st;
                    uint16_t ch = (uint16_t)zsil_value_as_i64(&ev);
                    ZsilValue sv;
                    st = zsil_new_string_utf16(vm, &ch, 1, &sv);
                    if (st != ZSIL_OK) return st;
                    sepsLocal[sepCount++] = sv;
                }
                (void)arrCls;
            }
        } else {
            whitespace = 1;
        }
        int removeEmpty = (options & 1) != 0;
        if (whitespace) removeEmpty = 1;
        ZsilStatus st = bi_string_split(vm, thisVal, whitespace ? NULL : sepsLocal, whitespace ? 0 : sepCount, removeEmpty, outRet);
        if (st != ZSIL_OK) return st;
        if ((options & 2) != 0 && outRet && outRet->kind == ZSIL_V_OBJ) {
            ZsilClass *strCls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
            ZsilRtType *elemRt = zsil_rt_intern(vm, 0x0E, strCls, NULL, 0);
            uint32_t len = 0;
            if (zsil_get_array_length(vm, outRet, &len)) {
                for (uint32_t i = 0; i < len; i++) {
                    ZsilValue ev, tv;
                    st = bi_array_get_raw(vm, outRet, elemRt, i, &ev);
                    if (st != ZSIL_OK) return st;
                    st = bi_trim(vm, &ev, NULL, 0, 0, 1, 1, &tv);
                    if (st != ZSIL_OK) return st;
                    st = bi_array_set_raw(vm, outRet, elemRt, i, &tv);
                    if (st != ZSIL_OK) return st;
                }
            }
        }
        return ZSIL_OK;
    }
    if (strcmp(name, "ToCharArray") == 0) {
        uint32_t len = bi_str_len(vm, thisVal);
        const uint16_t *c = bi_str_data(vm, thisVal);
        uint32_t start = 0, count = len;
        if (argc >= 1) start = (uint32_t)zsil_value_as_i64(&args[0]);
        if (argc >= 2) count = (uint32_t)zsil_value_as_i64(&args[1]);
        if (start > len || count > len - start) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        ZsilRtType *elemRt = zsil_rt_primitive(vm, 0x03);
        ZsilValue arr;
        ZsilStatus st = bi_array_new_filled(vm, elemRt, count, &arr);
        if (st != ZSIL_OK) return st;
        for (uint32_t i = 0; i < count; i++) {
            ZsilValue cv;
            memset(&cv, 0, sizeof(cv));
            cv.kind = ZSIL_V_I4;
            cv.v.i = c ? c[start + i] : 0;
            st = bi_array_set_raw(vm, &arr, elemRt, i, &cv);
            if (st != ZSIL_OK) return st;
        }
        return bi_ret_obj(outRet, &arr);
    }
    if (strcmp(name, "PadLeft") == 0 || strcmp(name, "PadRight") == 0) {
        int left = strcmp(name, "PadLeft") == 0;
        int64_t total = zsil_value_as_i64(&args[0]);
        uint16_t pad = argc >= 2 ? (uint16_t)zsil_value_as_i64(&args[1]) : ' ';
        uint32_t len = bi_str_len(vm, thisVal);
        if (total < (int64_t)len || total > 0x7FFFFFFF) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "totalWidth");
        uint32_t padCount = (uint32_t)total - len;
        BiU16Buf b;
        memset(&b, 0, sizeof(b));
        if (left) for (uint32_t i = 0; i < padCount; i++) bi_ub_append(&b, &pad, 1);
        bi_ub_append(&b, bi_str_data(vm, thisVal), len);
        if (!left) for (uint32_t i = 0; i < padCount; i++) bi_ub_append(&b, &pad, 1);
        return bi_ub_to_string(vm, &b, outRet);
    }
    if (strcmp(name, "Insert") == 0 && argc == 2) {
        int64_t idx = zsil_value_as_i64(&args[0]);
        uint32_t len = bi_str_len(vm, thisVal);
        if (idx < 0 || idx > (int64_t)len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "startIndex");
        if (bi_str_is_null(&args[1])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "value");
        const uint16_t *c = bi_str_data(vm, thisVal);
        BiU16Buf b;
        memset(&b, 0, sizeof(b));
        bi_ub_append(&b, c, (uint32_t)idx);
        bi_ub_append(&b, bi_str_data(vm, &args[1]), bi_str_len(vm, &args[1]));
        bi_ub_append(&b, c + idx, len - (uint32_t)idx);
        return bi_ub_to_string(vm, &b, outRet);
    }
    if (strcmp(name, "Remove") == 0 && (argc == 1 || argc == 2)) {
        int64_t start = zsil_value_as_i64(&args[0]);
        uint32_t len = bi_str_len(vm, thisVal);
        int64_t count = argc >= 2 ? zsil_value_as_i64(&args[1]) : (int64_t)len - start;
        if (start < 0 || start > (int64_t)len || count < 0 || start + count > (int64_t)len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        const uint16_t *c = bi_str_data(vm, thisVal);
        BiU16Buf b;
        memset(&b, 0, sizeof(b));
        bi_ub_append(&b, c, (uint32_t)start);
        if ((uint32_t)(start + count) < len) bi_ub_append(&b, c + start + count, len - (uint32_t)(start + count));
        return bi_ub_to_string(vm, &b, outRet);
    }
    if (strcmp(name, "Clone") == 0 || strcmp(name, "Normalize") == 0) return bi_ret_obj(outRet, thisVal);
    if (strcmp(name, "CompareTo") == 0 && argc == 1) {
        if (zsil_is_null(&args[0])) return bi_ret_i4(outRet, 1);
        return bi_ret_i4(outRet, bi_str_cmp(vm, thisVal, &args[0]));
    }
    int done = 0;
    ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
    if (done || st != ZSIL_OK) return st;
    zsil_set_error(vm, "unsupported builtin method System.String.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static void *bi_receiver_addr(ZsilVm *vm, const ZsilValue *thisVal) {
    if (!thisVal) return NULL;
    if (thisVal->kind == ZSIL_V_OBJ && thisVal->v.p) {
        ZsilManagedObject *mo = (ZsilManagedObject *)thisVal->v.p;
        if (mo->kind == ZSIL_MOBJ_OBJECT) return mo->data;
    }
    if (thisVal->kind == ZSIL_V_BYREF) return thisVal->v.p;
    if (thisVal->kind == ZSIL_V_VT) return thisVal->aux ? thisVal->aux : (void *)thisVal->inlineData;
    (void)vm;
    return NULL;
}

static ZsilStatus bi_prim_read(ZsilVm *vm, ZsilClass *cls, const ZsilValue *val, ZsilValue *out) {
    if (!cls || !val || !out) return ZSIL_ERR_ARG;
    ZsilBuiltinId id = bi_builtin_of_class(vm, cls);
    uint8_t et = bi_prim_et_for_builtin(id);
    if (!et) return ZSIL_ERR_FORMAT;
    ZsilRtType *rt = zsil_rt_primitive(vm, et);
    if (!rt) return ZSIL_ERR_FORMAT;
    if (val->kind == ZSIL_V_I4 || val->kind == ZSIL_V_I8 || val->kind == ZSIL_V_R4 || val->kind == ZSIL_V_R8) {
        *out = *val;
        return ZSIL_OK;
    }
    if ((val->kind == ZSIL_V_OBJ || val->kind == ZSIL_V_BYREF || val->kind == ZSIL_V_VT) && val->v.p) {
        const void *addr = NULL;
        if (val->kind == ZSIL_V_OBJ) {
            ZsilManagedObject *mo = (ZsilManagedObject *)val->v.p;
            if (mo->kind != ZSIL_MOBJ_OBJECT) return ZSIL_ERR_FORMAT;
            addr = mo->data;
        } else if (val->kind == ZSIL_V_BYREF) {
            addr = val->v.p;
        } else {
            addr = val->aux ? val->aux : (const void *)val->inlineData;
        }
        return zsil_value_from_address(vm, rt, addr, out);
    }
    if (val->kind == ZSIL_V_TYPEHANDLE && id == ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE) {
        *out = *val;
        return ZSIL_OK;
    }
    return ZSIL_ERR_FORMAT;
}

static ZsilStatus bi_prim_write(ZsilVm *vm, ZsilClass *cls, ZsilValue *thisVal, const ZsilValue *val) {
    if (!cls || !thisVal || !val) return ZSIL_ERR_ARG;
    uint8_t et = bi_prim_et_for_builtin(bi_builtin_of_class(vm, cls));
    if (!et) return ZSIL_ERR_FORMAT;
    void *addr = bi_receiver_addr(vm, thisVal);
    if (!addr) return ZSIL_ERR_FORMAT;
    return zsil_value_to_address(vm, zsil_rt_primitive(vm, et), val, addr);
}

static ZsilStatus bi_typed_ret(ZsilVm *vm, ZsilMethodInst *inst, ZsilValue *outRet, int64_t iv, double dv, int isFloat) {
    if (!outRet) return ZSIL_OK;
    ZsilRtType *rt = inst->returnType;
    if (!rt) return bi_ret_i8(outRet, iv);
    if (rt->kind == 0x0C) return bi_ret_r4(outRet, isFloat ? (float)dv : (float)iv);
    if (rt->kind == 0x0D) return bi_ret_r8(outRet, isFloat ? dv : (double)iv);
    if (rt->kind == 0x0A || rt->kind == 0x0B || rt->kind == 0x18 || rt->kind == 0x19) return bi_ret_i8(outRet, iv);
    if (rt->kind == ZSIL_RT_VALUETYPE && rt->cls) {
        ZsilBuiltinId id = bi_builtin_of_class(vm, rt->cls);
        if (id == ZSIL_BUILTIN_INTPTR || id == ZSIL_BUILTIN_UINTPTR) {
            memset(outRet, 0, sizeof(*outRet));
            outRet->kind = ZSIL_V_VT;
            outRet->size = 8;
            memcpy(outRet->inlineData, &iv, 8);
            return ZSIL_OK;
        }
    }
    return bi_ret_i4(outRet, (int32_t)iv);
}

static ZsilStatus bi_value_to_i64_any(ZsilVm *vm, const ZsilValue *v, int64_t *out) {
    if (!v) return ZSIL_ERR_ARG;
    if (v->kind == ZSIL_V_I4 || v->kind == ZSIL_V_I8 || v->kind == ZSIL_V_TYPEHANDLE) { *out = v->v.i; return ZSIL_OK; }
    if (v->kind == ZSIL_V_R4) { *out = (int64_t)v->v.f; return ZSIL_OK; }
    if (v->kind == ZSIL_V_R8) { *out = (int64_t)v->v.d; return ZSIL_OK; }
    if (v->kind == ZSIL_V_VT) { *out = zsil_value_as_i64(v); return ZSIL_OK; }
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *mo = (ZsilManagedObject *)v->v.p;
        if (mo->kind == ZSIL_MOBJ_OBJECT && mo->cls) {
            int64_t len = 0;
            if (mo->cls->builtinId == ZSIL_BUILTIN_STRING || (mo->cls->typeName && strcmp(mo->cls->typeName, "String") == 0 && vm->hasHost)) {
                (void)len;
            }
            uint8_t et = bi_prim_et_for_builtin(bi_builtin_of_class(vm, mo->cls));
            if (et) {
                ZsilValue inner;
                if (zsil_value_from_address(vm, zsil_rt_primitive(vm, et), mo->data, &inner) == ZSIL_OK) {
                    *out = zsil_value_as_i64(&inner);
                    return ZSIL_OK;
                }
            }
            if (mo->cls->isEnum) {
                ZsilValue inner;
                ZsilRtType *rt = zsil_rt_for_class(vm, mo->cls);
                if (rt && zsil_value_from_address(vm, rt, mo->data, &inner) == ZSIL_OK) {
                    *out = zsil_value_as_i64(&inner);
                    return ZSIL_OK;
                }
            }
        }
    }
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilClass *sc = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
        if (zsil_class_of_value(vm, v) == sc) {
            char *s = zsil_string_to_utf8(vm, v);
            *out = s ? (int64_t)strtoll(s, NULL, 10) : 0;
            return ZSIL_OK;
        }
    }
    *out = zsil_value_as_i64(v);
    return ZSIL_OK;
}

static ZsilStatus bi_value_to_double_any(ZsilVm *vm, const ZsilValue *v, double *out) {
    if (!v) return ZSIL_ERR_ARG;
    if (v->kind == ZSIL_V_R4) { *out = (double)v->v.f; return ZSIL_OK; }
    if (v->kind == ZSIL_V_R8) { *out = v->v.d; return ZSIL_OK; }
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *mo = (ZsilManagedObject *)v->v.p;
        if (mo->kind == ZSIL_MOBJ_OBJECT && mo->cls) {
            uint8_t et = bi_prim_et_for_builtin(bi_builtin_of_class(vm, mo->cls));
            if (et) {
                ZsilValue inner;
                if (zsil_value_from_address(vm, zsil_rt_primitive(vm, et), mo->data, &inner) == ZSIL_OK) {
                    *out = zsil_value_as_double(&inner);
                    return ZSIL_OK;
                }
            }
        }
        ZsilClass *sc = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
        if (zsil_class_of_value(vm, v) == sc) {
            char *s = zsil_string_to_utf8(vm, v);
            *out = s ? strtod(s, NULL) : 0.0;
            return ZSIL_OK;
        }
    }
    *out = zsil_value_as_double(v);
    return ZSIL_OK;
}

static ZsilStatus bi_box_for_rt(ZsilVm *vm, ZsilRtType *rt, const ZsilValue *val, ZsilValue *out) {
    return bi_box_value(vm, rt, val, out);
}

static int bi_array_get_len(ZsilVm *vm, const ZsilValue *arr, ZsilClass **outCls, uint32_t *outLen) {
    if (!arr || zsil_is_null(arr)) return 0;
    uint32_t len = 0;
    if (!zsil_get_array_length(vm, arr, &len)) return 0;
    ZsilClass *cls = zsil_class_of_value(vm, arr);
    if (outCls) *outCls = cls;
    if (outLen) *outLen = len;
    return 1;
}

static ZsilStatus bi_array_copy_elements(ZsilVm *vm, const ZsilValue *srcArr, ZsilRtType *srcElem, uint32_t srcIdx,
                                          const ZsilValue *dstArr, ZsilRtType *dstElem, uint32_t dstIdx, uint32_t count) {
    if (!srcElem || !dstElem) return ZSIL_ERR_FORMAT;
    if (srcArr->v.p == dstArr->v.p && dstIdx > srcIdx) {
        for (uint32_t i = count; i > 0; i--) {
            ZsilValue ev;
            ZsilStatus st = bi_array_get_raw(vm, srcArr, srcElem, srcIdx + i - 1, &ev);
            if (st != ZSIL_OK) return st;
            st = bi_array_set_raw(vm, dstArr, dstElem, dstIdx + i - 1, &ev);
            if (st != ZSIL_OK) return st;
        }
        return ZSIL_OK;
    }
    for (uint32_t i = 0; i < count; i++) {
        ZsilValue ev;
        ZsilStatus st = bi_array_get_raw(vm, srcArr, srcElem, srcIdx + i, &ev);
        if (st != ZSIL_OK) return st;
        st = bi_array_set_raw(vm, dstArr, dstElem, dstIdx + i, &ev);
        if (st != ZSIL_OK) return st;
    }
    return ZSIL_OK;
}

static ZsilStatus bi_array_zero_range(ZsilVm *vm, const ZsilValue *arr, ZsilRtType *elemRt, uint32_t index, uint32_t count) {
    if (!elemRt) return ZSIL_ERR_FORMAT;
    ZsilValue zero;
    memset(&zero, 0, sizeof(zero));
    zero.kind = bi_rt_is_ref(vm, elemRt) ? ZSIL_V_OBJ : ZSIL_V_I4;
    for (uint32_t i = 0; i < count; i++) {
        ZsilStatus st = bi_array_set_raw(vm, arr, elemRt, index + i, &zero);
        if (st != ZSIL_OK) return st;
    }
    return ZSIL_OK;
}

static ZsilStatus bi_array_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) return ZSIL_OK;
    int hasThis = inst->hasThis;
    ZsilValue arrayVal;
    memset(&arrayVal, 0, sizeof(arrayVal));
    if (hasThis) {
        if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
        arrayVal = *thisVal;
        if (arrayVal.kind == ZSIL_V_BYREF && arrayVal.v.p) {
            void *p = NULL;
            memcpy(&p, arrayVal.v.p, sizeof(void *));
            memset(&arrayVal, 0, sizeof(arrayVal));
            arrayVal.kind = (owner && owner->kind == ZSIL_CLASS_HOST) ? ZSIL_V_HOST : ZSIL_V_OBJ;
            arrayVal.v.p = p;
        }
    }
    ZsilClass *arrCls = NULL;
    uint32_t len = 0;
    ZsilRtType *elemRt = NULL;
    if (hasThis) {
        if (!bi_array_get_len(vm, &arrayVal, &arrCls, &len)) return ZSIL_ERR_FORMAT;
        elemRt = arrCls ? arrCls->arrayElem : NULL;
        if (!elemRt && owner) elemRt = owner->arrayElem;
    }

    if (strcmp(name, "get_Length") == 0) {
        if (!hasThis) return ZSIL_ERR_FORMAT;
        return bi_ret_i4(outRet, (int32_t)len);
    }
    if (strcmp(name, "get_LongLength") == 0) {
        if (!hasThis) return ZSIL_ERR_FORMAT;
        return bi_ret_i8(outRet, len);
    }
    if (strcmp(name, "get_Rank") == 0) return bi_ret_i4(outRet, 1);
    if (strcmp(name, "GetLowerBound") == 0) return bi_ret_i4(outRet, 0);
    if (strcmp(name, "GetUpperBound") == 0) {
        if (!hasThis) return ZSIL_ERR_FORMAT;
        return bi_ret_i4(outRet, (int32_t)len - 1);
    }
    if (strcmp(name, "GetLength") == 0 && argc >= 1) {
        if (!hasThis) return ZSIL_ERR_FORMAT;
        if (zsil_value_as_i64(&args[0]) != 0) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        return bi_ret_i4(outRet, (int32_t)len);
    }
    if (strcmp(name, "Clone") == 0) {
        if (!hasThis) return ZSIL_ERR_FORMAT;
        if (!elemRt) return ZSIL_ERR_FORMAT;
        ZsilValue copy;
        ZsilStatus st = bi_array_new_filled(vm, elemRt, len, &copy);
        if (st != ZSIL_OK) return st;
        st = bi_array_copy_elements(vm, &arrayVal, elemRt, 0, &copy, elemRt, 0, len);
        if (st != ZSIL_OK) return st;
        return bi_ret_obj(outRet, &copy);
    }
    if (strcmp(name, "GetValue") == 0) {
        if (!hasThis || argc <= 0) return ZSIL_ERR_FORMAT;
        if (!elemRt) return ZSIL_ERR_FORMAT;
        int64_t idx = 0;
        if (args[0].kind == ZSIL_V_OBJ && args[0].v.p) {
            ZsilManagedObject *idxArr = (ZsilManagedObject *)args[0].v.p;
            if (idxArr->kind != ZSIL_MOBJ_ARRAY) return ZSIL_ERR_FORMAT;
            ZsilRtType *i32 = zsil_rt_primitive(vm, 0x08);
            ZsilValue first;
            if (zsil_value_from_address(vm, i32, idxArr->data, &first) != ZSIL_OK) return ZSIL_ERR_FORMAT;
            idx = zsil_value_as_i64(&first);
        } else {
            idx = zsil_value_as_i64(&args[0]);
        }
        if (idx < 0 || idx >= (int64_t)len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        ZsilValue ev;
        ZsilStatus st = bi_array_get_raw(vm, &arrayVal, elemRt, (uint32_t)idx, &ev);
        if (st != ZSIL_OK) return st;
        if (bi_rt_is_ref(vm, elemRt)) return bi_ret_obj(outRet, &ev);
        ZsilValue boxed;
        st = bi_box_for_rt(vm, elemRt, &ev, &boxed);
        if (st != ZSIL_OK) return st;
        return bi_ret_obj(outRet, &boxed);
    }
    if (strcmp(name, "SetValue") == 0 && argc >= 2) {
        if (!hasThis) return ZSIL_ERR_FORMAT;
        if (!elemRt) return ZSIL_ERR_FORMAT;
        int64_t idx = 0;
        if (args[1].kind == ZSIL_V_OBJ && args[1].v.p) {
            ZsilManagedObject *idxArr = (ZsilManagedObject *)args[1].v.p;
            if (idxArr->kind == ZSIL_MOBJ_ARRAY) {
                ZsilRtType *i32 = zsil_rt_primitive(vm, 0x08);
                ZsilValue first;
                if (zsil_value_from_address(vm, i32, idxArr->data, &first) != ZSIL_OK) return ZSIL_ERR_FORMAT;
                idx = zsil_value_as_i64(&first);
            }
        } else {
            idx = zsil_value_as_i64(&args[1]);
        }
        if (idx < 0 || idx >= (int64_t)len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        ZsilValue src;
        ZsilStatus st = bi_source_value(vm, elemRt, &args[0], &src);
        if (st != ZSIL_OK) return st;
        return bi_array_set_raw(vm, &arrayVal, elemRt, (uint32_t)idx, &src);
    }
    if (strcmp(name, "Clear") == 0) {
        if (hasThis) {
            uint32_t index = argc >= 1 ? (uint32_t)zsil_value_as_i64(&args[0]) : 0;
            uint32_t count = argc >= 2 ? (uint32_t)zsil_value_as_i64(&args[1]) : len;
            if (index > len || count > len - index) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
            return bi_array_zero_range(vm, &arrayVal, elemRt, index, count);
        }
        if (argc < 3) return ZSIL_ERR_FORMAT;
        ZsilClass *cCls = NULL;
        uint32_t cLen = 0;
        if (!bi_array_get_len(vm, &args[0], &cCls, &cLen)) return ZSIL_ERR_FORMAT;
        ZsilRtType *cElem = cCls ? cCls->arrayElem : elemRt;
        if (!cElem) return ZSIL_ERR_FORMAT;
        uint32_t index = (uint32_t)zsil_value_as_i64(&args[1]);
        uint32_t count = (uint32_t)zsil_value_as_i64(&args[2]);
        if (index > cLen || count > cLen - index) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        return bi_array_zero_range(vm, &args[0], cElem, index, count);
    }
    if (strcmp(name, "Copy") == 0) {
        ZsilValue srcArr, dstArr;
        memset(&srcArr, 0, sizeof(srcArr));
        memset(&dstArr, 0, sizeof(dstArr));
        uint32_t srcIdx = 0, dstIdx = 0;
        int64_t count = 0;
        if (hasThis) {
            dstArr = arrayVal;
            if (argc >= 4) {
                srcArr = args[0];
                srcIdx = (uint32_t)zsil_value_as_i64(&args[1]);
                dstIdx = (uint32_t)zsil_value_as_i64(&args[2]);
                count = zsil_value_as_i64(&args[3]);
            } else if (argc == 3) {
                srcArr = args[0];
                count = zsil_value_as_i64(&args[2]);
            } else {
                return ZSIL_ERR_FORMAT;
            }
        } else if (argc >= 5) {
            srcArr = args[0];
            srcIdx = (uint32_t)zsil_value_as_i64(&args[1]);
            dstArr = args[2];
            dstIdx = (uint32_t)zsil_value_as_i64(&args[3]);
            count = zsil_value_as_i64(&args[4]);
        } else if (argc == 3) {
            srcArr = args[0];
            dstArr = args[1];
            count = zsil_value_as_i64(&args[2]);
        } else {
            return ZSIL_ERR_FORMAT;
        }
        if (count < 0) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "length");
        ZsilClass *sCls = NULL, *dCls = NULL;
        uint32_t sLen = 0, dLen = 0;
        if (!bi_array_get_len(vm, &srcArr, &sCls, &sLen) || !bi_array_get_len(vm, &dstArr, &dCls, &dLen)) return ZSIL_ERR_FORMAT;
        if (srcIdx > sLen || dstIdx > dLen || (uint64_t)count > (uint64_t)(sLen - srcIdx) || (uint64_t)count > (uint64_t)(dLen - dstIdx)) {
            return zsil_throw_builtin(vm, "System.ArgumentException", "Source array was not long enough.");
        }
        ZsilRtType *sElem = sCls ? sCls->arrayElem : NULL;
        ZsilRtType *dElem = dCls ? dCls->arrayElem : sElem;
        if (!sElem) sElem = dElem;
        if (!sElem || !dElem) return ZSIL_ERR_FORMAT;
        return bi_array_copy_elements(vm, &srcArr, sElem, srcIdx, &dstArr, dElem, dstIdx, (uint32_t)count);
    }
    if (strcmp(name, "CopyTo") == 0 && hasThis && argc >= 2) {
        ZsilValue dstArr = args[0];
        uint32_t dstIdx = (uint32_t)zsil_value_as_i64(&args[1]);
        ZsilClass *dCls = NULL;
        uint32_t dLen = 0;
        if (!bi_array_get_len(vm, &dstArr, &dCls, &dLen)) return ZSIL_ERR_FORMAT;
        if (dstIdx > dLen || len > dLen - dstIdx) return zsil_throw_builtin(vm, "System.ArgumentException", "Destination array was not long enough.");
        ZsilRtType *dElem = dCls ? dCls->arrayElem : elemRt;
        if (!dElem || !elemRt) return ZSIL_ERR_FORMAT;
        return bi_array_copy_elements(vm, &arrayVal, elemRt, 0, &dstArr, dElem, dstIdx, len);
    }
    if (strcmp(name, "get_IsReadOnly") == 0 || strcmp(name, "get_IsFixedSize") == 0 || strcmp(name, "get_IsSynchronized") == 0) return bi_ret_i4(outRet, 0);
    if (strcmp(name, "get_SyncRoot") == 0) return bi_ret_null(outRet);
    if (strcmp(name, "GetEnumerator") == 0) return zsil_throw_builtin(vm, "System.NotSupportedException", "array enumerator is not supported");
    zsil_set_error(vm, "unsupported builtin method Array.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static ZsilStatus bi_try_parse_common(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *args, int argc, ZsilValue *outRet) {
    if (argc < 2 || bi_str_is_null(&args[0])) {
        if (outRet) bi_ret_i4(outRet, 0);
        if (argc >= 2) {
            ZsilRtType *rt = inst->paramTypes && inst->paramTypes[1] ? inst->paramTypes[1] : NULL;
            uint8_t et = bi_prim_et_for_builtin(bi_builtin_of_class(vm, owner));
            if (rt && rt->kind == ZSIL_RT_BYREF && rt->elem) {
                ZsilValue zero;
                memset(&zero, 0, sizeof(zero));
                if (et == 0x0A || et == 0x0B || et == 0x18 || et == 0x19) { zero.kind = ZSIL_V_I8; }
                else if (et == 0x0C) { zero.kind = ZSIL_V_R4; }
                else if (et == 0x0D) { zero.kind = ZSIL_V_R8; }
                else { zero.kind = ZSIL_V_I4; }
                if (!zsil_is_null(&args[1]) && args[1].v.p) zsil_value_to_address(vm, rt->elem, &zero, args[1].v.p);
            }
        }
        return ZSIL_OK;
    }
    if (bi_str_is_null(&args[0])) {
        bi_ret_i4(outRet, 0);
        return ZSIL_OK;
    }
    char *s = zsil_string_to_utf8(vm, &args[0]);
    ZsilBuiltinId id = bi_builtin_of_class(vm, owner);
    uint8_t et = bi_prim_et_for_builtin(id);
    char *end = NULL;
    ZsilValue parsed;
    memset(&parsed, 0, sizeof(parsed));
    int ok = 1;
    if (et == 0x0C) {
        parsed.kind = ZSIL_V_R4;
        parsed.v.f = s ? strtof(s, &end) : 0.0f;
        if (!s || end == s) ok = 0;
    } else if (et == 0x0D) {
        parsed.kind = ZSIL_V_R8;
        parsed.v.d = s ? strtod(s, &end) : 0.0;
        if (!s || end == s) ok = 0;
    } else if (et == 0x0A || et == 0x0B || et == 0x18 || et == 0x19) {
        parsed.kind = ZSIL_V_I8;
        parsed.v.i = s ? (int64_t)strtoll(s, &end, 10) : 0;
        if (!s || end == s) ok = 0;
    } else {
        parsed.kind = ZSIL_V_I4;
        parsed.v.i = (int32_t)(s ? strtoll(s, &end, 10) : 0);
        if (!s || end == s) ok = 0;
    }
    if (s) { while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++; if (*end) ok = 0; }
    if (outRet) bi_ret_i4(outRet, ok ? 1 : 0);
    if (ok && argc >= 2) {
        ZsilRtType *rt = inst->paramTypes && inst->paramTypes[1] ? inst->paramTypes[1] : NULL;
        if (rt && rt->kind == ZSIL_RT_BYREF && rt->elem && !zsil_is_null(&args[1]) && args[1].v.p) {
            zsil_value_to_address(vm, rt->elem, &parsed, args[1].v.p);
        }
    }
    return ZSIL_OK;
}

static ZsilStatus bi_primitive_parse_value(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *args, int argc, ZsilValue *outRet) {
    (void)inst;
    ZsilBuiltinId id = bi_builtin_of_class(vm, owner);
    if (id == ZSIL_BUILTIN_BOOLEAN) {
        if (argc < 1 || bi_str_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "value");
        char *s = zsil_string_to_utf8(vm, &args[0]);
        int v = 0;
        if (s) {
            while (*s == ' ') s++;
            if ((s[0] == 'T' || s[0] == 't') && (s[1] == 'r' || s[1] == 'R')) v = 1;
            else if ((s[0] == 'F' || s[0] == 'f') && (s[1] == 'a' || s[1] == 'A')) v = 0;
            else return zsil_throw_builtin(vm, "System.FormatException", "String was not recognized as a valid Boolean.");
        }
        return bi_ret_i4(outRet, v);
    }
    if (argc < 1 || bi_str_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "s");
    char *s = zsil_string_to_utf8(vm, &args[0]);
    if (!s) return zsil_throw_builtin(vm, "System.ArgumentNullException", "s");
    uint8_t et = bi_prim_et_for_builtin(id);
    char *end = NULL;
    ZsilValue parsed;
    memset(&parsed, 0, sizeof(parsed));
    if (et == 0x0C) {
        parsed.kind = ZSIL_V_R4;
        parsed.v.f = strtof(s, &end);
    } else if (et == 0x0D) {
        parsed.kind = ZSIL_V_R8;
        parsed.v.d = strtod(s, &end);
    } else if (et == 0x0A || et == 0x0B) {
        parsed.kind = ZSIL_V_I8;
        parsed.v.i = et == 0x0B ? (int64_t)strtoull(s, &end, 10) : (int64_t)strtoll(s, &end, 10);
    } else {
        parsed.kind = ZSIL_V_I4;
        parsed.v.i = et == 0x09 ? (int32_t)strtoul(s, &end, 10) : (int32_t)strtol(s, &end, 10);
    }
    if (strlen(s) == 0 || end == s) return zsil_throw_builtin(vm, "System.FormatException", "Input string was not in a correct format.");
    if (outRet) *outRet = parsed;
    return ZSIL_OK;
}

static ZsilStatus bi_primitive_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    ZsilBuiltinId id = bi_builtin_of_class(vm, owner);
    if (strcmp(name, ".ctor") == 0) {
        if (argc == 1 && !bi_this_is_null(thisVal)) {
            ZsilStatus st = bi_prim_write(vm, owner, (ZsilValue *)thisVal, &args[0]);
            return st;
        }
        if (id == ZSIL_BUILTIN_CHAR && argc == 1) return ZSIL_OK;
        return ZSIL_OK;
    }
    if (strcmp(name, "Parse") == 0) return bi_primitive_parse_value(vm, inst, owner, args, argc, outRet);
    if (strcmp(name, "TryParse") == 0) return bi_try_parse_common(vm, inst, owner, args, argc, outRet);
    if (inst->hasThis && bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    if (strcmp(name, "GetHashCode") == 0) {
        ZsilValue pv;
        ZsilStatus st = bi_prim_read(vm, owner, thisVal, &pv);
        if (st != ZSIL_OK) return st;
        return bi_ret_i4(outRet, bi_value_hash(vm, &pv));
    }
    if (strcmp(name, "Equals") == 0) {
        if (!inst->hasThis) {
            if (argc < 2) return ZSIL_ERR_FORMAT;
            if (zsil_is_null(&args[0]) || zsil_is_null(&args[1])) return bi_ret_i4(outRet, zsil_is_null(&args[0]) && zsil_is_null(&args[1]) ? 1 : 0);
            ZsilClass *owner0 = zsil_class_of_value(vm, &args[0]);
            ZsilClass *owner1 = zsil_class_of_value(vm, &args[1]);
            ZsilValue p0, p1;
            ZsilStatus st = owner0 ? bi_prim_read(vm, owner0, &args[0], &p0) : ZSIL_ERR_FORMAT;
            if (st != ZSIL_OK) return st;
            st = owner1 ? bi_prim_read(vm, owner1, &args[1], &p1) : ZSIL_ERR_FORMAT;
            if (st != ZSIL_OK) return st;
            return bi_ret_i4(outRet, bi_values_equal(vm, &p0, &p1) ? 1 : 0);
        }
        if (argc < 1 || zsil_is_null(&args[0])) return bi_ret_i4(outRet, 0);
        ZsilValue pv, ov;
        ZsilStatus st = bi_prim_read(vm, owner, thisVal, &pv);
        if (st != ZSIL_OK) return st;
        ZsilClass *oCls = zsil_class_of_value(vm, &args[0]);
        if (!oCls) return bi_ret_i4(outRet, 0);
        st = bi_prim_read(vm, oCls, &args[0], &ov);
        if (st != ZSIL_OK) return st;
        return bi_ret_i4(outRet, bi_values_equal(vm, &pv, &ov) ? 1 : 0);
    }
    if (strcmp(name, "CompareTo") == 0 && argc >= 1) {
        if (zsil_is_null(&args[0])) return bi_ret_i4(outRet, 1);
        ZsilValue pv, ov;
        ZsilStatus st = bi_prim_read(vm, owner, thisVal, &pv);
        if (st != ZSIL_OK) return st;
        ZsilClass *oCls = zsil_class_of_value(vm, &args[0]);
        if (!oCls) return bi_ret_i4(outRet, 1);
        st = bi_prim_read(vm, oCls, &args[0], &ov);
        if (st != ZSIL_OK) return st;
        if (pv.kind == ZSIL_V_R4 || pv.kind == ZSIL_V_R8 || ov.kind == ZSIL_V_R4 || ov.kind == ZSIL_V_R8) {
            double a = zsil_value_as_double(&pv), b = zsil_value_as_double(&ov);
            return bi_ret_i4(outRet, a < b ? -1 : (a > b ? 1 : 0));
        }
        int64_t a = zsil_value_as_i64(&pv), b = zsil_value_as_i64(&ov);
        return bi_ret_i4(outRet, a < b ? -1 : (a > b ? 1 : 0));
    }
    if (strcmp(name, "ToString") == 0) {
        ZsilValue pv;
        ZsilStatus st = bi_prim_read(vm, owner, thisVal, &pv);
        if (st != ZSIL_OK) return st;
        if (id == ZSIL_BUILTIN_BOOLEAN) return bi_ret_string_utf8(vm, outRet, zsil_value_as_i64(&pv) ? "True" : "False");
        if (id == ZSIL_BUILTIN_CHAR) {
            uint16_t ch = (uint16_t)zsil_value_as_i64(&pv);
            ZsilValue res;
            st = zsil_new_string_utf16(vm, &ch, 1, &res);
            if (st != ZSIL_OK) return st;
            return bi_ret_obj(outRet, &res);
        }
        if (argc >= 1 && !bi_str_is_null(&args[0])) {
            ZsilRtType *p0 = NULL;
            bi_get_arg_rt(vm, inst, 0, &p0);
            if (p0 && p0->kind == 0x0E) {
                BiU16Buf b;
                memset(&b, 0, sizeof(b));
                char *fmt = zsil_string_to_utf8(vm, &args[0]);
                int plus = fmt && strchr(fmt, '+') != NULL;
                if (pv.kind == ZSIL_V_I4 || pv.kind == ZSIL_V_I8) {
                    int64_t iv = pv.v.i;
                    if (fmt && (strchr(fmt, 'X') || strchr(fmt, 'x'))) {
                        char buf[64];
                        const char *f = fmt;
                        while (*f == 'X' || *f == 'x' || (*f >= '0' && *f <= '9')) f++;
                        char zero = 0;
                        for (const char *q = fmt; q < f && q - fmt < 7; q++) if (*q >= '0' && *q <= '9') zero = 1;
                        (void)zero;
                        int width = 0, hexUpper = strchr(fmt, 'X') != NULL;
                        for (const char *q = fmt + 1; *q >= '0' && *q <= '9'; q++) width = width * 10 + (*q - '0');
                        if (hexUpper) {
                            if (width > 0) snprintf(buf, sizeof(buf), "%0*llX", width, (unsigned long long)iv);
                            else snprintf(buf, sizeof(buf), "%llX", (unsigned long long)iv);
                        } else {
                            if (width > 0) snprintf(buf, sizeof(buf), "%0*llx", width, (unsigned long long)iv);
                            else snprintf(buf, sizeof(buf), "%llx", (unsigned long long)iv);
                        }
                        bi_ub_append_ascii(&b, buf);
                    } else {
                        char buf[64];
                        if (fmt && strchr(fmt, 'N')) snprintf(buf, sizeof(buf), "%lld", (long long)iv);
                        else if (fmt && (strchr(fmt, 'D') || strchr(fmt, 'd'))) {
                            int width = 0;
                            for (const char *q = fmt + 1; *q >= '0' && *q <= '9'; q++) width = width * 10 + (*q - '0');
                            if (width > 0) snprintf(buf, sizeof(buf), "%0*lld", width, (long long)iv);
                            else snprintf(buf, sizeof(buf), "%lld", (long long)iv);
                        } else snprintf(buf, sizeof(buf), "%lld", (long long)iv);
                        bi_ub_append_ascii(&b, buf);
                    }
                } else {
                    char buf[128];
                    if (pv.kind == ZSIL_V_R4) snprintf(buf, sizeof(buf), "%.7g", (double)pv.v.f);
                    else snprintf(buf, sizeof(buf), "%.15g", pv.v.d);
                    bi_ub_append_ascii(&b, buf);
                }
                (void)plus;
                return bi_ub_to_string(vm, &b, outRet);
            }
        }
        ZsilValue sv;
        if (bi_value_to_string(vm, &pv, &sv) != ZSIL_OK) return ZSIL_ERR_FORMAT;
        return bi_ret_obj(outRet, &sv);
    }
    if (strcmp(name, "CompareTo") == 0) return bi_ret_i4(outRet, 0);
    if (strcmp(name, "GetTypeCode") == 0) return bi_ret_i4(outRet, (int32_t)(id - ZSIL_BUILTIN_BOOLEAN + 3));
    if (id == ZSIL_BUILTIN_CHAR) {
        if (strcmp(name, "IsDigit") == 0 && argc == 1) { int64_t c = zsil_value_as_i64(&args[0]); return bi_ret_i4(outRet, c >= '0' && c <= '9'); }
        if (strcmp(name, "IsLetter") == 0 && argc == 1) { int64_t c = zsil_value_as_i64(&args[0]); return bi_ret_i4(outRet, (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')); }
        if (strcmp(name, "IsWhiteSpace") == 0 && argc == 1) { int64_t c = zsil_value_as_i64(&args[0]); return bi_ret_i4(outRet, c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'); }
        if (strcmp(name, "ToLowerInvariant") == 0 || strcmp(name, "ToLower") == 0) { int64_t c = zsil_value_as_i64(&args[0]); return bi_ret_i4(outRet, (c >= 'A' && c <= 'Z') ? c + 32 : c); }
        if (strcmp(name, "ToUpperInvariant") == 0 || strcmp(name, "ToUpper") == 0) { int64_t c = zsil_value_as_i64(&args[0]); return bi_ret_i4(outRet, (c >= 'a' && c <= 'z') ? c - 32 : c); }
    }
    int done = 0;
    ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
    if (done || st != ZSIL_OK) return st;
    zsil_set_error(vm, "unsupported builtin method %s.%s/%d", owner->typeName ? owner->typeName : "?", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static int bi_read_intptr_bits(ZsilVm *vm, const ZsilValue *v, int64_t *out) {
    if (!v) return 0;
    if (v->kind == ZSIL_V_I4 || v->kind == ZSIL_V_I8) { *out = v->v.i; return 1; }
    if (v->kind == ZSIL_V_OBJ && v->v.p) {
        ZsilManagedObject *mo = (ZsilManagedObject *)v->v.p;
        if (mo->kind == ZSIL_MOBJ_OBJECT) { memcpy(out, mo->data, 8); return 1; }
    }
    if (v->kind == ZSIL_V_BYREF && v->v.p) { memcpy(out, v->v.p, 8); return 1; }
    if (v->kind == ZSIL_V_VT) { memcpy(out, v->aux ? v->aux : (const void *)v->inlineData, 8); return 1; }
    (void)vm;
    return 0;
}

static int bi_make_intptr_value(ZsilValue *out, int64_t bits) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_VT;
    out->size = 8;
    memcpy(out->inlineData, &bits, 8);
    return 1;
}

static ZsilStatus bi_intptr_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) {
        if (argc >= 1 && !zsil_is_null(thisVal)) {
            int64_t bits = 0;
            if (args[0].kind == ZSIL_V_OBJ && args[0].v.p) {
                ZsilManagedObject *mo = (ZsilManagedObject *)args[0].v.p;
                if (mo->kind == ZSIL_MOBJ_OBJECT) memcpy(&bits, mo->data, 8);
            } else if (!bi_read_intptr_bits(vm, &args[0], &bits)) {
                bits = zsil_value_as_i64(&args[0]);
            }
            void *addr = bi_receiver_addr(vm, thisVal);
            if (!addr) return ZSIL_ERR_FORMAT;
            memcpy(addr, &bits, 8);
        }
        return ZSIL_OK;
    }
    if (strcmp(name, "op_Explicit") == 0 || strcmp(name, "op_Implicit") == 0 || strcmp(name, "op_Equality") == 0 || strcmp(name, "op_Inequality") == 0 || strcmp(name, "op_Addition") == 0 || strcmp(name, "op_Subtraction") == 0) {
        if (argc >= 2) {
            if (strcmp(name, "op_Equality") == 0 || strcmp(name, "op_Inequality") == 0) {
                int64_t a = 0, b = 0;
                bi_read_intptr_bits(vm, &args[0], &a);
                bi_read_intptr_bits(vm, &args[1], &b);
                int eq = a == b;
                return bi_ret_i4(outRet, strcmp(name, "op_Equality") == 0 ? eq : !eq);
            }
            int64_t a = 0, b = 0;
            if (!bi_read_intptr_bits(vm, &args[0], &a)) a = zsil_value_as_i64(&args[0]);
            if (!bi_read_intptr_bits(vm, &args[1], &b)) b = zsil_value_as_i64(&args[1]);
            int64_t r = 0;
            if (strcmp(name, "op_Addition") == 0) r = a + b;
            else if (strcmp(name, "op_Subtraction") == 0) r = a - b;
            else {
                const ZsilValue *which = &args[0];
                const ZsilValue *other = &args[1];
                int64_t tmp = 0;
                if (inst->returnType && inst->returnType->kind == ZSIL_RT_VALUETYPE) {
                    ZsilClass *rc = inst->returnType->cls;
                    if (!rc || (rc->builtinId != ZSIL_BUILTIN_INTPTR && rc->builtinId != ZSIL_BUILTIN_UINTPTR)) {
                        which = &args[1];
                        other = &args[0];
                    }
                }
                if (!bi_read_intptr_bits(vm, which, &tmp)) tmp = zsil_value_as_i64(which);
                if (which == &args[0] && other == &args[1] && args[1].kind == ZSIL_V_VT) {
                    if (!bi_read_intptr_bits(vm, &args[0], &tmp)) tmp = zsil_value_as_i64(other);
                }
                r = tmp;
            }
            if (inst->returnType && inst->returnType->kind != ZSIL_RT_VALUETYPE) {
                if (inst->returnType->kind == 0x08) return bi_ret_i4(outRet, (int32_t)r);
                return bi_ret_i8(outRet, r);
            }
            ZsilValue vt;
            bi_make_intptr_value(&vt, r);
            if (outRet) *outRet = vt;
            return ZSIL_OK;
        }
    }
    if (inst->hasThis && bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    if (strcmp(name, "get_Zero") == 0) {
        ZsilValue r = {0};
        if (inst->returnType && inst->returnType->kind == ZSIL_RT_VALUETYPE) {
            bi_make_intptr_value(&r, 0);
        } else {
            bi_ret_i8(&r, 0);
        }
        if (outRet) *outRet = r;
        return ZSIL_OK;
    }
    if (strcmp(name, "ToInt64") == 0) {
        int64_t bits = 0;
        if (!bi_read_intptr_bits(vm, thisVal, &bits)) return ZSIL_ERR_FORMAT;
        return bi_ret_i8(outRet, bits);
    }
    if (strcmp(name, "ToInt32") == 0) {
        int64_t bits = 0;
        if (!bi_read_intptr_bits(vm, thisVal, &bits)) return ZSIL_ERR_FORMAT;
        return bi_ret_i4(outRet, (int32_t)bits);
    }
    if (strcmp(name, "ToPointer") == 0) {
        int64_t bits = 0;
        if (!bi_read_intptr_bits(vm, thisVal, &bits)) return ZSIL_ERR_FORMAT;
        return bi_ret_i8(outRet, bits);
    }
    if (strcmp(name, "ToString") == 0) {
        int64_t bits = 0;
        if (!bi_read_intptr_bits(vm, thisVal, &bits)) bits = 0;
        char buf[48];
        snprintf(buf, sizeof(buf), "%lld", (long long)bits);
        return bi_ret_string_utf8(vm, outRet, buf);
    }
    if (strcmp(name, "Add") == 0 && argc == 2) {
        int64_t a = 0, b = 0, r = 0;
        if (!bi_read_intptr_bits(vm, &args[0], &a)) a = zsil_value_as_i64(&args[0]);
        if (!bi_read_intptr_bits(vm, &args[1], &b)) b = zsil_value_as_i64(&args[1]);
        r = a + b;
        ZsilValue vt;
        bi_make_intptr_value(&vt, r);
        if (outRet) *outRet = vt;
        return ZSIL_OK;
    }
    int done = 0;
    ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
    if (done || st != ZSIL_OK) return st;
    (void)owner;
    zsil_set_error(vm, "unsupported builtin method IntPtr.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static ZsilStatus bi_enum_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) return ZSIL_OK;
    if (!inst->hasThis) {
        if (strcmp(name, "ToObject") == 0 && argc == 2) {
            int64_t v = 0;
            bi_value_to_i64_any(vm, &args[1], &v);
            return bi_typed_ret(vm, inst, outRet, v, (double)v, 0);
        }
        if (strcmp(name, "Parse") == 0 && argc >= 1) {
            if (bi_str_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "value");
            char *s = zsil_string_to_utf8(vm, &args[0]);
            int64_t v = s ? strtoll(s, NULL, 10) : 0;
            return bi_typed_ret(vm, inst, outRet, v, (double)v, 0);
        }
        if (strcmp(name, "GetNames") == 0 || strcmp(name, "GetValues") == 0) return bi_ret_null(outRet);
        if (strcmp(name, "GetValues") == 0 || strcmp(name, "GetNames") == 0) return bi_ret_null(outRet);
        if (strcmp(name, "IsDefined") == 0) return bi_ret_i4(outRet, 1);
        if (strcmp(name, "GetUnderlyingType") == 0 && argc == 1) {
            ZsilClass *tc = NULL;
            if (bi_extract_type(vm, &args[0], &tc) == ZSIL_OK && tc && tc->isEnum && tc->parent) {
                return zsil_builtin_type_object(vm, tc->parent, outRet);
            }
            return bi_ret_null(outRet);
        }
    }
    if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    int64_t tv = 0;
    if (!bi_value_to_i64_any(vm, thisVal, &tv)) return ZSIL_ERR_FORMAT;
    if (strcmp(name, "ToString") == 0) {
        if (argc >= 1 && !bi_str_is_null(&args[0])) {
            char *fmt = zsil_string_to_utf8(vm, &args[0]);
            if (fmt && strchr(fmt, 'X')) return bi_ret_string_utf8(vm, outRet, "0");
        }
        char buf[48];
        if (owner && owner->isEnum) {
            ZsilClass *underlying = owner->parent ? owner : NULL;
            (void)underlying;
        }
        snprintf(buf, sizeof(buf), "%lld", (long long)tv);
        return bi_ret_string_utf8(vm, outRet, buf);
    }
    if (strcmp(name, "HasFlag") == 0 && argc == 1) {
        int64_t fv = 0;
        bi_value_to_i64_any(vm, &args[0], &fv);
        return bi_ret_i4(outRet, ((tv & fv) == fv) ? 1 : 0);
    }
    if (strcmp(name, "CompareTo") == 0 && argc == 1) {
        int64_t ov = 0;
        bi_value_to_i64_any(vm, &args[0], &ov);
        return bi_ret_i4(outRet, tv < ov ? -1 : (tv > ov ? 1 : 0));
    }
    int done = 0;
    ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
    if (done || st != ZSIL_OK) return st;
    zsil_set_error(vm, "unsupported builtin method Enum.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static int bi_param_is_byref_rt(ZsilVm *vm, ZsilMethodInst *inst, int idx, ZsilRtType **outElem) {
    if (outElem) *outElem = NULL;
    if (!inst || idx < 0 || idx >= inst->paramCount || !inst->paramTypes) return 0;
    ZsilRtType *rt = inst->paramTypes[idx];
    if (rt && rt->kind == ZSIL_RT_BYREF) {
        if (outElem) *outElem = rt->elem;
        return 1;
    }
    (void)vm;
    return 0;
}

static ZsilStatus bi_math_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    int isMathF = owner && owner->typeName && strncmp(owner->typeName, "MathF", 5) == 0;
    double a = argc > 0 ? zsil_value_as_double(&args[0]) : 0.0;
    double b = argc > 1 ? zsil_value_as_double(&args[1]) : 0.0;
    double c = argc > 2 ? zsil_value_as_double(&args[2]) : 0.0;
    int64_t ia = argc > 0 ? zsil_value_as_i64(&args[0]) : 0;
    int64_t ib = argc > 1 ? zsil_value_as_i64(&args[1]) : 0;
    int64_t ic = argc > 2 ? zsil_value_as_i64(&args[2]) : 0;
    double r = 0.0;
    int64_t ir = 0;
    int isInt = 0;
    uint8_t retKind = inst->returnType ? inst->returnType->kind : 0x0D;
    int retIsFloat = (retKind == 0x0C || retKind == 0x0D);
    if (strcmp(name, "Abs") == 0) {
        if (retIsFloat) r = fabs(a);
        else { isInt = 1; ir = ia < 0 ? -ia : ia; }
    } else if (strcmp(name, "Sqrt") == 0) r = sqrt(a);
    else if (strcmp(name, "Cbrt") == 0) r = cbrt(a);
    else if (strcmp(name, "Pow") == 0) r = pow(a, b);
    else if (strcmp(name, "Exp") == 0) r = exp(a);
    else if (strcmp(name, "Log") == 0) r = argc >= 2 ? log(a) / log(b) : log(a);
    else if (strcmp(name, "Log10") == 0) r = log10(a);
    else if (strcmp(name, "Log2") == 0) r = log2(a);
    else if (strcmp(name, "Sin") == 0) r = sin(a);
    else if (strcmp(name, "Cos") == 0) r = cos(a);
    else if (strcmp(name, "Tan") == 0) r = tan(a);
    else if (strcmp(name, "Asin") == 0) r = asin(a);
    else if (strcmp(name, "Acos") == 0) r = acos(a);
    else if (strcmp(name, "Atan") == 0) r = atan(a);
    else if (strcmp(name, "Atan2") == 0) r = atan2(a, b);
    else if (strcmp(name, "Sinh") == 0) r = sinh(a);
    else if (strcmp(name, "Cosh") == 0) r = cosh(a);
    else if (strcmp(name, "Tanh") == 0) r = tanh(a);
    else if (strcmp(name, "Floor") == 0) r = floor(a);
    else if (strcmp(name, "Ceiling") == 0) r = ceil(a);
    else if (strcmp(name, "Truncate") == 0) r = trunc(a);
    else if (strcmp(name, "Round") == 0) {
        int digits = argc >= 2 ? (int)ib : 0;
        if (retIsFloat || argc >= 2) {
            double scale = pow(10.0, digits);
            r = round(a * scale) / scale;
        } else {
            isInt = 1;
            ir = (int64_t)llround(a);
        }
    } else if (strcmp(name, "Sign") == 0) {
        isInt = 1;
        if (a > 0) ir = 1; else if (a < 0) ir = -1; else ir = 0;
    } else if (strcmp(name, "Min") == 0) {
        if (retIsFloat) r = a < b ? a : b;
        else { isInt = 1; ir = ia < ib ? ia : ib; }
    } else if (strcmp(name, "Max") == 0) {
        if (retIsFloat) r = a > b ? a : b;
        else { isInt = 1; ir = ia > ib ? ia : ib; }
    } else if (strcmp(name, "Clamp") == 0) {
        if (retIsFloat) { double v = a < c ? c : (a > b ? b : a); r = v; }
        else { int64_t v = ia < ic ? ic : (ia > ib ? ib : ia); isInt = 1; ir = v; }
    } else if (strcmp(name, "FusedMultiplyAdd") == 0) r = fma(a, b, c);
    else if (strcmp(name, "IEEERemainder") == 0) r = remainder(a, b);
    else if (strcmp(name, "BitDecrement") == 0) r = nextafter(a, -INFINITY);
    else if (strcmp(name, "BitIncrement") == 0) r = nextafter(a, INFINITY);
    else if (strcmp(name, "CopySign") == 0) r = copysign(a, b);
    else if (strcmp(name, "DivRem") == 0 && argc >= 4) {
        int64_t q = ib != 0 ? ia / ib : 0;
        int64_t rem = ib != 0 ? ia % ib : 0;
        ZsilRtType *elem = NULL;
        if (bi_param_is_byref_rt(vm, inst, 2, &elem) && !zsil_is_null(&args[2]) && args[2].v.p) {
            ZsilValue rv = {0};
            rv.kind = (elem && (elem->kind == 0x0A || elem->kind == 0x0B)) ? ZSIL_V_I8 : ZSIL_V_I4;
            rv.v.i = rem;
            zsil_value_to_address(vm, elem ? elem : zsil_rt_primitive(vm, 0x08), &rv, args[2].v.p);
        }
        return bi_typed_ret(vm, inst, outRet, q, (double)q, 0);
    } else if (strcmp(name, "BigMul") == 0) {
        return bi_ret_i8(outRet, (int64_t)ia * (int64_t)ib);
    } else {
        zsil_set_error(vm, "unsupported builtin method Math.%s/%d", name, argc);
        return ZSIL_ERR_UNSUPPORTED;
    }
    (void)isMathF;
    if (retIsFloat) {
        if (retKind == 0x0C) return bi_ret_r4(outRet, (float)r);
        return bi_ret_r8(outRet, r);
    }
    if (isInt || isMathF) return bi_typed_ret(vm, inst, outRet, ir, (double)ir, 0);
    return bi_typed_ret(vm, inst, outRet, (int64_t)r, r, 1);
}

static void bi_int_to_base(int64_t value, int base, BiU16Buf *out) {
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    if (base < 2 || base > 36) base = 10;
    uint64_t uv;
    int neg = 0;
    if (value < 0 && base == 10) { neg = 1; uv = (uint64_t)(-(value + 1)) + 1; }
    else uv = (uint64_t)value;
    char tmp[80];
    int n = 0;
    do {
        tmp[n++] = digits[uv % (uint64_t)base];
        uv /= (uint64_t)base;
    } while (uv && n < (int)sizeof(tmp));
    if (neg) bi_ub_append_ascii(out, "-");
    while (n > 0) {
        uint16_t ch = (uint16_t)(uint8_t)tmp[--n];
        bi_ub_append(out, &ch, 1);
    }
}

static ZsilStatus bi_convert_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, "ToString") == 0) {
        if (argc < 1 || zsil_is_null(&args[0])) {
            if (inst->paramCount >= 1) {
                ZsilRtType *p0 = inst->paramTypes ? inst->paramTypes[0] : NULL;
                if (p0 && p0->kind != 0x0E) return bi_ret_string_utf8(vm, outRet, "");
            }
            return bi_ret_string_utf8(vm, outRet, "");
        }
        if (argc >= 2 && args[1].kind == ZSIL_V_I4 && inst->paramCount >= 2) {
            ZsilRtType *p1 = inst->paramTypes[1];
            if (p1 && p1->kind == 0x08) {
                int base = (int)zsil_value_as_i64(&args[1]);
                BiU16Buf b;
                memset(&b, 0, sizeof(b));
                ZsilValue num = args[0];
                if (num.kind == ZSIL_V_OBJ && num.v.p) {
                    ZsilManagedObject *mo = (ZsilManagedObject *)num.v.p;
                    if (mo->kind == ZSIL_MOBJ_OBJECT) {
                        uint8_t et = bi_prim_et_for_builtin(bi_builtin_of_class(vm, mo->cls));
                        if (et) zsil_value_from_address(vm, zsil_rt_primitive(vm, et), mo->data, &num);
                    }
                }
                int64_t iv = 0;
                if (num.kind == ZSIL_V_I4 || num.kind == ZSIL_V_I8) iv = num.v.i;
                else if (num.kind == ZSIL_V_R4) iv = (int64_t)num.v.f;
                else if (num.kind == ZSIL_V_R8) iv = (int64_t)num.v.d;
                else iv = zsil_value_as_i64(&num);
                bi_int_to_base(iv, base, &b);
                return bi_ub_to_string(vm, &b, outRet);
            }
        }
        ZsilValue sv;
        if (bi_value_to_string(vm, &args[0], &sv) != ZSIL_OK) return ZSIL_ERR_UNSUPPORTED;
        return bi_ret_obj(outRet, &sv);
    }
    if (strcmp(name, "ToBoolean") == 0 && argc >= 1) {
        if (zsil_is_null(&args[0])) return bi_ret_i4(outRet, 0);
        ZsilValue sv;
        if (args[0].kind == ZSIL_V_OBJ) {
            ZsilClass *sc = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
            if (zsil_class_of_value(vm, &args[0]) == sc) {
                char *s = zsil_string_to_utf8(vm, &args[0]);
                int truth = 0;
                if (s) {
                    while (*s == ' ') s++;
                    if ((s[0] == 't' || s[0] == 'T') || strcmp(s, "1") == 0) truth = 1;
                    else if (!((s[0] == 'f' || s[0] == 'F') || strcmp(s, "0") == 0) && *s) truth = 1;
                }
                return bi_ret_i4(outRet, truth);
            }
        }
        if (args[0].kind == ZSIL_V_R4 || args[0].kind == ZSIL_V_R8) return bi_ret_i4(outRet, zsil_value_as_double(&args[0]) != 0.0 ? 1 : 0);
        int64_t iv = 0;
        bi_value_to_i64_any(vm, &args[0], &iv);
        (void)sv;
        return bi_ret_i4(outRet, iv != 0 ? 1 : 0);
    }
    if (strcmp(name, "FromBase64String") == 0 && argc == 1) {
        static const int8_t dec[128] = {
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
            52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
            -1,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,
            15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
            -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
            41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1
        };
        if (bi_str_is_null(&args[0])) return zsil_throw_builtin(vm, "System.ArgumentNullException", "s");
        uint32_t slen = bi_str_len(vm, &args[0]);
        const uint16_t *sc = bi_str_data(vm, &args[0]);
        uint8_t *bytes = (uint8_t *)malloc(slen + 1);
        uint32_t n = 0;
        if (!bytes) return ZSIL_ERR_MEMORY;
        int acc = 0, bits = 0;
        for (uint32_t i = 0; i < slen; i++) {
            uint16_t ch = sc[i];
            if (ch == '=' || ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t') continue;
            if (ch >= 128 || dec[ch] < 0) { free(bytes); return zsil_throw_builtin(vm, "System.FormatException", "The input is not a valid Base-64 string."); }
            acc = (acc << 6) | dec[ch];
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                bytes[n++] = (uint8_t)((acc >> bits) & 0xFF);
            }
        }
        ZsilRtType *rt = zsil_rt_primitive(vm, 0x05);
        ZsilValue arr;
        ZsilStatus st = zsil_array_new(vm, rt, n, &arr);
        if (st == ZSIL_OK) {
            ZsilManagedObject *mo = (ZsilManagedObject *)arr.v.p;
            memcpy(mo->data, bytes, n);
            if (outRet) *outRet = arr;
        }
        free(bytes);
        return st;
    }
    /* numeric conversions */
    if (argc < 1) return ZSIL_ERR_FORMAT;
    if (zsil_is_null(&args[0])) {
        if (strcmp(name, "ToInt32") == 0 || strcmp(name, "ToInt64") == 0 || strcmp(name, "ToInt16") == 0 || strcmp(name, "ToSByte") == 0 || strcmp(name, "ToByte") == 0 || strcmp(name, "ToUInt16") == 0 || strcmp(name, "ToUInt32") == 0 || strcmp(name, "ToUInt64") == 0) return bi_ret_i4(outRet, 0);
        return bi_ret_r8(outRet, 0.0);
    }
    ZsilClass *argCls = zsil_class_of_value(vm, &args[0]);
    ZsilClass *strCls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
    int isStr = argCls == strCls || (args[0].kind == ZSIL_V_OBJ && argCls && argCls->typeName && strcmp(argCls->typeName, "String") == 0 && vm->hasHost);
    int64_t iv = 0;
    double dv = 0.0;
    if (isStr) {
        char *s = zsil_string_to_utf8(vm, &args[0]);
        if (!s) return zsil_throw_builtin(vm, "System.FormatException", "Input string was not in a correct format.");
        int base = 10;
        if (argc >= 2 && args[1].kind == ZSIL_V_I4 && inst->paramCount >= 2 && inst->paramTypes[1] && inst->paramTypes[1]->kind == 0x08) base = (int)args[1].v.i;
        char *end = NULL;
        if (strcmp(name, "ToDouble") == 0 || strcmp(name, "ToSingle") == 0 || strcmp(name, "ToDecimal") == 0) {
            dv = strtod(s, &end);
        } else {
            iv = base == 10 ? strtoll(s, &end, 10) : strtoll(s, &end, base);
            dv = (double)iv;
        }
        if (!s[0] || (end && end == s)) return zsil_throw_builtin(vm, "System.FormatException", "Input string was not in a correct format.");
    } else {
        if (strcmp(name, "ToDouble") == 0 || strcmp(name, "ToSingle") == 0 || strcmp(name, "ToDecimal") == 0) bi_value_to_double_any(vm, &args[0], &dv);
        else { bi_value_to_i64_any(vm, &args[0], &iv); dv = (double)iv; }
    }
    uint8_t rk = inst->returnType ? inst->returnType->kind : 0x08;
    if (rk == 0x0D) return bi_ret_r8(outRet, isStr ? dv : (double)iv);
    if (rk == 0x0C) return bi_ret_r4(outRet, (float)(isStr ? dv : (double)iv));
    if (rk == 0x0A || rk == 0x0B || rk == 0x18 || rk == 0x19) {
        if (rk == 0x0B) return bi_ret_i8(outRet, (int64_t)(uint64_t)(isStr ? dv : (double)iv));
        return bi_ret_i8(outRet, isStr ? (int64_t)dv : iv);
    }
    if (rk == 0x09 || rk == 0x07 || rk == 0x05) return bi_ret_i4(outRet, (int32_t)(uint32_t)(isStr ? dv : (double)iv));
    if (rk == 0x06 || rk == 0x04) return bi_ret_i4(outRet, (int32_t)(int16_t)(isStr ? (int64_t)dv : iv));
    if (strcmp(name, "ToChar") == 0) return bi_ret_i4(outRet, (int32_t)(uint16_t)(isStr ? dv : (double)iv));
    (void)owner;
    return bi_ret_i4(outRet, (int32_t)(isStr ? (int64_t)dv : iv));
}

typedef struct BiSbState {
    uint16_t *buf;
    uint32_t len;
    uint32_t cap;
} BiSbState;

static BiSbState *bi_sb_get(ZsilVm *vm, const ZsilValue *thisVal, int create) {
    void *addr = bi_receiver_addr(vm, thisVal);
    if (!addr) return NULL;
    BiSbState *sb = NULL;
    memcpy(&sb, addr, sizeof(void *));
    if (!sb && create) {
        sb = (BiSbState *)zsil_arena_alloc(vm, sizeof(BiSbState));
        if (!sb) return NULL;
        memset(sb, 0, sizeof(*sb));
        memcpy(addr, &sb, sizeof(void *));
    }
    return sb;
}

static int bi_sb_reserve(BiSbState *sb, uint32_t extra) {
    if (!sb) return 0;
    if (extra > 0x7FFFFFFFu - sb->len) return 0;
    uint32_t need = sb->len + extra;
    if (need <= sb->cap) return 1;
    uint32_t ncap = sb->cap ? sb->cap : 16;
    while (ncap < need) {
        if (ncap > 0x3FFFFFFFu) { ncap = need; break; }
        ncap *= 2;
    }
    uint16_t *nb = (uint16_t *)realloc(sb->buf, (size_t)ncap * sizeof(uint16_t));
    if (!nb) return 0;
    sb->buf = nb;
    sb->cap = ncap;
    return 1;
}

static int bi_sb_append_chars(BiSbState *sb, const uint16_t *chars, uint32_t n) {
    if (!sb) return 0;
    if (n == 0) return 1;
    if (!bi_sb_reserve(sb, n)) return 0;
    memcpy(sb->buf + sb->len, chars, (size_t)n * sizeof(uint16_t));
    sb->len += n;
    return 1;
}

static int bi_sb_append_ascii(BiSbState *sb, const char *text) {
    if (!sb) return 0;
    if (!text) return 1;
    size_t n = strlen(text);
    if (!bi_sb_reserve(sb, (uint32_t)n)) return 0;
    for (size_t i = 0; i < n; i++) sb->buf[sb->len + i] = (uint16_t)(uint8_t)text[i];
    sb->len += (uint32_t)n;
    return 1;
}

static ZsilStatus bi_sb_append_any(ZsilVm *vm, BiSbState *sb, const ZsilValue *val, int asChar) {
    if (!sb) return ZSIL_ERR_FORMAT;
    if (asChar) {
        uint16_t ch = (uint16_t)zsil_value_as_i64(val);
        return bi_sb_append_chars(sb, &ch, 1) ? ZSIL_OK : ZSIL_ERR_MEMORY;
    }
    if (zsil_is_null(val)) return ZSIL_OK;
    if (val->kind == ZSIL_V_OBJ && val->v.p) {
        ZsilManagedObject *mo = (ZsilManagedObject *)val->v.p;
        if (mo->kind == ZSIL_MOBJ_ARRAY) {
            uint32_t n = mo->length;
            ZsilClass *ac = mo->cls;
            ZsilRtType *elem = ac ? ac->arrayElem : NULL;
            if (elem && elem->kind == 0x03) {
                for (uint32_t i = 0; i < n; i++) {
                    ZsilValue cv;
                    if (bi_array_get_raw(vm, val, elem, i, &cv) != ZSIL_OK) return ZSIL_ERR_FORMAT;
                    uint16_t ch = (uint16_t)zsil_value_as_i64(&cv);
                    if (!bi_sb_append_chars(sb, &ch, 1)) return ZSIL_ERR_MEMORY;
                }
                return ZSIL_OK;
            }
            for (uint32_t i = 0; i < n; i++) {
                ZsilValue ev;
                if (!elem || bi_array_get_raw(vm, val, elem, i, &ev) != ZSIL_OK) continue;
                ZsilValue sv;
                if (bi_value_to_string(vm, &ev, &sv) == ZSIL_OK) bi_sb_append_chars(sb, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
            }
            return ZSIL_OK;
        }
        if (mo->kind == ZSIL_MOBJ_STRING) {
            return bi_sb_append_chars(sb, (const uint16_t *)mo->data, mo->length) ? ZSIL_OK : ZSIL_ERR_MEMORY;
        }
    }
    ZsilValue sv;
    ZsilStatus st = bi_value_to_string(vm, val, &sv);
    if (st != ZSIL_OK) return st;
    return bi_sb_append_chars(sb, bi_str_data(vm, &sv), bi_str_len(vm, &sv)) ? ZSIL_OK : ZSIL_ERR_MEMORY;
}

static ZsilStatus bi_sb_to_string(ZsilVm *vm, BiSbState *sb, ZsilValue *out) {
    if (!sb) return zsil_new_string_utf16(vm, NULL, 0, out);
    return zsil_new_string_utf16(vm, sb->buf, sb->len, out);
}

static ZsilStatus bi_stringbuilder_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) {
        if (bi_this_is_null(thisVal)) return ZSIL_ERR_FORMAT;
        BiSbState *sb = bi_sb_get(vm, thisVal, 1);
        if (!sb) return ZSIL_ERR_MEMORY;
        if (argc >= 1) {
            ZsilRtType *p0 = NULL;
            bi_get_arg_rt(vm, inst, 0, &p0);
            if (p0 && p0->kind == 0x0E) {
                if (!bi_str_is_null(&args[0])) bi_sb_append_chars(sb, bi_str_data(vm, &args[0]), bi_str_len(vm, &args[0]));
            } else if (p0 && p0->kind == 0x03 && argc >= 2) {
                int64_t count = zsil_value_as_i64(&args[1]);
                uint16_t ch = (uint16_t)zsil_value_as_i64(&args[0]);
                for (int64_t i = 0; i < count && i < 0x7FFFFFFF; i++) if (!bi_sb_append_chars(sb, &ch, 1)) return ZSIL_ERR_MEMORY;
            }
        }
        return ZSIL_OK;
    }
    if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    BiSbState *sb = bi_sb_get(vm, thisVal, 1);
    if (!sb) return ZSIL_ERR_FORMAT;
    if (strcmp(name, "Append") == 0 && argc >= 1) {
        ZsilRtType *p0 = NULL;
        bi_get_arg_rt(vm, inst, 0, &p0);
        int asChar = p0 && p0->kind == 0x03;
        if (asChar && argc >= 2) {
            int64_t count = zsil_value_as_i64(&args[1]);
            uint16_t ch = (uint16_t)zsil_value_as_i64(&args[0]);
            for (int64_t i = 0; i < count && i < 0x7FFFFFFF; i++) if (!bi_sb_append_chars(sb, &ch, 1)) return ZSIL_ERR_MEMORY;
        } else {
            ZsilStatus st = bi_sb_append_any(vm, sb, &args[0], asChar);
            if (st != ZSIL_OK) return st;
            if (argc >= 2 && args[1].kind == ZSIL_V_I4 && p0 && p0->kind != 0x1D) {
                int64_t start = 0, count = zsil_value_as_i64(&args[1]);
                (void)start;
                (void)count;
            }
        }
        return bi_ret_obj(outRet, thisVal);
    }
    if (strcmp(name, "AppendLine") == 0) {
        if (argc >= 1) {
            ZsilStatus st = bi_sb_append_any(vm, sb, &args[0], 0);
            if (st != ZSIL_OK) return st;
        }
        if (!bi_sb_append_ascii(sb, "\n")) return ZSIL_ERR_MEMORY;
        return bi_ret_obj(outRet, thisVal);
    }
    if (strcmp(name, "AppendFormat") == 0 && argc >= 1) {
        ZsilValue *vals = NULL;
        int vc = 0;
        ZsilValue fmt = args[0];
        if (argc == 2 && args[1].kind == ZSIL_V_OBJ && args[1].v.p) {
            ZsilManagedObject *mo = (ZsilManagedObject *)args[1].v.p;
            if (mo->kind == ZSIL_MOBJ_ARRAY && mo->cls && mo->cls->arrayElem) {
                vc = (int)mo->length;
                vals = (ZsilValue *)calloc((size_t)(vc ? vc : 1), sizeof(ZsilValue));
                for (int i = 0; i < vc; i++) {
                    if (bi_array_get_raw(vm, &args[1], mo->cls->arrayElem, (uint32_t)i, &vals[i]) != ZSIL_OK) { free(vals); return ZSIL_ERR_FORMAT; }
                }
            }
        }
        if (!vals) {
            vc = argc - 1;
            vals = vc > 0 ? (ZsilValue *)calloc((size_t)vc, sizeof(ZsilValue)) : NULL;
            for (int i = 0; i < vc; i++) vals[i] = args[i + 1];
        }
        ZsilValue formatted;
        ZsilStatus st = bi_string_format_impl(vm, &fmt, vals, vc, &formatted);
        free(vals);
        if (st != ZSIL_OK) return st;
        if (!bi_sb_append_chars(sb, bi_str_data(vm, &formatted), bi_str_len(vm, &formatted))) return ZSIL_ERR_MEMORY;
        return bi_ret_obj(outRet, thisVal);
    }
    if (strcmp(name, "ToString") == 0) {
        if (argc >= 2) {
            int64_t start = zsil_value_as_i64(&args[0]), count = zsil_value_as_i64(&args[1]);
            if (start < 0 || start > (int64_t)sb->len || count < 0 || start + count > (int64_t)sb->len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
            return zsil_new_string_utf16(vm, sb->buf + start, (uint32_t)count, outRet);
        }
        return bi_sb_to_string(vm, sb, outRet);
    }
    if (strcmp(name, "get_Length") == 0) return bi_ret_i4(outRet, (int32_t)sb->len);
    if (strcmp(name, "get_Capacity") == 0) return bi_ret_i4(outRet, (int32_t)(sb->cap ? sb->cap : 16));
    if (strcmp(name, "set_Capacity") == 0 && argc == 1) {
        int64_t cap = zsil_value_as_i64(&args[0]);
        if (cap < (int64_t)sb->len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "capacity");
        if (cap > 0x7FFFFFFF) return ZSIL_ERR_MEMORY;
        if (!bi_sb_reserve(sb, (uint32_t)cap > sb->len ? (uint32_t)cap - sb->len : 0)) return ZSIL_ERR_MEMORY;
        sb->cap = (uint32_t)cap;
        return ZSIL_OK;
    }
    if (strcmp(name, "set_Length") == 0 && argc == 1) {
        int64_t nlen = zsil_value_as_i64(&args[0]);
        if (nlen < 0 || nlen > 0x7FFFFFFF) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "value");
        if ((uint32_t)nlen > sb->len) {
            if (!bi_sb_reserve(sb, (uint32_t)nlen - sb->len)) return ZSIL_ERR_MEMORY;
            memset(sb->buf + sb->len, 0, ((size_t)nlen - sb->len) * sizeof(uint16_t));
        }
        sb->len = (uint32_t)nlen;
        return ZSIL_OK;
    }
    if (strcmp(name, "Clear") == 0) { sb->len = 0; return bi_ret_obj(outRet, thisVal); }
    if (strcmp(name, "get_Chars") == 0 && argc == 1) {
        int64_t idx = zsil_value_as_i64(&args[0]);
        if (idx < 0 || idx >= (int64_t)sb->len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        return bi_ret_i4(outRet, sb->buf[idx]);
    }
    if (strcmp(name, "set_Chars") == 0 && argc == 2) {
        int64_t idx = zsil_value_as_i64(&args[0]);
        if (idx < 0 || idx >= (int64_t)sb->len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        sb->buf[idx] = (uint16_t)zsil_value_as_i64(&args[1]);
        return ZSIL_OK;
    }
    if (strcmp(name, "Insert") == 0 && argc >= 2) {
        int64_t idx = zsil_value_as_i64(&args[0]);
        if (idx < 0 || idx > (int64_t)sb->len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "index");
        ZsilValue sv;
        ZsilStatus st = bi_value_to_string(vm, &args[1], &sv);
        if (st != ZSIL_OK) return st;
        uint32_t n = bi_str_len(vm, &sv);
        const uint16_t *chars = bi_str_data(vm, &sv);
        if (!bi_sb_reserve(sb, n)) return ZSIL_ERR_MEMORY;
        memmove(sb->buf + idx + n, sb->buf + idx, ((size_t)sb->len - (uint32_t)idx) * sizeof(uint16_t));
        memcpy(sb->buf + idx, chars, (size_t)n * sizeof(uint16_t));
        sb->len += n;
        return bi_ret_obj(outRet, thisVal);
    }
    if (strcmp(name, "Remove") == 0 && argc == 2) {
        int64_t start = zsil_value_as_i64(&args[0]), count = zsil_value_as_i64(&args[1]);
        if (start < 0 || count < 0 || start + count > (int64_t)sb->len) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        memmove(sb->buf + start, sb->buf + start + count, ((size_t)sb->len - (size_t)(start + count)) * sizeof(uint16_t));
        sb->len -= (uint32_t)count;
        return bi_ret_obj(outRet, thisVal);
    }
    if (strcmp(name, "Replace") == 0 && argc >= 2) {
        ZsilValue oldv, newv;
        ZsilStatus st = bi_value_to_string(vm, &args[0], &oldv);
        if (st != ZSIL_OK) return st;
        st = bi_value_to_string(vm, &args[1], &newv);
        if (st != ZSIL_OK) return st;
        uint32_t olen = bi_str_len(vm, &oldv), nlen = bi_str_len(vm, &newv);
        const uint16_t *oc = bi_str_data(vm, &oldv), *nc = bi_str_data(vm, &newv);
        if (olen == 0) return ZSIL_ERR_FORMAT;
        BiSbState out;
        memset(&out, 0, sizeof(out));
        uint32_t i = 0;
        while (i < sb->len) {
            int hit = bi_str_find(vm, sb->len, sb->buf, olen, oc, i, 0);
            if (hit < 0) { bi_sb_append_chars(&out, sb->buf + i, sb->len - i); break; }
            bi_sb_append_chars(&out, sb->buf + i, (uint32_t)hit - i);
            bi_sb_append_chars(&out, nc, nlen);
            i = (uint32_t)hit + olen;
        }
        free(sb->buf);
        sb->buf = out.buf;
        sb->len = out.len;
        sb->cap = out.cap;
        return bi_ret_obj(outRet, thisVal);
    }
    if (strcmp(name, "EnsureCapacity") == 0 && argc == 1) {
        int64_t cap = zsil_value_as_i64(&args[0]);
        if (cap > 0x7FFFFFFF) return ZSIL_ERR_MEMORY;
        if ((uint32_t)cap > sb->cap) {
            if (!bi_sb_reserve(sb, (uint32_t)cap - sb->len)) return ZSIL_ERR_MEMORY;
        }
        return bi_ret_i4(outRet, (int32_t)(sb->cap ? sb->cap : 16));
    }
    zsil_set_error(vm, "unsupported builtin method StringBuilder.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static ZsilStatus bi_console_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strncmp(name, "Write", 5) != 0) {
        zsil_set_error(vm, "unsupported builtin method Console.%s/%d", name, argc);
        return ZSIL_ERR_UNSUPPORTED;
    }
    int newline = strcmp(name, "WriteLine") == 0;
    BiU16Buf b;
    memset(&b, 0, sizeof(b));
    if (argc >= 2 && bi_str_data(vm, &args[0]) && bi_str_len(vm, &args[0]) > 0) {
        ZsilRtType *p0 = NULL;
        bi_get_arg_rt(vm, inst, 0, &p0);
        if (p0 && p0->kind == 0x0E) {
            ZsilValue *vals = (ZsilValue *)zsil_arena_alloc(vm, sizeof(ZsilValue) * (size_t)(argc - 1));
            if (!vals) return ZSIL_ERR_MEMORY;
            for (int i = 1; i < argc; i++) vals[i - 1] = args[i];
            ZsilValue formatted;
            ZsilStatus st = bi_string_format_impl(vm, &args[0], vals, argc - 1, &formatted);
            if (st != ZSIL_OK) return st;
            bi_ub_append(&b, bi_str_data(vm, &formatted), bi_str_len(vm, &formatted));
        } else {
            for (int i = 0; i < argc; i++) {
                ZsilValue sv;
                if (bi_value_to_string(vm, &args[i], &sv) == ZSIL_OK) bi_ub_append(&b, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
            }
        }
    } else {
        for (int i = 0; i < argc; i++) {
            ZsilValue sv;
            if (bi_value_to_string(vm, &args[i], &sv) == ZSIL_OK) bi_ub_append(&b, bi_str_data(vm, &sv), bi_str_len(vm, &sv));
        }
    }
    if (newline) bi_ub_append_ascii(&b, "\n");
    ZsilValue text;
    ZsilStatus st = bi_ub_to_string(vm, &b, &text);
    if (st != ZSIL_OK) return st;
    char *utf8 = zsil_string_to_utf8(vm, &text);
    if (utf8) zsil_log(vm, 1, "%s", utf8);
    (void)outRet;
    return ZSIL_OK;
}

static ZsilStatus bi_runtimetypehandle_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) {
        if (argc >= 1 && !zsil_is_null(thisVal)) {
            int64_t bits = 0;
            if (!bi_read_intptr_bits(vm, &args[0], &bits)) bits = zsil_value_as_i64(&args[0]);
            void *addr = bi_receiver_addr(vm, thisVal);
            if (addr) memcpy(addr, &bits, 8);
        }
        return ZSIL_OK;
    }
    if (strcmp(name, "get_Value") == 0) {
        int64_t bits = 0;
        if (!bi_read_intptr_bits(vm, thisVal, &bits)) return ZSIL_ERR_FORMAT;
        if (inst->returnType && inst->returnType->kind == ZSIL_RT_VALUETYPE) {
            ZsilValue vt;
            bi_make_intptr_value(&vt, bits);
            if (outRet) *outRet = vt;
            return ZSIL_OK;
        }
        return bi_ret_i8(outRet, bits);
    }
    zsil_set_error(vm, "unsupported builtin method RuntimeTypeHandle.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static ZsilStatus bi_delegate_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, "Combine") == 0 && argc >= 2) {
        if (zsil_is_null(&args[0])) return bi_ret_obj(outRet, &args[1]);
        if (zsil_is_null(&args[1])) return bi_ret_obj(outRet, &args[0]);
        return bi_ret_obj(outRet, &args[0]);
    }
    if (strcmp(name, "Remove") == 0 && argc >= 2) {
        if (zsil_is_null(&args[0]) || zsil_is_null(&args[1])) return bi_ret_obj(outRet, &args[0]);
        if (args[0].v.p == args[1].v.p) return bi_ret_null(outRet);
        return bi_ret_obj(outRet, &args[0]);
    }
    if (strcmp(name, "get_HasSingleTarget") == 0) return bi_ret_i4(outRet, 1);
    if (strcmp(name, "GetInvocationList") == 0) {
        ZsilRtType *elem = inst->returnType && inst->returnType->kind == 0x1D ? inst->returnType->elem : NULL;
        if (!elem) return bi_ret_null(outRet);
        ZsilValue arr;
        ZsilStatus st = zsil_array_new(vm, elem, 1, &arr);
        if (st != ZSIL_OK) return st;
        return bi_ret_obj(outRet, &arr);
    }
    zsil_set_error(vm, "unsupported builtin method Delegate.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

typedef struct BiListState {
    ZsilValue *items;
    int32_t count;
    int32_t cap;
} BiListState;

typedef struct BiDictState {
    ZsilValue *keys;
    ZsilValue *values;
    int32_t count;
    int32_t cap;
} BiDictState;

static void *bi_state_get(ZsilVm *vm, const ZsilValue *thisVal, size_t size, int create) {
    void *addr = bi_receiver_addr(vm, thisVal);
    if (!addr) return NULL;
    void *state = NULL;
    memcpy(&state, addr, sizeof(void *));
    if (!state && create) {
        state = calloc(1, size);
        if (state) memcpy(addr, &state, sizeof(void *));
    }
    return state;
}

static int bi_list_reserve(BiListState *state, int32_t need) {
    if (need <= state->cap) return 1;
    int32_t ncap = state->cap ? state->cap : 4;
    while (ncap < need) {
        if (ncap > 0x3FFFFFFF) return 0;
        ncap *= 2;
    }
    ZsilValue *grown = (ZsilValue *)realloc(state->items, sizeof(ZsilValue) * (size_t)ncap);
    if (!grown) return 0;
    memset(grown + state->cap, 0, sizeof(ZsilValue) * (size_t)(ncap - state->cap));
    state->items = grown;
    state->cap = ncap;
    return 1;
}

static int bi_dict_reserve(BiDictState *state, int32_t need) {
    if (need <= state->cap) return 1;
    int32_t ncap = state->cap ? state->cap : 4;
    while (ncap < need) {
        if (ncap > 0x3FFFFFFF) return 0;
        ncap *= 2;
    }
    ZsilValue *newKeys = (ZsilValue *)realloc(state->keys, sizeof(ZsilValue) * (size_t)ncap);
    if (!newKeys) return 0;
    state->keys = newKeys;
    ZsilValue *newValues = (ZsilValue *)realloc(state->values, sizeof(ZsilValue) * (size_t)ncap);
    if (!newValues) return 0;
    state->values = newValues;
    memset(state->keys + state->cap, 0, sizeof(ZsilValue) * (size_t)(ncap - state->cap));
    memset(state->values + state->cap, 0, sizeof(ZsilValue) * (size_t)(ncap - state->cap));
    state->cap = ncap;
    return 1;
}

static ZsilStatus bi_ret_elem(ZsilValue *outRet, const ZsilValue *value) {
    if (!outRet) return ZSIL_OK;
    *outRet = *value;
    return ZSIL_OK;
}

static ZsilStatus bi_list_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) {
        BiListState *state = (BiListState *)bi_state_get(vm, thisVal, sizeof(BiListState), 1);
        if (!state) return ZSIL_ERR_FORMAT;
        if (argc >= 1) {
            int32_t capacity = (int32_t)zsil_value_as_i64(&args[0]);
            if (capacity > 0 && !bi_list_reserve(state, capacity)) return ZSIL_ERR_MEMORY;
        }
        return ZSIL_OK;
    }
    if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    BiListState *state = (BiListState *)bi_state_get(vm, thisVal, sizeof(BiListState), 1);
    if (!state) return ZSIL_ERR_FORMAT;
    if (strcmp(name, "get_Count") == 0) return bi_ret_i4(outRet, state->count);
    if (strcmp(name, "get_Capacity") == 0) return bi_ret_i4(outRet, state->cap);
    if (strcmp(name, "set_Capacity") == 0 && argc >= 1) {
        int32_t capacity = (int32_t)zsil_value_as_i64(&args[0]);
        if (capacity < state->count) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "capacity");
        if (!bi_list_reserve(state, capacity)) return ZSIL_ERR_MEMORY;
        return ZSIL_OK;
    }
    if (strcmp(name, "Add") == 0 && argc >= 1) {
        if (!bi_list_reserve(state, state->count + 1)) return ZSIL_ERR_MEMORY;
        state->items[state->count++] = args[0];
        return ZSIL_OK;
    }
    if (strcmp(name, "AddRange") == 0 && argc >= 1) {
        uint32_t len = 0;
        if (zsil_get_array_length(vm, &args[0], &len)) {
            ZsilRtType *elemRt = owner && owner->typeArgCount > 0 ? owner->typeArgs[0] : NULL;
            for (uint32_t i = 0; i < len; i++) {
                ZsilValue ev;
                memset(&ev, 0, sizeof(ev));
                if (elemRt) {
                    ZsilRtType *arrRt = zsil_rt_szarray(vm, elemRt);
                    void *addr = NULL;
                    if (arrRt && zsil_array_address(vm, &args[0], arrRt, i, &addr) == ZSIL_OK && addr) zsil_value_from_address(vm, elemRt, addr, &ev);
                }
                if (!bi_list_reserve(state, state->count + 1)) return ZSIL_ERR_MEMORY;
                state->items[state->count++] = ev;
            }
            return ZSIL_OK;
        }
        BiListState *other = (BiListState *)bi_state_get(vm, &args[0], sizeof(BiListState), 0);
        if (!other) return ZSIL_ERR_FORMAT;
        if (!bi_list_reserve(state, state->count + other->count)) return ZSIL_ERR_MEMORY;
        memcpy(state->items + state->count, other->items, sizeof(ZsilValue) * (size_t)other->count);
        state->count += other->count;
        return ZSIL_OK;
    }
    if (strcmp(name, "Clear") == 0) {
        state->count = 0;
        return ZSIL_OK;
    }
    if (strcmp(name, "Contains") == 0 && argc >= 1) {
        for (int32_t i = 0; i < state->count; i++) {
            if (bi_values_equal(vm, &state->items[i], &args[0])) return bi_ret_i4(outRet, 1);
        }
        return bi_ret_i4(outRet, 0);
    }
    if (strcmp(name, "IndexOf") == 0 && argc >= 1) {
        for (int32_t i = 0; i < state->count; i++) {
            if (bi_values_equal(vm, &state->items[i], &args[0])) return bi_ret_i4(outRet, i);
        }
        return bi_ret_i4(outRet, -1);
    }
    if (strcmp(name, "get_Item") == 0 && argc >= 1) {
        int32_t index = (int32_t)zsil_value_as_i64(&args[0]);
        if (index < 0 || index >= state->count) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        return bi_ret_elem(outRet, &state->items[index]);
    }
    if (strcmp(name, "set_Item") == 0 && argc >= 2) {
        int32_t index = (int32_t)zsil_value_as_i64(&args[0]);
        if (index < 0 || index >= state->count) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        state->items[index] = args[1];
        return ZSIL_OK;
    }
    if (strcmp(name, "Insert") == 0 && argc >= 2) {
        int32_t index = (int32_t)zsil_value_as_i64(&args[0]);
        if (index < 0 || index > state->count) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        if (!bi_list_reserve(state, state->count + 1)) return ZSIL_ERR_MEMORY;
        if (index < state->count) memmove(&state->items[index + 1], &state->items[index], sizeof(ZsilValue) * (size_t)(state->count - index));
        state->items[index] = args[1];
        state->count++;
        return ZSIL_OK;
    }
    if (strcmp(name, "RemoveAt") == 0 && argc >= 1) {
        int32_t index = (int32_t)zsil_value_as_i64(&args[0]);
        if (index < 0 || index >= state->count) return zsil_throw_builtin(vm, "System.ArgumentOutOfRangeException", "Index was out of range.");
        if (index + 1 < state->count) memmove(&state->items[index], &state->items[index + 1], sizeof(ZsilValue) * (size_t)(state->count - index - 1));
        state->count--;
        return ZSIL_OK;
    }
    if (strcmp(name, "Remove") == 0 && argc >= 1) {
        for (int32_t i = 0; i < state->count; i++) {
            if (!bi_values_equal(vm, &state->items[i], &args[0])) continue;
            if (i + 1 < state->count) memmove(&state->items[i], &state->items[i + 1], sizeof(ZsilValue) * (size_t)(state->count - i - 1));
            state->count--;
            return bi_ret_i4(outRet, 1);
        }
        return bi_ret_i4(outRet, 0);
    }
    if (strcmp(name, "ToArray") == 0 || strcmp(name, "CopyTo") == 0) {
        ZsilRtType *elemRt = owner && owner->typeArgCount > 0 ? owner->typeArgs[0] : NULL;
        if (!elemRt && inst->returnType && inst->returnType->kind == ZSIL_RT_SZARRAY) elemRt = inst->returnType->elem;
        if (!elemRt) return ZSIL_ERR_FORMAT;
        ZsilRtType *arrRt = zsil_rt_szarray(vm, elemRt);
        if (strcmp(name, "ToArray") == 0) {
            ZsilValue array;
            ZsilStatus st = zsil_array_new(vm, elemRt, (uint32_t)state->count, &array);
            if (st != ZSIL_OK) return st;
            for (int32_t i = 0; i < state->count; i++) {
                void *addr = NULL;
                if (zsil_array_address(vm, &array, arrRt, (uint32_t)i, &addr) != ZSIL_OK || !addr) continue;
                zsil_value_to_address(vm, elemRt, &state->items[i], addr);
            }
            return bi_ret_obj(outRet, &array);
        }
        int32_t index = argc >= 2 ? (int32_t)zsil_value_as_i64(&args[1]) : 0;
        for (int32_t i = 0; i < state->count; i++) {
            void *addr = NULL;
            if (zsil_array_address(vm, &args[0], arrRt, (uint32_t)(index + i), &addr) != ZSIL_OK || !addr) continue;
            zsil_value_to_address(vm, elemRt, &state->items[i], addr);
        }
        return ZSIL_OK;
    }
    zsil_set_error(vm, "unsupported builtin method List`1.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

static int bi_dict_find(ZsilVm *vm, BiDictState *state, const ZsilValue *key) {
    for (int32_t i = 0; i < state->count; i++) {
        if (bi_values_equal(vm, &state->keys[i], key)) return i;
    }
    return -1;
}

static ZsilStatus bi_dictionary_invoke(ZsilVm *vm, ZsilMethodInst *inst, ZsilClass *owner, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    const char *name = inst->method->name ? inst->method->name : "";
    if (strcmp(name, ".ctor") == 0) {
        BiDictState *state = (BiDictState *)bi_state_get(vm, thisVal, sizeof(BiDictState), 1);
        if (!state) return ZSIL_ERR_FORMAT;
        if (argc >= 1) {
            int32_t capacity = (int32_t)zsil_value_as_i64(&args[0]);
            if (capacity > 0 && !bi_dict_reserve(state, capacity)) return ZSIL_ERR_MEMORY;
        }
        return ZSIL_OK;
    }
    if (bi_this_is_null(thisVal)) return bi_throw_nre(vm);
    BiDictState *state = (BiDictState *)bi_state_get(vm, thisVal, sizeof(BiDictState), 1);
    if (!state) return ZSIL_ERR_FORMAT;
    if (strcmp(name, "get_Count") == 0) return bi_ret_i4(outRet, state->count);
    if (strcmp(name, "Clear") == 0) {
        state->count = 0;
        return ZSIL_OK;
    }
    if (strcmp(name, "ContainsKey") == 0 && argc >= 1) return bi_ret_i4(outRet, bi_dict_find(vm, state, &args[0]) >= 0 ? 1 : 0);
    if (strcmp(name, "ContainsValue") == 0 && argc >= 1) {
        for (int32_t i = 0; i < state->count; i++) {
            if (bi_values_equal(vm, &state->values[i], &args[0])) return bi_ret_i4(outRet, 1);
        }
        return bi_ret_i4(outRet, 0);
    }
    if (strcmp(name, "get_Item") == 0 && argc >= 1) {
        int32_t index = bi_dict_find(vm, state, &args[0]);
        if (index < 0) return zsil_throw_builtin(vm, "System.Collections.Generic.KeyNotFoundException", "The given key was not present in the dictionary.");
        return bi_ret_elem(outRet, &state->values[index]);
    }
    if (strcmp(name, "set_Item") == 0 && argc >= 2) {
        int32_t index = bi_dict_find(vm, state, &args[0]);
        if (index >= 0) {
            state->values[index] = args[1];
            return ZSIL_OK;
        }
        if (!bi_dict_reserve(state, state->count + 1)) return ZSIL_ERR_MEMORY;
        state->keys[state->count] = args[0];
        state->values[state->count] = args[1];
        state->count++;
        return ZSIL_OK;
    }
    if (strcmp(name, "Add") == 0 && argc >= 2) {
        if (bi_dict_find(vm, state, &args[0]) >= 0) return zsil_throw_builtin(vm, "System.ArgumentException", "An item with the same key has already been added.");
        if (!bi_dict_reserve(state, state->count + 1)) return ZSIL_ERR_MEMORY;
        state->keys[state->count] = args[0];
        state->values[state->count] = args[1];
        state->count++;
        return ZSIL_OK;
    }
    if (strcmp(name, "TryGetValue") == 0 && argc >= 2) {
        int32_t index = bi_dict_find(vm, state, &args[0]);
        if (index < 0) {
            return bi_ret_i4(outRet, 0);
        }
        if (args[1].kind == ZSIL_V_BYREF && args[1].v.p) {
            ZsilRtType *valRt = owner && owner->typeArgCount > 1 ? owner->typeArgs[1] : NULL;
            if (valRt) zsil_value_to_address(vm, valRt, &state->values[index], args[1].v.p);
        }
        return bi_ret_i4(outRet, 1);
    }
    if (strcmp(name, "Remove") == 0 && argc >= 1) {
        int32_t index = bi_dict_find(vm, state, &args[0]);
        if (index < 0) return bi_ret_i4(outRet, 0);
        if (index + 1 < state->count) {
            memmove(&state->keys[index], &state->keys[index + 1], sizeof(ZsilValue) * (size_t)(state->count - index - 1));
            memmove(&state->values[index], &state->values[index + 1], sizeof(ZsilValue) * (size_t)(state->count - index - 1));
        }
        state->count--;
        return bi_ret_i4(outRet, 1);
    }
    if (strcmp(name, "get_Keys") == 0 || strcmp(name, "get_Values") == 0) {
        int keys = strcmp(name, "get_Keys") == 0;
        ZsilValue listVal;
        memset(&listVal, 0, sizeof(listVal));
        ZsilClass *listCls = zsil_find_external_class(vm, "", "System.Collections.Generic", "List`1", NULL);
        if (!listCls) return bi_ret_null(outRet);
        if (zsil_new_managed_object(vm, listCls, &listVal) != ZSIL_OK) return bi_ret_null(outRet);
        BiListState *listState = (BiListState *)bi_state_get(vm, &listVal, sizeof(BiListState), 1);
        if (!listState) return bi_ret_null(outRet);
        if (!bi_list_reserve(listState, state->count)) return ZSIL_ERR_MEMORY;
        for (int32_t i = 0; i < state->count; i++) listState->items[listState->count++] = keys ? state->keys[i] : state->values[i];
        return bi_ret_obj(outRet, &listVal);
    }
    zsil_set_error(vm, "unsupported builtin method Dictionary`2.%s/%d", name, argc);
    return ZSIL_ERR_UNSUPPORTED;
}

ZsilStatus zsil_builtin_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, int *outHandled) {
    if (outHandled) *outHandled = 0;
    if (!vm || !inst || !inst->method) return ZSIL_ERR_ARG;
    ZsilClass *owner = inst->method->owner;
    if (!owner) return ZSIL_ERR_FORMAT;
    BiCategory cat = bi_category(vm, owner);
    if (outHandled) *outHandled = 1;
    if (cat == BI_CAT_ARRAY || owner->kind == ZSIL_CLASS_ARRAY || owner->isArray) {
        return bi_array_invoke(vm, inst, owner, thisVal, args, argc, outRet);
    }
    if (owner->kind == ZSIL_CLASS_BUILTIN && (owner->builtinId == ZSIL_BUILTIN_INTPTR || owner->builtinId == ZSIL_BUILTIN_UINTPTR)) {
        return bi_intptr_invoke(vm, inst, owner, thisVal, args, argc, outRet);
    }
    switch (cat) {
        case BI_CAT_OBJECT:
            return bi_object_invoke(vm, inst, thisVal, args, argc, outRet);
        case BI_CAT_STRING:
            return bi_string_invoke(vm, inst, thisVal, args, argc, outRet);
        case BI_CAT_TYPE:
            return bi_type_invoke(vm, inst, thisVal, args, argc, outRet);
        case BI_CAT_EXCEPTION:
            return bi_exception_invoke(vm, inst, thisVal, args, argc, outRet);
        case BI_CAT_ENUM:
            return bi_enum_invoke(vm, inst, owner, thisVal, args, argc, outRet);
        case BI_CAT_PRIM:
            return bi_primitive_invoke(vm, inst, owner, thisVal, args, argc, outRet);
        case BI_CAT_MATH:
            return bi_math_invoke(vm, inst, owner, args, argc, outRet);
        case BI_CAT_CONVERT:
            return bi_convert_invoke(vm, inst, owner, args, argc, outRet);
        case BI_CAT_CONSOLE:
            return bi_console_invoke(vm, inst, args, argc, outRet);
        case BI_CAT_STRINGBUILDER:
            return bi_stringbuilder_invoke(vm, inst, thisVal, args, argc, outRet);
        case BI_CAT_RUNTIMETYPEHANDLE:
            return bi_runtimetypehandle_invoke(vm, inst, thisVal, args, argc, outRet);
        case BI_CAT_DELEGATE:
            return bi_delegate_invoke(vm, inst, args, argc, outRet);
        case BI_CAT_LIST:
            return bi_list_invoke(vm, inst, owner, thisVal, args, argc, outRet);
        case BI_CAT_DICTIONARY:
            return bi_dictionary_invoke(vm, inst, owner, thisVal, args, argc, outRet);
        default:
            break;
    }
    if (owner->kind == ZSIL_CLASS_BUILTIN && owner->builtinId == 0) {
        const char *nm = inst->method->name ? inst->method->name : "";
        int done = 0;
        ZsilStatus st = bi_common_object_method(vm, inst, thisVal, args, argc, outRet, &done);
        if (done || st != ZSIL_OK) return st;
        (void)nm;
    }
    if (outHandled) *outHandled = 0;
    return ZSIL_OK;
}
