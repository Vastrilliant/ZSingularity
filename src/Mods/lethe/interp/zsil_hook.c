#include "zsil_hook.h"
#include "zsil_shims.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <sys/mman.h>
#endif

#if defined(__APPLE__) && defined(__aarch64__)
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_port.h>
#include <mach/vm_map.h>
#include <mach/vm_region.h>
#endif

static ZsilHookInstallerFn gSiteInstaller;
static ZsilHookInstallerFn gPointerInstaller;
static ZsilHookInstallerFn gInlineInstaller;
static int gInlineEnabled = 1;
static const char *gInlineFailReason;

void *zsil_hook_records[ZSIL_HOOK_STUB_COUNT];

void zsil_hook_set_installers(ZsilHookInstallerFn siteInstaller, ZsilHookInstallerFn pointerInstaller) {
    gSiteInstaller = siteInstaller;
    gPointerInstaller = pointerInstaller;
}

void zsil_hook_set_inline_installer(ZsilHookInstallerFn inlineInstaller) {
    gInlineInstaller = inlineInstaller;
}

void zsil_hook_set_inline_enabled(int enabled) {
    gInlineEnabled = enabled != 0;
}

int zsil_hook_is_patched(void *methodInfo) {
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        ZsilHookRecord *rec = (ZsilHookRecord *)zsil_hook_records[i];
        if (rec && rec->methodInfo == methodInfo) return 1;
    }
    return 0;
}

static int gHookSlotCount;

#if defined(__APPLE__) && defined(__aarch64__)

static void zsil_hook_stub_0(void);
static void zsil_hook_stub_1(void);
static void zsil_hook_stub_2(void);
static void zsil_hook_stub_3(void);
static void zsil_hook_stub_4(void);
static void zsil_hook_stub_5(void);
static void zsil_hook_stub_6(void);
static void zsil_hook_stub_7(void);
static void zsil_hook_stub_8(void);
static void zsil_hook_stub_9(void);
static void zsil_hook_stub_10(void);
static void zsil_hook_stub_11(void);
static void zsil_hook_stub_12(void);
static void zsil_hook_stub_13(void);
static void zsil_hook_stub_14(void);
static void zsil_hook_stub_15(void);
static void zsil_hook_stub_16(void);
static void zsil_hook_stub_17(void);
static void zsil_hook_stub_18(void);
static void zsil_hook_stub_19(void);
static void zsil_hook_stub_20(void);
static void zsil_hook_stub_21(void);
static void zsil_hook_stub_22(void);
static void zsil_hook_stub_23(void);
static void zsil_hook_stub_24(void);
static void zsil_hook_stub_25(void);
static void zsil_hook_stub_26(void);
static void zsil_hook_stub_27(void);
static void zsil_hook_stub_28(void);
static void zsil_hook_stub_29(void);
static void zsil_hook_stub_30(void);
static void zsil_hook_stub_31(void);

static void *const gHookStubs[ZSIL_HOOK_STUB_COUNT] = {
    (void *)&zsil_hook_stub_0, (void *)&zsil_hook_stub_1, (void *)&zsil_hook_stub_2, (void *)&zsil_hook_stub_3,
    (void *)&zsil_hook_stub_4, (void *)&zsil_hook_stub_5, (void *)&zsil_hook_stub_6, (void *)&zsil_hook_stub_7,
    (void *)&zsil_hook_stub_8, (void *)&zsil_hook_stub_9, (void *)&zsil_hook_stub_10, (void *)&zsil_hook_stub_11,
    (void *)&zsil_hook_stub_12, (void *)&zsil_hook_stub_13, (void *)&zsil_hook_stub_14, (void *)&zsil_hook_stub_15,
    (void *)&zsil_hook_stub_16, (void *)&zsil_hook_stub_17, (void *)&zsil_hook_stub_18, (void *)&zsil_hook_stub_19,
    (void *)&zsil_hook_stub_20, (void *)&zsil_hook_stub_21, (void *)&zsil_hook_stub_22, (void *)&zsil_hook_stub_23,
    (void *)&zsil_hook_stub_24, (void *)&zsil_hook_stub_25, (void *)&zsil_hook_stub_26, (void *)&zsil_hook_stub_27,
    (void *)&zsil_hook_stub_28, (void *)&zsil_hook_stub_29, (void *)&zsil_hook_stub_30, (void *)&zsil_hook_stub_31,
};

#define ZSIL_HOOK_STUB_ASM(N) \
__asm__( \
    ".text\n" \
    ".p2align 2\n" \
    "_zsil_hook_stub_" #N ":\n" \
    "adrp x17, _zsil_hook_records@PAGE\n" \
    "add x17, x17, _zsil_hook_records@PAGEOFF\n" \
    "ldr x17, [x17, #(" #N "*8)]\n" \
    "b _zsil_hook_trampoline\n" \
);

