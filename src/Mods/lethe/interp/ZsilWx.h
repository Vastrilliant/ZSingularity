#ifndef ZSIL_WX_H
#define ZSIL_WX_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint64_t x[31];
    uint64_t sp;
    __uint128_t v[32];
} ZsilWxCpu;

typedef void *(*ZsilWxAliasFn)(uint64_t address, size_t length);

static inline uint64_t zsil_wx_reg(const ZsilWxCpu *cpu, unsigned n) {
    return n == 31 ? 0 : cpu->x[n];
}

static inline uint64_t zsil_wx_base(const ZsilWxCpu *cpu, unsigned n) {
    return n == 31 ? cpu->sp : cpu->x[n];
}

static inline void zsil_wx_set_base(ZsilWxCpu *cpu, unsigned n, uint64_t value) {
    if (n == 31) cpu->sp = value;
    else cpu->x[n] = value;
}

static inline void zsil_wx_put(void *dst, const void *src, size_t size) {
    uintptr_t d = (uintptr_t)dst;
    if (size == 8 && !(d & 7)) { uint64_t t; memcpy(&t, src, 8); *(volatile uint64_t *)dst = t; }
    else if (size == 4 && !(d & 3)) { uint32_t t; memcpy(&t, src, 4); *(volatile uint32_t *)dst = t; }
    else if (size == 2 && !(d & 1)) { uint16_t t; memcpy(&t, src, 2); *(volatile uint16_t *)dst = t; }
    else memcpy(dst, src, size);
}

static inline int zsil_wx_store(const ZsilWxCpu *cpu, ZsilWxAliasFn alias, uint64_t address,
                                unsigned rt, int vector, size_t size) {
    void *dst = alias(address, size);
    if (!dst) return 0;
    if (vector) {
        zsil_wx_put(dst, &cpu->v[rt], size);
    } else {
        uint64_t value = zsil_wx_reg(cpu, rt);
        zsil_wx_put(dst, &value, size);
    }
    return 1;
}

#define ZSIL_WX_ATOMIC(type) do { \
    type *p = (type *)dst; \
    if (isCas) { \
        type expected = (type)zsil_wx_reg(cpu, rs); \
        __atomic_compare_exchange_n(p, &expected, (type)zsil_wx_reg(cpu, rt), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
        old = expected; \
    } else { \
        old = __atomic_exchange_n(p, (type)zsil_wx_reg(cpu, rs), __ATOMIC_SEQ_CST); \
    } \
} while (0)

static inline int zsil_wx_emulate(uint32_t insn, ZsilWxCpu *cpu, ZsilWxAliasFn alias) {
    unsigned rt = insn & 31;
    unsigned rn = (insn >> 5) & 31;
    unsigned sizeBits = insn >> 30;
    int vector = (insn >> 26) & 1;

    if ((insn & 0xFFFFFFE0u) == 0xD50B7420u) {
        uint64_t address = zsil_wx_reg(cpu, rt) & ~63ull;
        void *dst = alias(address, 64);
        if (!dst) return 0;
        memset(dst, 0, 64);
        return 1;
    }

    if ((insn & 0x3A400000u) == 0x28000000u) {
        unsigned mode = (insn >> 23) & 3;
        unsigned rt2 = (insn >> 10) & 31;
        if (sizeBits == 3 || (!vector && sizeBits == 1)) return 0;
        size_t size = vector ? (size_t)4 << sizeBits : (sizeBits == 2 ? 8 : 4);
        int64_t offset = (int64_t)((int32_t)(insn << 10) >> 25) * (int64_t)size;
        uint64_t base = zsil_wx_base(cpu, rn);
        uint64_t address = mode == 1 ? base : base + offset;
        if (!zsil_wx_store(cpu, alias, address, rt, vector, size)) return 0;
        if (!zsil_wx_store(cpu, alias, address + size, rt2, vector, size)) return 0;
        if (mode == 1 || mode == 3) zsil_wx_set_base(cpu, rn, base + offset);
        return 1;
    }

    if ((insn & 0x3A000000u) == 0x38000000u) {
        unsigned opc = (insn >> 22) & 3;
        size_t size = (size_t)1 << sizeBits;
        if (vector && (opc & 2)) {
            if (sizeBits) return 0;
            size = 16;
        }
        int isStore = vector ? !(opc & 1) : opc == 0;
        uint64_t base = zsil_wx_base(cpu, rn);
        if (insn & 0x01000000u) {
            if (!isStore) return 0;
            return zsil_wx_store(cpu, alias, base + (uint64_t)((insn >> 10) & 0xFFF) * size, rt, vector, size);
        }
        if (!(insn & 0x00200000u)) {
            if (!isStore) return 0;
            unsigned mode = (insn >> 10) & 3;
            int64_t offset = (int32_t)(insn << 11) >> 23;
            uint64_t address = mode == 1 ? base : base + offset;
            if (!zsil_wx_store(cpu, alias, address, rt, vector, size)) return 0;
            if (mode == 1 || mode == 3) zsil_wx_set_base(cpu, rn, base + offset);
            return 1;
        }
        if ((insn & 0x00000C00u) == 0x00000800u) {
            if (!isStore) return 0;
            unsigned option = (insn >> 13) & 7;
            uint64_t index = zsil_wx_reg(cpu, (insn >> 16) & 31);
            if (option == 2) index = (uint32_t)index;
            else if (option == 6) index = (uint64_t)(int64_t)(int32_t)index;
            if (insn & 0x1000u) {
                unsigned shift = 0;
                while (((size_t)1 << shift) < size) shift++;
                index <<= shift;
            }
            return zsil_wx_store(cpu, alias, base + index, rt, vector, size);
        }
    }

    int isCas = (insn & 0x3FA07C00u) == 0x08A07C00u;
    int isSwap = (insn & 0x3F20FC00u) == 0x38208000u;
    if (isCas || isSwap) {
        unsigned rs = (insn >> 16) & 31;
        size_t size = (size_t)1 << sizeBits;
        void *dst = alias(zsil_wx_base(cpu, rn), size);
        if (!dst) return 0;
        uint64_t old = 0;
        if (size == 1) ZSIL_WX_ATOMIC(uint8_t);
        else if (size == 2) ZSIL_WX_ATOMIC(uint16_t);
        else if (size == 4) ZSIL_WX_ATOMIC(uint32_t);
        else ZSIL_WX_ATOMIC(uint64_t);
        unsigned out = isCas ? rs : rt;
        if (out != 31) cpu->x[out] = old;
        return 1;
    }

    int exclusive = (insn & 0x3FE00000u) == 0x08000000u;
    int release = (insn & 0x3FE00000u) == 0x08800000u;
    if (exclusive || release) {
        if (!zsil_wx_store(cpu, alias, zsil_wx_base(cpu, rn), rt, 0, (size_t)1 << sizeBits)) return 0;
        unsigned status = (insn >> 16) & 31;
        if (exclusive && status != 31) cpu->x[status] = 0;
        return 1;
    }

    return 0;
}

#undef ZSIL_WX_ATOMIC

#endif
