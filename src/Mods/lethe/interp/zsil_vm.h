#ifndef ZSIL_VM_H
#define ZSIL_VM_H

#include "zsil_meta.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZsilVm ZsilVm;
typedef struct ZsilAssembly ZsilAssembly;
typedef struct ZsilClass ZsilClass;
typedef struct ZsilMethod ZsilMethod;
typedef struct ZsilMethodInst ZsilMethodInst;
typedef struct ZsilField ZsilField;
typedef struct ZsilRtType ZsilRtType;
typedef struct ZsilHost ZsilHost;

#define ZSIL_VALUE_INLINE 32

typedef enum {
    ZSIL_V_I4 = 1,
    ZSIL_V_I8,
    ZSIL_V_R4,
    ZSIL_V_R8,
    ZSIL_V_OBJ,
    ZSIL_V_HOST,
    ZSIL_V_BYREF,
    ZSIL_V_VT,
    ZSIL_V_FNPTR,
    ZSIL_V_TYPEHANDLE,
} ZsilValueKind;

typedef struct ZsilValue {
    uint8_t kind;
    uint8_t reserved[3];
    uint32_t size;
    union {
        int64_t i;
        double d;
        float f;
        void *p;
    } v;
    void *aux;
    uint8_t inlineData[ZSIL_VALUE_INLINE];
} __attribute__((aligned(16))) ZsilValue;

enum {
    ZSIL_RT_PTR = 0x0F,
    ZSIL_RT_BYREF = 0x10,
    ZSIL_RT_VALUETYPE = 0x11,
    ZSIL_RT_CLASS = 0x12,
    ZSIL_RT_VAR = 0x13,
    ZSIL_RT_ARRAY = 0x14,
    ZSIL_RT_GENERICINST = 0x15,
    ZSIL_RT_FNPTR = 0x1B,
    ZSIL_RT_OBJECT = 0x1C,
    ZSIL_RT_SZARRAY = 0x1D,
    ZSIL_RT_MVAR = 0x1E,
};

typedef struct {
    const char *assembly;
    const char *namespaze;
    const char *name;
    void *enclosingHostClass;
} ZsilHostTypeName;

typedef struct {
    int hasThis;
    int paramCount;
    int genericArity;
    uint8_t returnEt;
    void *returnHostClass;
    struct {
        uint8_t et;
        uint8_t byref;
        void *hostClass;
    } params[24];
} ZsilHostSig;

typedef struct ZsilHostMethodInfo {
    int hasThis;
    int paramCount;
    uint8_t returnEt;
    struct {
        uint8_t et;
        uint8_t byref;
        const char *name;
    } params[24];
} ZsilHostMethodInfo;

struct ZsilHost {
    void *user;
    void (*log)(void *user, int level, const char *message);
    ZsilStatus (*resolve_type)(void *user, const ZsilHostTypeName *name, void **outHandle);
    ZsilStatus (*inflate_type)(void *user, void *genericDefHandle, void **argHandles, int argCount, void **outHandle);
    ZsilStatus (*resolve_array_class)(void *user, void *elementHandle, int rank, void **outHandle);
    ZsilStatus (*host_class_info)(void *user, void *classHandle, int *isValueType, int *isEnum, int *isInterface, uint32_t *valueSize, void **parentHandle);
    int (*class_is_assignable)(void *user, void *sourceHandle, void *targetHandle);
    ZsilStatus (*resolve_field)(void *user, void *classHandle, const char *name, void **outHandle);
    int (*field_is_static)(void *user, void *fieldHandle);
    ZsilStatus (*field_get)(void *user, void *fieldHandle, void *obj, const void *vtData, ZsilValue *out);
    ZsilStatus (*field_set)(void *user, void *fieldHandle, void *obj, void *vtData, const ZsilValue *in);
    ZsilStatus (*field_address)(void *user, void *fieldHandle, void *obj, const void *vtData, void **outAddress);
    ZsilStatus (*resolve_method)(void *user, void *classHandle, const char *name, const ZsilHostSig *sig, void **outHandle);
    ZsilStatus (*inflate_method)(void *user, void *methodHandle, void **argHandles, int argCount, void **outHandle);
    ZsilStatus (*invoke_method)(void *user, void *methodHandle, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilValue *outThrown);
    ZsilStatus (*new_object)(void *user, void *classHandle, ZsilValue *out);
    ZsilStatus (*object_class)(void *user, void *obj, void **outClassHandle);
    ZsilStatus (*box)(void *user, void *classHandle, const void *data, ZsilValue *out);
    ZsilStatus (*unbox)(void *user, void *obj, void **outData);
    ZsilStatus (*type_object)(void *user, void *classHandle, ZsilValue *outType);
    ZsilStatus (*new_array)(void *user, void *arrayClassHandle, uint32_t length, ZsilValue *out);
    ZsilStatus (*array_length)(void *user, const ZsilValue *array, uint32_t *outLength);
    ZsilStatus (*array_element_address)(void *user, const ZsilValue *array, uint32_t index, void **outAddress);
    ZsilStatus (*string_new)(void *user, const uint16_t *chars, uint32_t length, ZsilValue *out);
    uint32_t (*string_length)(void *user, void *obj);
    const uint16_t *(*string_chars)(void *user, void *obj);
    const char *(*class_name)(void *user, void *classHandle);
    ZsilStatus (*find_method)(void *user, void *classHandle, const char *name, int paramCount, void **outHandle);
    ZsilStatus (*describe_method)(void *user, void *methodHandle, ZsilHostMethodInfo *outInfo);
    int (*patch_vtable)(void *user, void *baseClassHandle, void *methodHandle, void *replacement, void **outOriginal);
};