ZSIL_HOOK_STUB_ASM(0)
ZSIL_HOOK_STUB_ASM(1)
ZSIL_HOOK_STUB_ASM(2)
ZSIL_HOOK_STUB_ASM(3)
ZSIL_HOOK_STUB_ASM(4)
ZSIL_HOOK_STUB_ASM(5)
ZSIL_HOOK_STUB_ASM(6)
ZSIL_HOOK_STUB_ASM(7)
ZSIL_HOOK_STUB_ASM(8)
ZSIL_HOOK_STUB_ASM(9)
ZSIL_HOOK_STUB_ASM(10)
ZSIL_HOOK_STUB_ASM(11)
ZSIL_HOOK_STUB_ASM(12)
ZSIL_HOOK_STUB_ASM(13)
ZSIL_HOOK_STUB_ASM(14)
ZSIL_HOOK_STUB_ASM(15)
ZSIL_HOOK_STUB_ASM(16)
ZSIL_HOOK_STUB_ASM(17)
ZSIL_HOOK_STUB_ASM(18)
ZSIL_HOOK_STUB_ASM(19)
ZSIL_HOOK_STUB_ASM(20)
ZSIL_HOOK_STUB_ASM(21)
ZSIL_HOOK_STUB_ASM(22)
ZSIL_HOOK_STUB_ASM(23)
ZSIL_HOOK_STUB_ASM(24)
ZSIL_HOOK_STUB_ASM(25)
ZSIL_HOOK_STUB_ASM(26)
ZSIL_HOOK_STUB_ASM(27)
ZSIL_HOOK_STUB_ASM(28)
ZSIL_HOOK_STUB_ASM(29)
ZSIL_HOOK_STUB_ASM(30)
ZSIL_HOOK_STUB_ASM(31)

__asm__(
    ".text\n"
    ".p2align 2\n"
    ".globl _zsil_hook_trampoline\n"
    "_zsil_hook_trampoline:\n"
    "stp x19, x20, [sp, #-32]!\n"
    "stp x29, x30, [sp, #16]\n"
    "mov x19, x17\n"
    "sub sp, sp, #208\n"
    "stp x0, x1, [sp, #0]\n"
    "stp x2, x3, [sp, #16]\n"
    "stp x4, x5, [sp, #32]\n"
    "stp x6, x7, [sp, #48]\n"
    "str x8, [sp, #64]\n"
    "stp q0, q1, [sp, #80]\n"
    "stp q2, q3, [sp, #112]\n"
    "stp q4, q5, [sp, #144]\n"
    "stp q6, q7, [sp, #176]\n"
    "mov x0, x19\n"
    "mov x1, sp\n"
    "add x2, sp, #240\n"
    "bl _zsil_hook_before\n"
    "cbz w0, 1f\n"
    "ldp q0, q1, [sp, #80]\n"
    "ldp q2, q3, [sp, #112]\n"
    "ldp q4, q5, [sp, #144]\n"
    "ldp q6, q7, [sp, #176]\n"
    "ldp x0, x1, [sp, #0]\n"
    "ldp x2, x3, [sp, #16]\n"
    "ldp x4, x5, [sp, #32]\n"
    "ldp x6, x7, [sp, #48]\n"
    "ldr x8, [sp, #64]\n"
    "ldr x16, [x19, #0]\n"
    "add sp, sp, #240\n"
    "blr x16\n"
    "sub sp, sp, #240\n"
    "str x0, [sp, #0]\n"
    "str q0, [sp, #80]\n"
    "b 2f\n"
    "1:\n"
    "2:\n"
    "mov x0, x19\n"
    "mov x1, sp\n"
    "bl _zsil_hook_after\n"
    "ldr q0, [sp, #80]\n"
    "ldr x0, [sp, #0]\n"
    "add sp, sp, #208\n"
    "ldp x29, x30, [sp, #16]\n"
    "ldp x19, x20, [sp], #32\n"
    "ret\n"
);

#else

static void *const gHookStubs[ZSIL_HOOK_STUB_COUNT] = { NULL };

#endif

static int hook_is_float(uint8_t et) {
    return et == 0x0C || et == 0x0D;
}

static int64_t hook_sign_extend(uint64_t value, int bits) {
    uint64_t m = 1ULL << (bits - 1);
    return (int64_t)((value ^ m) - m);
}

typedef struct {
    uint8_t *pool;
    int poolCount;
    int poolCap;
} HookLiteralPool;

