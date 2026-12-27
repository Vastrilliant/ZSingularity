#include "ZsilJit.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/vm_region.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/ucontext.h>
#include <unistd.h>

#ifndef CS_OPS_STATUS
#define CS_OPS_STATUS 0
#endif
#ifndef CS_DEBUGGED
#define CS_DEBUGGED ZSIL_JIT_CS_DEBUGGED
#endif
extern int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);
#endif

static ZsilJitDebuggedFn gDebuggedHook;
static ZsilJitPrepareFn gPrepareHook;
static ZsilJitLogFn gLogger;
static int gAcquired;
static void *gProbePage;
static void *gPreparedPage;
static char gError[512];

static void jit_set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(gError, sizeof(gError), fmt, ap);
    va_end(ap);
}

static void jit_log(int level, const char *fmt, ...) {
    if (!gLogger) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    gLogger(level, buf);
}

void zsil_jit_set_logger(ZsilJitLogFn fn) {
    gLogger = fn;
}

void zsil_jit_set_hooks(ZsilJitDebuggedFn debugged, ZsilJitPrepareFn prepare) {
    gDebuggedHook = debugged;
    gPrepareHook = prepare;
}

#if defined(__APPLE__)

static void zsil_sigtrap_handler(int sig, siginfo_t *info, void *context) {
    (void)info;
    ucontext_t *uc = (ucontext_t *)context;
    uint64_t pc = uc->uc_mcontext->__ss.__pc;
    if ((pc & 3) || *(const uint32_t *)(uintptr_t)pc != ZSIL_JIT_BRK_INSN) {
        struct sigaction dfl;
        memset(&dfl, 0, sizeof(dfl));
        dfl.sa_handler = SIG_DFL;
        sigaction(sig, &dfl, NULL);
        return;
    }
    uc->uc_mcontext->__ss.__pc += 4;
    uc->uc_mcontext->__ss.__x[0] = 0;
}

static int zsil_page_protection(void *addr, int *outProt, int *outMax) {
    if (outProt) *outProt = 0;
    if (outMax) *outMax = 0;
    vm_address_t query = (vm_address_t)(uintptr_t)addr;
    vm_size_t size = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    kern_return_t kr = vm_region_64(mach_task_self(), &query, &size, VM_REGION_BASIC_INFO_64,
                                      (vm_region_info_t)&info, &count, &object);
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    if (kr != KERN_SUCCESS) return 0;
    if (outProt) *outProt = info.protection;
    if (outMax) *outMax = info.max_protection;
    return 1;
}

static int zsil_page_is_executable(void *addr) {
    int prot = 0;
    if (!zsil_page_protection(addr, &prot, NULL)) return 0;
    return (prot & VM_PROT_EXECUTE) != 0;
}

static int zsil_address_looks_usable(void *addr) {
    if (!addr) return 0;
    uintptr_t value = (uintptr_t)addr;
    if (value == (uintptr_t)-1) return 0;
    if (value == 0x690000e0ull) return 0;
    if ((value & 0x3FFFull) != 0) return 0;
    return 1;
}

static uintptr_t gSelfImageStart;
static uintptr_t gSelfImageEnd;
static void *(*gRealMmap)(void *, size_t, int, int, int, off_t);
static _Thread_local int tInMmapHook;
static volatile unsigned long gBlessedRegions;

static void zsil_init_image_range(void) {
    if (gSelfImageStart) return;
    Dl_info info;
    if (dladdr((const void *)&zsil_init_image_range, &info) == 0 || !info.dli_fbase) return;
    const struct mach_header_64 *header = (const struct mach_header_64 *)info.dli_fbase;
    if (header->magic != MH_MAGIC_64) return;
    unsigned long size = 0;
    uint8_t *text = getsegmentdata(header, SEG_TEXT, &size);
    if (!text || !size) return;
    gSelfImageStart = (uintptr_t)text;
    gSelfImageEnd = (uintptr_t)text + size;
}

static void zsil_init_mmap_hook(void) {
    if (gRealMmap) return;
    zsil_init_image_range();
    gRealMmap = (void *(*)(void *, size_t, int, int, int, off_t))dlsym(RTLD_NEXT, "mmap");
}

