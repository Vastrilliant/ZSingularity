#include "ZsilJit.h"
#include "ZsilWx.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <dlfcn.h>
#include <errno.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/vm_region.h>
#include <pthread.h>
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
static unsigned long gHandledFaults;
static unsigned long gUnhandledFaults;
static uint32_t gUnhandledInsn;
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

#define ZSIL_WX_MAX_REGIONS 8192

typedef struct {
    uintptr_t rx;
    uintptr_t rw;
    size_t size;
} ZsilWxRegion;

static ZsilWxRegion gRegions[ZSIL_WX_MAX_REGIONS];
static unsigned gRegionCount;
static pthread_mutex_t gRegionLock = PTHREAD_MUTEX_INITIALIZER;
static int (*gRealSigaction)(int, const struct sigaction *, struct sigaction *);
static struct sigaction gChainedBus;
static struct sigaction gChainedSegv;
static int gFaultHandlersInstalled;

static void *zsil_wx_alias(uint64_t address, size_t length) {
    unsigned count = __atomic_load_n(&gRegionCount, __ATOMIC_ACQUIRE);
    while (count--) {
        const ZsilWxRegion *r = &gRegions[count];
        if (address >= r->rx && address - r->rx < r->size && length <= r->size - (address - r->rx)) {
            return (void *)(r->rw + (uintptr_t)(address - r->rx));
        }
    }
    return NULL;
}

