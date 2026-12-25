#include "zsil_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *zsil_tag_pointer(void *ptr, uint32_t tag) {
    return (void *)((uintptr_t)ptr | (uintptr_t)(tag & 7u));
}

void *zsil_untag_pointer(void *tagged, uint32_t *outTag) {
    if (outTag) *outTag = (uint32_t)((uintptr_t)tagged & 7u);
    return (void *)((uintptr_t)tagged & ~(uintptr_t)7u);
}

int zsil_ref_uses_host(ZsilVm *vm, const ZsilRtType *rt) {
    if (!vm || !vm->hasHost || !rt) return 0;
    switch (rt->kind) {
        case 0x0E: {
            ZsilClass *cls = rt->cls ? rt->cls : vm->stringClass;
            return cls && cls->kind == ZSIL_CLASS_HOST;
        }
        case 0x1C: {
            ZsilClass *cls = rt->cls ? rt->cls : vm->objectClass;
            return cls && cls->kind == ZSIL_CLASS_HOST;
        }
        case 0x0F:
            return 1;
        case 0x12:
        case 0x14:
        case 0x1D:
        case 0x1B:
            return rt->cls && rt->cls->kind == ZSIL_CLASS_HOST;
        default:
            return 0;
    }
}

static int is_ref_rt(const ZsilRtType *rt) {
    if (!rt) return 0;
    switch (rt->kind) {
        case 0x0E: case 0x1C: case 0x12: case 0x14: case 0x1D: return 1;
        default: return 0;
    }
}

int zsil_is_null(const ZsilValue *value) {
    if (!value) return 1;
    switch (value->kind) {
        case ZSIL_V_OBJ:
        case ZSIL_V_HOST:
        case ZSIL_V_FNPTR:
            return value->v.p == NULL;
        default:
            return 0;
    }
}

bool zsil_value_is_null(const ZsilValue *value) {
    return zsil_is_null(value) != 0;
}

void zsil_value_set_null(ZsilValue *value) {
    if (!value) return;
    memset(value, 0, sizeof(*value));
    value->kind = ZSIL_V_OBJ;
    value->v.p = NULL;
}

int zsil_value_truthy(const ZsilValue *value) {
    if (!value) return 0;
    switch (value->kind) {
        case ZSIL_V_I4:
        case ZSIL_V_I8:
        case ZSIL_V_TYPEHANDLE:
            return value->v.i != 0;
        case ZSIL_V_R4:
            return value->v.f != 0.0f;
        case ZSIL_V_R8:
            return value->v.d != 0.0;
        case ZSIL_V_OBJ:
        case ZSIL_V_HOST:
        case ZSIL_V_FNPTR:
            return value->v.p != NULL;
        default:
            return 1;
    }
}

int64_t zsil_value_as_i64(const ZsilValue *value) {
    if (!value) return 0;
    switch (value->kind) {
        case ZSIL_V_I4:
        case ZSIL_V_I8:
        case ZSIL_V_TYPEHANDLE:
            return value->v.i;
        case ZSIL_V_R4:
            return (int64_t)value->v.f;
        case ZSIL_V_R8:
            return (int64_t)value->v.d;
        case ZSIL_V_OBJ:
        case ZSIL_V_HOST:
        case ZSIL_V_FNPTR:
        case ZSIL_V_BYREF:
            return (int64_t)(intptr_t)value->v.p;
        case ZSIL_V_VT:
            if (value->size == 4) {
                int32_t v;
                memcpy(&v, zsil_value_vt_data(value), 4);
                return v;
            }
            if (value->size == 8) {
                int64_t v;
                memcpy(&v, zsil_value_vt_data(value), 8);
                return v;
            }
            return 0;
        default:
            return 0;
    }
}

double zsil_value_as_double(const ZsilValue *value) {
    if (!value) return 0.0;
    switch (value->kind) {
        case ZSIL_V_I4:
        case ZSIL_V_I8:
        case ZSIL_V_TYPEHANDLE:
            return (double)value->v.i;
        case ZSIL_V_R4:
            return (double)value->v.f;
        case ZSIL_V_R8:
            return value->v.d;
        default:
            return (double)zsil_value_as_i64(value);
    }
}

void *zsil_value_vt_data(const ZsilValue *value) {
    if (!value || value->kind != ZSIL_V_VT) return NULL;
    return value->aux ? value->aux : (void *)value->inlineData;
}

void *zsil_value_vt_data_mut(ZsilValue *value) {
    if (!value || value->kind != ZSIL_V_VT) return NULL;
    return value->aux ? value->aux : (void *)value->inlineData;
}

ZsilStatus zsil_value_copy(ZsilVm *vm, ZsilValue *dst, const ZsilValue *src) {
    if (!dst || !src) return ZSIL_ERR_ARG;
    *dst = *src;
    if (src->kind == ZSIL_V_VT && src->size > 0) {
        if (src->size <= sizeof(src->inlineData)) {
            dst->aux = NULL;
            memcpy(dst->inlineData, src->inlineData, src->size);
        } else {
            void *buf = zsil_arena_alloc(vm, src->size);
            if (!buf) return ZSIL_ERR_MEMORY;
            const void *sdata = src->aux ? src->aux : (const void *)src->inlineData;
            memcpy(buf, sdata, src->size);
            dst->aux = buf;
        }
    }
    return ZSIL_OK;
}

