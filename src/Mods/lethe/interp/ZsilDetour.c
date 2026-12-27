#include "ZsilDetour.h"
#include "zsil_hook.h"
#include "ZsilJit.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__) && defined(__aarch64__)
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/vm_region.h>
#include <pthread.h>
#include <sys/mman.h>
#endif

typedef struct ZsilDetourRecord {
    void *target;
    void *replacement;
    uint8_t *page;
    size_t pageSize;
    uint8_t original[ZSIL_DETOUR_MAX_OVERWRITE * 4];
    uint32_t overwriteCount;
    void *trampoline;
    int applied;
    struct ZsilDetourRecord *next;
} ZsilDetourRecord;

static ZsilDetourRecord *gRecords;
static ZsilDetourLogFn gLogger;

#if defined(__APPLE__) && defined(__aarch64__)
static pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
#define DETOUR_LOCK() pthread_mutex_lock(&gLock)
#define DETOUR_UNLOCK() pthread_mutex_unlock(&gLock)
#else
#define DETOUR_LOCK() ((void)0)
#define DETOUR_UNLOCK() ((void)0)
#endif

static void detour_log(int level, const char *fmt, ...) {
    if (!gLogger) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    gLogger(level, buf);
}

void zsil_detour_set_logger(ZsilDetourLogFn fn) {
    gLogger = fn;
}

static ZsilDetourRecord *find_record(void *target) {
    for (ZsilDetourRecord *r = gRecords; r; r = r->next) {
        if (r->target == target) return r;
    }
    return NULL;
}

int zsil_detour_count(void) {
    int n = 0;
    for (ZsilDetourRecord *r = gRecords; r; r = r->next) n++;
    return n;
}

#if defined(__APPLE__) && defined(__aarch64__)

static uint8_t *detour_alloc_near(void *target, size_t size) {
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
    for (int guard = 0; guard < 4096 && cursor < high; guard++) {
        vm_address_t regionAddr = (vm_address_t)cursor;
        vm_size_t regionSize = 0;
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t objectName = MACH_PORT_NULL;
        kern_return_t kr = vm_region_64(task, &regionAddr, &regionSize, VM_REGION_BASIC_INFO_64,
                                          (vm_region_info_t)&info, &count, &objectName);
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
                    return (uint8_t *)addr;
                }
            }
        }
        if (regionEnd <= cursor) break;
        cursor = (regionEnd + pageSize - 1) & ~(uintptr_t)(pageSize - 1);
    }
    return NULL;
}

static int detour_patch_code(void *addr, const void *bytes, size_t length) {
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    vm_address_t page = (vm_address_t)(uintptr_t)addr & ~(vm_address_t)(pageSize - 1);
    kern_return_t kr = vm_protect(mach_task_self(), page, pageSize, FALSE, VM_PROT_READ | VM_PROT_WRITE);
    if (kr != KERN_SUCCESS) {
        if (mprotect((void *)(uintptr_t)page, pageSize, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
            detour_log(2, "could not make %p writable (kr=%d)", addr, kr);
            return 0;
        }
    }
    memcpy(addr, bytes, length);
    sys_icache_invalidate(addr, length);
    kr = vm_protect(mach_task_self(), page, pageSize, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS) {
        if (mprotect((void *)(uintptr_t)page, pageSize, PROT_READ | PROT_EXEC) != 0) {
            detour_log(2, "could not restore execute protection at %p (kr=%d)", addr, kr);
            return 0;
        }
    }
    return 1;
}

static int detour_prepare_locked(void *target, void *replacement, void **outTrampoline) {
    if (zsil_jit_uses_pool()) {
        detour_log(2, "refusing to patch signed code at %p while JIT runs from the debugger pool", target);
        return 0;
    }
    size_t pageSize = (size_t)vm_page_size;
    if (pageSize == 0) pageSize = 0x4000;
    uint8_t *page = detour_alloc_near(target, pageSize);
    if (!page) {
        detour_log(2, "no memory near %p for a detour page", target);
        return 0;
    }
    kern_return_t kr = vm_protect(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize,
                                   FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS && mprotect(page, pageSize, PROT_READ | PROT_EXEC) != 0) {
        vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize);
        detour_log(2, "could not make detour page executable (kr=%d)", kr);
        return 0;
    }

    uint32_t stub[4];
    uint64_t replacementAddr = (uint64_t)(uintptr_t)replacement;
    stub[0] = 0x58000050u;
    stub[1] = 0xD61F0200u;
    memcpy(&stub[2], &replacementAddr, sizeof(replacementAddr));
    memcpy(page, stub, sizeof(stub));

    int count = 0;
    if (zsil_a64_build_trampoline(page + 16, target, 1)) count = 1;
    else if (zsil_a64_build_trampoline(page + 16, target, 4)) count = 4;
    if (count == 0) {
        vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize);
        detour_log(2, "could not relocate entry instructions at %p", target);
        return 0;
    }
    sys_icache_invalidate(page, pageSize);

    ZsilDetourRecord *rec = (ZsilDetourRecord *)calloc(1, sizeof(ZsilDetourRecord));
    if (!rec) {
        vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)page, (vm_size_t)pageSize);
        return 0;
    }
    rec->target = target;
    rec->replacement = replacement;
    rec->page = page;
    rec->pageSize = pageSize;
    rec->overwriteCount = (uint32_t)count;
    rec->trampoline = page + 16;
    memcpy(rec->original, target, (size_t)count * 4);
    rec->next = gRecords;
    gRecords = rec;
    *outTrampoline = rec->trampoline;
    detour_log(1, "prepared detour %p -> %p (trampoline %p, %d insn)", target, replacement, rec->trampoline, count);
    return 1;
}