ZsilVm *zsil_vm_create(const ZsilHost *host);
void zsil_vm_destroy(ZsilVm *vm);
void zsil_vm_set_arena(ZsilVm *vm, void *arena);

ZsilStatus zsil_vm_load_assembly(ZsilVm *vm, const char *path, ZsilAssembly **outAssembly);
ZsilStatus zsil_vm_load_memory(ZsilVm *vm, const char *name, const uint8_t *data, size_t size, ZsilAssembly **outAssembly);
ZsilAssembly *zsil_vm_first_assembly(ZsilVm *vm);
ZsilAssembly *zsil_vm_next_assembly(ZsilAssembly *assembly);
const char *zsil_assembly_name(ZsilAssembly *assembly);
uint32_t zsil_assembly_type_count(ZsilAssembly *assembly);
ZsilClass *zsil_assembly_type_at(ZsilAssembly *assembly, uint32_t index);
ZsilStatus zsil_vm_find_type(ZsilAssembly *assembly, const char *namespaze, const char *name, ZsilClass **outClass);
const char *zsil_class_name(ZsilClass *cls);
const char *zsil_class_namespace(ZsilClass *cls);
ZsilClass *zsil_class_parent(ZsilClass *cls);
uint32_t zsil_class_attribute_count(ZsilClass *cls);
bool zsil_class_is_value_type(ZsilClass *cls);

ZsilStatus zsil_class_find_method(ZsilClass *cls, const char *name, int paramCount, ZsilMethod **outMethod);
ZsilStatus zsil_class_get_methods(ZsilClass *cls, ZsilMethod ***outMethods, uint32_t *outCount);
const char *zsil_method_name(ZsilMethod *method);
ZsilClass *zsil_method_declaring_class(ZsilMethod *method);
uint32_t zsil_method_param_count(ZsilMethod *method);

ZsilStatus zsil_vm_new_object(ZsilVm *vm, ZsilClass *cls, ZsilValue *out);
ZsilStatus zsil_vm_invoke(ZsilVm *vm, ZsilMethod *method, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilValue *outThrown);
ZsilStatus zsil_vm_invoke_named(ZsilVm *vm, ZsilClass *cls, const char *name, int paramCount, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilValue *outThrown);
ZsilStatus zsil_vm_set_static_int32(ZsilVm *vm, ZsilClass *cls, const char *name, int32_t value);
ZsilStatus zsil_vm_get_static_int32(ZsilVm *vm, ZsilClass *cls, const char *name, int32_t *outValue);

void *zsil_value_vt_data(const ZsilValue *value);
void *zsil_value_vt_data_mut(ZsilValue *value);
bool zsil_value_is_null(const ZsilValue *value);

ZsilMethodInst *zsil_method_inst_for(ZsilMethod *method, int methodArgCount);
int zsil_method_inst_param_count(ZsilMethodInst *inst);
const char *zsil_method_inst_name(ZsilMethodInst *inst);
bool zsil_method_inst_has_this(ZsilMethodInst *inst);
bool zsil_method_inst_returns_void(ZsilMethodInst *inst);

#ifdef __cplusplus
}
#endif

#endif
