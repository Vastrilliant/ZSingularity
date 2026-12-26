#include "ZsilJit.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/vm_region.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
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

static int zsil_page_is_executable(void *addr) {
    vm_address_t query = (vm_address_t)(uintptr_t)addr;
    vm_size_t size = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    kern_return_t kr = vm_region_64(mach_task_self(), &query, &size, VM_REGION_BASIC_INFO_64,
                                      (vm_region_info_t)&info, &count, &object);
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    if (kr != KERN_SUCCESS) return 0;
    return (info.protection & VM_PROT_EXECUTE) != 0;
}

static void *zsil_direct_rwx_probe(void) {
    void *page = mmap(NULL, ZSIL_JIT_PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) return NULL;
    if (!zsil_page_is_executable(page)) {
        munmap(page, ZSIL_JIT_PAGE_SIZE);
        return NULL;
    }
    return page;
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

int zsil_jit_acquire(void) {
    if (gAcquired) return 1;
    gError[0] = 0;
    zsil_jit_install_trap_handler();
    if (!zsil_jit_is_debugged()) {
        jit_set_error("JIT is not enabled: CS_DEBUGGED is not set (no debugger attached)");
        return 0;
    }
#if defined(__APPLE__)
    void *direct = zsil_direct_rwx_probe();
    if (direct) {
        gProbePage = direct;
        gPreparedPage = direct;
        gAcquired = 1;
        jit_log(1, "JIT acquired via direct RWX mapping (%p)", direct);
        return 1;
    }
    void *page = mmap(NULL, ZSIL_JIT_PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) {
        jit_set_error("JIT is not enabled: could not reserve a probe page");
        return 0;
    }
#else
    void *page = calloc(1, ZSIL_JIT_PAGE_SIZE);
    if (!page) {
        jit_set_error("JIT is not enabled: could not reserve a probe page");
        return 0;
    }
#endif
    memset(page, 0, ZSIL_JIT_PAGE_SIZE);
    void *prepared = zsil_jit_prepare_region(page, ZSIL_JIT_PAGE_SIZE);
#if defined(__APPLE__)
    if (prepared && zsil_page_is_executable(prepared)) {
        gProbePage = page;
        gPreparedPage = prepared;
        gAcquired = 1;
        jit_log(1, "JIT acquired via debugger (probe %p, executable %p)", page, prepared);
        return 1;
    }
    munmap(page, ZSIL_JIT_PAGE_SIZE);
    jit_set_error(prepared ? "JIT is not enabled: the prepared page is not executable"
                            : "JIT is not enabled: the debugger did not grant executable memory");
    return 0;
#else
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