static int hook_relocate_insn(uint32_t in, uint64_t from, uint64_t to, uint32_t *out, HookLiteralPool *pool) {
    if (!out) return 0;
    if ((in & 0x7C000000u) == 0x14000000u) {
        int64_t off = hook_sign_extend(in & 0x03FFFFFFu, 26) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 27) || newOff >= (1LL << 27) || (newOff & 3)) return 0;
        *out = (in & 0xFC000000u) | ((uint32_t)(newOff >> 2) & 0x03FFFFFFu);
        return 1;
    }
    if ((in & 0xFF000010u) == 0x54000000u) {
        int64_t off = hook_sign_extend((in >> 5) & 0x7FFFFu, 19) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 20) || newOff >= (1LL << 20) || (newOff & 3)) return 0;
        *out = (in & 0xFF00001Fu) | (((uint32_t)(newOff >> 2) & 0x7FFFFu) << 5);
        return 1;
    }
    if ((in & 0x7E000000u) == 0x34000000u) {
        int64_t off = hook_sign_extend((in >> 5) & 0x7FFFFu, 19) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 20) || newOff >= (1LL << 20) || (newOff & 3)) return 0;
        *out = (in & 0xFF00001Fu) | (((uint32_t)(newOff >> 2) & 0x7FFFFu) << 5);
        return 1;
    }
    if ((in & 0x7E000000u) == 0x36000000u) {
        int64_t off = hook_sign_extend((in >> 5) & 0x3FFFu, 14) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 15) || newOff >= (1LL << 15) || (newOff & 3)) return 0;
        *out = (in & 0xFFF8001Fu) | (((uint32_t)(newOff >> 2) & 0x3FFFu) << 5);
        return 1;
    }
    if ((in & 0x1F000000u) == 0x10000000u) {
        int64_t imm = (int64_t)(((in >> 5) & 0x7FFFFu) << 2 | ((in >> 29) & 3u));
        int isPage = (in & 0x80000000u) != 0;
        int64_t base = isPage ? (int64_t)(from & ~0xFFFULL) : (int64_t)from;
        int64_t dest = base + hook_sign_extend((uint64_t)imm, 21) * (isPage ? 4096 : 1);
        int64_t newBase = isPage ? (int64_t)(to & ~0xFFFULL) : (int64_t)to;
        int64_t newImm = dest - newBase;
        if (isPage) {
            if (newImm & 0xFFF) return 0;
            newImm >>= 12;
        }
        if (newImm < -(1LL << 20) || newImm >= (1LL << 20)) return 0;
        uint32_t u = (uint32_t)newImm;
        *out = (in & 0x9F00001Fu) | ((u & 3u) << 29) | (((u >> 2) & 0x7FFFFu) << 5);
        return 1;
    }
    if ((in & 0x3B000000u) == 0x18000000u) {
        int v = (int)((in >> 26) & 1);
        int opc = (int)((in >> 30) & 3);
        size_t size = 0;
        if (!v) {
            if (opc == 0) size = 4;
            else if (opc == 1) size = 8;
            else if (opc == 2) size = 4;
            else { *out = in; return 1; }
        } else {
            if (opc == 0) size = 4;
            else if (opc == 1) size = 8;
            else if (opc == 2) size = 16;
            else return 0;
        }
        if (!pool || !pool->pool || pool->poolCount >= pool->poolCap) return 0;
        int64_t off = hook_sign_extend((in >> 5) & 0x7FFFFu, 19) * 4;
        uint8_t *slot = pool->pool + (size_t)pool->poolCount * 16;
        memcpy(slot, (const void *)(uintptr_t)((int64_t)from + off), size);
        int64_t newOff = (int64_t)(uintptr_t)slot - (int64_t)to;
        if (newOff < -(1LL << 20) || newOff >= (1LL << 20) || (newOff & 3)) return 0;
        uint32_t imm19 = (uint32_t)(newOff >> 2) & 0x7FFFFu;
        *out = (in & ~(0x7FFFFu << 5)) | (imm19 << 5);
        pool->poolCount++;
        return 1;
    }
    *out = in;
    return 1;
}

int zsil_a64_relocate_insn(uint32_t in, uint64_t from, uint64_t to, uint32_t *out) {
    return hook_relocate_insn(in, from, to, out, NULL);
}

#define ZSIL_HOOK_TRAMPOLINE_SIZE 128

int zsil_a64_build_trampoline(uint8_t *base, void *target, int count)
{
    if (!base || !target || count < 1 || count > 4) return 0;
    memset(base, 0, ZSIL_HOOK_TRAMPOLINE_SIZE);
    HookLiteralPool pool = { base + 32, 0, 6 };
    uint32_t relocated[4];
    for (int i = 0; i < count; i++) {
        uint32_t in = 0;
        memcpy(&in, (const uint8_t *)target + i * 4, 4);
        if (!hook_relocate_insn(in, (uint64_t)(uintptr_t)target + (uint64_t)(i * 4), (uint64_t)(uintptr_t)(base + i * 4), &relocated[i], &pool)) return 0;
    }
    for (int i = 0; i < count; i++) memcpy(base + i * 4, &relocated[i], 4);
    size_t jmpOff = (size_t)count * 4;
    size_t litOff = (jmpOff + 8 + 7) & ~(size_t)7;
    uint32_t ldrInsn = 0x58000000u | (uint32_t)(((litOff - jmpOff) >> 2) << 5) | 17u;
    uint32_t brInsn = 0xD61F0220u;
    memcpy(base + jmpOff, &ldrInsn, 4);
    memcpy(base + jmpOff + 4, &brInsn, 4);
    uint64_t resume = (uint64_t)(uintptr_t)target + (uint64_t)count * 4;
    memcpy(base + litOff, &resume, 8);
    return 1;
}


#if defined(__APPLE__) && defined(__aarch64__)

