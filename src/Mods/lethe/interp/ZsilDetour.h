#ifndef ZSIL_DETOUR_H
#define ZSIL_DETOUR_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZSIL_DETOUR_MAX_OVERWRITE 4

typedef void (*ZsilDetourLogFn)(int level, const char *message);

void zsil_detour_set_logger(ZsilDetourLogFn fn);
int zsil_detour_prepare(void *target, void *replacement, void **outTrampoline);
int zsil_detour_apply(void *target);
int zsil_detour_remove(void *target);
int zsil_detour_create(void *target, void *replacement, void **outTrampoline);
int zsil_detour_count(void);
int zsil_detour_prepatch(const char *manifestPath);

#ifdef __cplusplus
}
#endif

#endif
