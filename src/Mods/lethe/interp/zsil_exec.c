#include "zsil_internal.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct ExecCtx ExecCtx;
struct ExecCtx {
    ZsilVm *vm;
    ZsilMethodInst *inst;
    ZsilMethod *method;
    ZsilMethodDef *def;
    ZsilClass *owner;
    int hasThis;
    int paramCount;
    ZsilRtType **paramTypes;
    ZsilRtType *returnType;
    int localCount;
    ZsilRtType **localTypes;
    uint32_t *localOff;
    uint32_t *argOff;
    uint8_t *frameMem;
    uint32_t pc;
    uint32_t instrOffset;
    ZsilStatus status;
    ZsilValue *stack;
    int sp;
    int stackCap;
    ZsilRtType *constrained;
    ZsilValue curException;
    int hasCurException;
    ZsilValue retVal;
    int returned;
};

static int pop_ctx(ExecCtx *c, ZsilValue *out) {
    if (c->sp <= 0) return 0;
    *out = c->stack[--c->sp];
    return 1;
}

static int push_ctx(ExecCtx *c, const ZsilValue *v) {
    if (c->sp >= c->stackCap) return 0;
    c->stack[c->sp++] = *v;
    return 1;
}

static int rd_u8(ExecCtx *c, uint8_t *out) {
    if (c->pc >= c->def->ilSize) return 0;
    *out = c->def->ilCode[c->pc++];
    return 1;
}

static int rd_u16(ExecCtx *c, uint16_t *out) {
    if (c->def->ilSize - c->pc < 2) return 0;
    *out = zsil_rd16(c->def->ilCode + c->pc);
    c->pc += 2;
    return 1;
}

static int rd_u32(ExecCtx *c, uint32_t *out) {
    if (c->def->ilSize - c->pc < 4) return 0;
    *out = zsil_rd32(c->def->ilCode + c->pc);
    c->pc += 4;
    return 1;
}

static int rd_i32(ExecCtx *c, int32_t *out) {
    uint32_t v;
    if (!rd_u32(c, &v)) return 0;
    *out = (int32_t)v;
    return 1;
}

static int rd_i64(ExecCtx *c, int64_t *out) {
    if (c->def->ilSize - c->pc < 8) return 0;
    *out = (int64_t)zsil_rd64(c->def->ilCode + c->pc);
    c->pc += 8;
    return 1;
}

static int rd_float(ExecCtx *c, float *out) {
    if (c->def->ilSize - c->pc < 4) return 0;
    *out = zsil_rdfloat(c->def->ilCode + c->pc);
    c->pc += 4;
    return 1;
}

static int rd_double(ExecCtx *c, double *out) {
    if (c->def->ilSize - c->pc < 8) return 0;
    *out = zsil_rddouble(c->def->ilCode + c->pc);
    c->pc += 8;
    return 1;
}

static ZsilValue make_i4(int32_t v) {
    ZsilValue out;
    memset(&out, 0, sizeof(out));
    out.kind = ZSIL_V_I4;
    out.v.i = v;
    return out;
}

static ZsilValue make_i8(int64_t v) {
    ZsilValue out;
    memset(&out, 0, sizeof(out));
    out.kind = ZSIL_V_I8;
    out.v.i = v;
    return out;
}

static ZsilValue make_r4(float v) {
    ZsilValue out;
    memset(&out, 0, sizeof(out));
    out.kind = ZSIL_V_R4;
    out.v.f = v;
    return out;
}

static ZsilValue make_r8(double v) {
    ZsilValue out;
    memset(&out, 0, sizeof(out));
    out.kind = ZSIL_V_R8;
    out.v.d = v;
    return out;
}

static ZsilValue make_null(void) {
    ZsilValue out;
    memset(&out, 0, sizeof(out));
    out.kind = ZSIL_V_OBJ;
    return out;
}

static int is_float_kind(uint8_t kind) {
    return kind == ZSIL_V_R4 || kind == ZSIL_V_R8;
}

static int is_wide_value(const ZsilValue *v) {
    return v->kind != ZSIL_V_I4 && v->kind != ZSIL_V_R4 && v->kind != ZSIL_V_R8 && v->kind != ZSIL_V_VT;
}

static double value_double(const ZsilValue *v) {
    if (v->kind == ZSIL_V_R4) return (double)v->v.f;
    if (v->kind == ZSIL_V_R8) return v->v.d;
    return (double)zsil_value_as_i64(v);
}

static uint64_t value_bits64(const ZsilValue *v) {
    switch (v->kind) {
        case ZSIL_V_OBJ:
        case ZSIL_V_HOST:
        case ZSIL_V_FNPTR:
        case ZSIL_V_BYREF:
            return (uint64_t)(uintptr_t)v->v.p;
        case ZSIL_V_TYPEHANDLE:
            return (uint64_t)(uintptr_t)v->v.p;
        default:
            return (uint64_t)zsil_value_as_i64(v);
    }
}

static int64_t value_signed64(const ZsilValue *v) {
    switch (v->kind) {
        case ZSIL_V_OBJ:
        case ZSIL_V_HOST:
        case ZSIL_V_FNPTR:
        case ZSIL_V_BYREF:
        case ZSIL_V_TYPEHANDLE:
            return (int64_t)(intptr_t)v->v.p;
        case ZSIL_V_I4:
            return (int32_t)zsil_value_as_i64(v);
        default:
            return zsil_value_as_i64(v);
    }
}

enum {
    CMP_EQ = 0,
    CMP_GT,
    CMP_LT,
    CMP_GE,
    CMP_LE,
    CMP_NE,
    CMP_UN = 0x10,
};

static int eval_compare(const ZsilValue *a, const ZsilValue *b, int mode) {
    int un = (mode & CMP_UN) != 0;
    int base = mode & 0x0F;
    if (is_float_kind(a->kind) || is_float_kind(b->kind)) {
        double x = value_double(a), y = value_double(b);
        if (isnan(x) || isnan(y)) return base == CMP_NE;
        switch (base) {
            case CMP_EQ: return x == y;
            case CMP_NE: return x != y;
            case CMP_GT: return x > y;
            case CMP_LT: return x < y;
            case CMP_GE: return x >= y;
            case CMP_LE: return x <= y;
        }
        return 0;
    }
    if (a->kind == ZSIL_V_I4 && b->kind == ZSIL_V_I4) {
        if (un) {
            uint32_t x = (uint32_t)zsil_value_as_i64(a);
            uint32_t y = (uint32_t)zsil_value_as_i64(b);
            switch (base) {
                case CMP_EQ: return x == y;
                case CMP_NE: return x != y;
                case CMP_GT: return x > y;
                case CMP_LT: return x < y;
                case CMP_GE: return x >= y;
                case CMP_LE: return x <= y;
            }
        } else {
            int32_t x = (int32_t)zsil_value_as_i64(a);
            int32_t y = (int32_t)zsil_value_as_i64(b);
            switch (base) {
                case CMP_EQ: return x == y;
                case CMP_NE: return x != y;
                case CMP_GT: return x > y;
                case CMP_LT: return x < y;
                case CMP_GE: return x >= y;
                case CMP_LE: return x <= y;
            }
        }
    } else if (un) {
        uint64_t x = value_bits64(a), y = value_bits64(b);
        switch (base) {
            case CMP_EQ: return x == y;
            case CMP_NE: return x != y;
            case CMP_GT: return x > y;
            case CMP_LT: return x < y;
            case CMP_GE: return x >= y;
            case CMP_LE: return x <= y;
        }
    } else {
        int64_t x = value_signed64(a), y = value_signed64(b);
        switch (base) {
            case CMP_EQ: return x == y;
            case CMP_NE: return x != y;
            case CMP_GT: return x > y;
            case CMP_LT: return x < y;
            case CMP_GE: return x >= y;
            case CMP_LE: return x <= y;
        }
    }
    return 0;
}

static ZsilStatus eval_binary(ExecCtx *c, uint8_t op) {
    ZsilVm *vm = c->vm;
    ZsilValue b, a;
    if (!pop_ctx(c, &b) || !pop_ctx(c, &a)) return ZSIL_ERR_FORMAT;
    ZsilValue r = make_i4(0);
    if (is_float_kind(a.kind) || is_float_kind(b.kind)) {
        int dbl = a.kind == ZSIL_V_R8 || b.kind == ZSIL_V_R8;
        if (dbl) {
            double x = value_double(&a), y = value_double(&b), z = 0;
            switch (op) {
                case 0x58: z = x + y; break;
                case 0x59: z = x - y; break;
                case 0x5A: z = x * y; break;
                case 0x5B: z = x / y; break;
                case 0x5D: z = fmod(x, y); break;
                default: return ZSIL_ERR_UNSUPPORTED;
            }
            r = make_r8(z);
        } else {
            float x = (float)value_double(&a), y = (float)value_double(&b), z = 0;
            switch (op) {
                case 0x58: z = x + y; break;
                case 0x59: z = x - y; break;
                case 0x5A: z = x * y; break;
                case 0x5B: z = x / y; break;
                case 0x5D: z = fmodf(x, y); break;
                default: return ZSIL_ERR_UNSUPPORTED;
            }
            r = make_r4(z);
        }
    } else {
        int wide = is_wide_value(&a) || is_wide_value(&b);
        if (op >= 0x5F && op <= 0x64) {
            if (wide) {
                uint64_t x = value_bits64(&a), y = value_bits64(&b), z = 0;
                if (op == 0x62) {
                    z = x << (y & 63);
                    r = make_i8((int64_t)z);
                } else if (op == 0x63) {
                    z = (uint64_t)((int64_t)x >> (y & 63));
                    r = make_i8((int64_t)z);
                } else if (op == 0x64) {
                    z = x >> (y & 63);
                    r = make_i8((int64_t)z);
                } else {
                    switch (op) {
                        case 0x5F: z = x & y; break;
                        case 0x60: z = x | y; break;
                        case 0x61: z = x ^ y; break;
                        default: break;
                    }
                    r = make_i8((int64_t)z);
                }
            } else {
                uint32_t x = (uint32_t)zsil_value_as_i64(&a), y = (uint32_t)zsil_value_as_i64(&b), z = 0;
                if (op == 0x62) z = x << (y & 31);
                else if (op == 0x63) z = (uint32_t)((int32_t)x >> (y & 31));
                else if (op == 0x64) z = x >> (y & 31);
                else if (op == 0x5F) z = x & y;
                else if (op == 0x60) z = x | y;
                else if (op == 0x61) z = x ^ y;
                r = make_i4((int32_t)z);
            }
        } else if (op == 0x5B || op == 0x5C || op == 0x5D || op == 0x5E) {
            int is_unsigned = (op == 0x5C || op == 0x5E);
            if (wide) {
                uint64_t ux = value_bits64(&a), uy = value_bits64(&b);
                if (uy == 0) return zsil_throw_builtin(vm, "System.DivideByZeroException", "Attempted to divide by zero.");
                if (is_unsigned) {
                    uint64_t z = (op == 0x5C) ? (ux / uy) : (ux % uy);
                    r = make_i8((int64_t)z);
                } else {
                    int64_t x = value_signed64(&a), y = value_signed64(&b);
                    if (x == INT64_MIN && y == -1) return zsil_throw_builtin(vm, "System.OverflowException", "Arithmetic operation resulted in an overflow.");
                    int64_t z = (op == 0x5B) ? (x / y) : (x % y);
                    r = make_i8(z);
                }
            } else {
                uint32_t ux = (uint32_t)zsil_value_as_i64(&a), uy = (uint32_t)zsil_value_as_i64(&b);
                if (uy == 0) return zsil_throw_builtin(vm, "System.DivideByZeroException", "Attempted to divide by zero.");
                if (is_unsigned) {
                    uint32_t z = (op == 0x5C) ? (ux / uy) : (ux % uy);
                    r = make_i4((int32_t)z);
                } else {
                    int32_t x = (int32_t)ux, y = (int32_t)uy;
                    if (x == INT32_MIN && y == -1) return zsil_throw_builtin(vm, "System.OverflowException", "Arithmetic operation resulted in an overflow.");
                    int32_t z = (op == 0x5B) ? (x / y) : (x % y);
                    r = make_i4(z);
                }
            }
        } else {
            if (wide) {
                uint64_t x = value_bits64(&a), y = value_bits64(&b), z = 0;
                switch (op) {
                    case 0x58: z = x + y; break;
                    case 0x59: z = x - y; break;
                    case 0x5A: z = x * y; break;
                    default: return ZSIL_ERR_UNSUPPORTED;
                }
                r = make_i8((int64_t)z);
            } else {
                uint32_t x = (uint32_t)zsil_value_as_i64(&a), y = (uint32_t)zsil_value_as_i64(&b), z = 0;
                switch (op) {
                    case 0x58: z = x + y; break;
                    case 0x59: z = x - y; break;
                    case 0x5A: z = x * y; break;
                    default: return ZSIL_ERR_UNSUPPORTED;
                }
                r = make_i4((int32_t)z);
            }
        }
    }
    return push_ctx(c, &r) ? ZSIL_OK : ZSIL_ERR_FORMAT;
}

