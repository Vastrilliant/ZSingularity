#ifndef ZSIL_JIT_H
#define ZSIL_JIT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZSIL_JIT_PAGE_SIZE 0x4000u
#define ZSIL_JIT_CS_DEBUGGED 0x10000000u
#define ZSIL_JIT_BRK_IMMEDIATE 0xf00du
#define ZSIL_JIT_BRK_INSN 0xd43e01a0u

typedef int (*ZsilJitDebuggedFn)(void);
typedef void *(*ZsilJitPrepareFn)(void *addr, size_t len);
typedef void (*ZsilJitLogFn)(int level, const char *message);

void zsil_jit_set_logger(ZsilJitLogFn fn);
void zsil_jit_set_hooks(ZsilJitDebuggedFn debugged, ZsilJitPrepareFn prepare);
int zsil_jit_cs_status(uint32_t *flags);
int zsil_jit_is_debugged(void);
int zsil_jit_is_traced(void);
int zsil_jit_owns_range(const void *address, size_t length);
void zsil_jit_mirror_exec(const void *address, size_t length);
int zsil_jit_install_trap_handler(void);
void *zsil_jit_prepare_region(void *addr, size_t len);
int zsil_jit_acquire(void);
int zsil_jit_can_patch(void);
int zsil_jit_patch_code(void *target, const void *bytes, size_t length);
typedef struct {
    uint64_t target;
    uint32_t length;
    uint32_t reserved;
    uint8_t bytes[16];
} ZsilJitPatch;

size_t zsil_jit_patch_batch(const ZsilJitPatch *patches, size_t count);
void zsil_jit_detach(void);
int zsil_jit_is_acquired(void);
int zsil_jit_uses_pool(void);
void *zsil_jit_code_page(void **writable);
int zsil_jit_write_code(void *target, const void *bytes, size_t length);
const char *zsil_jit_last_error(void);
void zsil_jit_fault_stats(unsigned long *handled, unsigned long *unhandled, uint32_t *insn);
void *zsil_jit_probe_address(void);
void zsil_jit_reset(void);

#ifdef __cplusplus
}
#endif

#endif