static int zsil_wx_register(void *rx, size_t size) {
    vm_address_t rw = 0;
    vm_prot_t current = 0, maximum = 0;
    kern_return_t kr = vm_remap(mach_task_self(), &rw, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
                                (vm_address_t)(uintptr_t)rx, FALSE, &current, &maximum, VM_INHERIT_NONE);
    if (kr == KERN_SUCCESS) kr = vm_protect(mach_task_self(), rw, size, FALSE, VM_PROT_READ | VM_PROT_WRITE);
    if (kr != KERN_SUCCESS) {
        jit_log(2, "could not create a writable alias for %p: %d", rx, kr);
        if (rw) vm_deallocate(mach_task_self(), rw, size);
        return 0;
    }
    pthread_mutex_lock(&gRegionLock);
    unsigned index = gRegionCount;
    int ok = index < ZSIL_WX_MAX_REGIONS;
    if (ok) {
        gRegions[index].rx = (uintptr_t)rx;
        gRegions[index].rw = (uintptr_t)rw;
        gRegions[index].size = size;
        __atomic_store_n(&gRegionCount, index + 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&gRegionLock);
    if (!ok) {
        jit_log(2, "JIT alias table is full");
        vm_deallocate(mach_task_self(), rw, size);
    }
    return ok;
}

#define ZSIL_MIRROR_MAX 256

typedef struct {
    uintptr_t start;
    size_t size;
    uint8_t *copy;
} ZsilMirror;

static ZsilMirror gMirrors[ZSIL_MIRROR_MAX];
static unsigned gMirrorCount;
static pthread_mutex_t gMirrorLock = PTHREAD_MUTEX_INITIALIZER;

static void *zsil_pool_alloc(size_t length);

void zsil_jit_mirror_exec(const void *address, size_t length) {
    uintptr_t mask = ZSIL_JIT_PAGE_SIZE - 1;
    uintptr_t start = (uintptr_t)address & ~mask;
    size_t size = (((uintptr_t)address + length + mask) & ~mask) - start;
    if (!size) return;
    pthread_mutex_lock(&gMirrorLock);
    unsigned i = 0;
    while (i < gMirrorCount && !(start >= gMirrors[i].start && start + size <= gMirrors[i].start + gMirrors[i].size)) i++;
    if (i == gMirrorCount) {
        if (gMirrorCount < ZSIL_MIRROR_MAX) {
            gMirrors[i].start = start;
            gMirrors[i].size = size;
            gMirrors[i].copy = NULL;
            gMirrorCount++;
        } else {
            jit_log(2, "executable mirror table is full");
        }
    }
    pthread_mutex_unlock(&gMirrorLock);
}

static uint64_t zsil_mirror_redirect(uint64_t pc) {
    uint64_t redirected = 0;
    pthread_mutex_lock(&gMirrorLock);
    unsigned i = gMirrorCount;
    while (i--) {
        ZsilMirror *m = &gMirrors[i];
        if (pc < m->start || pc - m->start >= m->size) continue;
        if (!m->copy) m->copy = (uint8_t *)zsil_pool_alloc(m->size);
        if (!m->copy) break;
        void *writable = zsil_wx_alias((uint64_t)(uintptr_t)m->copy, m->size);
        if (!writable) break;
        memcpy(writable, (const void *)m->start, m->size);
        sys_icache_invalidate(m->copy, m->size);
        redirected = (uint64_t)(uintptr_t)m->copy + (pc - m->start);
        break;
    }
    pthread_mutex_unlock(&gMirrorLock);
    return redirected;
}

static int zsil_wx_handle(arm_thread_state64_t *ss, const arm_neon_state64_t *ns, uint64_t far) {
    uint64_t pc = ss->__pc;
    if (pc & 3) return 0;
    if (pc == far) {
        uint64_t target = zsil_mirror_redirect(pc);
        if (!target) return 0;
        ss->__pc = target;
        return 1;
    }
    if (!zsil_wx_alias(far, 1)) return 0;
    ZsilWxCpu cpu;
    for (int i = 0; i < 29; i++) cpu.x[i] = ss->__x[i];
    cpu.x[29] = ss->__fp;
    cpu.x[30] = ss->__lr;
    cpu.sp = ss->__sp;
    memcpy(cpu.v, ns->__v, sizeof(cpu.v));
    if (!zsil_wx_emulate(*(const uint32_t *)(uintptr_t)pc, &cpu, zsil_wx_alias)) {
        gUnhandledInsn = *(const uint32_t *)(uintptr_t)pc;
        return 0;
    }
    for (int i = 0; i < 29; i++) ss->__x[i] = cpu.x[i];
    ss->__fp = cpu.x[29];
    ss->__lr = cpu.x[30];
    ss->__sp = cpu.sp;
    ss->__pc = pc + 4;
    return 1;
}

#pragma pack(push, 4)
typedef struct {
    mach_msg_header_t header;
    mach_msg_body_t body;
    mach_msg_port_descriptor_t thread;
    mach_msg_port_descriptor_t task;
    NDR_record_t ndr;
    exception_type_t exception;
    mach_msg_type_number_t codeCount;
    int64_t code[2];
    uint8_t trailer[128];
} ZsilExcRequest;

typedef struct {
    mach_msg_header_t header;
    NDR_record_t ndr;
    kern_return_t result;
} ZsilExcReply;
#pragma pack(pop)

static mach_port_t gExceptionPort;

static void zsil_wx_report(const char *route, uint64_t pc, uint64_t far) {
    static unsigned reports;
    if (__atomic_fetch_add(&reports, 1, __ATOMIC_RELAXED) >= 32) return;
    uint32_t insn = 0;
    vm_size_t read = 0;
    if (vm_read_overwrite(mach_task_self(), (vm_address_t)pc, sizeof(insn), (vm_address_t)(uintptr_t)&insn,
                          &read) != KERN_SUCCESS) insn = 0;
    Dl_info image;
    memset(&image, 0, sizeof(image));
    const char *name = "no image";
    uint64_t offset = pc;
    if (dladdr((const void *)(uintptr_t)pc, &image) && image.dli_fname) {
        const char *slash = strrchr(image.dli_fname, '/');
        name = slash ? slash + 1 : image.dli_fname;
        offset = pc - (uint64_t)(uintptr_t)image.dli_fbase;
    }
    jit_log(2, "unresolved fault (%s): insn 0x%08x at %s+0x%llx, target 0x%llx, in pool %d", route, insn, name,
            (unsigned long long)offset, (unsigned long long)far, zsil_wx_alias(far, 1) != NULL);
}

static int zsil_wx_handle_thread(thread_act_t thread) {
    arm_thread_state64_t ss;
    arm_neon_state64_t ns;
    arm_exception_state64_t es;
    mach_msg_type_number_t ssCount = ARM_THREAD_STATE64_COUNT;
    mach_msg_type_number_t nsCount = ARM_NEON_STATE64_COUNT;
    mach_msg_type_number_t esCount = ARM_EXCEPTION_STATE64_COUNT;
    if (thread_get_state(thread, ARM_THREAD_STATE64, (thread_state_t)&ss, &ssCount) != KERN_SUCCESS) return 0;
    if (thread_get_state(thread, ARM_NEON_STATE64, (thread_state_t)&ns, &nsCount) != KERN_SUCCESS) return 0;
    if (thread_get_state(thread, ARM_EXCEPTION_STATE64, (thread_state_t)&es, &esCount) != KERN_SUCCESS) return 0;
    if (!zsil_wx_handle(&ss, &ns, es.__far)) {
        zsil_wx_report("mach", ss.__pc, es.__far);
        return 0;
    }
    return thread_set_state(thread, ARM_THREAD_STATE64, (thread_state_t)&ss, ssCount) == KERN_SUCCESS;
}

static void *zsil_wx_exception_thread(void *unused) {
    (void)unused;
    for (;;) {
        ZsilExcRequest request;
        memset(&request, 0, sizeof(request));
        if (mach_msg(&request.header, MACH_RCV_MSG, 0, sizeof(request), gExceptionPort,
                     MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL) != MACH_MSG_SUCCESS) continue;
        ZsilExcReply reply;
        memset(&reply, 0, sizeof(reply));
        reply.header.msgh_bits = MACH_MSGH_BITS(MACH_MSGH_BITS_REMOTE(request.header.msgh_bits), 0);
        reply.header.msgh_remote_port = request.header.msgh_remote_port;
        reply.header.msgh_size = sizeof(reply);
        reply.header.msgh_id = request.header.msgh_id + 100;
        reply.ndr = request.ndr;
        reply.result = zsil_wx_handle_thread(request.thread.name) ? KERN_SUCCESS : KERN_FAILURE;
        __atomic_add_fetch(reply.result == KERN_SUCCESS ? &gHandledFaults : &gUnhandledFaults, 1, __ATOMIC_RELAXED);
        mach_port_deallocate(mach_task_self(), request.thread.name);
        mach_port_deallocate(mach_task_self(), request.task.name);
        mach_msg(&reply.header, MACH_SEND_MSG, sizeof(reply), 0, MACH_PORT_NULL,
                 MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
    }
    return NULL;
}

static int zsil_wx_route_faults(void) {
    return task_set_exception_ports(mach_task_self(), EXC_MASK_BAD_ACCESS, gExceptionPort,
                                    (exception_behavior_t)(EXCEPTION_DEFAULT | MACH_EXCEPTION_CODES),
                                    ARM_THREAD_STATE64) == KERN_SUCCESS;
}

static int zsil_wx_claim_exceptions(void) {
    pthread_mutex_lock(&gRegionLock);
    if (!gExceptionPort) {
        mach_port_t port = MACH_PORT_NULL;
        pthread_t thread;
        if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port) == KERN_SUCCESS &&
            mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS) {
            gExceptionPort = port;
            if (pthread_create(&thread, NULL, zsil_wx_exception_thread, NULL) == 0) pthread_detach(thread);
            else gExceptionPort = MACH_PORT_NULL;
        }
    }
    int ok = gExceptionPort != MACH_PORT_NULL && zsil_wx_route_faults();
    pthread_mutex_unlock(&gRegionLock);
    return ok;
}