static size_t hook_function_size(void *target)
{
    Dl_info dl;
    if (!dladdr(target, &dl) || !dl.dli_fbase) return 0;
    const struct mach_header_64 *header = (const struct mach_header_64 *)dl.dli_fbase;
    if (header->magic != MH_MAGIC_64) return 0;
    intptr_t slide = 0;
    const struct segment_command_64 *linkedit = NULL;
    const struct linkedit_data_command *starts = NULL;
    const uint8_t *cursor = (const uint8_t *)(header + 1);
    for (uint32_t c = 0; c < header->ncmds; c++) {
        const struct load_command *command = (const struct load_command *)cursor;
        if (command->cmdsize == 0) break;
        if (command->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *seg = (const struct segment_command_64 *)command;
            if (strcmp(seg->segname, SEG_TEXT) == 0) slide = (intptr_t)header - (intptr_t)seg->vmaddr;
            else if (strcmp(seg->segname, SEG_LINKEDIT) == 0) linkedit = seg;
        } else if (command->cmd == LC_FUNCTION_STARTS) {
            starts = (const struct linkedit_data_command *)command;
        }
        cursor += command->cmdsize;
    }
    if (!starts || !linkedit || !starts->datasize) return 0;
    const uint8_t *p = (const uint8_t *)(slide + (intptr_t)linkedit->vmaddr - (intptr_t)linkedit->fileoff + (intptr_t)starts->dataoff);
    const uint8_t *end = p + starts->datasize;
    uintptr_t address = (uintptr_t)dl.dli_fbase;
    uintptr_t targetAddr = (uintptr_t)target;
    while (p < end) {
        uint64_t delta = 0;
        int shift = 0;
        uint8_t byte;
        do {
            if (p >= end) break;
            byte = *p++;
            delta |= (uint64_t)(byte & 0x7F) << shift;
            shift += 7;
        } while ((byte & 0x80) && shift < 64);
        if (!delta) break;
        address += (uintptr_t)delta;
        if (address > targetAddr) return (size_t)(address - targetAddr);
    }
    return 0;
}

static void *hook_alloc_near(void *target, size_t size)
{
    mach_port_t task = mach_task_self();
    uintptr_t targetAddr = (uintptr_t)target;
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    size = (size + pageSize - 1) & ~(pageSize - 1);
    const uintptr_t maxDistance = 0x07800000ULL;
    uintptr_t low = targetAddr > maxDistance ? targetAddr - maxDistance : 0x100000000ULL;
    uintptr_t high = targetAddr + maxDistance;
    low &= ~(uintptr_t)(pageSize - 1);
    uintptr_t cursor = low;
    for (int guard = 0; guard < 2048 && cursor < high; guard++) {
        vm_address_t regionAddr = (vm_address_t)cursor;
        vm_size_t regionSize = 0;
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t objectName = MACH_PORT_NULL;
        kern_return_t kr = vm_region_64(task, &regionAddr, &regionSize, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &objectName);
        if (objectName != MACH_PORT_NULL) mach_port_deallocate(task, objectName);
        if (kr != KERN_SUCCESS || regionSize == 0) break;
        uintptr_t regionStart = (uintptr_t)regionAddr;
        uintptr_t regionEnd = regionStart + (uintptr_t)regionSize;
        if (regionStart > cursor) {
            uintptr_t gapStart = (cursor + pageSize - 1) & ~(uintptr_t)(pageSize - 1);
            uintptr_t gapEnd = regionStart & ~(uintptr_t)(pageSize - 1);
            if (gapEnd > gapStart && (gapEnd - gapStart) >= size) {
                vm_address_t addr = (vm_address_t)gapStart;
                if (vm_allocate(task, &addr, size, VM_FLAGS_FIXED) == KERN_SUCCESS) {
                    return (void *)addr;
                }
            }
        }
        if (regionEnd <= cursor) break;
        cursor = (regionEnd + pageSize - 1) & ~(uintptr_t)(pageSize - 1);
    }
    return NULL;
}

static int hook_set_code_protection(void *page, size_t pageSize, int writable)
{
    if (writable) {
        if (vm_protect(mach_task_self(), (vm_address_t)page, pageSize, FALSE, VM_PROT_READ | VM_PROT_WRITE) == KERN_SUCCESS) return 1;
        return mprotect(page, pageSize, PROT_READ | PROT_WRITE | PROT_EXEC) == 0;
    }
    if (vm_protect(mach_task_self(), (vm_address_t)page, pageSize, FALSE, VM_PROT_READ | VM_PROT_EXECUTE) == KERN_SUCCESS) return 1;
    if (mprotect(page, pageSize, PROT_READ | PROT_EXEC) == 0) return 1;
    vm_protect(mach_task_self(), (vm_address_t)page, pageSize, FALSE, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE);
    return 0;
}

static int hook_patch_code(void *addr, const void *bytes, size_t length)
{
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    void *page = (void *)((uintptr_t)addr & ~(uintptr_t)(pageSize - 1));
    if (!hook_set_code_protection(page, pageSize, 1)) return 0;
    if (!hook_set_code_protection(page, pageSize, 0)) return 0;
    if (!hook_set_code_protection(page, pageSize, 1)) return 0;
    memcpy(addr, bytes, length);
    sys_icache_invalidate(addr, length);
    return hook_set_code_protection(page, pageSize, 0);
}