static int64_t to_i64_trunc(const ZsilValue *v) {
    if (is_float_kind(v->kind)) {
        double x = value_double(v);
        if (isnan(x)) return 0;
        if (x >= 9223372036854775807.0) return INT64_MAX;
        if (x <= -9223372036854775808.0) return INT64_MIN;
        return (int64_t)x;
    }
    return zsil_value_as_i64(v);
}

static uint64_t to_u64_trunc(const ZsilValue *v) {
    if (is_float_kind(v->kind)) {
        double x = value_double(v);
        if (isnan(x) || x <= 0.0) return 0;
        if (x >= 18446744073709551615.0) return UINT64_MAX;
        return (uint64_t)x;
    }
    uint64_t u = (uint64_t)zsil_value_as_i64(v);
    if (v->kind == ZSIL_V_I4) u = (uint32_t)u;
    return u;
}

static ZsilStatus throw_ovf(ZsilVm *vm) {
    return zsil_throw_builtin(vm, "System.OverflowException", "Arithmetic operation resulted in an overflow.");
}

static int ovf_convert(ZsilVm *vm, const ZsilValue *v, int bytes, int isUnsigned, int srcUnsigned, ZsilValue *out) {
    (void)vm;
    int bits = bytes * 8;
    int is64 = bits >= 64;
    int64_t sv = 0;
    uint64_t uv = 0;
    if (is_float_kind(v->kind)) {
        double x = value_double(v);
        if (!isfinite(x)) return 0;
        double tx = x < 0 ? -floor(-x) : floor(x);
        if (isUnsigned) {
            double limit = is64 ? 18446744073709551616.0 : (double)(1ULL << bits);
            if (tx < 0.0 || tx >= limit) return 0;
            if (tx >= 9223372036854775808.0) uv = (uint64_t)(tx - 9223372036854775808.0) + 0x8000000000000000ULL;
            else uv = (uint64_t)tx;
        } else {
            double limit = is64 ? 9223372036854775808.0 : (double)(1LL << (bits - 1));
            if (tx < -limit || tx >= limit) return 0;
            sv = (int64_t)tx;
        }
    } else {
        if (v->kind == ZSIL_V_I4) {
            sv = (int32_t)zsil_value_as_i64(v);
            uv = srcUnsigned ? (uint64_t)(uint32_t)zsil_value_as_i64(v) : (uint64_t)sv;
        } else {
            sv = zsil_value_as_i64(v);
            uv = (uint64_t)sv;
        }
        if (srcUnsigned) {
            if (isUnsigned) {
                if (!is64 && uv > ((1ULL << bits) - 1ULL)) return 0;
            } else {
                if (is64) {
                    if (uv > (uint64_t)INT64_MAX) return 0;
                } else if (uv > ((1ULL << (bits - 1)) - 1ULL)) return 0;
                sv = (int64_t)uv;
            }
        } else {
            if (isUnsigned) {
                if (sv < 0) return 0;
                uv = (uint64_t)sv;
                if (!is64 && uv > ((1ULL << bits) - 1ULL)) return 0;
            } else if (!is64) {
                int64_t minv = -(1LL << (bits - 1));
                int64_t maxv = (1LL << (bits - 1)) - 1;
                if (sv < minv || sv > maxv) return 0;
            }
        }
    }
    if (isUnsigned) {
        if (is64) *out = make_i8((int64_t)uv);
        else *out = make_i4((int32_t)(uint32_t)uv);
    } else {
        if (is64) *out = make_i8(sv);
        else *out = make_i4((int32_t)sv);
    }
    return 1;
}

static ZsilStatus eval_conv(ExecCtx *c, uint8_t op) {
    ZsilVm *vm = c->vm;
    ZsilValue v, r;
    memset(&r, 0, sizeof(r));
    if (!pop_ctx(c, &v)) return ZSIL_ERR_FORMAT;
    switch (op) {
        case 0x67: r = make_i4((int8_t)to_i64_trunc(&v)); break;
        case 0xD2: r = make_i4((uint8_t)to_i64_trunc(&v)); break;
        case 0x68: r = make_i4((int16_t)to_i64_trunc(&v)); break;
        case 0xD1: r = make_i4((uint16_t)to_i64_trunc(&v)); break;
        case 0x69: r = make_i4((int32_t)to_i64_trunc(&v)); break;
        case 0x6D: r = make_i4((int32_t)(uint32_t)to_i64_trunc(&v)); break;
        case 0x6A:
        case 0xD3: {
            int64_t x;
            if (is_float_kind(v.kind)) x = to_i64_trunc(&v);
            else if (v.kind == ZSIL_V_I4) x = (int32_t)zsil_value_as_i64(&v);
            else x = zsil_value_as_i64(&v);
            r = make_i8(x);
            break;
        }
        case 0x6E:
        case 0xE0: {
            uint64_t u;
            if (is_float_kind(v.kind)) u = to_u64_trunc(&v);
            else if (v.kind == ZSIL_V_I4) u = (uint32_t)zsil_value_as_i64(&v);
            else u = (uint64_t)zsil_value_as_i64(&v);
            r = make_i8((int64_t)u);
            break;
        }
        case 0x6B: r = make_r4((float)zsil_value_as_double(&v)); break;
        case 0x6C: r = make_r8(zsil_value_as_double(&v)); break;
        case 0x76: {
            double x;
            if (is_float_kind(v.kind)) x = value_double(&v);
            else if (v.kind == ZSIL_V_I4) x = (double)(uint32_t)zsil_value_as_i64(&v);
            else x = (double)(uint64_t)zsil_value_as_i64(&v);
            r = make_r8(x);
            break;
        }
        case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89:
        case 0x8A: case 0x8B: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: case 0xB8:
        case 0xB9: case 0xBA: case 0xD4: case 0xD5: {
            int bytes = 0, outUnsigned = 0, srcUnsigned = 0;
            switch (op) {
                case 0x82: bytes = 1; break;
                case 0x83: bytes = 1; outUnsigned = 1; break;
                case 0x84: bytes = 2; break;
                case 0x85: bytes = 2; outUnsigned = 1; break;
                case 0x86: bytes = 4; break;
                case 0x87: bytes = 4; outUnsigned = 1; break;
                case 0x88: bytes = 8; break;
                case 0x89: bytes = 8; outUnsigned = 1; break;
                case 0x8A: bytes = 8; break;
                case 0x8B: bytes = 8; outUnsigned = 1; break;
                case 0xB3: bytes = 1; srcUnsigned = 1; break;
                case 0xB4: bytes = 1; outUnsigned = 1; srcUnsigned = 1; break;
                case 0xB5: bytes = 2; srcUnsigned = 1; break;
                case 0xB6: bytes = 2; outUnsigned = 1; srcUnsigned = 1; break;
                case 0xB7: bytes = 4; srcUnsigned = 1; break;
                case 0xB8: bytes = 4; outUnsigned = 1; srcUnsigned = 1; break;
                case 0xB9: bytes = 8; srcUnsigned = 1; break;
                case 0xBA: bytes = 8; outUnsigned = 1; srcUnsigned = 1; break;
                case 0xD4: bytes = 8; break;
                case 0xD5: bytes = 8; outUnsigned = 1; break;
                default: return ZSIL_ERR_UNSUPPORTED;
            }
            if (!ovf_convert(vm, &v, bytes, outUnsigned, srcUnsigned, &r)) return throw_ovf(vm);
            break;
        }
        default:
            return ZSIL_ERR_UNSUPPORTED;
    }
    return push_ctx(c, &r) ? ZSIL_OK : ZSIL_ERR_FORMAT;
}

static uint8_t *arg_slot_addr(ExecCtx *c, int slot) {
    return c->frameMem + c->argOff[slot];
}

static int arg_slot_count(ExecCtx *c) {
    return (c->hasThis ? 1 : 0) + c->paramCount;
}

static ZsilRtType *arg_slot_rt(ExecCtx *c, int slot) {
    if (c->hasThis) {
        if (slot == 0) return zsil_rt_for_class(c->vm, c->owner);
        slot--;
    }
    if (slot < 0 || slot >= c->paramCount) return NULL;
    return c->paramTypes[slot];
}

static ZsilStatus load_arg_slot(ExecCtx *c, int slot, ZsilValue *out) {
    ZsilVm *vm = c->vm;
    if (slot < 0 || slot >= arg_slot_count(c)) return ZSIL_ERR_FORMAT;
    uint8_t *addr = arg_slot_addr(c, slot);
    if (c->hasThis && slot == 0 && c->owner && c->owner->isValueType) {
        void *ptr = NULL;
        memcpy(&ptr, addr, sizeof(void *));
        memset(out, 0, sizeof(*out));
        out->kind = ZSIL_V_BYREF;
        out->v.p = ptr;
        out->aux = zsil_rt_for_class(vm, c->owner);
        out->size = 8;
        return ZSIL_OK;
    }
    ZsilRtType *rt = arg_slot_rt(c, slot);
    if (!rt) return ZSIL_ERR_FORMAT;
    return zsil_value_from_address(vm, rt, addr, out);
}

static ZsilStatus store_arg_slot(ExecCtx *c, int slot, const ZsilValue *value) {
    ZsilVm *vm = c->vm;
    if (slot < 0 || slot >= arg_slot_count(c)) return ZSIL_ERR_FORMAT;
    uint8_t *addr = arg_slot_addr(c, slot);
    if (c->hasThis && slot == 0) {
        void *ptr = NULL;
        if (c->owner && c->owner->isValueType) {
            if (value->kind == ZSIL_V_BYREF || value->kind == ZSIL_V_OBJ || value->kind == ZSIL_V_HOST) {
                ptr = value->v.p;
            } else {
                ptr = (void *)(intptr_t)zsil_value_as_i64(value);
            }
        } else {
            if (value->kind == ZSIL_V_OBJ || value->kind == ZSIL_V_HOST || value->kind == ZSIL_V_FNPTR) ptr = value->v.p;
            else if (value->kind == ZSIL_V_I8 || value->kind == ZSIL_V_I4) ptr = (void *)(intptr_t)zsil_value_as_i64(value);
            else if (value->kind == ZSIL_V_BYREF) ptr = value->v.p;
        }
        memcpy(addr, &ptr, sizeof(void *));
        return ZSIL_OK;
    }
    ZsilRtType *rt = arg_slot_rt(c, slot);
    if (!rt) return ZSIL_ERR_FORMAT;
    return zsil_value_to_address(vm, rt, value, addr);
}

static ZsilStatus load_local_slot(ExecCtx *c, int index, ZsilValue *out) {
    if (index < 0 || index >= c->localCount) return ZSIL_ERR_FORMAT;
    return zsil_value_from_address(c->vm, c->localTypes[index], c->frameMem + c->localOff[index], out);
}

static ZsilStatus store_local_slot(ExecCtx *c, int index, const ZsilValue *value) {
    if (index < 0 || index >= c->localCount) return ZSIL_ERR_FORMAT;
    return zsil_value_to_address(c->vm, c->localTypes[index], value, c->frameMem + c->localOff[index]);
}

static void push_byref(ExecCtx *c, void *addr, ZsilRtType *rt);