static uint32_t enum_storage_size(const ZsilRtType *rt) {
    uint32_t sz = rt->size;
    if (sz == 0 && rt->cls) sz = rt->cls->hostValueSize;
    if (sz == 0) sz = 4;
    return sz;
}

ZsilStatus zsil_value_from_address(ZsilVm *vm, ZsilRtType *rt, const void *addr, ZsilValue *out) {
    if (!rt || !addr || !out) return ZSIL_ERR_ARG;
    memset(out, 0, sizeof(*out));
    if (rt->kind == ZSIL_RT_BYREF) {
        out->kind = ZSIL_V_BYREF;
        out->size = 8;
        memcpy(&out->v.p, addr, sizeof(void *));
        out->aux = rt->elem;
        return ZSIL_OK;
    }
    if (is_ref_rt(rt)) {
        void *ptr = NULL;
        memcpy(&ptr, addr, sizeof(void *));
        out->kind = zsil_ref_uses_host(vm, rt) ? ZSIL_V_HOST : ZSIL_V_OBJ;
        out->v.p = ptr;
        out->size = 8;
        return ZSIL_OK;
    }
    switch (rt->kind) {
        case 0x01:
            return ZSIL_ERR_FORMAT;
        case 0x02: {
            uint8_t v;
            memcpy(&v, addr, 1);
            out->kind = ZSIL_V_I4;
            out->v.i = v != 0 ? 1 : 0;
            return ZSIL_OK;
        }
        case 0x03: {
            uint16_t v;
            memcpy(&v, addr, 2);
            out->kind = ZSIL_V_I4;
            out->v.i = (int64_t)v;
            return ZSIL_OK;
        }
        case 0x04: {
            int8_t v;
            memcpy(&v, addr, 1);
            out->kind = ZSIL_V_I4;
            out->v.i = (int64_t)v;
            return ZSIL_OK;
        }
        case 0x05: {
            uint8_t v;
            memcpy(&v, addr, 1);
            out->kind = ZSIL_V_I4;
            out->v.i = (int64_t)v;
            return ZSIL_OK;
        }
        case 0x06: {
            int16_t v;
            memcpy(&v, addr, 2);
            out->kind = ZSIL_V_I4;
            out->v.i = (int64_t)v;
            return ZSIL_OK;
        }
        case 0x07: {
            uint16_t v;
            memcpy(&v, addr, 2);
            out->kind = ZSIL_V_I4;
            out->v.i = (int64_t)v;
            return ZSIL_OK;
        }
        case 0x08: {
            int32_t v;
            memcpy(&v, addr, 4);
            out->kind = ZSIL_V_I4;
            out->v.i = (int64_t)v;
            return ZSIL_OK;
        }
        case 0x09: {
            uint32_t v;
            memcpy(&v, addr, 4);
            out->kind = ZSIL_V_I4;
            out->v.i = (int64_t)(int32_t)v;
            return ZSIL_OK;
        }
        case 0x0A: {
            int64_t v;
            memcpy(&v, addr, 8);
            out->kind = ZSIL_V_I8;
            out->v.i = v;
            return ZSIL_OK;
        }
        case 0x0B: {
            uint64_t v;
            memcpy(&v, addr, 8);
            out->kind = ZSIL_V_I8;
            out->v.i = (int64_t)v;
            return ZSIL_OK;
        }
        case 0x0C: {
            float v;
            memcpy(&v, addr, 4);
            out->kind = ZSIL_V_R4;
            out->v.f = v;
            return ZSIL_OK;
        }
        case 0x0D: {
            double v;
            memcpy(&v, addr, 8);
            out->kind = ZSIL_V_R8;
            out->v.d = v;
            return ZSIL_OK;
        }
        case 0x18:
        case 0x19:
        case 0x0F: {
            int64_t v;
            memcpy(&v, addr, 8);
            out->kind = ZSIL_V_I8;
            out->v.i = v;
            return ZSIL_OK;
        }
        case 0x1B: {
            void *p = NULL;
            memcpy(&p, addr, 8);
            out->kind = ZSIL_V_FNPTR;
            out->v.p = p;
            return ZSIL_OK;
        }
        case ZSIL_RT_VALUETYPE: {
            if (rt->cls && rt->cls->builtinId == ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE) {
                void *p = NULL;
                memcpy(&p, addr, 8);
                out->kind = ZSIL_V_TYPEHANDLE;
                out->v.p = p;
                out->size = 8;
                return ZSIL_OK;
            }
            if (rt->cls && rt->cls->isEnum) {
                uint32_t sz = enum_storage_size(rt);
                if (sz == 1) {
                    int8_t v;
                    memcpy(&v, addr, 1);
                    out->kind = ZSIL_V_I4;
                    out->v.i = v;
                    return ZSIL_OK;
                }
                if (sz == 2) {
                    int16_t v;
                    memcpy(&v, addr, 2);
                    out->kind = ZSIL_V_I4;
                    out->v.i = v;
                    return ZSIL_OK;
                }
                if (sz == 4) {
                    int32_t v;
                    memcpy(&v, addr, 4);
                    out->kind = ZSIL_V_I4;
                    out->v.i = v;
                    return ZSIL_OK;
                }
                int64_t v;
                memcpy(&v, addr, 8);
                out->kind = ZSIL_V_I8;
                out->v.i = v;
                return ZSIL_OK;
            }
            uint32_t sz = zsil_rt_storage_size(rt);
            if (sz == 0) sz = 1;
            out->kind = ZSIL_V_VT;
            out->size = sz;
            if (sz <= sizeof(out->inlineData)) {
                memcpy(out->inlineData, addr, sz);
                out->aux = NULL;
            } else {
                void *buf = zsil_arena_alloc(vm, sz);
                if (!buf) return ZSIL_ERR_MEMORY;
                memcpy(buf, addr, sz);
                out->aux = buf;
            }
            return ZSIL_OK;
        }
        default:
            return ZSIL_ERR_UNSUPPORTED;
    }
}