static void zsil_wx_fault_handler(int sig, siginfo_t *info, void *context) {
    ucontext_t *uc = (ucontext_t *)context;
    if (zsil_wx_handle(&uc->uc_mcontext->__ss, &uc->uc_mcontext->__ns, uc->uc_mcontext->__es.__far)) {
        if (gExceptionPort) zsil_wx_route_faults();
        return;
    }
    zsil_wx_report("signal", uc->uc_mcontext->__ss.__pc, uc->uc_mcontext->__es.__far);
    struct sigaction *chained = sig == SIGBUS ? &gChainedBus : &gChainedSegv;
    if (chained->sa_flags & SA_SIGINFO) {
        chained->sa_sigaction(sig, info, context);
    } else if (chained->sa_handler == SIG_DFL) {
        gRealSigaction(sig, chained, NULL);
    } else if (chained->sa_handler != SIG_IGN) {
        chained->sa_handler(sig);
    }
}

int sigaction(int sig, const struct sigaction *act, struct sigaction *old) {
    if (!gRealSigaction) {
        gRealSigaction = (int (*)(int, const struct sigaction *, struct sigaction *))dlsym(RTLD_NEXT, "sigaction");
        if (!gRealSigaction) return -1;
    }
    if (!gFaultHandlersInstalled || (sig != SIGBUS && sig != SIGSEGV)) return gRealSigaction(sig, act, old);
    struct sigaction *chained = sig == SIGBUS ? &gChainedBus : &gChainedSegv;
    struct sigaction previous = *chained;
    if (act) *chained = *act;
    if (old) *old = previous;
    return 0;
}