static void push_local_addr(ExecCtx *c, int index) {
    if (index < 0 || index >= c->localCount) {
        c->status = ZSIL_ERR_FORMAT;
        return;
    }
    push_byref(c, c->frameMem + c->localOff[index], c->localTypes[index]);
}

static void push_arg_addr(ExecCtx *c, int slot) {
    if (slot < 0 || slot >= arg_slot_count(c)) {
        c->status = ZSIL_ERR_FORMAT;
        return;
    }
    push_byref(c, arg_slot_addr(c, slot), arg_slot_rt(c, slot));
}

static void push_byref(ExecCtx *c, void *addr, ZsilRtType *rt) {
    ZsilValue v;
    memset(&v, 0, sizeof(v));
    v.kind = ZSIL_V_BYREF;
    v.v.p = addr;
    v.aux = rt;
    v.size = 8;
    if (!push_ctx(c, &v)) c->status = ZSIL_ERR_FORMAT;
}

static ZsilStatus resolve_type_operand(ExecCtx *c, uint32_t token, ZsilRtType **outRt, ZsilClass **outCls) {
    ZsilVm *vm = c->vm;
    if (outRt) *outRt = NULL;
    if (outCls) *outCls = NULL;
    uint16_t table = (uint16_t)(token >> 24);
    uint32_t rid = token & 0x00FFFFFFu;
    if (table == ZSIL_T_TYPEDEF || table == ZSIL_T_TYPEREF) {
        ZsilClass *cls = NULL;
        ZsilStatus st = zsil_resolve_typedef_or_ref(vm, c->owner->assembly, token, c->owner, c->inst->methodArgs, c->inst->methodArgCount, &cls);
        if (st != ZSIL_OK || !cls) return st != ZSIL_OK ? st : ZSIL_ERR_FORMAT;
        ZsilRtType *rt = zsil_rt_for_class(vm, cls);
        if (!rt) return ZSIL_ERR_FORMAT;
        if (outRt) *outRt = rt;
        if (outCls) *outCls = cls;
        return ZSIL_OK;
    }
    if (table == ZSIL_T_TYPESPEC) {
        const ZsilMeta *m = &c->owner->assembly->meta;
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_TYPESPEC)) return ZSIL_ERR_FORMAT;
        ZsilBlob blob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_TYPESPEC, rid, 0));
        ZsilSig sig;
        zsil_sig_init(&sig, blob);
        ZsilType *type = NULL;
        ZsilStatus st = zsil_parse_type(vm, &sig, &type);
        if (st != ZSIL_OK) return st;
        ZsilRtType *rt = zsil_rt_resolve(vm, type, c->owner, c->owner->assembly, c->inst->methodArgs, c->inst->methodArgCount);
        if (!rt) return ZSIL_ERR_FORMAT;
        if (outRt) *outRt = rt;
        if (outCls) *outCls = rt->cls ? rt->cls : zsil_rt_boxed_class(vm, rt);
        return ZSIL_OK;
    }
    return ZSIL_ERR_FORMAT;
}