static void *zsil_debugger_alloc(size_t length) {
    size_t request = (length + ZSIL_JIT_PAGE_SIZE - 1) & ~(size_t)(ZSIL_JIT_PAGE_SIZE - 1);
    if (request == 0) request = ZSIL_JIT_PAGE_SIZE;
    for (int attempt = 0; attempt < 3; attempt++) {
        void *addr = zsil_jit_prepare_region(NULL, request);
        if (zsil_address_looks_usable(addr)) return addr;
        usleep(50 * 1000);
    }
    return NULL;
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset) {
    if (!gRealMmap) {
        if (tInMmapHook) return (void *)-1;
        tInMmapHook = 1;
        zsil_init_mmap_hook();
        tInMmapHook = 0;
        if (!gRealMmap) return (void *)-1;
    }
    void *result = gRealMmap(addr, length, prot, flags, fd, offset);
    if (result == MAP_FAILED) return result;
    if ((prot & PROT_EXEC) == 0) return result;
    if (fd != -1 || (flags & MAP_ANON) == 0) return result;
    if (tInMmapHook || !gAcquired) return result;
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    if (caller < gSelfImageStart || caller >= gSelfImageEnd) return result;
    tInMmapHook = 1;
    size_t arenaSize = (length + ZSIL_JIT_PAGE_SIZE - 1) & ~(size_t)(ZSIL_JIT_PAGE_SIZE - 1);
    if (arenaSize == 0) arenaSize = ZSIL_JIT_PAGE_SIZE;
    void *arena = zsil_debugger_alloc(arenaSize);
    int arenaProt = 0;
    int arenaMax = 0;
    if (arena) {
        kern_return_t kr = vm_protect(mach_task_self(), (vm_address_t)(uintptr_t)arena, (vm_size_t)arenaSize, FALSE,
                                       VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE);
        if (kr == KERN_SUCCESS) {
            zsil_page_protection(arena, &arenaProt, &arenaMax);
            if ((arenaProt & (VM_PROT_WRITE | VM_PROT_EXECUTE)) == (VM_PROT_WRITE | VM_PROT_EXECUTE)) {
                munmap(result, length);
                gBlessedRegions++;
                if (gBlessedRegions <= 20 || (gBlessedRegions % 100) == 0) {
                    jit_log(1, "blessed debugger arena %p (%zu bytes) prot=%d max=%d", arena, length, arenaProt, arenaMax);
                }
                tInMmapHook = 0;
                return arena;
            }
        }
        zsil_page_protection(arena, &arenaProt, &arenaMax);
        jit_log(2, "debugger arena %p rejected: vm_protect=%d prot=%d max=%d", arena, kr, arenaProt, arenaMax);
        vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)arena, (vm_size_t)arenaSize);
    }
    void *blessed = zsil_jit_prepare_region(result, length);
    if (blessed) {
        gBlessedRegions++;
        if (gBlessedRegions <= 20 || (gBlessedRegions % 100) == 0) {
            zsil_page_protection(result, &arenaProt, &arenaMax);
            jit_log(1, "blessed self-mapped page %p (%zu bytes) prot=%d max=%d", result, length, arenaProt, arenaMax);
        }
    } else {
        jit_log(2, "could not bless executable mmap at %p (%zu bytes)", result, length);
    }
    tInMmapHook = 0;
    return result;
}

#endif

int zsil_jit_install_trap_handler(void) {
#if defined(__APPLE__)
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_flags = SA_SIGINFO;
    sa.sa_sigaction = zsil_sigtrap_handler;
    return sigaction(SIGTRAP, &sa, NULL) == 0 ? 1 : 0;
#else
    return 0;
#endif
}

int zsil_jit_cs_status(uint32_t *flags) {
    if (flags) *flags = 0;
#if defined(__APPLE__)
    uint32_t value = 0;
    if (csops(getpid(), CS_OPS_STATUS, &value, sizeof(value)) != 0) return 0;
    if (flags) *flags = value;
    return 1;
#else
    return 0;
#endif
}

int zsil_jit_is_debugged(void) {
    if (gDebuggedHook) return gDebuggedHook() ? 1 : 0;
#if defined(__APPLE__)
    uint32_t flags = 0;
    if (!zsil_jit_cs_status(&flags)) return 0;
    return (flags & ZSIL_JIT_CS_DEBUGGED) != 0;
#else
    return 0;
#endif
}

int zsil_jit_is_traced(void) {
#if defined(__APPLE__)
    struct kinfo_proc info;
    memset(&info, 0, sizeof(info));
    size_t size = sizeof(info);
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
    if (sysctl(mib, 4, &info, &size, NULL, 0) != 0) return 0;
    return (info.kp_proc.p_flag & P_TRACED) != 0 ? 1 : 0;
#else
    return 0;
#endif
}

#if defined(__APPLE__) && defined(__aarch64__)
__attribute__((noinline))
static void *zsil_brk_prepare(void *addr, size_t len) {
    register void *x0 __asm__("x0") = addr;
    register size_t x1 __asm__("x1") = len;
    __asm__ volatile(
        "mov x16, #1\n"
        "brk #0xf00d\n"
        : "+r"(x0)
        : "r"(x1)
        : "x16", "memory");
    return x0;
}

__attribute__((noinline))
static void zsil_brk_detach(void) {
    __asm__ volatile(
        "mov x16, #0\n"
        "brk #0xf00d\n"
        :
        :
        : "x16", "memory");
}
#endif

void *zsil_jit_prepare_region(void *addr, size_t len) {
    if (gPrepareHook) return gPrepareHook(addr, len);
#if defined(__APPLE__) && defined(__aarch64__)
    return zsil_brk_prepare(addr, len);
#else
    (void)addr;
    (void)len;
    return NULL;
#endif
}