static int zsil_wx_install_handlers(void) {
    if (gFaultHandlersInstalled) return zsil_wx_claim_exceptions();
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sa.sa_sigaction = zsil_wx_fault_handler;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGBUS, &sa, &gChainedBus) != 0) return 0;
    if (sigaction(SIGSEGV, &sa, &gChainedSegv) != 0) return 0;
    gFaultHandlersInstalled = 1;
    jit_log(1, "fault diagnostics active");
    return zsil_wx_claim_exceptions();
}

static void zsil_init_mmap_hook(void) {
    if (gRealMmap) return;
    zsil_init_image_range();
    gRealMmap = (void *(*)(void *, size_t, int, int, int, off_t))dlsym(RTLD_NEXT, "mmap");
}

#define ZSIL_JIT_POOL_SIZE (512u * 1024u * 1024u)

static uintptr_t gPool;
static size_t gPoolSize;
static size_t gPoolUsed;

static void *zsil_pool_alloc(size_t length) {
    size_t offset = __atomic_fetch_add(&gPoolUsed, length, __ATOMIC_RELAXED);
    if (offset > gPoolSize || length > gPoolSize - offset) return NULL;
    return (void *)(gPool + offset);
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
    int resultProt = 0;
    if (zsil_page_protection(result, &resultProt, NULL) &&
        (resultProt & (VM_PROT_WRITE | VM_PROT_EXECUTE)) == (VM_PROT_WRITE | VM_PROT_EXECUTE)) return result;
    tInMmapHook = 1;
    size_t arenaSize = (length + ZSIL_JIT_PAGE_SIZE - 1) & ~(size_t)(ZSIL_JIT_PAGE_SIZE - 1);
    if (arenaSize == 0) arenaSize = ZSIL_JIT_PAGE_SIZE;
    munmap(result, length);
    void *arena = gPool ? zsil_pool_alloc(arenaSize) : NULL;
    if (arena && zsil_wx_install_handlers()) {
        gBlessedRegions++;
        if (gBlessedRegions <= 20 || (gBlessedRegions % 100) == 0) {
            jit_log(1, "JIT arena %p (%zu bytes) taken from the pool, %zu used", arena, arenaSize, gPoolUsed);
        }
        tInMmapHook = 0;
        return arena;
    }
    jit_log(2, "no executable arena for a %zu byte mapping (%zu of %zu used)", length, gPoolUsed, gPoolSize);
    tInMmapHook = 0;
    errno = ENOMEM;
    return MAP_FAILED;
}

#endif

int zsil_jit_owns_range(const void *address, size_t length) {
#if defined(__APPLE__)
    uintptr_t start = (uintptr_t)address;
    if (!gPool || start >= gPool + gPoolSize) return 0;
    return start >= gPool || length > gPool - start;
#else
    (void)address;
    (void)length;
    return 0;
#endif
}

#if defined(__APPLE__)
#define ZSIL_SHADOW_MAX 512

typedef struct {
    uintptr_t page;
    uint8_t *writable;
} ZsilShadow;