static void store_int(uint8_t *addr, uint32_t size, uint64_t bits) {
    switch (size) {
        case 1: addr[0] = (uint8_t)bits; break;
        case 2: {
            uint16_t v = (uint16_t)bits;
            memcpy(addr, &v, 2);
            break;
        }
        case 4: {
            uint32_t v = (uint32_t)bits;
            memcpy(addr, &v, 4);
            break;
        }
        case 8: default: {
            uint64_t v = bits;
            memcpy(addr, &v, 8);
            break;
        }
    }
}

static ZsilStatus value_to_address_inner(ZsilVm *vm, ZsilRtType *rt, const ZsilValue *value, void *addr) {
    if (!rt || !value || !addr) return ZSIL_ERR_ARG;
    if (rt->kind == ZSIL_RT_BYREF) {
        void *p = NULL;
        switch (value->kind) {
            case ZSIL_V_BYREF:
            case ZSIL_V_OBJ:
            case ZSIL_V_HOST:
            case ZSIL_V_FNPTR:
                p = value->v.p;
                break;
            default:
                p = (void *)(intptr_t)zsil_value_as_i64(value);
                break;
        }
        memcpy(addr, &p, sizeof(void *));
        return ZSIL_OK;
    }
    if (is_ref_rt(rt)) {
        void *p = NULL;
        if (zsil_is_null(value)) {
            p = NULL;
        } else if (value->kind == ZSIL_V_OBJ || value->kind == ZSIL_V_HOST || value->kind == ZSIL_V_FNPTR) {
            p = value->v.p;
        } else if (value->kind == ZSIL_V_I8 || value->kind == ZSIL_V_I4) {
            p = (void *)(intptr_t)zsil_value_as_i64(value);
        } else if (value->kind == ZSIL_V_BYREF) {
            if (!value->v.p) return ZSIL_ERR_FORMAT;
            ZsilValue temp;
            ZsilRtType *targetRt = value->aux ? (ZsilRtType *)value->aux : rt;
            ZsilStatus st = zsil_value_from_address(vm, targetRt, value->v.p, &temp);
            if (st != ZSIL_OK) return st;
            return value_to_address_inner(vm, rt, &temp, addr);
        } else {
            return ZSIL_ERR_FORMAT;
        }
        memcpy(addr, &p, sizeof(void *));
        return ZSIL_OK;
    }
    if (value->kind == ZSIL_V_BYREF && rt->kind != 0x1B) {
        if (!value->v.p) return ZSIL_ERR_FORMAT;
        ZsilRtType *targetRt = value->aux ? (ZsilRtType *)value->aux : rt;
        if (targetRt->kind == ZSIL_RT_BYREF) targetRt = targetRt->elem ? targetRt->elem : rt;
        ZsilValue temp;
        ZsilStatus st = zsil_value_from_address(vm, targetRt, value->v.p, &temp);
        if (st != ZSIL_OK) return st;
        return value_to_address_inner(vm, rt, &temp, addr);
    }
    switch (rt->kind) {
        case 0x01:
            return ZSIL_ERR_FORMAT;
        case 0x02:
        case 0x04:
        case 0x05:
            store_int((uint8_t *)addr, 1, (uint64_t)zsil_value_as_i64(value));
            return ZSIL_OK;
        case 0x03:
        case 0x06:
        case 0x07:
            store_int((uint8_t *)addr, 2, (uint64_t)zsil_value_as_i64(value));
            return ZSIL_OK;
        case 0x08:
        case 0x09:
            store_int((uint8_t *)addr, 4, (uint64_t)zsil_value_as_i64(value));
            return ZSIL_OK;
        case 0x0A:
        case 0x0B:
        case 0x18:
        case 0x19:
        case 0x0F: {
            if (value->kind == ZSIL_V_FNPTR || value->kind == ZSIL_V_OBJ || value->kind == ZSIL_V_HOST) {
                void *p = value->v.p;
                memcpy(addr, &p, 8);
            } else {
                store_int((uint8_t *)addr, 8, (uint64_t)zsil_value_as_i64(value));
            }
            return ZSIL_OK;
        }
        case 0x0C: {
            float f = (value->kind == ZSIL_V_R4) ? value->v.f : (float)zsil_value_as_double(value);
            memcpy(addr, &f, 4);
            return ZSIL_OK;
        }
        case 0x0D: {
            double d = zsil_value_as_double(value);
            memcpy(addr, &d, 8);
            return ZSIL_OK;
        }
        case 0x1B: {
            void *p = zsil_fnptr_from_value(value);
            memcpy(addr, &p, 8);
            return ZSIL_OK;
        }
        case ZSIL_RT_VALUETYPE: {
            if (rt->cls && rt->cls->builtinId == ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE) {
                void *p = (value->kind == ZSIL_V_TYPEHANDLE || value->kind == ZSIL_V_OBJ || value->kind == ZSIL_V_HOST) ? value->v.p : (void *)(intptr_t)zsil_value_as_i64(value);
                memcpy(addr, &p, 8);
                return ZSIL_OK;
            }
            if (rt->cls && rt->cls->isEnum) {
                uint32_t sz = enum_storage_size(rt);
                store_int((uint8_t *)addr, sz, (uint64_t)zsil_value_as_i64(value));
                return ZSIL_OK;
            }
            uint32_t sz = zsil_rt_storage_size(rt);
            if (sz == 0) sz = 1;
            if (value->kind == ZSIL_V_VT && value->size == sz) {
                const void *src = value->aux ? value->aux : (const void *)value->inlineData;
                memcpy(addr, src, sz);
                return ZSIL_OK;
            }
            if (value->kind == ZSIL_V_OBJ && value->v.p) {
                ZsilManagedObject *obj = (ZsilManagedObject *)value->v.p;
                if (obj->kind == ZSIL_MOBJ_OBJECT) {
                    memcpy(addr, obj->data, sz);
                    return ZSIL_OK;
                }
            }
            if (value->kind == ZSIL_V_BYREF) {
                return ZSIL_ERR_FORMAT;
            }
            memset(addr, 0, sz);
            return ZSIL_OK;
        }
        default:
            return ZSIL_ERR_UNSUPPORTED;
    }
}