static int hook_make_executable(void *addr, size_t size)
{
    if (mprotect(addr, size, PROT_READ | PROT_EXEC) == 0) return 1;
    return vm_protect(mach_task_self(), (vm_address_t)addr, size, FALSE, VM_PROT_READ | VM_PROT_EXECUTE) == KERN_SUCCESS;
}

static int hook_inline_install(void *target, void *replacement, void **outOriginal)
{
    if (!target || !replacement || !outOriginal) return 0;
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    size_t funcSize = hook_function_size(target);
    uint8_t *nearPage = (uint8_t *)hook_alloc_near(target, pageSize);
    uint8_t *jumpStub = NULL;
    uint8_t *trampoline = NULL;
    int overwriteCount = 0;
    if (nearPage) {
        if (zsil_a64_build_trampoline(nearPage + 16, target, 1)) {
            trampoline = nearPage + 16;
            jumpStub = nearPage;
            overwriteCount = 1;
        } else if (zsil_a64_build_trampoline(nearPage + 16, target, 4)) {
            trampoline = nearPage + 16;
            jumpStub = nearPage;
            overwriteCount = 4;
        } else {
            munmap(nearPage, pageSize);
            nearPage = NULL;
        }
    }
    if (!trampoline) {
        if (funcSize < 16) {
            gInlineFailReason = "no near memory";
            return 0;
        }
        uint8_t *page = (uint8_t *)mmap(NULL, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED || page == NULL) {
            gInlineFailReason = "no trampoline memory";
            return 0;
        }
        if (!zsil_a64_build_trampoline(page, target, 4)) {
            munmap(page, pageSize);
            gInlineFailReason = "cannot relocate first instructions";
            return 0;
        }
        trampoline = page;
        overwriteCount = 4;
    }

    uint32_t jump[4] = { 0x58000050u, 0xD61F0200u, 0, 0 };
    uint64_t replacementAddr = (uint64_t)(uintptr_t)replacement;
    memcpy(&jump[2], &replacementAddr, sizeof(replacementAddr));

    if (jumpStub) {
        memcpy(jumpStub, jump, sizeof(jump));
        sys_icache_invalidate(jumpStub, sizeof(jump));
        if (!hook_make_executable(jumpStub, pageSize)) {
            munmap(jumpStub, pageSize);
            gInlineFailReason = "could not make trampoline executable";
            return 0;
        }
        if (overwriteCount == 1) {
            int64_t delta = (int64_t)(uintptr_t)jumpStub - (int64_t)(uintptr_t)target;
            if (delta < -(128LL << 20) || delta >= (128LL << 20) || (delta & 3)) {
                munmap(jumpStub, pageSize);
                gInlineFailReason = "branch out of range";
                return 0;
            }
            uint32_t branch = 0x14000000u | ((uint32_t)(delta >> 2) & 0x03FFFFFFu);
            if (!hook_patch_code(target, &branch, sizeof(branch))) {
                munmap(jumpStub, pageSize);
                gInlineFailReason = "could not write branch";
                return 0;
            }
        } else if (!hook_patch_code(target, jump, sizeof(jump))) {
            munmap(jumpStub, pageSize);
            gInlineFailReason = "could not write branch";
            return 0;
        }
    } else {
        if (!hook_make_executable(trampoline, pageSize)) {
            munmap(trampoline, pageSize);
            gInlineFailReason = "could not make trampoline executable";
            return 0;
        }
        if (!hook_patch_code(target, jump, sizeof(jump))) {
            munmap(trampoline, pageSize);
            gInlineFailReason = "could not write branch";
            return 0;
        }
    }
    *outOriginal = trampoline;
    return 1;
}

#endif

static int hook_try_inline(void *methodInfo, void *stub, void **outOriginal)
{
    gInlineFailReason = NULL;
    if (!methodInfo || !gInlineEnabled) return 0;
    if (gInlineInstaller) {
        void *target = *(void **)methodInfo;
        void *original = NULL;
        if (target && gInlineInstaller(target, stub, &original) && original) {
            *outOriginal = original;
            return 1;
        }
        return 0;
    }
#if defined(__APPLE__) && defined(__aarch64__)
    {
        void *target = *(void **)methodInfo;
        void *original = NULL;
        if (target && hook_inline_install(target, stub, &original) && original) {
            *outOriginal = original;
            return 1;
        }
        if (!gInlineFailReason) gInlineFailReason = "unsupported entry";
    }
#endif
    return 0;
}