static ZsilShadow gShadows[ZSIL_SHADOW_MAX];
static unsigned gShadowCount;
static pthread_mutex_t gShadowLock = PTHREAD_MUTEX_INITIALIZER;

static uint8_t *zsil_shadow_page(uintptr_t page) {
    for (unsigned i = 0; i < gShadowCount; i++) {
        if (gShadows[i].page == page) return gShadows[i].writable;
    }
    if (gShadowCount >= ZSIL_SHADOW_MAX) {
        jit_log(2, "shadow page table is full");
        return NULL;
    }
    void *writable = NULL;
    uint8_t *copy = (uint8_t *)zsil_jit_code_page(&writable);
    if (!copy) {
        jit_log(2, "no pool page left to shadow %p", (void *)page);
        return NULL;
    }
    memcpy(writable, (const void *)page, ZSIL_JIT_PAGE_SIZE);
    sys_icache_invalidate(copy, ZSIL_JIT_PAGE_SIZE);

    vm_address_t backup = 0;
    vm_prot_t current = 0, maximum = 0;
    kern_return_t kr = vm_remap(mach_task_self(), &backup, ZSIL_JIT_PAGE_SIZE, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
                                (vm_address_t)page, FALSE, &current, &maximum, VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS) {
        jit_log(2, "could not back up code page %p: %d", (void *)page, kr);
        return NULL;
    }
    vm_address_t destination = (vm_address_t)page;
    jit_log(1, "shadowing code page %p with pool page %p", (void *)page, copy);
    kr = vm_remap(mach_task_self(), &destination, ZSIL_JIT_PAGE_SIZE, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
                  mach_task_self(), (vm_address_t)(uintptr_t)copy, FALSE, &current, &maximum, VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS || !(current & VM_PROT_EXECUTE)) {
        jit_log(2, "could not shadow code page %p: kr=%d protection=%d", (void *)page, kr, current);
        if (kr == KERN_SUCCESS) {
            destination = (vm_address_t)page;
            vm_remap(mach_task_self(), &destination, ZSIL_JIT_PAGE_SIZE, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
                     mach_task_self(), backup, FALSE, &current, &maximum, VM_INHERIT_NONE);
        }
        vm_deallocate(mach_task_self(), backup, ZSIL_JIT_PAGE_SIZE);
        return NULL;
    }
    vm_deallocate(mach_task_self(), backup, ZSIL_JIT_PAGE_SIZE);
    gShadows[gShadowCount].page = page;
    gShadows[gShadowCount].writable = (uint8_t *)writable;
    gShadowCount++;
    return (uint8_t *)writable;
}
#endif

void *zsil_jit_code_page(void **writable) {
#if defined(__APPLE__)
    void *page = gPool ? zsil_pool_alloc(ZSIL_JIT_PAGE_SIZE) : NULL;
    if (!page) return NULL;
    *writable = zsil_wx_alias((uint64_t)(uintptr_t)page, ZSIL_JIT_PAGE_SIZE);
    return *writable ? page : NULL;
#else
    (void)writable;
    return NULL;
#endif
}

int zsil_jit_write_code(void *target, const void *bytes, size_t length) {
#if defined(__APPLE__)
    uintptr_t address = (uintptr_t)target;
    const uint8_t *source = (const uint8_t *)bytes;
    size_t done = 0;
    int ok = 1;
    pthread_mutex_lock(&gShadowLock);
    while (ok && done < length) {
        uintptr_t page = (address + done) & ~(uintptr_t)(ZSIL_JIT_PAGE_SIZE - 1);
        size_t offset = address + done - page;
        size_t chunk = ZSIL_JIT_PAGE_SIZE - offset;
        if (chunk > length - done) chunk = length - done;
        uint8_t *writable = zsil_shadow_page(page);
        if (writable) {
            memcpy(writable + offset, source + done, chunk);
            sys_icache_invalidate((void *)(address + done), chunk);
            done += chunk;
        } else {
            ok = 0;
        }
    }
    pthread_mutex_unlock(&gShadowLock);
    return ok;
#else
    (void)target;
    (void)bytes;
    (void)length;
    return 0;
#endif
}