ZsilStatus zsil_value_to_address(ZsilVm *vm, ZsilRtType *rt, const ZsilValue *value, void *addr) {
    return value_to_address_inner(vm, rt, value, addr);
}

static uint32_t class_payload_size(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return 0;
    if (zsil_class_ensure_info(vm, cls) != ZSIL_OK) return 0;
    if (cls->kind == ZSIL_CLASS_INTERPRETED) {
        if (zsil_class_ensure_layout(vm, cls) != ZSIL_OK) return 0;
        return cls->instanceSize;
    }
    if (cls->kind == ZSIL_CLASS_BUILTIN) return zsil_class_size(vm, cls);
    if (cls->kind == ZSIL_CLASS_HOST) return cls->hostValueSize ? cls->hostValueSize : 8;
    return 0;
}

static ZsilManagedObject *alloc_managed(ZsilVm *vm, ZsilClass *cls, uint8_t kind, uint32_t length, uint32_t payload) {
    if (payload == 0) payload = 1;
    if ((uint64_t)payload + sizeof(ZsilManagedObject) > (uint64_t)SIZE_MAX) return NULL;
    ZsilManagedObject *obj = (ZsilManagedObject *)zsil_arena_alloc(vm, sizeof(ZsilManagedObject) + payload);
    if (!obj) return NULL;
    obj->cls = cls;
    obj->kind = kind;
    obj->length = length;
    return obj;
}

ZsilStatus zsil_new_managed_object(ZsilVm *vm, ZsilClass *cls, ZsilValue *out) {
    if (!vm || !cls || !out) return ZSIL_ERR_ARG;
    uint32_t payload = class_payload_size(vm, cls);
    ZsilManagedObject *obj = alloc_managed(vm, cls, ZSIL_MOBJ_OBJECT, payload, payload);
    if (!obj) return ZSIL_ERR_MEMORY;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_OBJ;
    out->v.p = obj;
    out->size = 8;
    return ZSIL_OK;
}

int zsil_get_array_info(ZsilVm *vm, const ZsilValue *array, ZsilManagedObject **outObj, ZsilClass **outCls, uint32_t *outLength) {
    (void)vm;
    if (!array) return 0;
    if (outObj) *outObj = NULL;
    if (outCls) *outCls = NULL;
    if (outLength) *outLength = 0;
    if (array->kind == ZSIL_V_OBJ && array->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)array->v.p;
        if (obj->kind != ZSIL_MOBJ_ARRAY) return 0;
        if (outObj) *outObj = obj;
        if (outCls) *outCls = obj->cls;
        if (outLength) *outLength = obj->length;
        return 1;
    }
    return 0;
}