int zsil_hook_install(ZsilVm *vm, void *methodInfo, void *klassHandle, const char *targetLabel, ZsilMethod **prefixes, int prefixCount, ZsilMethod **postfixes, int postfixCount) {
    if (!vm || !methodInfo) return 0;
    if (!gHookStubs[0] && !(gSiteInstaller || gPointerInstaller || gInlineInstaller)) {
        zsil_shims_log(2, "%s: native method hooks are not available on this platform", targetLabel ? targetLabel : "?");
        return 0;
    }
    ZsilHostMethodInfo info;
    memset(&info, 0, sizeof(info));
    if (!vm->host.describe_method || vm->host.describe_method(vm->host.user, methodInfo, &info) != ZSIL_OK) {
        zsil_shims_log(2, "%s: method description unavailable", targetLabel ? targetLabel : "?");
        return 0;
    }
    if (info.paramCount > ZSIL_HOOK_MAX_PARAMS) {
        zsil_shims_log(2, "%s: too many parameters (%d)", targetLabel ? targetLabel : "?", info.paramCount);
        return 0;
    }
    if (info.returnEt == 0x11 || info.returnEt == 0x15) {
        zsil_shims_log(2, "%s: value-type return is not supported", targetLabel ? targetLabel : "?");
        return 0;
    }
    for (int i = 0; i < info.paramCount; i++) {
        if (info.params[i].et == 0x11 || info.params[i].et == 0x15) {
            zsil_shims_log(2, "%s: value-type parameter %d is not supported", targetLabel ? targetLabel : "?", i);
            return 0;
        }
    }
    if (prefixCount > ZSIL_HOOK_MAX_PATCHES || postfixCount > ZSIL_HOOK_MAX_PATCHES) return 0;
    int slot = -1;
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        if (!zsil_hook_records[i]) { slot = i; break; }
    }
    if (slot < 0) {
        zsil_shims_log(2, "%s: hook stub table is full", targetLabel ? targetLabel : "?");
        return 0;
    }
    ZsilHookRecord *rec = (ZsilHookRecord *)zsil_arena_alloc(vm, sizeof(ZsilHookRecord));
    if (!rec) return 0;
    rec->vm = vm;
    rec->methodInfo = methodInfo;
    rec->targetLabel = targetLabel && targetLabel[0] ? zsil_arena_strdup(vm, targetLabel) : NULL;
    rec->slot = slot;
    rec->isStatic = info.hasThis ? 0 : 1;
    rec->paramCount = info.paramCount;
    rec->returnEt = info.returnEt;
    rec->returnIsFloat = hook_is_float(info.returnEt);
    for (int i = 0; i < info.paramCount; i++) {
        rec->params[i].et = info.params[i].et;
        rec->params[i].byref = info.params[i].byref;
        if (info.params[i].name && info.params[i].name[0]) {
            rec->params[i].name = zsil_arena_strdup(vm, info.params[i].name);
        }
    }
    for (int i = 0; i < prefixCount; i++) rec->prefixes[rec->prefixCount++] = prefixes[i];
    for (int i = 0; i < postfixCount; i++) rec->postfixes[rec->postfixCount++] = postfixes[i];

    void *stub = gHookStubs[slot];
    zsil_hook_records[slot] = rec;
    void *original = NULL;
    int installed = 0;
    const char *mode = NULL;
    if (hook_try_inline(methodInfo, stub, &original) && original) {
        installed = 1;
        mode = "inline patch";
    } else if (gInlineFailReason) {
        zsil_shims_log(1, "%s: inline patch unavailable (%s)", targetLabel ? targetLabel : "?", gInlineFailReason);
    }
    if (!installed) {
        original = NULL;
        if (gSiteInstaller) {
            if (gSiteInstaller(methodInfo, stub, &original) && original) { installed = 1; mode = "call site"; }
        } else {
#if defined(__APPLE__) && defined(__aarch64__)
            extern int zs_hook_patched_method(const void *method, void *replacement, void **original);
            if (zs_hook_patched_method(methodInfo, stub, &original) && original) { installed = 1; mode = "call site"; }
#endif
        }
    }
    if (!installed && klassHandle && vm->host.patch_vtable) {
        original = NULL;
        int patched = vm->host.patch_vtable(vm->host.user, klassHandle, methodInfo, stub, &original);
        if (patched > 0 && original) {
            installed = 1;
            mode = "vtable";
            static char vtableMode[64];
            snprintf(vtableMode, sizeof(vtableMode), "vtable (%d classes)", patched);
            mode = vtableMode;
            if (gPointerInstaller) gPointerInstaller(methodInfo, stub, NULL);
            else {
#if defined(__APPLE__) && defined(__aarch64__)
                extern int zs_hook_il2cpp_method(const void *method, void *replacement, void **original);
                zs_hook_il2cpp_method(methodInfo, stub, NULL);
#endif
            }
        }
    }
    if (!installed) {
        original = NULL;
        if (gPointerInstaller) {
            if (gPointerInstaller(methodInfo, stub, &original) && original) { installed = 1; mode = "method pointer"; }
        } else {
#if defined(__APPLE__) && defined(__aarch64__)
            extern int zs_hook_il2cpp_method(const void *method, void *replacement, void **original);
            if (zs_hook_il2cpp_method(methodInfo, stub, &original) && original) { installed = 1; mode = "method pointer"; }
#endif
        }
    }
    if (!installed) {
        zsil_hook_records[slot] = NULL;
        zsil_shims_log(2, "%s: could not install native hook", targetLabel ? targetLabel : "?");
        return 0;
    }
    rec->original = original;
    zsil_shims_log(1, "%s: installed native hook via %s", targetLabel ? targetLabel : "?", mode ? mode : "?");
    gHookSlotCount++;
    return 1;
}