int zsil_jit_uses_pool(void) {
#if defined(__APPLE__)
    return gPool != 0;
#else
    return 0;
#endif
}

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
#define ZSIL_JIT_SCRIPT_MAGIC 0x5a534a31ull
#define ZSIL_JIT_SCRIPT_BATCH_MAGIC 0x5a534a32ull

static int gScriptCanPatch;
static int gScriptCanBatch;
static int gDebuggerHeld;
static uint64_t (*gPatchedProbe)(int);

__attribute__((noinline))
static void *zsil_brk_prepare(void *addr, size_t len) {
    register void *x0 __asm__("x0") = addr;
    register uint64_t x1 __asm__("x1") = len;
    __asm__ volatile(
        "mov x16, #1\n"
        "brk #0xf00d\n"
        : "+r"(x0), "+r"(x1)
        :
        : "x16", "memory");
    if (x1 == ZSIL_JIT_SCRIPT_MAGIC || x1 == ZSIL_JIT_SCRIPT_BATCH_MAGIC) gScriptCanPatch = 1;
    if (x1 == ZSIL_JIT_SCRIPT_BATCH_MAGIC) gScriptCanBatch = 1;
    return x0;
}

__attribute__((noinline))
static uint64_t zsil_brk_patch(void *target, const void *bytes, size_t length) {
    register uint64_t x0 __asm__("x0") = (uint64_t)(uintptr_t)target;
    register const void *x1 __asm__("x1") = bytes;
    register size_t x2 __asm__("x2") = length;
    __asm__ volatile(
        "mov x16, #90\n"
        "brk #0xf00d\n"
        : "+r"(x0)
        : "r"(x1), "r"(x2)
        : "x16", "memory");
    return x0;
}

__attribute__((noinline))
static uint64_t zsil_brk_patch_batch(const ZsilJitPatch *patches, size_t count) {
    register uint64_t x0 __asm__("x0") = (uint64_t)(uintptr_t)patches;
    register size_t x1 __asm__("x1") = count;
    __asm__ volatile(
        "mov x16, #91\n"
        "brk #0xf00d\n"
        : "+r"(x0)
        : "r"(x1)
        : "x16", "memory");
    return x0;
}

typedef uint64_t (*ZsilProbeFn)(int stat);