uint32_t zsil_string_length(ZsilVm *vm, const ZsilValue *str) {
    if (!str) return 0;
    if (str->kind == ZSIL_V_HOST && vm && vm->hasHost && vm->host.string_length) {
        return str->v.p ? vm->host.string_length(vm->host.user, str->v.p) : 0;
    }
    if (str->kind == ZSIL_V_OBJ && str->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)str->v.p;
        if (obj->kind == ZSIL_MOBJ_STRING) return obj->length;
    }
    return 0;
}

const uint16_t *zsil_string_chars(ZsilVm *vm, const ZsilValue *str) {
    if (!str) return NULL;
    if (str->kind == ZSIL_V_HOST && vm && vm->hasHost && vm->host.string_chars) {
        return str->v.p ? vm->host.string_chars(vm->host.user, str->v.p) : NULL;
    }
    if (str->kind == ZSIL_V_OBJ && str->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)str->v.p;
        if (obj->kind == ZSIL_MOBJ_STRING) return (const uint16_t *)obj->data;
    }
    return NULL;
}

char *zsil_string_to_utf8(ZsilVm *vm, const ZsilValue *str) {
    uint32_t len = zsil_string_length(vm, str);
    const uint16_t *chars = zsil_string_chars(vm, str);
    if (!chars) return zsil_arena_strdup(vm, "");
    size_t cap = (size_t)len * 3 + 1;
    char *out = (char *)zsil_arena_alloc(vm, cap);
    if (!out) return NULL;
    size_t pos = 0;
    for (uint32_t i = 0; i < len; i++) {
        uint32_t c = chars[i];
        if (c < 0x80) {
            out[pos++] = (char)c;
        } else if (c < 0x800) {
            out[pos++] = (char)(0xC0 | (c >> 6));
            out[pos++] = (char)(0x80 | (c & 0x3F));
        } else {
            if (c >= 0xD800 && c <= 0xDBFF && i + 1 < len && chars[i + 1] >= 0xDC00 && chars[i + 1] <= 0xDFFF) {
                uint32_t lo = chars[++i];
                uint32_t cp = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                out[pos++] = (char)(0xF0 | (cp >> 18));
                out[pos++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                out[pos++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[pos++] = (char)(0x80 | (cp & 0x3F));
            } else {
                out[pos++] = (char)(0xE0 | (c >> 12));
                out[pos++] = (char)(0x80 | ((c >> 6) & 0x3F));
                out[pos++] = (char)(0x80 | (c & 0x3F));
            }
        }
    }
    out[pos] = 0;
    return out;
}

static uint16_t *utf8_to_utf16(ZsilVm *vm, const char *text, uint32_t *outLen) {
    size_t len = text ? strlen(text) : 0;
    uint16_t *out = (uint16_t *)zsil_arena_alloc(vm, (len + 1) * sizeof(uint16_t));
    if (!out) {
        if (outLen) *outLen = 0;
        return NULL;
    }
    uint32_t n = 0;
    const uint8_t *p = (const uint8_t *)(text ? text : "");
    while ((size_t)(p - (const uint8_t *)(text ? text : "")) < len) {
        uint32_t cp = *p++;
        if (cp >= 0xF0 && len - (size_t)(p - (const uint8_t *)(text ? text : "")) >= 3) {
            cp = ((cp & 0x07) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
            if (cp >= 0x10000) {
                cp -= 0x10000;
                out[n++] = (uint16_t)(0xD800 + (cp >> 10));
                out[n++] = (uint16_t)(0xDC00 + (cp & 0x3FF));
            }
        } else if (cp >= 0xE0 && len - (size_t)(p - (const uint8_t *)(text ? text : "")) >= 2) {
            uint32_t c = ((cp & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F);
            p += 2;
            out[n++] = (uint16_t)c;
        } else if (cp >= 0xC0 && len - (size_t)(p - (const uint8_t *)(text ? text : "")) >= 1) {
            uint32_t c = ((cp & 0x1F) << 6) | (p[0] & 0x3F);
            p += 1;
            out[n++] = (uint16_t)c;
        } else if (cp < 0x80) {
            out[n++] = (uint16_t)cp;
        } else {
            out[n++] = '?';
        }
    }
    out[n] = 0;
    if (outLen) *outLen = n;
    return out;
}

ZsilStatus zsil_new_string_utf16(ZsilVm *vm, const uint16_t *chars, uint32_t len, ZsilValue *out) {
    if (!vm || !out) return ZSIL_ERR_ARG;
    ZsilClass *strCls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
    if (!strCls) return ZSIL_ERR_FORMAT;
    if (vm->hasHost && strCls->kind == ZSIL_CLASS_HOST && vm->host.string_new) {
        if (len > 0 && !chars) return ZSIL_ERR_ARG;
        ZsilStatus st = vm->host.string_new(vm->host.user, chars, len, out);
        if (st == ZSIL_OK) return ZSIL_OK;
    }
    if ((uint64_t)len > 0x7FFFFFFFu) return ZSIL_ERR_MEMORY;
    ZsilManagedObject *obj = alloc_managed(vm, strCls, ZSIL_MOBJ_STRING, len, (len + 1) * 2);
    if (!obj) return ZSIL_ERR_MEMORY;
    uint16_t *dst = (uint16_t *)obj->data;
    if (len && chars) memcpy(dst, chars, (size_t)len * 2);
    dst[len] = 0;
    memset(out, 0, sizeof(*out));
    out->kind = zsil_ref_uses_host(vm, zsil_rt_for_class(vm, strCls)) && strCls->kind == ZSIL_CLASS_HOST ? ZSIL_V_HOST : ZSIL_V_OBJ;
    out->v.p = obj;
    out->size = 8;
    return ZSIL_OK;
}

ZsilStatus zsil_new_string_utf8(ZsilVm *vm, const char *text, ZsilValue *out) {
    uint32_t len = 0;
    uint16_t *chars = utf8_to_utf16(vm, text ? text : "", &len);
    if (!chars) return ZSIL_ERR_MEMORY;
    return zsil_new_string_utf16(vm, chars, len, out);
}

ZsilStatus zsil_new_managed_string(ZsilVm *vm, const uint16_t *chars, uint32_t length, ZsilValue *out) {
    return zsil_new_string_utf16(vm, chars, length, out);
}

ZsilStatus zsil_new_managed_array(ZsilVm *vm, ZsilClass *arrayCls, uint32_t length, ZsilValue *out) {
    if (!vm || !arrayCls || !out) return ZSIL_ERR_ARG;
    if (arrayCls->kind == ZSIL_CLASS_HOST) {
        if (vm->hasHost && vm->host.new_array) {
            ZsilStatus st = vm->host.new_array(vm->host.user, arrayCls->hostHandle, length, out);
            if (st == ZSIL_OK) return ZSIL_OK;
        }
        return ZSIL_ERR_HOST;
    }
    ZsilRtType *elem = arrayCls->arrayElem;
    if (!elem) return ZSIL_ERR_FORMAT;
    uint32_t elemSize = zsil_rt_storage_size(elem);
    if (elemSize == 0) elemSize = 1;
    if (elemSize > 0 && (uint64_t)elemSize * length > 0x7FFFFFFFu) return ZSIL_ERR_MEMORY;
    ZsilManagedObject *obj = alloc_managed(vm, arrayCls, ZSIL_MOBJ_ARRAY, length, elemSize * length);
    if (!obj) return ZSIL_ERR_MEMORY;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_OBJ;
    out->v.p = obj;
    out->size = 8;
    return ZSIL_OK;
}

ZsilStatus zsil_array_new(ZsilVm *vm, ZsilRtType *elem, uint32_t length, ZsilValue *out) {
    if (!vm || !elem || !out) return ZSIL_ERR_ARG;
    if (vm->hasHost && zsil_rt_is_host_value(vm, elem)) {
        ZsilRtType *arrRt = zsil_rt_szarray(vm, elem);
        if (!arrRt || !arrRt->cls) return ZSIL_ERR_FORMAT;
        if (arrRt->cls->kind == ZSIL_CLASS_HOST) return zsil_new_managed_array(vm, arrRt->cls, length, out);
    }
    ZsilRtType *arrRt = zsil_rt_szarray(vm, elem);
    if (!arrRt || !arrRt->cls) return ZSIL_ERR_FORMAT;
    return zsil_new_managed_array(vm, arrRt->cls, length, out);
}

ZsilStatus zsil_array_address(ZsilVm *vm, const ZsilValue *array, ZsilRtType *arrayRt, uint32_t index, void **outAddress) {
    if (!vm || !array || !outAddress) return ZSIL_ERR_ARG;
    *outAddress = NULL;
    if (array->kind == ZSIL_V_HOST) {
        if (vm->hasHost && vm->host.array_element_address) {
            return vm->host.array_element_address(vm->host.user, array, index, outAddress);
        }
        return ZSIL_ERR_HOST;
    }
    if (array->kind != ZSIL_V_OBJ || !array->v.p) return ZSIL_ERR_FORMAT;
    ZsilManagedObject *obj = (ZsilManagedObject *)array->v.p;
    if (obj->kind != ZSIL_MOBJ_ARRAY) return ZSIL_ERR_FORMAT;
    if (index >= obj->length) return ZSIL_ERR_THROWN;
    ZsilRtType *elem = (arrayRt && arrayRt->kind == ZSIL_RT_SZARRAY && arrayRt->elem) ? arrayRt->elem : (obj->cls ? obj->cls->arrayElem : NULL);
    if (!elem && obj->cls) elem = obj->cls->arrayElem;
    if (!elem) return ZSIL_ERR_FORMAT;
    uint32_t elemSize = zsil_rt_storage_size(elem);
    if (elemSize == 0) elemSize = 1;
    *outAddress = obj->data + (size_t)index * elemSize;
    return ZSIL_OK;
}

int zsil_get_array_length(ZsilVm *vm, const ZsilValue *array, uint32_t *outLen) {
    if (!array) return 0;
    if (array->kind == ZSIL_V_HOST) {
        if (vm && vm->hasHost && vm->host.array_length) {
            uint32_t len = 0;
            if (vm->host.array_length(vm->host.user, array, &len) == ZSIL_OK) {
                if (outLen) *outLen = len;
                return 1;
            }
        }
        return 0;
    }
    ZsilManagedObject *obj = NULL;
    uint32_t len = 0;
    if (!zsil_get_array_info(vm, array, &obj, NULL, &len)) return 0;
    if (outLen) *outLen = len;
    return 1;
}

void *zsil_fnptr_from_value(const ZsilValue *value) {
    if (!value) return NULL;
    if (value->kind == ZSIL_V_FNPTR) return value->v.p;
    if (value->kind == ZSIL_V_I8 || value->kind == ZSIL_V_I4 || value->kind == ZSIL_V_TYPEHANDLE) return (void *)(intptr_t)value->v.i;
    if (value->kind == ZSIL_V_OBJ || value->kind == ZSIL_V_HOST) return value->v.p;
    return NULL;
}

int zsil_is_fnptr(const ZsilValue *value) {
    return value && value->kind == ZSIL_V_FNPTR && value->v.p != NULL;
}

static ZsilClass *exception_base_class(ZsilVm *vm) {
    ZsilClass *exc = zsil_canonical_class(vm, ZSIL_BUILTIN_EXCEPTION, "System", "Exception");
    if (!exc) return NULL;
    if (vm->exceptionClass == NULL) vm->exceptionClass = exc;
    return exc;
}

static char *class_display_name(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return zsil_arena_strdup(vm, "System.Exception");
    if (zsil_class_ensure_info(vm, cls) != ZSIL_OK) return zsil_arena_strdup(vm, "System.Exception");
    if (cls->fullName && cls->fullName[0] == 'S' && strchr(cls->fullName, '.') != NULL) return zsil_arena_strdup(vm, cls->fullName);
    const char *ns = cls->typeNamespace ? cls->typeNamespace : "";
    const char *nm = cls->typeName ? cls->typeName : "Exception";
    if (strcmp(nm, "<host>") == 0) return zsil_arena_strdup(vm, "System.Exception");
    size_t sl = strlen(ns), nl = strlen(nm);
    char *out = (char *)zsil_arena_alloc(vm, sl + nl + 2);
    if (!out) return zsil_arena_strdup(vm, "System.Exception");
    if (sl) {
        memcpy(out, ns, sl);
        out[sl] = '.';
        memcpy(out + sl + 1, nm, nl + 1);
    } else {
        memcpy(out, nm, nl + 1);
    }
    return out;
}

ZsilStatus zsil_new_exception_object(ZsilVm *vm, ZsilClass *cls, const char *typeName, const char *message, ZsilValue *out) {
    if (!vm || !out) return ZSIL_ERR_ARG;
    ZsilClass *base = exception_base_class(vm);
    if (!cls) cls = base;
    ZsilManagedObject *obj = alloc_managed(vm, cls, ZSIL_MOBJ_EXCEPTION, 0, sizeof(ZsilExceptionRecord));
    if (!obj) return ZSIL_ERR_MEMORY;
    ZsilExceptionRecord *rec = (ZsilExceptionRecord *)obj->data;
    rec->typeName = zsil_arena_strdup(vm, typeName ? typeName : "System.Exception");
    rec->message = zsil_arena_strdup(vm, message ? message : "");
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_OBJ;
    out->v.p = obj;
    out->size = 8;
    return ZSIL_OK;
}

ZsilStatus zsil_throw_builtin(ZsilVm *vm, const char *typeName, const char *message) {
    if (!vm) return ZSIL_ERR_ARG;
    ZsilClass *base = exception_base_class(vm);
    ZsilValue exc;
    ZsilStatus st = zsil_new_exception_object(vm, base, typeName, message, &exc);
    if (st != ZSIL_OK) return st;
    if (!vm->hasThrown) {
        vm->thrown = exc;
        vm->hasThrown = 1;
    }
    return ZSIL_ERR_THROWN;
}

ZsilStatus zsil_set_exception_message(ZsilVm *vm, const ZsilValue *exc, const char *message) {
    (void)vm;
    if (!exc || exc->kind != ZSIL_V_OBJ || !exc->v.p) return ZSIL_ERR_FORMAT;
    ZsilManagedObject *obj = (ZsilManagedObject *)exc->v.p;
    if (obj->kind != ZSIL_MOBJ_EXCEPTION) return ZSIL_ERR_FORMAT;
    ZsilExceptionRecord *rec = (ZsilExceptionRecord *)obj->data;
    rec->message = zsil_arena_strdup(vm, message ? message : "");
    return ZSIL_OK;
}

const char *zsil_exception_type_name(const ZsilValue *exc) {
    if (!exc || exc->kind != ZSIL_V_OBJ || !exc->v.p) return "";
    ZsilManagedObject *obj = (ZsilManagedObject *)exc->v.p;
    if (obj->kind != ZSIL_MOBJ_EXCEPTION) return "";
    ZsilExceptionRecord *rec = (ZsilExceptionRecord *)obj->data;
    return rec->typeName ? rec->typeName : "";
}

const char *zsil_exception_message(const ZsilValue *exc) {
    if (!exc || exc->kind != ZSIL_V_OBJ || !exc->v.p) return "";
    ZsilManagedObject *obj = (ZsilManagedObject *)exc->v.p;
    if (obj->kind != ZSIL_MOBJ_EXCEPTION) return "";
    ZsilExceptionRecord *rec = (ZsilExceptionRecord *)obj->data;
    return rec->message ? rec->message : "";
}

int zsil_exception_matches(ZsilVm *vm, const ZsilValue *exc, ZsilClass *target) {
    if (!target || !exc) return 0;
    ZsilClass *base = exception_base_class(vm);
    if (target == base) return 1;
    if (target->typeName && strcmp(target->typeName, "Object") == 0 && target->typeNamespace && strcmp(target->typeNamespace, "System") == 0) return 1;
    char *targetName = class_display_name(vm, target);
    if (exc->kind == ZSIL_V_OBJ && exc->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)exc->v.p;
        if (obj->kind == ZSIL_MOBJ_EXCEPTION) {
            ZsilExceptionRecord *rec = (ZsilExceptionRecord *)obj->data;
            if (rec->typeName && targetName && strcmp(rec->typeName, targetName) == 0) return 1;
            if (target == obj->cls) return 1;
            if (obj->cls && zsil_class_is_assignable(vm, obj->cls, target)) return 1;
            return 0;
        }
        if (obj->cls && zsil_class_is_assignable(vm, obj->cls, target)) return 1;
    }
    return 0;
}

ZsilStatus zsil_new_object_for_class(ZsilVm *vm, ZsilClass *cls, ZsilValue *out) {
    if (!vm || !cls || !out) return ZSIL_ERR_ARG;
    ZsilStatus st = zsil_class_ensure_info(vm, cls);
    if (st != ZSIL_OK) return st;
    if (cls->kind == ZSIL_CLASS_HOST) {
        if (vm->hasHost && vm->host.new_object) return vm->host.new_object(vm->host.user, cls->hostHandle, out);
        return ZSIL_ERR_HOST;
    }
    ZsilClass *base = exception_base_class(vm);
    if (base && (cls == base || zsil_class_is_assignable(vm, cls, base))) {
        char *tn = class_display_name(vm, cls);
        return zsil_new_exception_object(vm, cls, tn, "", out);
    }
    if (cls->isDelegate) {
        ZsilManagedObject *obj = alloc_managed(vm, cls, ZSIL_MOBJ_DELEGATE, 0, sizeof(ZsilDelegateRecord));
        if (!obj) return ZSIL_ERR_MEMORY;
        memset(out, 0, sizeof(*out));
        out->kind = ZSIL_V_OBJ;
        out->v.p = obj;
        out->size = 8;
        return ZSIL_OK;
    }
    return zsil_new_managed_object(vm, cls, out);
}

ZsilStatus zsil_new_delegate(ZsilVm *vm, ZsilClass *cls, const ZsilValue *target, const ZsilValue *fnptr, ZsilValue *out) {
    if (!vm || !cls || !out || !target || !fnptr) return ZSIL_ERR_ARG;
    ZsilStatus st = zsil_new_object_for_class(vm, cls, out);
    if (st != ZSIL_OK) return st;
    if (out->kind != ZSIL_V_OBJ || !out->v.p) return ZSIL_ERR_FORMAT;
    ZsilManagedObject *obj = (ZsilManagedObject *)out->v.p;
    if (obj->kind != ZSIL_MOBJ_DELEGATE) return ZSIL_ERR_FORMAT;
    ZsilDelegateRecord *rec = (ZsilDelegateRecord *)obj->data;
    memset(rec, 0, sizeof(*rec));
    zsil_value_copy(vm, &rec->target, target);
    zsil_value_copy(vm, &rec->fnptr, fnptr);
    return ZSIL_OK;
}

ZsilStatus zsil_builtin_type_object(ZsilVm *vm, ZsilClass *cls, ZsilValue *out) {
    if (!vm || !out) return ZSIL_ERR_ARG;
    ZsilClass *typeCls = zsil_canonical_class(vm, ZSIL_BUILTIN_TYPE, "System", "Type");
    if (!typeCls) return ZSIL_ERR_FORMAT;
    ZsilManagedObject *obj = alloc_managed(vm, typeCls, ZSIL_MOBJ_TYPE, 0, sizeof(ZsilTypeRecord));
    if (!obj) return ZSIL_ERR_MEMORY;
    ZsilTypeRecord *rec = (ZsilTypeRecord *)obj->data;
    rec->cls = cls;
    memset(out, 0, sizeof(*out));
    out->kind = ZSIL_V_OBJ;
    out->v.p = obj;
    out->size = 8;
    return ZSIL_OK;
}