static ZsilStatus instance_object_ptr(ExecCtx *c, ZsilValue *obj, ZsilField *field, void **outObjPtr, const void **outVtData, void **outBase) {
    ZsilVm *vm = c->vm;
    *outObjPtr = NULL;
    *outVtData = NULL;
    *outBase = NULL;
    if (zsil_is_null(obj)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
    if (field->isHost) {
        if (obj->kind == ZSIL_V_HOST) {
            *outObjPtr = obj->v.p;
            return ZSIL_OK;
        }
        if (obj->kind == ZSIL_V_OBJ && obj->v.p) {
            *outVtData = obj->v.p;
            return ZSIL_OK;
        }
        if (obj->kind == ZSIL_V_BYREF) {
            *outVtData = obj->v.p;
            return ZSIL_OK;
        }
        if (obj->kind == ZSIL_V_VT) {
            *outVtData = zsil_value_vt_data(obj);
            return ZSIL_OK;
        }
        return ZSIL_ERR_FORMAT;
    }
    ZsilClass *fieldOwner = field->owner;
    if (fieldOwner && fieldOwner->isValueType) {
        if (obj->kind == ZSIL_V_BYREF) *outBase = obj->v.p;
        else if (obj->kind == ZSIL_V_VT) *outBase = zsil_value_vt_data_mut(obj);
        else if (obj->kind == ZSIL_V_OBJ && obj->v.p) {
            ZsilManagedObject *mo = (ZsilManagedObject *)obj->v.p;
            *outBase = mo->data;
        } else return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
        if (!*outBase) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
        return ZSIL_OK;
    }
    if (obj->kind == ZSIL_V_OBJ && obj->v.p) {
        ZsilManagedObject *mo = (ZsilManagedObject *)obj->v.p;
        if (mo->kind != ZSIL_MOBJ_OBJECT) return ZSIL_ERR_FORMAT;
        *outBase = mo->data;
        return ZSIL_OK;
    }
    if (obj->kind == ZSIL_V_BYREF && obj->v.p) {
        *outBase = obj->v.p;
        return ZSIL_OK;
    }
    if (obj->kind == ZSIL_V_HOST) {
        return ZSIL_ERR_FORMAT;
    }
    return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
}

static uint8_t *shim_field_slot(ZsilVm *vm, void *owner, ZsilField *field, int create, uint32_t size) {
    if (!vm || !owner || !field) return NULL;
    for (ZsilShimSlot *s = vm->shimSlots; s; s = s->next) {
        if (s->owner == owner && s->field == field) return s->data;
    }
    if (!create) return NULL;
    if (size == 0) size = 8;
    ZsilShimSlot *slot = (ZsilShimSlot *)zsil_arena_alloc(vm, sizeof(ZsilShimSlot));
    if (!slot) return NULL;
    uint8_t *data = (uint8_t *)zsil_arena_alloc(vm, size);
    if (!data) return NULL;
    slot->owner = owner;
    slot->field = field;
    slot->data = data;
    slot->next = vm->shimSlots;
    vm->shimSlots = slot;
    return data;
}

static ZsilStatus field_get_or_set_value(ExecCtx *c, ZsilField *field, int isStatic, ZsilValue *obj, int isStore, ZsilValue *value, ZsilValue *outVal) {
    ZsilVm *vm = c->vm;
    ZsilStatus st = zsil_field_resolve(vm, field);
    if (st != ZSIL_OK) return st;
    if (field->isHost) {
        if (!vm->hasHost) return ZSIL_ERR_HOST;
        void *objPtr = NULL;
        const void *vtData = NULL;
        if (!isStatic) {
            if (zsil_is_null(obj)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
            void *base = NULL;
            st = instance_object_ptr(c, obj, field, &objPtr, &vtData, &base);
            if (st != ZSIL_OK) return st;
        }
        if (isStore) {
            if (!vm->host.field_set) return ZSIL_ERR_HOST;
            return vm->host.field_set(vm->host.user, field->hostHandle, objPtr, (void *)vtData, value);
        }
        if (!vm->host.field_get) return ZSIL_ERR_HOST;
        return vm->host.field_get(vm->host.user, field->hostHandle, objPtr, vtData, outVal);
    }
    if (field->isBuiltin) {
        int isShimClass = field->owner && field->owner->kind == ZSIL_CLASS_BUILTIN && field->owner->builtinId == 0;
        if (!isStore && field->isStatic) {
            if (isShimClass && field->type) {
                uint32_t sz = zsil_rt_storage_size(field->type);
                uint8_t *existing = shim_field_slot(vm, (void *)field->owner, field, 0, sz);
                if (existing) {
                    if (!outVal) return ZSIL_ERR_ARG;
                    return zsil_value_from_address(vm, field->type, existing, outVal);
                }
            }
            if (!outVal) return ZSIL_ERR_ARG;
            ZsilValue v = make_null();
            const char *tn = field->owner ? field->owner->typeName : "";
            if (strcmp(tn, "String") == 0 && strcmp(field->name, "Empty") == 0) {
                st = zsil_new_string_utf16(vm, NULL, 0, &v);
                if (st != ZSIL_OK) return st;
            } else if (field->type && field->type->kind == 0x08) {
                int32_t c = 0;
                if (strcmp(field->name, "MaxValue") == 0) c = INT32_MAX;
                else if (strcmp(field->name, "MinValue") == 0) c = INT32_MIN;
                v = make_i4(c);
            } else if (field->type && field->type->kind == 0x0A) {
                int64_t c = 0;
                if (strcmp(field->name, "MaxValue") == 0) c = INT64_MAX;
                else if (strcmp(field->name, "MinValue") == 0) c = INT64_MIN;
                v = make_i8(c);
            } else if (field->type && field->type->kind == 0x0D) {
                double c = 0.0;
                if (strcmp(field->name, "NaN") == 0) c = NAN;
                else if (strcmp(field->name, "PositiveInfinity") == 0) c = INFINITY;
                else if (strcmp(field->name, "NegativeInfinity") == 0) c = -INFINITY;
                v = make_r8(c);
            } else if (field->type && field->type->kind == 0x0C) {
                float c = 0.0f;
                if (strcmp(field->name, "NaN") == 0) c = NAN;
                else if (strcmp(field->name, "PositiveInfinity") == 0) c = INFINITY;
                else if (strcmp(field->name, "NegativeInfinity") == 0) c = -INFINITY;
                v = make_r4(c);
            }
            *outVal = v;
            return ZSIL_OK;
        }
        if (isShimClass && field->type) {
            void *owner = NULL;
            if (isStatic) {
                owner = (void *)field->owner;
            } else {
                if (zsil_is_null(obj)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
                if (obj->kind == ZSIL_V_OBJ || obj->kind == ZSIL_V_HOST || obj->kind == ZSIL_V_FNPTR) owner = obj->v.p;
                else if (obj->kind == ZSIL_V_BYREF || obj->kind == ZSIL_V_VT) owner = obj->v.p ? obj->v.p : zsil_value_vt_data(obj);
            }
            if (!owner) return ZSIL_ERR_FORMAT;
            uint32_t sz = zsil_rt_storage_size(field->type);
            uint8_t *slot = shim_field_slot(vm, owner, field, 1, sz);
            if (!slot) return ZSIL_ERR_MEMORY;
            if (isStore) return zsil_value_to_address(vm, field->type, value, slot);
            if (!outVal) return ZSIL_ERR_ARG;
            return zsil_value_from_address(vm, field->type, slot, outVal);
        }
        zsil_set_error(vm, "unsupported field access %s.%s", field->owner && field->owner->typeName ? field->owner->typeName : "?", field->name ? field->name : "?");
        return ZSIL_ERR_UNSUPPORTED;
    }
    uint8_t *addr = NULL;
    if (isStatic) {
        if (zsil_ensure_cctor(vm, field->owner) == ZSIL_ERR_THROWN) return ZSIL_ERR_THROWN;
        addr = (field->owner && field->owner->staticData) ? field->owner->staticData + field->offset : NULL;
    } else {
        if (zsil_is_null(obj)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
        void *objPtr = NULL, *base = NULL;
        const void *vtData = NULL;
        st = instance_object_ptr(c, obj, field, &objPtr, &vtData, &base);
        if (st != ZSIL_OK) return st;
        addr = (uint8_t *)base + field->offset;
    }
    if (!addr) return ZSIL_ERR_FORMAT;
    if (isStore) return zsil_value_to_address(vm, field->type, value, addr);
    return zsil_value_from_address(vm, field->type, addr, outVal);
}

static ZsilStatus field_address_ptr(ExecCtx *c, ZsilField *field, int isStatic, ZsilValue *obj, void **outAddr) {
    ZsilVm *vm = c->vm;
    *outAddr = NULL;
    ZsilStatus st = zsil_field_resolve(vm, field);
    if (st != ZSIL_OK) return st;
    if (field->isHost) {
        if (!vm->hasHost || !vm->host.field_address) return ZSIL_ERR_HOST;
        void *objPtr = NULL, *base = NULL;
        const void *vtData = NULL;
        if (!isStatic) {
            if (zsil_is_null(obj)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
            st = instance_object_ptr(c, obj, field, &objPtr, &vtData, &base);
            if (st != ZSIL_OK) return st;
        }
        return vm->host.field_address(vm->host.user, field->hostHandle, objPtr, vtData, outAddr);
    }
    if (field->isBuiltin) {
        int isShimClass = field->owner && field->owner->kind == ZSIL_CLASS_BUILTIN && field->owner->builtinId == 0;
        if (!isShimClass || !field->type) return ZSIL_ERR_UNSUPPORTED;
        void *owner = NULL;
        if (isStatic) {
            owner = (void *)field->owner;
        } else {
            if (zsil_is_null(obj)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
            if (obj->kind == ZSIL_V_OBJ || obj->kind == ZSIL_V_HOST || obj->kind == ZSIL_V_FNPTR) owner = obj->v.p;
            else if (obj->kind == ZSIL_V_BYREF || obj->kind == ZSIL_V_VT) owner = obj->v.p ? obj->v.p : zsil_value_vt_data(obj);
        }
        if (!owner) return ZSIL_ERR_FORMAT;
        *outAddr = shim_field_slot(vm, owner, field, 1, zsil_rt_storage_size(field->type));
        return *outAddr ? ZSIL_OK : ZSIL_ERR_MEMORY;
    }
    if (isStatic) {
        if (zsil_ensure_cctor(vm, field->owner) == ZSIL_ERR_THROWN) return ZSIL_ERR_THROWN;
        if (!field->owner->staticData) return ZSIL_ERR_FORMAT;
        *outAddr = field->owner->staticData + field->offset;
        return ZSIL_OK;
    }
    if (zsil_is_null(obj)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
    void *objPtr = NULL, *base = NULL;
    const void *vtData = NULL;
    st = instance_object_ptr(c, obj, field, &objPtr, &vtData, &base);
    if (st != ZSIL_OK) return st;
    *outAddr = (uint8_t *)base + field->offset;
    return ZSIL_OK;
}

static ZsilStatus array_elem_addr(ExecCtx *c, ZsilValue *array, uint32_t index, ZsilRtType *elemRt, void **outAddr, ZsilRtType **outElemRt) {
    ZsilVm *vm = c->vm;
    *outAddr = NULL;
    if (zsil_is_null(array)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
    if (array->kind == ZSIL_V_HOST) {
        uint32_t len = 0;
        if (!zsil_get_array_length(vm, array, &len)) return ZSIL_ERR_FORMAT;
        if (index >= len) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
        if (!vm->hasHost || !vm->host.array_element_address) return ZSIL_ERR_HOST;
        ZsilStatus st = vm->host.array_element_address(vm->host.user, array, index, outAddr);
        if (st != ZSIL_OK) return st;
        if (outElemRt) *outElemRt = elemRt;
        return ZSIL_OK;
    }
    if (array->kind != ZSIL_V_OBJ || !array->v.p) return ZSIL_ERR_FORMAT;
    ZsilManagedObject *obj = (ZsilManagedObject *)array->v.p;
    if (obj->kind != ZSIL_MOBJ_ARRAY) return ZSIL_ERR_FORMAT;
    if (index >= obj->length) return zsil_throw_builtin(vm, "System.IndexOutOfRangeException", "Index was outside the bounds of the array.");
    ZsilRtType *elem = (obj->cls && obj->cls->arrayElem) ? obj->cls->arrayElem : elemRt;
    if (!elem) return ZSIL_ERR_FORMAT;
    uint32_t elemSize = zsil_rt_storage_size(elem);
    if (elemSize == 0) elemSize = 1;
    *outAddr = obj->data + (size_t)index * elemSize;
    if (outElemRt) *outElemRt = elem;
    return ZSIL_OK;
}

static ZsilStatus do_call(ExecCtx *c, uint32_t token, int isVirtual, ZsilRtType *constrained) {
    ZsilVm *vm = c->vm;
    ZsilMethodInst *callee = NULL;
    ZsilStatus st = zsil_class_resolve_method_token_inst(vm, c->owner, c->inst->methodArgs, c->inst->methodArgCount, token, &callee);
    if (st != ZSIL_OK) return st;
    if (callee->state != 2) {
        st = zsil_method_inst_resolve_full(vm, callee);
        if (st != ZSIL_OK) return st;
    }
    int pc = callee->paramCount;
    if (pc > 64) return ZSIL_ERR_UNSUPPORTED;
    ZsilValue argv[64];
    for (int i = pc - 1; i >= 0; i--) {
        if (!pop_ctx(c, &argv[i])) return ZSIL_ERR_FORMAT;
    }
    ZsilValue thisVal;
    memset(&thisVal, 0, sizeof(thisVal));
    int hasThis = callee->hasThis;
    if (hasThis) {
        if (!pop_ctx(c, &thisVal)) return ZSIL_ERR_FORMAT;
        if (zsil_is_null(&thisVal)) {
            if (callee->method && callee->method->owner && callee->method->owner->isValueType && constrained) {
                return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
            }
            if (isVirtual || !(callee->method && callee->method->owner && callee->method->owner->isValueType)) {
                if (isVirtual) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
            }
        }
    }
    if (constrained && constrained->cls && constrained->cls->isValueType && hasThis) {
        ZsilClass *target = constrained->cls;
        ZsilMethod *found = NULL;
        ZsilStatus fst = zsil_class_find_method_vm(vm, target, callee->method->name, callee->paramCount, &found);
        if (fst == ZSIL_OK && found) {
            ZsilMethodInst *ni = zsil_method_inst_get(vm, found, callee->methodArgs, callee->methodArgCount);
            if (!ni) return ZSIL_ERR_FORMAT;
            callee = ni;
        }
    } else if (isVirtual && hasThis) {
        ZsilMethodInst *virtInst = NULL;
        st = zsil_dispatch_virtual(vm, callee, &thisVal, &virtInst);
        if (st != ZSIL_OK) return st;
        callee = virtInst;
    }
    ZsilValue retVal;
    memset(&retVal, 0, sizeof(retVal));
    ZsilStatus callStatus = zsil_exec_method(vm, callee, hasThis ? &thisVal : NULL, argv, pc, &retVal);
    if (callStatus != ZSIL_OK) return callStatus;
    if (!zsil_rt_is_void(callee->returnType)) {
        if (!push_ctx(c, &retVal)) return ZSIL_ERR_FORMAT;
    }
    return ZSIL_OK;
}

static ZsilStatus do_newobj(ExecCtx *c, uint32_t token) {
    ZsilVm *vm = c->vm;
    ZsilMethodInst *ctor = NULL;
    ZsilStatus st = zsil_class_resolve_method_token_inst(vm, c->owner, c->inst->methodArgs, c->inst->methodArgCount, token, &ctor);
    if (st != ZSIL_OK) return st;
    if (ctor->state != 2) {
        st = zsil_method_inst_resolve_full(vm, ctor);
        if (st != ZSIL_OK) return st;
    }
    ZsilMethod *cm = ctor->method;
    ZsilClass *cls = cm ? cm->owner : NULL;
    if (!cls) return ZSIL_ERR_FORMAT;
    int pc = ctor->paramCount;
    if (pc > 64) return ZSIL_ERR_UNSUPPORTED;
    ZsilValue argv[64];
    for (int i = pc - 1; i >= 0; i--) {
        if (!pop_ctx(c, &argv[i])) return ZSIL_ERR_FORMAT;
    }
    if (zsil_class_ensure_info(vm, cls) != ZSIL_OK) return ZSIL_ERR_FORMAT;
    if (cls->kind != ZSIL_CLASS_HOST) {
        ZsilStatus cst = zsil_ensure_cctor(vm, cls);
        if (cst != ZSIL_OK) return cst;
    }
    ZsilValue objVal;
    st = zsil_new_object_for_class(vm, cls, &objVal);
    if (st != ZSIL_OK) return st;
    ZsilStatus callStatus = zsil_exec_method(vm, ctor, &objVal, argv, pc, NULL);
    if (callStatus != ZSIL_OK) return callStatus;
    ZsilValue result;
    memset(&result, 0, sizeof(result));
    if (cls->isValueType && cls->kind != ZSIL_CLASS_HOST) {
        ZsilRtType *rt = zsil_rt_for_class(vm, cls);
        if (objVal.kind == ZSIL_V_OBJ && objVal.v.p) {
            ZsilManagedObject *mo = (ZsilManagedObject *)objVal.v.p;
            st = zsil_value_from_address(vm, rt, mo->data, &result);
            if (st != ZSIL_OK) return st;
        } else {
            result = objVal;
        }
    } else {
        result = objVal;
    }
    if (!push_ctx(c, &result)) return ZSIL_ERR_FORMAT;
    return ZSIL_OK;
}

static int handle_exception(ExecCtx *c) {
    ZsilVm *vm = c->vm;
    if (!vm->hasThrown) return 0;
    ZsilValue exc = vm->thrown;
    for (int i = 0; i < c->def->clauseCount; i++) {
        ZsilEhClause *cl = &c->def->clauses[i];
        if (cl->flags != 0) continue;
        if (c->instrOffset < cl->tryOffset || c->instrOffset >= cl->tryOffset + cl->tryLength) continue;
        int match = 0;
        if (cl->classToken == 0) {
            match = 1;
        } else {
            ZsilRtType *trt = NULL;
            ZsilClass *tc = NULL;
            if (resolve_type_operand(c, cl->classToken, &trt, &tc) == ZSIL_OK && tc) {
                match = zsil_exception_matches(vm, &exc, tc);
            }
        }
        if (!match) continue;
        vm->hasThrown = 0;
        c->sp = 0;
        if (!push_ctx(c, &exc)) return 0;
        c->curException = exc;
        c->hasCurException = 1;
        c->pc = cl->handlerOffset;
        return 1;
    }
    return 0;
}

static void *pop_ptr(ExecCtx *c, ZsilStatus *outSt) {
    ZsilValue v;
    if (outSt) *outSt = ZSIL_OK;
    if (!pop_ctx(c, &v)) {
        if (outSt) *outSt = ZSIL_ERR_FORMAT;
        return NULL;
    }
    switch (v.kind) {
        case ZSIL_V_BYREF:
        case ZSIL_V_OBJ:
        case ZSIL_V_HOST:
        case ZSIL_V_FNPTR:
            return v.v.p;
        case ZSIL_V_I8:
        case ZSIL_V_I4:
        case ZSIL_V_TYPEHANDLE:
            return (void *)(intptr_t)zsil_value_as_i64(&v);
        default:
            if (outSt) *outSt = ZSIL_ERR_FORMAT;
            return NULL;
    }
}

static int branch_to(ExecCtx *c, int64_t off, uint32_t *outDest) {
    int64_t dest = (int64_t)c->pc + off;
    if (dest < 0 || dest > (int64_t)c->def->ilSize) return 0;
    *outDest = (uint32_t)dest;
    return 1;
}

static ZsilStatus exec_branch_cond(ExecCtx *c, int mode, int64_t off) {
    ZsilValue b, a;
    if (!pop_ctx(c, &b) || !pop_ctx(c, &a)) return ZSIL_ERR_FORMAT;
    uint32_t dest = 0;
    if (!branch_to(c, off, &dest)) return ZSIL_ERR_FORMAT;
    if (eval_compare(&a, &b, mode)) c->pc = dest;
    return ZSIL_OK;
}

static ZsilStatus exec_branch_bool(ExecCtx *c, int wantTrue, int64_t off) {
    ZsilValue v;
    if (!pop_ctx(c, &v)) return ZSIL_ERR_FORMAT;
    uint32_t dest = 0;
    if (!branch_to(c, off, &dest)) return ZSIL_ERR_FORMAT;
    int truth = zsil_value_truthy(&v) != 0;
    if (truth == (wantTrue != 0)) c->pc = dest;
    return ZSIL_OK;
}

static ZsilStatus call_fn_ptr(ExecCtx *c, ZsilFnPtr *fp, ZsilValue *argv, int argc, int sigHasThis, ZsilValue *outRet) {
    ZsilVm *vm = c->vm;
    if (!fp || !fp->inst) return zsil_throw_builtin(vm, "System.NullReferenceException", "Function pointer is null.");
    ZsilMethodInst *inst = fp->inst;
    const ZsilValue *thisVal = NULL;
    ZsilValue *callArgs = argv;
    int callArgc = argc;
    if (sigHasThis) {
        if (argc < 1) return ZSIL_ERR_FORMAT;
        thisVal = &argv[0];
        callArgs = argv + 1;
        callArgc = argc - 1;
    } else if (fp->isVirtual) {
        return zsil_throw_builtin(vm, "System.NullReferenceException", "Virtual function pointer requires a receiver.");
    }
    if (fp->isVirtual && thisVal) {
        if (zsil_is_null(thisVal)) return zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
        ZsilMethodInst *virt = NULL;
        ZsilStatus dst = zsil_dispatch_virtual(vm, inst, thisVal, &virt);
        if (dst != ZSIL_OK) return dst;
        inst = virt;
    }
    int targetHasThis = inst->method ? inst->method->hasThis : 0;
    if (sigHasThis) targetHasThis = 1;
    if (inst->method && inst->method->isHost) targetHasThis = inst->method->hasThis;
    return zsil_exec_method(vm, inst, targetHasThis ? thisVal : NULL, callArgs, callArgc, outRet);
}

ZsilStatus zsil_exec_enter(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    if (!vm || !inst || !inst->method) return ZSIL_ERR_ARG;
    if (inst->state != 2) {
        ZsilStatus rs = zsil_method_inst_resolve_full(vm, inst);
        if (rs != ZSIL_OK) return rs;
    }
    ZsilMethod *method = inst->method;
    ZsilClass *owner = method->owner;
    ZsilMethodDef *def = method->def;
    if (!def) return zsil_throw_builtin(vm, "System.MissingMethodException", "Method has no IL body.");
    ZsilStatus st = zsil_method_def_body(vm, def);
    if (st != ZSIL_OK) return st;
    if (def->rva == 0 || def->ilSize == 0) {
        zsil_set_error(vm, "method %s has no IL body", method->name ? method->name : "?");
        return ZSIL_ERR_UNSUPPORTED;
    }
    ExecCtx c;
    memset(&c, 0, sizeof(c));
    c.vm = vm;
    c.inst = inst;
    c.method = method;
    c.def = def;
    c.owner = owner;
    c.hasThis = inst->hasThis;
    c.paramCount = inst->paramCount;
    c.paramTypes = inst->paramTypes;
    c.returnType = inst->returnType;
    int argSlots = (c.hasThis ? 1 : 0) + c.paramCount;
    if (argSlots > 128 || c.paramCount > 120) return ZSIL_ERR_UNSUPPORTED;
    c.argOff = argSlots ? (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * (size_t)argSlots) : NULL;
    uint32_t *argSz = argSlots ? (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * (size_t)argSlots) : NULL;
    if (argSlots && (!c.argOff || !argSz)) return ZSIL_ERR_MEMORY;
    uint32_t pos = 0;
    for (int i = 0; i < argSlots; i++) {
        ZsilRtType *rt = NULL;
        if (c.hasThis && i == 0) rt = inst->thisType ? inst->thisType : zsil_rt_for_class(vm, owner);
        else rt = c.paramTypes ? c.paramTypes[i - (c.hasThis ? 1 : 0)] : NULL;
        uint32_t sz = 8;
        if (rt && rt->kind == ZSIL_RT_VALUETYPE) {
            sz = zsil_rt_storage_size(rt);
            if (sz < 8) sz = 8;
            if (sz > (1u << 20)) return ZSIL_ERR_FORMAT;
        }
        pos = (pos + 7u) & ~7u;
        c.argOff[i] = pos;
        argSz[i] = sz;
        pos += sz;
    }
    if (def->localSigToken != 0) {
        uint16_t table = (uint16_t)(def->localSigToken >> 24);
        uint32_t rid = def->localSigToken & 0x00FFFFFFu;
        const ZsilMeta *m = &def->assembly->meta;
        if (table != ZSIL_T_STANDALONESIG || rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_STANDALONESIG)) {
            zsil_set_error(vm, "bad local signature token in %s", method->name ? method->name : "?");
            return ZSIL_ERR_FORMAT;
        }
        ZsilBlob blob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_STANDALONESIG, rid, 0));
        ZsilType **rawLocals = NULL;
        int rawCount = 0;
        st = zsil_parse_local_sig(vm, blob, &rawLocals, &rawCount);
        if (st != ZSIL_OK) {
            zsil_set_error(vm, "bad local signature in %s", method->name ? method->name : "?");
            return st;
        }
        c.localCount = rawCount;
        if (rawCount > 0) {
            c.localTypes = (ZsilRtType **)zsil_arena_alloc(vm, sizeof(ZsilRtType *) * (size_t)rawCount);
            c.localOff = (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * (size_t)rawCount);
            if (!c.localTypes || !c.localOff) return ZSIL_ERR_MEMORY;
            for (int i = 0; i < rawCount; i++) {
                c.localTypes[i] = zsil_rt_resolve(vm, rawLocals[i], owner, owner ? owner->assembly : NULL, inst->methodArgs, inst->methodArgCount);
                if (!c.localTypes[i]) {
                    zsil_set_error(vm, "failed to resolve local %d in %s", i, method->name ? method->name : "?");
                    return ZSIL_ERR_FORMAT;
                }
                uint32_t sz = 8;
                if (c.localTypes[i]->kind == ZSIL_RT_VALUETYPE) {
                    sz = zsil_rt_storage_size(c.localTypes[i]);
                    if (sz < 8) sz = 8;
                    if (sz > (1u << 20)) return ZSIL_ERR_FORMAT;
                }
                pos = (pos + 7u) & ~7u;
                c.localOff[i] = pos;
                pos += sz;
            }
        }
    }
    if (pos > (4u << 20)) return ZSIL_ERR_FORMAT;
    c.frameMem = (uint8_t *)zsil_arena_alloc(vm, pos ? pos : 8);
    if (!c.frameMem) return ZSIL_ERR_MEMORY;
    memset(c.frameMem, 0, pos ? pos : 8);
    if (c.hasThis) {
        void *ptr = NULL;
        if (thisVal) {
            int ownerIsVt = owner && owner->isValueType;
            switch (thisVal->kind) {
                case ZSIL_V_OBJ:
                case ZSIL_V_HOST:
                case ZSIL_V_FNPTR:
                case ZSIL_V_BYREF:
                    ptr = thisVal->v.p;
                    break;
                case ZSIL_V_VT:
                    ptr = zsil_value_vt_data_mut((ZsilValue *)thisVal);
                    break;
                case ZSIL_V_I8:
                case ZSIL_V_I4:
                    ptr = (void *)(intptr_t)zsil_value_as_i64(thisVal);
                    break;
                default:
                    break;
            }
            if (ownerIsVt && ptr && thisVal->kind == ZSIL_V_OBJ && thisVal->v.p) {
                ZsilManagedObject *mo = (ZsilManagedObject *)thisVal->v.p;
                if (mo->kind == ZSIL_MOBJ_OBJECT) ptr = mo->data;
            }
        }
        memcpy(c.frameMem + c.argOff[0], &ptr, sizeof(void *));
    }
    if (argc < c.paramCount) {
        zsil_set_error(vm, "too few arguments for %s (got %d, need %d)", method->name ? method->name : "?", argc, c.paramCount);
        return ZSIL_ERR_ARG;
    }
    for (int i = 0; i < c.paramCount; i++) {
        ZsilRtType *rt = c.paramTypes[i];
        uint8_t *slot = c.frameMem + c.argOff[(c.hasThis ? 1 : 0) + i];
        st = zsil_value_to_address(vm, rt, &args[i], slot);
        if (st != ZSIL_OK) {
            zsil_set_error(vm, "failed to marshal argument %d for %s", i, method->name ? method->name : "?");
            return st;
        }
    }
    c.stackCap = (int)def->maxStack + 16;
    if (c.stackCap < 64) c.stackCap = 64;
    if (c.stackCap > 65536) return ZSIL_ERR_FORMAT;
    c.stack = (ZsilValue *)zsil_arena_alloc(vm, sizeof(ZsilValue) * (size_t)c.stackCap);
    if (!c.stack) return ZSIL_ERR_MEMORY;
    c.sp = 0;
    c.pc = 0;
    c.constrained = NULL;

    for (;;) {
        if (c.pc >= def->ilSize) {
            zsil_set_error(vm, "IL fell off end of %s at 0x%X", method->name ? method->name : "?", c.pc);
            c.status = ZSIL_ERR_FORMAT;
            break;
        }
        c.instrOffset = c.pc;
        c.constrained = NULL;
        uint8_t b0 = def->ilCode[c.pc++];
        uint16_t op = b0;
        if (op == 0xFE) {
            uint8_t b1;
            if (!rd_u8(&c, &b1)) {
                zsil_set_error(vm, "truncated IL in %s", method->name ? method->name : "?");
                c.status = ZSIL_ERR_FORMAT;
                break;
            }
            op = (uint16_t)(0xFE00 | b1);
        }
        for (;;) {
            if (op == 0xFE16) {
                uint32_t token = 0;
                if (!rd_u32(&c, &token)) { c.status = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *crt = NULL;
                ZsilClass *ccls = NULL;
                ZsilStatus rst = resolve_type_operand(&c, token, &crt, &ccls);
                if (rst != ZSIL_OK) { c.status = rst; break; }
                c.constrained = crt;
            } else if (op == 0xFE12 || op == 0xFE19) {
                uint8_t dummy;
                if (!rd_u8(&c, &dummy)) { c.status = ZSIL_ERR_FORMAT; break; }
            } else if (op != 0xFE13 && op != 0xFE14 && op != 0xFE1E) {
                break;
            }
            uint8_t nb;
            if (!rd_u8(&c, &nb)) { c.status = ZSIL_ERR_FORMAT; break; }
            op = nb;
            if (op == 0xFE) {
                uint8_t lo;
                if (!rd_u8(&c, &lo)) { c.status = ZSIL_ERR_FORMAT; break; }
                op = (uint16_t)(0xFE00 | lo);
            }
        }
        if (c.status != ZSIL_OK) break;

        ZsilValue v1, v2, v3;
        ZsilStatus st2 = ZSIL_OK;
        switch (op) {
            case 0x00:
            case 0x01:
                break;
            case 0x02: case 0x03: case 0x04: case 0x05: {
                ZsilStatus lst = load_arg_slot(&c, op - 0x02, &v1);
                if (lst != ZSIL_OK) { st2 = lst; break; }
                if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x06: case 0x07: case 0x08: case 0x09:
                st2 = load_local_slot(&c, op - 0x06, &v1);
                if (st2 == ZSIL_OK && !push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            case 0x0A: case 0x0B: case 0x0C: case 0x0D:
                if (!pop_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; else st2 = store_local_slot(&c, op - 0x0A, &v1);
                break;
            case 0x0E: { uint8_t idx; if (!rd_u8(&c, &idx)) { st2 = ZSIL_ERR_FORMAT; break; } if (!load_arg_slot(&c, idx, &v1) || !push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; break; }
            case 0x0F: { uint8_t idx; if (!rd_u8(&c, &idx)) { st2 = ZSIL_ERR_FORMAT; break; } push_arg_addr(&c, idx); if (c.status != ZSIL_OK) { st2 = c.status; c.status = ZSIL_OK; } break; }
            case 0x10: { uint8_t idx; if (!rd_u8(&c, &idx)) { st2 = ZSIL_ERR_FORMAT; break; } if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; } st2 = store_arg_slot(&c, idx, &v1); break; }
            case 0x11: { uint8_t idx; if (!rd_u8(&c, &idx)) { st2 = ZSIL_ERR_FORMAT; break; } st2 = load_local_slot(&c, idx, &v1); if (st2 == ZSIL_OK && !push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; break; }
            case 0x12: { uint8_t idx; if (!rd_u8(&c, &idx)) { st2 = ZSIL_ERR_FORMAT; break; } push_local_addr(&c, idx); if (c.status != ZSIL_OK) { st2 = c.status; c.status = ZSIL_OK; } break; }
            case 0x13: { uint8_t idx; if (!rd_u8(&c, &idx)) { st2 = ZSIL_ERR_FORMAT; break; } if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; } st2 = store_local_slot(&c, idx, &v1); break; }
            case 0x14:
                memset(&v1, 0, sizeof(v1)); v1.kind = ZSIL_V_OBJ;
                if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            case 0x15: case 0x16: case 0x17: case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: {
                v1 = make_i4((int32_t)op - 0x16);
                if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x1F: { uint8_t v; if (!rd_u8(&c, &v)) { st2 = ZSIL_ERR_FORMAT; break; } v1 = make_i4((int8_t)v); if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; break; }
            case 0x20: { int32_t v; if (!rd_i32(&c, &v)) { st2 = ZSIL_ERR_FORMAT; break; } v1 = make_i4(v); if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; break; }
            case 0x21: { int64_t v; if (!rd_i64(&c, &v)) { st2 = ZSIL_ERR_FORMAT; break; } v1 = make_i8(v); if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; break; }
            case 0x22: { float v; if (!rd_float(&c, &v)) { st2 = ZSIL_ERR_FORMAT; break; } v1 = make_r4(v); if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; break; }
            case 0x23: { double v; if (!rd_double(&c, &v)) { st2 = ZSIL_ERR_FORMAT; break; } v1 = make_r8(v); if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; break; }
            case 0x25:
                if (c.sp < 1 || c.sp >= c.stackCap) { st2 = ZSIL_ERR_FORMAT; break; }
                c.stack[c.sp] = c.stack[c.sp - 1];
                c.sp++;
                break;
            case 0x26:
                if (!pop_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            case 0x28:
            case 0x6F: {
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                st2 = do_call(&c, token, op == 0x6F, c.constrained);
                break;
            }
            case 0x29: {
                uint32_t sigToken;
                if (!rd_u32(&c, &sigToken)) { st2 = ZSIL_ERR_FORMAT; break; }
                uint16_t sTable = (uint16_t)(sigToken >> 24);
                uint32_t sRid = sigToken & 0x00FFFFFFu;
                const ZsilMeta *m = &owner->assembly->meta;
                if (sTable != ZSIL_T_STANDALONESIG || sRid == 0 || sRid > zsil_meta_rows(m, ZSIL_T_STANDALONESIG)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilBlob blob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_STANDALONESIG, sRid, 0));
                ZsilType *sRetRaw = NULL; ZsilType **sParamRaw = NULL; int sParamCount = 0, sHasThis = 0, sGen = 0;
                st2 = zsil_parse_method_sig(vm, blob, &sRetRaw, &sParamRaw, &sParamCount, &sHasThis, &sGen);
                if (st2 != ZSIL_OK) break;
                if (sParamCount > 64) { st2 = ZSIL_ERR_UNSUPPORTED; break; }
                ZsilValue argv[64];
                for (int i = sParamCount - 1; i >= 0; i--) {
                    if (!pop_ctx(&c, &argv[i])) { st2 = ZSIL_ERR_FORMAT; break; }
                }
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (v1.kind != ZSIL_V_FNPTR || !v1.v.p) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Function pointer is null."); break; }
                v2 = v1;
                ZsilValue ret;
                memset(&ret, 0, sizeof(ret));
                st2 = call_fn_ptr(&c, (ZsilFnPtr *)v2.v.p, argv, sParamCount, sHasThis, &ret);
                if (st2 != ZSIL_OK) break;
                if (sRetRaw && sRetRaw->et != 0x01) {
                    if (!push_ctx(&c, &ret)) st2 = ZSIL_ERR_FORMAT;
                }
                break;
            }
            case 0x2A:
                if (c.returnType && !zsil_rt_is_void(c.returnType)) {
                    if (!pop_ctx(&c, &c.retVal)) { st2 = ZSIL_ERR_FORMAT; break; }
                }
                c.returned = 1;
                break;
            case 0x2B: case 0x38: {
                int64_t off;
                if (op == 0x2B) { int8_t o; if (!rd_u8(&c, (uint8_t *)&o)) { st2 = ZSIL_ERR_FORMAT; break; } off = o; }
                else { int32_t o; if (!rd_i32(&c, &o)) { st2 = ZSIL_ERR_FORMAT; break; } off = o; }
                uint32_t dest;
                if (!branch_to(&c, off, &dest)) { st2 = ZSIL_ERR_FORMAT; break; }
                c.pc = dest;
                break;
            }
            case 0x2C: case 0x39: case 0x2D: case 0x3A: {
                int64_t off;
                if (op == 0x2C || op == 0x2D) { int8_t o; if (!rd_u8(&c, (uint8_t *)&o)) { st2 = ZSIL_ERR_FORMAT; break; } off = o; }
                else { int32_t o; if (!rd_i32(&c, &o)) { st2 = ZSIL_ERR_FORMAT; break; } off = o; }
                int wantTrue = (op == 0x2D || op == 0x3A);
                st2 = exec_branch_bool(&c, wantTrue, off);
                break;
            }
            case 0x2E: case 0x2F: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: {
                int8_t o;
                if (!rd_u8(&c, (uint8_t *)&o)) { st2 = ZSIL_ERR_FORMAT; break; }
                static const uint8_t kShortMode[10] = { 0, 3, 1, 4, 2, 5, 3 | CMP_UN, 1 | CMP_UN, 4 | CMP_UN, 2 | CMP_UN };
                st2 = exec_branch_cond(&c, kShortMode[op - 0x2E], o);
                break;
            }
            case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F: case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: {
                int32_t o;
                if (!rd_i32(&c, &o)) { st2 = ZSIL_ERR_FORMAT; break; }
                static const uint8_t kLongMode[10] = { 0, 3, 1, 4, 2, 5, 3 | CMP_UN, 1 | CMP_UN, 4 | CMP_UN, 2 | CMP_UN };
                st2 = exec_branch_cond(&c, kLongMode[op - 0x3B], o);
                break;
            }
            case 0x45: {
                uint32_t n;
                if (!rd_u32(&c, &n)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (n > 65536) { st2 = ZSIL_ERR_FORMAT; break; }
                uint32_t base = c.pc + n * 4u;
                uint32_t *targets = n ? (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * n) : NULL;
                if (n && !targets) { st2 = ZSIL_ERR_MEMORY; break; }
                for (uint32_t i = 0; i < n; i++) {
                    int32_t off;
                    if (!rd_i32(&c, &off)) { st2 = ZSIL_ERR_FORMAT; break; }
                    int64_t dest = (int64_t)base + off;
                    if (dest < 0 || dest > (int64_t)def->ilSize) { st2 = ZSIL_ERR_FORMAT; break; }
                    targets[i] = (uint32_t)dest;
                }
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                uint32_t idx = (uint32_t)zsil_value_as_i64(&v1);
                if (idx < n) c.pc = targets[idx];
                break;
            }
            case 0x46: case 0x47: case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: case 0x50: {
                void *addr = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                if (!addr) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                if (op == 0x50) {
                    void *p = NULL;
                    memcpy(&p, addr, sizeof(void *));
                    memset(&v1, 0, sizeof(v1));
                    v1.kind = ZSIL_V_OBJ;
                    v1.v.p = p;
                    v1.size = 8;
                    if (p && vm->hasHost) {
                        for (ZsilArenaBlock *blk = vm->arena; blk; blk = blk->next) {
                            if ((const uint8_t *)p >= blk->data && (const uint8_t *)p < blk->data + blk->used) { v1.kind = ZSIL_V_OBJ; break; }
                            v1.kind = ZSIL_V_HOST;
                        }
                        if (vm->arena == NULL) v1.kind = ZSIL_V_HOST;
                    }
                    if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                    break;
                }
                static const uint8_t kLdindKind[10] = { 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x18, 0x0C, 0x0D };
                ZsilRtType *rt = zsil_rt_primitive(vm, kLdindKind[op - 0x46]);
                st2 = zsil_value_from_address(vm, rt, addr, &v1);
                if (st2 == ZSIL_OK && !push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: case 0xDF: {
                if (!pop_ctx(&c, &v1) || !pop_ctx(&c, &v2)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *addr = NULL;
                switch (v2.kind) {
                    case ZSIL_V_BYREF: case ZSIL_V_OBJ: case ZSIL_V_HOST: case ZSIL_V_FNPTR: addr = v2.v.p; break;
                    case ZSIL_V_I8: case ZSIL_V_I4: addr = (void *)(intptr_t)zsil_value_as_i64(&v2); break;
                    default: break;
                }
                if (!addr) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                if (op == 0x51) {
                    void *p = (v1.kind == ZSIL_V_OBJ || v1.kind == ZSIL_V_HOST || v1.kind == ZSIL_V_FNPTR || v1.kind == ZSIL_V_BYREF) ? v1.v.p : (void *)(intptr_t)zsil_value_as_i64(&v1);
                    memcpy(addr, &p, sizeof(void *));
                } else {
                    static const uint8_t kStindKind[7] = { 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0D, 0x18 };
                    uint8_t k = (op == 0xDF) ? 0x18 : kStindKind[op - 0x52];
                    ZsilRtType *rt = zsil_rt_primitive(vm, k);
                    st2 = zsil_value_to_address(vm, rt, &v1, addr);
                }
                break;
            }
            case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E:
            case 0x5F: case 0x60: case 0x61: case 0x62: case 0x63: case 0x64:
                st2 = eval_binary(&c, (uint8_t)op);
                break;
            case 0x65: {
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (v1.kind == ZSIL_V_R4) v2 = make_r4(-v1.v.f);
                else if (v1.kind == ZSIL_V_R8) v2 = make_r8(-v1.v.d);
                else if (v1.kind == ZSIL_V_I4) v2 = make_i4(-(int32_t)zsil_value_as_i64(&v1));
                else v2 = make_i8(-zsil_value_as_i64(&v1));
                if (!push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x66: {
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (v1.kind == ZSIL_V_I4) v2 = make_i4(~(int32_t)zsil_value_as_i64(&v1));
                else v2 = make_i8(~zsil_value_as_i64(&v1));
                if (!push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x67: case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E:
            case 0x76: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A: case 0x8B:
            case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: case 0xB8: case 0xB9: case 0xBA:
            case 0xD1: case 0xD2: case 0xD3: case 0xD4: case 0xD5: case 0xE0:
                st2 = eval_conv(&c, (uint8_t)op);
                break;
            case 0xD6: case 0xD7: case 0xD8: case 0xD9: case 0xDA: case 0xDB: {
                if (!pop_ctx(&c, &v2) || !pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                int wide = is_wide_value(&v1) || is_wide_value(&v2);
                int isUnsigned = (op == 0xD7 || op == 0xD9 || op == 0xDB);
                int base = (op == 0xD6 || op == 0xD7) ? 0 : (op == 0xD8 || op == 0xD9) ? 1 : 2;
                int ovf = 0;
                if (wide) {
                    if (isUnsigned) {
                        uint64_t x = value_bits64(&v1), y = value_bits64(&v2), z = 0;
                        if (base == 0) ovf = __builtin_add_overflow(x, y, &z);
                        else if (base == 1) ovf = __builtin_mul_overflow(x, y, &z);
                        else ovf = __builtin_sub_overflow(x, y, &z);
                        v3 = make_i8((int64_t)z);
                    } else {
                        int64_t x = value_signed64(&v1), y = value_signed64(&v2), z = 0;
                        if (base == 0) ovf = __builtin_add_overflow(x, y, &z);
                        else if (base == 1) ovf = __builtin_mul_overflow(x, y, &z);
                        else ovf = __builtin_sub_overflow(x, y, &z);
                        v3 = make_i8(z);
                    }
                } else {
                    int32_t x = (int32_t)zsil_value_as_i64(&v1), y = (int32_t)zsil_value_as_i64(&v2);
                    if (isUnsigned) {
                        uint32_t ux = (uint32_t)x, uy = (uint32_t)y, uz = 0;
                        if (base == 0) ovf = __builtin_add_overflow(ux, uy, &uz);
                        else if (base == 1) ovf = __builtin_mul_overflow(ux, uy, &uz);
                        else ovf = __builtin_sub_overflow(ux, uy, &uz);
                        v3 = make_i4((int32_t)uz);
                    } else {
                        int32_t z = 0;
                        if (base == 0) ovf = __builtin_add_overflow(x, y, &z);
                        else if (base == 1) ovf = __builtin_mul_overflow(x, y, &z);
                        else ovf = __builtin_sub_overflow(x, y, &z);
                        v3 = make_i4(z);
                    }
                }
                if (ovf) { st2 = zsil_throw_builtin(vm, "System.OverflowException", "Arithmetic operation resulted in an overflow."); break; }
                if (!push_ctx(&c, &v3)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x72: {
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                const ZsilMeta *m = &owner->assembly->meta;
                ZsilBlob ub = zsil_meta_user_string(m, token);
                uint32_t len = ub.size / 2;
                uint16_t *chars = NULL;
                if (len) {
                    chars = (uint16_t *)zsil_arena_alloc(vm, sizeof(uint16_t) * (size_t)len);
                    if (!chars) { st2 = ZSIL_ERR_MEMORY; break; }
                    if (ub.data) memcpy(chars, ub.data, (size_t)len * 2);
                }
                ZsilStatus sst = zsil_new_string_utf16(vm, chars, len, &v1);
                if (sst != ZSIL_OK) { st2 = sst; break; }
                if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x73: {
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                st2 = do_newobj(&c, token);
                break;
            }
            case 0x74: case 0x75: {
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL;
                ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (zsil_is_null(&v1)) {
                    if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                    break;
                }
                ZsilClass *actual = zsil_class_of_value(vm, &v1);
                int ok = actual && tcls && zsil_class_is_assignable(vm, actual, tcls);
                if (op == 0x74) {
                    if (!ok) {
                        char ebuf[160];
                        snprintf(ebuf, sizeof(ebuf), "Unable to cast object of type '%s' to type '%s'.",
                                 (actual && actual->fullName) ? actual->fullName : "?",
                                 (tcls && tcls->fullName) ? tcls->fullName : "?");
                        st2 = zsil_throw_builtin(vm, "System.InvalidCastException", ebuf);
                        break;
                    }
                    if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                } else {
                    if (ok) {
                        if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                    } else {
                        ZsilValue nul;
                        memset(&nul, 0, sizeof(nul));
                        nul.kind = ZSIL_V_OBJ;
                        if (!push_ctx(&c, &nul)) st2 = ZSIL_ERR_FORMAT;
                    }
                }
                break;
            }
            case 0x7A: {
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (zsil_is_null(&v1)) {
                    st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
                    break;
                }
                vm->thrown = v1;
                vm->hasThrown = 1;
                st2 = ZSIL_ERR_THROWN;
                break;
            }
            case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: case 0x80: {
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilField *f = NULL;
                ZsilStatus fst = zsil_resolve_field_token(vm, owner, inst->methodArgs, inst->methodArgCount, token, &f);
                if (fst != ZSIL_OK || !f) {
                    zsil_set_error(vm, "failed to resolve field token 0x%08X in %s", token, method->name ? method->name : "?");
                    st2 = fst != ZSIL_OK ? fst : ZSIL_ERR_FORMAT;
                    break;
                }
                if (op == 0x7B) {
                    if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                    st2 = field_get_or_set_value(&c, f, 0, &v1, 0, NULL, &v2);
                    if (st2 == ZSIL_OK && !push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                } else if (op == 0x7D) {
                    if (!pop_ctx(&c, &v1) || !pop_ctx(&c, &v2)) { st2 = ZSIL_ERR_FORMAT; break; }
                    st2 = field_get_or_set_value(&c, f, 0, &v2, 1, &v1, NULL);
                } else if (op == 0x7E) {
                    st2 = field_get_or_set_value(&c, f, 1, NULL, 0, NULL, &v2);
                    if (st2 == ZSIL_OK && !push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                } else if (op == 0x80) {
                    if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                    st2 = field_get_or_set_value(&c, f, 1, NULL, 1, &v1, NULL);
                } else if (op == 0x7C) {
                    if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                    void *addr = NULL;
                    st2 = field_address_ptr(&c, f, 0, &v1, &addr);
                    if (st2 == ZSIL_OK) push_byref(&c, addr, f->type);
                } else {
                    void *addr = NULL;
                    st2 = field_address_ptr(&c, f, 1, NULL, &addr);
                    if (st2 == ZSIL_OK) push_byref(&c, addr, f->type);
                }
                break;
            }
            case 0x70: { /* cpobj */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                void *dest = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                void *src = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                if (!dest || !src) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                uint32_t sz = zsil_rt_storage_size(trt);
                if (sz == 0) sz = 8;
                memcpy(dest, src, sz);
                break;
            }
            case 0x71: { /* ldobj */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                void *addr = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                if (!addr) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                st2 = zsil_value_from_address(vm, trt, addr, &v1);
                if (st2 == ZSIL_OK && !push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x81: { /* stobj */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *addr = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                if (!addr) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                st2 = zsil_value_to_address(vm, trt, &v1, addr);
                break;
            }
            case 0x79: case 0xA5: { /* unbox / unbox.any */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (zsil_is_null(&v1)) {
                    st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
                    break;
                }
                if (op == 0xA5 && (zsil_rt_is_ref(trt) || trt->kind == 0x0F || trt->kind == 0x1B)) {
                    if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                    break;
                }
                ZsilClass *boxCls = (trt->kind == ZSIL_RT_VALUETYPE) ? trt->cls : zsil_rt_boxed_class(vm, trt);
                if (v1.kind == ZSIL_V_OBJ && v1.v.p) {
                    ZsilManagedObject *mo = (ZsilManagedObject *)v1.v.p;
                    if (mo->kind != ZSIL_MOBJ_OBJECT) { st2 = zsil_throw_builtin(vm, "System.InvalidCastException", "Specified cast is not valid."); break; }
                    if (boxCls && mo->cls && mo->cls != boxCls && !zsil_class_is_assignable(vm, mo->cls, boxCls)) {
                        st2 = zsil_throw_builtin(vm, "System.InvalidCastException", "Specified cast is not valid.");
                        break;
                    }
                    if (op == 0x79) {
                        push_byref(&c, mo->data, trt);
                    } else {
                        st2 = zsil_value_from_address(vm, trt, mo->data, &v2);
                        if (st2 == ZSIL_OK && !push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                    }
                    break;
                }
                if (v1.kind == ZSIL_V_HOST) {
                    if (!vm->hasHost || !vm->host.unbox) { st2 = ZSIL_ERR_HOST; break; }
                    void *data = NULL;
                    st2 = vm->host.unbox(vm->host.user, v1.v.p, &data);
                    if (st2 != ZSIL_OK || !data) { st2 = st2 != ZSIL_OK ? st2 : ZSIL_ERR_FORMAT; break; }
                    if (op == 0x79) {
                        push_byref(&c, data, trt);
                    } else {
                        st2 = zsil_value_from_address(vm, trt, data, &v2);
                        if (st2 == ZSIL_OK && !push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                    }
                    break;
                }
                if (v1.kind == ZSIL_V_VT) {
                    if (op == 0xA5) { if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; }
                    else push_byref(&c, zsil_value_vt_data_mut(&v1), trt);
                    break;
                }
                if (op == 0x79) { st2 = ZSIL_ERR_FORMAT; break; }
                if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x8C: { /* box */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (zsil_is_null(&v1) || zsil_rt_is_ref(trt) || trt->kind == 0x0F || trt->kind == 0x1B) {
                    if (zsil_is_null(&v1)) {
                        memset(&v1, 0, sizeof(v1));
                        v1.kind = ZSIL_V_OBJ;
                    }
                    if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                    break;
                }
                ZsilClass *boxCls = (trt->kind == ZSIL_RT_VALUETYPE) ? trt->cls : zsil_rt_boxed_class(vm, trt);
                if (!boxCls) { st2 = ZSIL_ERR_FORMAT; break; }
                if (boxCls->kind == ZSIL_CLASS_HOST) {
                    if (!vm->hasHost || !vm->host.box) { st2 = ZSIL_ERR_HOST; break; }
                    uint32_t sz = zsil_rt_storage_size(trt);
                    if (sz == 0) sz = 8;
                    uint8_t tmp[64];
                    uint8_t *buf = tmp;
                    if (sz > sizeof(tmp)) { buf = (uint8_t *)zsil_arena_alloc(vm, sz); if (!buf) { st2 = ZSIL_ERR_MEMORY; break; } }
                    memset(buf, 0, sz);
                    ZsilStatus wst = zsil_value_to_address(vm, trt, &v1, buf);
                    if (wst != ZSIL_OK) { st2 = wst; break; }
                    ZsilValue outv;
                    st2 = vm->host.box(vm->host.user, boxCls->hostHandle, buf, &outv);
                    if (st2 == ZSIL_OK && !push_ctx(&c, &outv)) st2 = ZSIL_ERR_FORMAT;
                    break;
                }
                ZsilValue objv;
                st2 = zsil_new_managed_object(vm, boxCls, &objv);
                if (st2 != ZSIL_OK) break;
                ZsilManagedObject *mo = (ZsilManagedObject *)objv.v.p;
                st2 = zsil_value_to_address(vm, trt, &v1, mo->data);
                if (st2 != ZSIL_OK) break;
                if (!push_ctx(&c, &objv)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x8D: { /* newarr */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *ert = NULL; ZsilClass *ecls = NULL;
                st2 = resolve_type_operand(&c, token, &ert, &ecls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                int64_t n = zsil_value_as_i64(&v1);
                if (n < 0 || n > 0x7FFFFFFFLL) {
                    st2 = zsil_throw_builtin(vm, "System.OverflowException", "Arithmetic operation resulted in an overflow.");
                    break;
                }
                st2 = zsil_array_new(vm, ert, (uint32_t)n, &v2);
                if (st2 == ZSIL_OK && !push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x8E: { /* ldlen */
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (zsil_is_null(&v1)) {
                    st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object.");
                    break;
                }
                uint32_t len = 0;
                if (!zsil_get_array_length(vm, &v1, &len)) {
                    st2 = zsil_throw_builtin(vm, "System.InvalidCastException", "Object is not an array.");
                    break;
                }
                v2 = make_i4((int32_t)len);
                if (!push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x8F: { /* ldelema */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *ert = NULL; ZsilClass *ecls = NULL;
                st2 = resolve_type_operand(&c, token, &ert, &ecls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1) || !pop_ctx(&c, &v2)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *addr = NULL; ZsilRtType *realElem = NULL;
                st2 = array_elem_addr(&c, &v2, (uint32_t)zsil_value_as_i64(&v1), ert, &addr, &realElem);
                if (st2 != ZSIL_OK) break;
                push_byref(&c, addr, realElem ? realElem : ert);
                break;
            }
            case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: case 0x98: case 0x99: case 0x9A: {
                static const uint8_t kElemKind[11] = { 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x18, 0x0C, 0x0D, 0x00 };
                uint32_t token = 0;
                ZsilRtType *defRt = (op == 0x9A) ? NULL : zsil_rt_primitive(vm, kElemKind[op - 0x90]);
                if (op == 0x9A) { /* ldelem.ref: use object-ish element rt */ defRt = NULL; }
                if (!pop_ctx(&c, &v1) || !pop_ctx(&c, &v2)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *addr = NULL; ZsilRtType *realElem = NULL;
                st2 = array_elem_addr(&c, &v2, (uint32_t)zsil_value_as_i64(&v1), defRt, &addr, &realElem);
                if (st2 != ZSIL_OK) break;
                if (op == 0x9A) {
                    (void)token;
                    void *p = NULL;
                    memcpy(&p, addr, sizeof(void *));
                    memset(&v3, 0, sizeof(v3));
                    v3.kind = ZSIL_V_OBJ;
                    v3.v.p = p;
                    v3.size = 8;
                    if (p && vm->hasHost) {
                        int inArena = 0;
                        for (ZsilArenaBlock *blk = vm->arena; blk; blk = blk->next) {
                            if ((const uint8_t *)p >= blk->data && (const uint8_t *)p < blk->data + blk->used) { inArena = 1; break; }
                        }
                        v3.kind = inArena ? ZSIL_V_OBJ : ZSIL_V_HOST;
                    }
                } else {
                    st2 = zsil_value_from_address(vm, realElem ? realElem : defRt, addr, &v3);
                }
                if (st2 == ZSIL_OK && !push_ctx(&c, &v3)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0xA3: { /* ldelem <type> */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *ert = NULL; ZsilClass *ecls = NULL;
                st2 = resolve_type_operand(&c, token, &ert, &ecls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1) || !pop_ctx(&c, &v2)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *addr = NULL; ZsilRtType *realElem = NULL;
                st2 = array_elem_addr(&c, &v2, (uint32_t)zsil_value_as_i64(&v1), ert, &addr, &realElem);
                if (st2 != ZSIL_OK) break;
                st2 = zsil_value_from_address(vm, realElem ? realElem : ert, addr, &v3);
                if (st2 == ZSIL_OK && !push_ctx(&c, &v3)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F: case 0xA0: case 0xA1: case 0xA2: {
                static const uint8_t kStElemKind[8] = { 0x18, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0D, 0x00 };
                ZsilRtType *defRt = (op == 0xA2) ? NULL : zsil_rt_primitive(vm, kStElemKind[op - 0x9B]);
                if (!pop_ctx(&c, &v1) || !pop_ctx(&c, &v2) || !pop_ctx(&c, &v3)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *addr = NULL; ZsilRtType *realElem = NULL;
                st2 = array_elem_addr(&c, &v3, (uint32_t)zsil_value_as_i64(&v2), defRt, &addr, &realElem);
                if (st2 != ZSIL_OK) break;
                if (op == 0xA2) {
                    void *p = NULL;
                    switch (v1.kind) {
                        case ZSIL_V_OBJ: case ZSIL_V_HOST: case ZSIL_V_FNPTR: case ZSIL_V_BYREF: p = v1.v.p; break;
                        case ZSIL_V_I8: case ZSIL_V_I4: p = (void *)(intptr_t)zsil_value_as_i64(&v1); break;
                        default: break;
                    }
                    memcpy(addr, &p, sizeof(void *));
                } else {
                    st2 = zsil_value_to_address(vm, realElem ? realElem : defRt, &v1, addr);
                }
                break;
            }
            case 0xA4: { /* stelem <type> */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *ert = NULL; ZsilClass *ecls = NULL;
                st2 = resolve_type_operand(&c, token, &ert, &ecls);
                if (st2 != ZSIL_OK) break;
                if (!pop_ctx(&c, &v1) || !pop_ctx(&c, &v2) || !pop_ctx(&c, &v3)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *addr = NULL; ZsilRtType *realElem = NULL;
                st2 = array_elem_addr(&c, &v3, (uint32_t)zsil_value_as_i64(&v2), ert, &addr, &realElem);
                if (st2 != ZSIL_OK) break;
                st2 = zsil_value_to_address(vm, realElem ? realElem : ert, &v1, addr);
                break;
            }
            case 0x27:
                zsil_set_error(vm, "jmp opcode unsupported in %s", method->name ? method->name : "?");
                st2 = ZSIL_ERR_UNSUPPORTED;
                break;
            case 0xC3: { /* ckfinite */
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                double d = zsil_value_as_double(&v1);
                if (!isfinite(d)) {
                    st2 = zsil_throw_builtin(vm, "System.ArithmeticException", "Number encountered was not a finite quantity.");
                    break;
                }
                if (!push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0xC2: case 0xC6: case 0xFE1D: {
                zsil_set_error(vm, "typed reference opcodes unsupported in %s", method->name ? method->name : "?");
                st2 = ZSIL_ERR_UNSUPPORTED;
                break;
            }
            case 0xD0: { /* ldtoken */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                uint16_t table = (uint16_t)(token >> 24);
                if (table == ZSIL_T_TYPEDEF || table == ZSIL_T_TYPEREF || table == ZSIL_T_TYPESPEC) {
                    ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                    st2 = resolve_type_operand(&c, token, &trt, &tcls);
                    if (st2 != ZSIL_OK) break;
                    if (!tcls && trt) tcls = trt->cls ? trt->cls : zsil_rt_boxed_class(vm, trt);
                    memset(&v2, 0, sizeof(v2));
                    v2.kind = ZSIL_V_TYPEHANDLE;
                    v2.v.p = tcls;
                    v2.size = 8;
                    if (!push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                } else {
                    zsil_set_error(vm, "ldtoken on table 0x%02X unsupported in %s", table, method->name ? method->name : "?");
                    st2 = ZSIL_ERR_UNSUPPORTED;
                }
                break;
            }
            case 0xDC: /* endfinally */
                c.returned = 1;
                break;
            case 0xDD: case 0xDE: { /* leave */
                int64_t off;
                if (op == 0xDE) { int8_t o; if (!rd_u8(&c, (uint8_t *)&o)) { st2 = ZSIL_ERR_FORMAT; break; } off = o; }
                else { int32_t o; if (!rd_i32(&c, &o)) { st2 = ZSIL_ERR_FORMAT; break; } off = o; }
                uint32_t dest;
                if (!branch_to(&c, off, &dest)) { st2 = ZSIL_ERR_FORMAT; break; }
                c.sp = 0;
                c.pc = dest;
                break;
            }
            case 0xFE01: case 0xFE02: case 0xFE03: case 0xFE04: case 0xFE05: { /* ceq cgt clt cgt.un clt.un */
                if (!pop_ctx(&c, &v2) || !pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                int mode = (op == 0xFE01) ? 0 : (op == 0xFE02) ? 1 : (op == 0xFE04) ? 2 : (op == 0xFE03) ? (1 | CMP_UN) : (2 | CMP_UN);
                v3 = make_i4(eval_compare(&v1, &v2, mode) ? 1 : 0);
                if (!push_ctx(&c, &v3)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0xFE06: case 0xFE07: { /* ldftn ldvirtftn */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (op == 0xFE07) {
                    if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                }
                ZsilMethod *target = NULL;
                ZsilRtType **margs = NULL;
                int margc = 0;
                st2 = zsil_resolve_method_token(vm, owner, inst->methodArgs, inst->methodArgCount, token, &target, &margs, &margc);
                if (st2 != ZSIL_OK || !target) { st2 = st2 != ZSIL_OK ? st2 : ZSIL_ERR_NOT_FOUND; break; }
                ZsilMethodInst *tinst = zsil_method_inst_get(vm, target, margs, margc);
                if (!tinst) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilFnPtr *fp = (ZsilFnPtr *)zsil_arena_alloc(vm, sizeof(ZsilFnPtr));
                if (!fp) { st2 = ZSIL_ERR_MEMORY; break; }
                memset(fp, 0, sizeof(*fp));
                fp->vm = vm;
                fp->callerClass = owner;
                fp->callerMethodArgs = inst->methodArgs;
                fp->callerMethodArgCount = inst->methodArgCount;
                fp->token = token;
                fp->inst = tinst;
                fp->isVirtual = (op == 0xFE07);
                memset(&v2, 0, sizeof(v2));
                v2.kind = ZSIL_V_FNPTR;
                v2.v.p = fp;
                v2.size = 8;
                if (!push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0xFE09: case 0xFE0A: case 0xFE0B: case 0xFE0C: case 0xFE0D: case 0xFE0E: {
                uint16_t idx;
                if (!rd_u16(&c, &idx)) { st2 = ZSIL_ERR_FORMAT; break; }
                if (op == 0xFE09) { if (!load_arg_slot(&c, idx, &v1) || !push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; }
                else if (op == 0xFE0A) push_arg_addr(&c, idx);
                else if (op == 0xFE0B) { if (!pop_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; else st2 = store_arg_slot(&c, idx, &v1); }
                else if (op == 0xFE0C) { st2 = load_local_slot(&c, idx, &v1); if (st2 == ZSIL_OK && !push_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; }
                else if (op == 0xFE0D) push_local_addr(&c, idx);
                else { if (!pop_ctx(&c, &v1)) st2 = ZSIL_ERR_FORMAT; else st2 = store_local_slot(&c, idx, &v1); }
                break;
            }
            case 0xFE0F: { /* localloc */
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                int64_t sz = zsil_value_as_i64(&v1);
                if (sz < 0) { st2 = zsil_throw_builtin(vm, "System.OverflowException", "Arithmetic operation resulted in an overflow."); break; }
                if (sz > (4 << 20)) { st2 = ZSIL_ERR_MEMORY; break; }
                void *buf = zsil_arena_alloc(vm, (size_t)sz ? (size_t)sz : 1);
                if (!buf) { st2 = ZSIL_ERR_MEMORY; break; }
                memset(buf, 0, (size_t)sz ? (size_t)sz : 1);
                memset(&v2, 0, sizeof(v2));
                v2.kind = ZSIL_V_BYREF;
                v2.v.p = buf;
                v2.size = 8;
                if (!push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0xFE11: /* endfilter */
                zsil_set_error(vm, "exception filters unsupported in %s", method->name ? method->name : "?");
                st2 = ZSIL_ERR_UNSUPPORTED;
                break;
            case 0xFE15: { /* initobj */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                void *addr = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                if (!addr) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                uint32_t sz = zsil_rt_storage_size(trt);
                if (sz == 0) sz = 8;
                memset(addr, 0, sz);
                break;
            }
            case 0xFE17: { /* cpblk */
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                uint64_t sz = (v1.kind == ZSIL_V_I4) ? (uint64_t)(uint32_t)zsil_value_as_i64(&v1) : (uint64_t)zsil_value_as_i64(&v1);
                void *src = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                void *dest = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                if (!src || !dest) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                if (sz > (64u << 20)) { st2 = ZSIL_ERR_FORMAT; break; }
                memcpy(dest, src, (size_t)sz);
                break;
            }
            case 0xFE18: { /* initblk */
                if (!pop_ctx(&c, &v1)) { st2 = ZSIL_ERR_FORMAT; break; }
                uint64_t sz = (v1.kind == ZSIL_V_I4) ? (uint64_t)(uint32_t)zsil_value_as_i64(&v1) : (uint64_t)zsil_value_as_i64(&v1);
                if (!pop_ctx(&c, &v2)) { st2 = ZSIL_ERR_FORMAT; break; }
                void *dest = pop_ptr(&c, &st2);
                if (st2 != ZSIL_OK) break;
                if (!dest) { st2 = zsil_throw_builtin(vm, "System.NullReferenceException", "Object reference not set to an instance of an object."); break; }
                if (sz > (64u << 20)) { st2 = ZSIL_ERR_FORMAT; break; }
                memset(dest, (int)(zsil_value_as_i64(&v2) & 0xFF), (size_t)sz);
                break;
            }
            case 0xFE1A: { /* rethrow */
                if (!c.hasCurException) { st2 = ZSIL_ERR_FORMAT; break; }
                vm->thrown = c.curException;
                vm->hasThrown = 1;
                st2 = ZSIL_ERR_THROWN;
                break;
            }
            case 0xFE1C: { /* sizeof */
                uint32_t token;
                if (!rd_u32(&c, &token)) { st2 = ZSIL_ERR_FORMAT; break; }
                ZsilRtType *trt = NULL; ZsilClass *tcls = NULL;
                st2 = resolve_type_operand(&c, token, &trt, &tcls);
                if (st2 != ZSIL_OK) break;
                uint32_t sz = zsil_rt_storage_size(trt);
                if (sz == 0) sz = 1;
                v2 = make_i4((int32_t)sz);
                if (!push_ctx(&c, &v2)) st2 = ZSIL_ERR_FORMAT;
                break;
            }
            case 0xFE00: /* arglist */
                zsil_set_error(vm, "arglist unsupported in %s", method->name ? method->name : "?");
                st2 = ZSIL_ERR_UNSUPPORTED;
                break;

            default:
                zsil_set_error(vm, "unsupported IL opcode 0x%X at 0x%X in %s", op, c.instrOffset, method->name ? method->name : "?");
                st2 = ZSIL_ERR_UNSUPPORTED;
                break;
        }
        if (st2 == ZSIL_ERR_THROWN) {
            if (handle_exception(&c)) continue;
            c.status = ZSIL_ERR_THROWN;
            break;
        }
        if (st2 != ZSIL_OK) {
            c.status = st2;
            break;
        }
        if (c.returned) {
            c.status = ZSIL_OK;
            break;
        }
    }
    if (c.status == ZSIL_OK && c.returned && outRet && c.returnType && !zsil_rt_is_void(c.returnType)) {
        *outRet = c.retVal;
    }
    return c.status;
}