static ZsilProbeFn zsil_patch_probe(void) {
    if (!gScriptCanPatch) return NULL;
    ZsilProbeFn probe = (ZsilProbeFn)dlsym(RTLD_DEFAULT, "il2cpp_stats_get_value");
    if (!probe) {
        jit_log(2, "patch probe: il2cpp_stats_get_value not found");
        return NULL;
    }
    static const uint32_t code[2] = { 0xD2800540u, 0xD65F03C0u };
    jit_log(1, "patch probe: %p returns %llu before patching", (void *)probe, (unsigned long long)probe(99));
    if (!zsil_brk_patch((void *)probe, code, sizeof(code))) {
        jit_log(2, "patch probe: the debugger refused the write");
        return NULL;
    }
    sys_icache_invalidate((void *)probe, sizeof(code));
    jit_log(1, "patch probe: written, calling while attached");
    jit_log(1, "patch probe: attached call returned %llu (expected 42)", (unsigned long long)probe(99));
    return probe;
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

#if defined(__APPLE__)
static int zsil_prepare_pool(void) {
    size_t size = ZSIL_JIT_POOL_SIZE;
    void *pool = zsil_debugger_alloc(size);
    if (!pool) {
        size /= 2;
        pool = zsil_debugger_alloc(size);
    }
    if (!pool) {
        jit_set_error("JIT is not enabled: the debugger did not allocate executable memory");
        return 0;
    }
    if (!zsil_page_is_executable(pool) || !zsil_wx_register(pool, size)) {
        jit_set_error("JIT is not usable: the debugger memory at %p could not be mapped", pool);
        return 0;
    }
    jit_log(1, "prepared a %zu MB JIT pool at %p, detaching the debugger", size >> 20, pool);
#if defined(__aarch64__)
    gPatchedProbe = zsil_patch_probe();
    gDebuggerHeld = 1;
#endif
    if (!zsil_wx_install_handlers()) {
        jit_set_error("JIT is not usable: could not install the write fault handlers");
        return 0;
    }
    memset(zsil_wx_alias((uint64_t)(uintptr_t)pool, size), 0, size);
    volatile uint32_t *code = (volatile uint32_t *)pool;
    code[0] = 0x52800540u;
    code[1] = 0xd65f03c0u;
    sys_icache_invalidate(pool, 2 * sizeof(uint32_t));
    int (*probe)(void) = (int (*)(void))pool;
    int value = probe();
    jit_log(1, "write-through probe returned %d, debugger attached: %d", value, zsil_jit_is_traced());
    if (value != 42) {
        jit_set_error("JIT is not usable: could not write and execute through the alias of %p", pool);
        return 0;
    }
    gPool = (uintptr_t)pool;
    gPoolSize = size;
    gPoolUsed = ZSIL_JIT_PAGE_SIZE;
    gPreparedPage = pool;
    return 1;
}
#endif

int zsil_jit_can_patch(void) {
#if defined(__APPLE__) && defined(__aarch64__)
    return gDebuggerHeld && gScriptCanPatch;
#else
    return 0;
#endif
}

int zsil_jit_patch_code(void *target, const void *bytes, size_t length) {
#if defined(__APPLE__) && defined(__aarch64__)
    if (!zsil_jit_can_patch() || !zsil_brk_patch(target, bytes, length)) return 0;
    sys_icache_invalidate(target, length);
    return 1;
#else
    (void)target;
    (void)bytes;
    (void)length;
    return 0;
#endif
}

size_t zsil_jit_patch_batch(const ZsilJitPatch *patches, size_t count) {
#if defined(__APPLE__) && defined(__aarch64__)
    if (!zsil_jit_can_patch() || !count) return 0;
    size_t done = 0;
    if (gScriptCanBatch) {
        done = (size_t)zsil_brk_patch_batch(patches, count);
        if (done > count) done = 0;
    } else {
        while (done < count && zsil_brk_patch((void *)(uintptr_t)patches[done].target, patches[done].bytes,
                                              patches[done].length)) done++;
    }
    for (size_t i = 0; i < done; i++) {
        sys_icache_invalidate((void *)(uintptr_t)patches[i].target, patches[i].length);
    }
    return done;
#else
    (void)patches;
    (void)count;
    return 0;
#endif
}

void zsil_jit_detach(void) {
#if defined(__APPLE__) && defined(__aarch64__)
    if (!gDebuggerHeld) return;
    gDebuggerHeld = 0;
    zsil_brk_detach();
    for (int i = 0; i < 200 && zsil_jit_is_traced(); i++) usleep(10000);
    if (!zsil_wx_claim_exceptions()) jit_log(2, "could not reclaim the write fault port after detaching");
    jit_log(1, "debugger detached, still attached: %d", zsil_jit_is_traced());
    if (gPatchedProbe) {
        jit_log(1, "patch probe: late call returned %llu (expected 42)", (unsigned long long)gPatchedProbe(99));
    }
#endif
}

int zsil_jit_acquire(void) {
    if (gAcquired) return 1;
    gError[0] = 0;
    if (!zsil_jit_is_debugged()) {
        jit_set_error("JIT is not enabled: CS_DEBUGGED is not set (no debugger attached)");
        return 0;
    }
    zsil_jit_install_trap_handler();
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
    if (!zsil_jit_is_traced()) {
        jit_set_error("JIT is not usable: no executable mapping and no debugger is attached to provide one");
        return 0;
    }
    if (!zsil_prepare_pool()) return 0;
    gAcquired = 1;
    return 1;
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

void zsil_jit_fault_stats(unsigned long *handled, unsigned long *unhandled, uint32_t *insn) {
    *handled = __atomic_load_n(&gHandledFaults, __ATOMIC_RELAXED);
    *unhandled = __atomic_load_n(&gUnhandledFaults, __ATOMIC_RELAXED);
    *insn = gUnhandledInsn;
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