static void hook_read_target_param(ZsilHookRecord *rec, ZsilHookFrame *frame, uint64_t *stackArgs,
                                    int *gp, int *fp, int *sp, int index, ZsilValue *out) {
    memset(out, 0, sizeof(*out));
    uint8_t et = rec->params[index].et;
    int byref = rec->params[index].byref;
    if (!byref && hook_is_float(et)) {
        uint64_t raw = 0;
        if (*fp < 8) {
            memcpy(&raw, frame->q[*fp], 8);
            (*fp)++;
        } else {
            raw = stackArgs ? stackArgs[(*sp)++] : 0;
        }
        if (et == 0x0C) {
            uint32_t lo = (uint32_t)raw;
            out->kind = ZSIL_V_R4;
            memcpy(&out->v.f, &lo, 4);
            out->size = 4;
        } else {
            out->kind = ZSIL_V_R8;
            memcpy(&out->v.d, &raw, 8);
            out->size = 8;
        }
        return;
    }
    uint64_t raw = 0;
    if (*gp < 8) {
        raw = frame->x[(*gp)++];
    } else {
        raw = stackArgs ? stackArgs[(*sp)++] : 0;
    }
    if (byref) {
        out->kind = ZSIL_V_BYREF;
        out->v.p = (void *)(uintptr_t)raw;
        out->size = 8;
        return;
    }
    switch (et) {
        case 0x02: out->kind = ZSIL_V_I4; out->v.i = (raw & 0xFF) ? 1 : 0; break;
        case 0x04: out->kind = ZSIL_V_I4; out->v.i = (int8_t)(raw & 0xFF); break;
        case 0x05: out->kind = ZSIL_V_I4; out->v.i = (uint8_t)(raw & 0xFF); break;
        case 0x06: out->kind = ZSIL_V_I4; out->v.i = (int16_t)(raw & 0xFFFF); break;
        case 0x07: out->kind = ZSIL_V_I4; out->v.i = (uint16_t)(raw & 0xFFFF); break;
        case 0x08: out->kind = ZSIL_V_I4; out->v.i = (int32_t)(raw & 0xFFFFFFFFu); break;
        case 0x09: out->kind = ZSIL_V_I4; out->v.i = (int32_t)(uint32_t)(raw & 0xFFFFFFFFu); break;
        case 0x0A:
        case 0x0B:
        case 0x18:
        case 0x19: out->kind = ZSIL_V_I8; out->v.i = (int64_t)raw; break;
        default:
            out->kind = ZSIL_V_HOST;
            out->v.p = (void *)(uintptr_t)raw;
            break;
    }
    out->size = 8;
}

static ZsilStatus hook_invoke_patch(ZsilVm *vm, ZsilHookRecord *rec, ZsilHookFrame *frame, ZsilValue *targs, ZsilMethod *method, ZsilValue *outRet) {
    ZsilMethodDef *def = method ? method->def : NULL;
    if (!def) return ZSIL_ERR_FORMAT;
    if (def->parsed != 2 && zsil_method_def_parse(vm, def) != ZSIL_OK) return ZSIL_ERR_FORMAT;
    int pc = def->paramCount;
    if (pc > 16) return ZSIL_ERR_UNSUPPORTED;
    ZsilValue args[16];
    memset(args, 0, sizeof(args));
    int64_t scratch[16];
    memset(scratch, 0, sizeof(scratch));
    int positional = 0;
    for (int i = 0; i < pc; i++) {
        const char *name = (def->paramNames && def->paramNames[i]) ? def->paramNames[i] : "";
        if (strcmp(name, "__instance") == 0) {
            args[i].kind = ZSIL_V_HOST;
            args[i].v.p = (void *)(uintptr_t)frame->x[0];
            args[i].size = 8;
        } else if (strcmp(name, "__result") == 0) {
            args[i].kind = ZSIL_V_BYREF;
            args[i].v.p = &rec->result;
            args[i].size = 8;
        } else if (strcmp(name, "__state") == 0 || strcmp(name, "__originalMethod") == 0 || strncmp(name, "___", 3) == 0) {
            args[i].kind = ZSIL_V_OBJ;
        } else {
            int found = -1;
            for (int j = 0; j < rec->paramCount; j++) {
                if (rec->params[j].name && name[0] && strcmp(rec->params[j].name, name) == 0) { found = j; break; }
            }
            if (found < 0 && positional < rec->paramCount) found = positional;
            positional++;
            if (found >= 0 && found < rec->paramCount) {
                args[i] = targs[found];
                if (def->paramTypes && def->paramTypes[i] && def->paramTypes[i]->et == 0x10 && args[i].kind != ZSIL_V_BYREF) {
                    args[i].kind = ZSIL_V_BYREF;
                    args[i].v.p = &scratch[i];
                    args[i].aux = NULL;
                    args[i].size = 8;
                }
            } else if (def->paramTypes && def->paramTypes[i]) {
                args[i].kind = ZSIL_V_OBJ;
            }
        }
    }
    ZsilMethodInst *inst = zsil_method_inst_get(vm, method, NULL, 0);
    if (!inst) return ZSIL_ERR_FORMAT;
    memset(outRet, 0, sizeof(*outRet));
    return zsil_exec_method(vm, inst, NULL, args, pc, outRet);
}