static int detour_apply_locked(ZsilDetourRecord *rec) {
    if (rec->applied) return 1;
    int64_t delta = (int64_t)(uintptr_t)rec->page - (int64_t)(uintptr_t)rec->target;
    if (delta < -(128LL << 20) || delta >= (128LL << 20) || (delta & 3)) {
        detour_log(2, "detour page %p is out of branch range of %p", rec->page, rec->target);
        return 0;
    }
    uint32_t words[ZSIL_DETOUR_MAX_OVERWRITE];
    words[0] = 0x14000000u | ((uint32_t)(delta >> 2) & 0x03FFFFFFu);
    for (uint32_t i = 1; i < rec->overwriteCount; i++) words[i] = 0xD503201Fu;
    if (!detour_patch_code(rec->target, words, (size_t)rec->overwriteCount * 4)) return 0;
    rec->applied = 1;
    detour_log(1, "applied detour %p -> %p", rec->target, rec->replacement);
    return 1;
}

#else

static int detour_prepare_locked(void *target, void *replacement, void **outTrampoline) {
    (void)target;
    (void)replacement;
    (void)outTrampoline;
    detour_log(2, "native detours are only supported on arm64 iOS");
    return 0;
}

static int detour_apply_locked(ZsilDetourRecord *rec) {
    (void)rec;
    return 0;
}

#endif

int zsil_detour_prepare(void *target, void *replacement, void **outTrampoline) {
    if (!target || !replacement || !outTrampoline) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *existing = find_record(target);
    if (existing) {
        *outTrampoline = existing->trampoline;
        DETOUR_UNLOCK();
        return 1;
    }
    int ok = detour_prepare_locked(target, replacement, outTrampoline);
    DETOUR_UNLOCK();
    return ok;
}

int zsil_detour_apply(void *target) {
    if (!target) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *rec = find_record(target);
    int ok = rec ? detour_apply_locked(rec) : 0;
    DETOUR_UNLOCK();
    return ok;
}

int zsil_detour_remove(void *target) {
    if (!target) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *rec = find_record(target);
    int ok = 0;
    if (rec && rec->applied) {
#if defined(__APPLE__) && defined(__aarch64__)
        ok = detour_patch_code(rec->target, rec->original, (size_t)rec->overwriteCount * 4);
        if (ok) {
            rec->applied = 0;
            detour_log(1, "removed detour %p", rec->target);
        }
#else
        rec->applied = 0;
        ok = 1;
#endif
    }
    DETOUR_UNLOCK();
    return ok;
}

int zsil_detour_create(void *target, void *replacement, void **outTrampoline) {
    if (!target || !replacement) return 0;
    DETOUR_LOCK();
    ZsilDetourRecord *rec = find_record(target);
    int ok = 0;
    if (rec) {
        if (outTrampoline) *outTrampoline = rec->trampoline;
        ok = detour_apply_locked(rec);
    } else {
        void *trampoline = NULL;
        if (detour_prepare_locked(target, replacement, &trampoline)) {
            rec = find_record(target);
            ok = rec ? detour_apply_locked(rec) : 0;
            if (ok && outTrampoline) *outTrampoline = trampoline;
        }
    }
    DETOUR_UNLOCK();
    return ok;
}