void zsil_jit_detach(void) {
#if defined(__APPLE__) && defined(__aarch64__)
    zsil_brk_detach();
#endif
}

#if defined(__APPLE__)
static void zsil_probe_dual_map(void *rx) {
    vm_address_t rw = 0;
    vm_prot_t current = 0, maximum = 0;
    kern_return_t kr = vm_remap(mach_task_self(), &rw, ZSIL_JIT_PAGE_SIZE, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
                                (vm_address_t)(uintptr_t)rx, FALSE, &current, &maximum, VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS) {
        jit_log(2, "dual map probe: vm_remap=%d", kr);
        return;
    }
    kr = vm_protect(mach_task_self(), rw, ZSIL_JIT_PAGE_SIZE, FALSE, VM_PROT_READ | VM_PROT_WRITE);
    int rwProt = 0, rwMax = 0, rxProt = 0, rxMax = 0;
    zsil_page_protection((void *)(uintptr_t)rw, &rwProt, &rwMax);
    zsil_page_protection(rx, &rxProt, &rxMax);
    jit_log(1, "dual map probe: rx=%p prot=%d rw=%p prot=%d vm_protect=%d", rx, rxProt, (void *)(uintptr_t)rw, rwProt, kr);
    if (kr == KERN_SUCCESS && (rwProt & VM_PROT_WRITE) && (rxProt & VM_PROT_EXECUTE)) {
        volatile uint32_t *code = (volatile uint32_t *)(uintptr_t)rw;
        code[0] = 0x52800540u;
        code[1] = 0xd65f03c0u;
        sys_icache_invalidate(rx, 2 * sizeof(uint32_t));
        int (*probe)(void) = (int (*)(void))rx;
        jit_log(1, "dual map probe: executed, returned %d", probe());
    }
    vm_deallocate(mach_task_self(), rw, ZSIL_JIT_PAGE_SIZE);
}
#endif

int zsil_jit_acquire(void) {
    if (gAcquired) return 1;
    gError[0] = 0;
    zsil_jit_install_trap_handler();
    if (!zsil_jit_is_debugged()) {
        jit_set_error("JIT is not enabled: CS_DEBUGGED is not set (no debugger attached)");
        return 0;
    }
#if defined(__APPLE__)
    zsil_init_mmap_hook();
    void *page = mmap(NULL, ZSIL_JIT_PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page != MAP_FAILED) {
        memset(page, 0, ZSIL_JIT_PAGE_SIZE);
        int prot = 0, maxProt = 0;
        zsil_page_protection(page, &prot, &maxProt);
        if (zsil_page_is_executable(page)) {
            gProbePage = page;
            gPreparedPage = page;
            gAcquired = 1;
            jit_log(1, "JIT acquired via direct RWX mapping (%p, prot=%d max=%d)", page, prot, maxProt);
            return 1;
        }
        munmap(page, ZSIL_JIT_PAGE_SIZE);
    }
    void *allocated = zsil_debugger_alloc(ZSIL_JIT_PAGE_SIZE);
    int aprot = 0, amax = 0;
    if (allocated) zsil_page_protection(allocated, &aprot, &amax);
    if (allocated && zsil_page_is_executable(allocated)) {
        gProbePage = allocated;
        gPreparedPage = allocated;
        gAcquired = 1;
        jit_log(1, "JIT acquired via debugger allocation (%p, prot=%d max=%d)", allocated, aprot, amax);
        zsil_probe_dual_map(allocated);
        return 1;
    }
    jit_set_error(allocated
        ? "JIT is not enabled: the debugger allocated %p but it is not executable (prot=%d max=%d)"
        : "JIT is not enabled: the debugger did not allocate executable memory",
        allocated, aprot, amax);
    return 0;
#else
    void *page = calloc(1, ZSIL_JIT_PAGE_SIZE);
    if (!page) {
        jit_set_error("JIT is not enabled: could not reserve a probe page");
        return 0;
    }
    memset(page, 0, ZSIL_JIT_PAGE_SIZE);
    void *prepared = zsil_jit_prepare_region(page, ZSIL_JIT_PAGE_SIZE);
    if (!prepared) {
        free(page);
        jit_set_error("JIT is not enabled: the debugger did not grant executable memory");
        return 0;
    }
    gProbePage = page;
    gPreparedPage = prepared;
    gAcquired = 1;
    jit_log(1, "JIT acquired (probe %p, executable %p)", page, prepared);
    return 1;
#endif
}

int zsil_jit_is_acquired(void) {
    return gAcquired;
}

const char *zsil_jit_last_error(void) {
    return gError;
}

void *zsil_jit_probe_address(void) {
    return gPreparedPage;
}

void zsil_jit_reset(void) {
    if (gProbePage) {
#if defined(__APPLE__)
        munmap(gProbePage, ZSIL_JIT_PAGE_SIZE);
#else
        free(gProbePage);
#endif
    }
    gProbePage = NULL;
    gPreparedPage = NULL;
    gAcquired = 0;
    gError[0] = 0;
}