static int gHookNesting;

int zsil_hook_before(ZsilHookRecord *rec, ZsilHookFrame *frame, uint64_t *stackArgs) {
    if (!rec || !rec->vm) return 1;
    rec->callCount++;
    ZsilVm *vm = rec->vm;
#if defined(__APPLE__)
    if (!pthread_main_np()) return 1;
#endif
    if (rec->callCount == 1) {
        zsil_shims_log(1, "%s: hook invoked", rec->targetLabel ? rec->targetLabel : "?");
    }
    if (gHookNesting > 16) return 1;
    gHookNesting++;
    ZsilValue targs[ZSIL_HOOK_MAX_PARAMS];
    memset(targs, 0, sizeof(targs));
    int gp = rec->isStatic ? 0 : 1;
    int fp = 0;
    int sp = 0;
    if (!stackArgs) stackArgs = (uint64_t *)((uint8_t *)frame + 240);
    for (int i = 0; i < rec->paramCount; i++) {
        hook_read_target_param(rec, frame, stackArgs, &gp, &fp, &sp, i, &targs[i]);
    }
    rec->skipped = 0;
    memset(rec->result, 0, sizeof(rec->result));
    for (int i = 0; i < rec->prefixCount; i++) {
        ZsilValue ret;
        memset(&ret, 0, sizeof(ret));
        ZsilMethod *pm = rec->prefixes[i];
        ZsilStatus st = hook_invoke_patch(vm, rec, frame, targs, pm, &ret);
        if (st != ZSIL_OK) {
            const char *reason = st == ZSIL_ERR_THROWN ? zsil_exception_message(&vm->thrown) : vm->error;
            zsil_shims_log(2, "%s: prefix %s failed: status %d %s", rec->targetLabel ? rec->targetLabel : "?", pm->name ? pm->name : "?", (int)st, reason ? reason : "");
            vm->hasThrown = 0;
            return 1;
        }
        int isBoolReturn = pm->def && pm->def->parsed == 2 && pm->def->returnType && pm->def->returnType->et == 0x02;
        if (isBoolReturn && zsil_value_as_i64(&ret) == 0) {
            rec->skipped = 1;
            return 0;
        }
    }
    return 1;
}

void zsil_hook_after(ZsilHookRecord *rec, ZsilHookFrame *frame) {
    if (!rec || !rec->vm) return;
    ZsilVm *vm = rec->vm;
    if (gHookNesting > 0) gHookNesting--;
    if (rec->returnEt == 0x01) {
        rec->skipped = 1;
    } else if (!rec->skipped) {
        memset(rec->result, 0, sizeof(rec->result));
        if (rec->returnIsFloat) {
            memcpy(rec->result, frame->q[0], rec->returnEt == 0x0C ? 4 : 8);
        } else {
            memcpy(rec->result, &frame->x[0], 8);
        }
    }
    if (rec->postfixCount > 0) {
        ZsilValue targs[ZSIL_HOOK_MAX_PARAMS];
        memset(targs, 0, sizeof(targs));
        int gp = rec->isStatic ? 0 : 1;
        int fp = 0;
        int sp = 0;
        uint64_t *stackArgs = (uint64_t *)((uint8_t *)frame + 240);
        for (int i = 0; i < rec->paramCount; i++) {
            hook_read_target_param(rec, frame, stackArgs, &gp, &fp, &sp, i, &targs[i]);
        }
        for (int i = 0; i < rec->postfixCount; i++) {
            ZsilValue ret;
            memset(&ret, 0, sizeof(ret));
            ZsilStatus st = hook_invoke_patch(vm, rec, frame, targs, rec->postfixes[i], &ret);
            if (st != ZSIL_OK) {
                const char *reason = st == ZSIL_ERR_THROWN ? zsil_exception_message(&vm->thrown) : vm->error;
                zsil_shims_log(2, "%s: postfix %s failed: status %d %s", rec->targetLabel ? rec->targetLabel : "?", rec->postfixes[i]->name ? rec->postfixes[i]->name : "?", (int)st, reason ? reason : "");
                vm->hasThrown = 0;
            }
        }
    }
    if (rec->returnEt == 0x01) return;
    if (rec->returnIsFloat) {
        if (rec->returnEt == 0x0C) memcpy(frame->q[0], rec->result, 4);
        else memcpy(frame->q[0], rec->result, 8);
    } else {
        memcpy(&frame->x[0], rec->result, 8);
    }
}

void zsil_hook_report(int *outRecordCount, int *outCallCount) {
    int calls = 0;
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        ZsilHookRecord *rec = (ZsilHookRecord *)zsil_hook_records[i];
        if (rec) calls += rec->callCount;
    }
    if (outRecordCount) *outRecordCount = gHookSlotCount;
    if (outCallCount) *outCallCount = calls;
}
