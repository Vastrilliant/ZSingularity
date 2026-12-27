#ifndef ZSIL_MONO_HOST_H
#define ZSIL_MONO_HOST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ZSIL_MONO_OK = 0,
    ZSIL_MONO_ERR_ARG = 1,
    ZSIL_MONO_ERR_NOT_STARTED = 2,
    ZSIL_MONO_ERR_LOAD = 3,
    ZSIL_MONO_ERR_TYPE = 4,
    ZSIL_MONO_ERR_METHOD = 5,
    ZSIL_MONO_ERR_THROWN = 6,
    ZSIL_MONO_ERR_MEMORY = 7,
} ZsilMonoStatus;

typedef void (*ZsilMonoLogFn)(int level, const char *message);

typedef struct ZsilMonoEntry {
    const char *namespaze;
    const char *typeName;
    const char *methodName;
    int hasThis;
} ZsilMonoEntry;

void zsil_mono_set_logger(ZsilMonoLogFn fn);
void zsil_mono_log_message(const char *message);
int zsil_mono_start(const char *assembliesDir);
int zsil_mono_is_started(void);
void *zsil_mono_attach_thread(void);
void zsil_mono_detach_thread(void *thread);
const char *zsil_mono_version(void);
const char *zsil_mono_last_error(void);
void *zsil_mono_load_assembly(const char *path);
const char *zsil_mono_assembly_name(void *assembly);
void *zsil_mono_find_assembly(const char *name);
int zsil_mono_has_loaded_assembly(const char *name);
int zsil_mono_find_entries(void *assembly, ZsilMonoEntry **outEntries, int *outCount);
void zsil_mono_free_entries(ZsilMonoEntry *entries);
int zsil_mono_invoke_entry(void *assembly, const ZsilMonoEntry *entry);
int zsil_mono_invoke_named(void *assembly, const char *namespaze, const char *typeName, const char *methodName);
int zsil_mono_invoke_named_int(void *assembly, const char *namespaze, const char *typeName, const char *methodName, int32_t *outResult);
int zsil_mono_has_type(void *assembly, const char *namespaze, const char *typeName);
int zsil_mono_class_descends_from(void *assembly, const char *namespaze, const char *typeName, const char *baseName);
void zsil_mono_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
