#ifndef ZSIL_HOOK_H
#define ZSIL_HOOK_H

#include "zsil_internal.h"

#define ZSIL_HOOK_MAX_PARAMS 16
#define ZSIL_HOOK_MAX_PATCHES 8
#define ZSIL_HOOK_STUB_COUNT 256

typedef struct ZsilHookFrame {
    uint64_t x[8];
    uint64_t x8;
    uint64_t pad;
    uint8_t q[8][16];
    uint64_t retX;
    uint64_t pad2;
    uint64_t retQ[2];
} ZsilHookFrame;

typedef struct ZsilHookRecord {
    void *original;
    ZsilVm *vm;
    void *methodInfo;
    const char *targetLabel;
    int paramCount;
    uint8_t returnEt;
    int returnIsFloat;
    int isStatic;
    struct {
        uint8_t et;
        uint8_t byref;
        const char *name;
    } params[ZSIL_HOOK_MAX_PARAMS];
    ZsilMethod *prefixes[ZSIL_HOOK_MAX_PATCHES];
    int prefixCount;
    ZsilMethod *postfixes[ZSIL_HOOK_MAX_PATCHES];
    int postfixCount;
    uint8_t result[16];
    int skipped;
    int slot;
    int callCount;
    int mode;
    int lowStack;
} ZsilHookRecord;

typedef int (*ZsilHookInstallerFn)(const void *method, void *replacement, void **original);

extern void *zsil_hook_records[ZSIL_HOOK_STUB_COUNT];
void zsil_hook_set_installers(ZsilHookInstallerFn siteInstaller, ZsilHookInstallerFn pointerInstaller);
void zsil_hook_set_inline_installer(ZsilHookInstallerFn inlineInstaller);
void zsil_hook_set_inline_enabled(int enabled);
int zsil_a64_relocate_insn(uint32_t in, uint64_t from, uint64_t to, uint32_t *out);
int zsil_a64_build_trampoline(uint8_t *base, void *target, int count);
int zsil_hook_is_patched(void *methodInfo);
int zsil_hook_uses_site(void *methodInfo);
int zsil_hook_add_patches(void *methodInfo, ZsilMethod **prefixes, int prefixCount, ZsilMethod **postfixes, int postfixCount);
int zsil_hook_install(ZsilVm *vm, void *methodInfo, void *klassHandle, const char *targetLabel, ZsilMethod **prefixes, int prefixCount, ZsilMethod **postfixes, int postfixCount);
int zsil_hook_before(ZsilHookRecord *rec, ZsilHookFrame *frame, uint64_t *stackArgs);
void zsil_hook_after(ZsilHookRecord *rec, ZsilHookFrame *frame, uint64_t *stackArgs);
void zsil_hook_report(int *outRecordCount, int *outCallCount);

#endif
