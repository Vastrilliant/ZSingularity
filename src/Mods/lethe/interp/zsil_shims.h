#ifndef ZSIL_SHIMS_H
#define ZSIL_SHIMS_H

#include "zsil_internal.h"

typedef void (*ZsilPlatformLogFn)(int level, const char *message);
typedef const char *(*ZsilPathResolverFn)(const char *property);

typedef struct ZsilPendingHook {
    const char *label;
    const char *typeSpec;
    const char *methodName;
    int argCount;
    void *methodInfo;
    void *function;
} ZsilPendingHook;

void zsil_shims_set_logger(ZsilPlatformLogFn fn);
void zsil_shims_set_path_resolver(ZsilPathResolverFn fn);
void zsil_shims_log(int level, const char *fmt, ...);
int zsil_shim_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilStatus *outStatus);
int zsil_harmony_patch_all(ZsilVm *vm);
int zsil_pending_hook_count(void);
int zsil_pending_hook_at(int index, ZsilPendingHook *out);

#endif
