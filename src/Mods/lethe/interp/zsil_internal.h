#ifndef ZSIL_INTERNAL_H
#define ZSIL_INTERNAL_H

#include "zsil_vm.h"

typedef struct ZsilType ZsilType;
typedef struct ZsilMethodDef ZsilMethodDef;
typedef struct ZsilFieldDef ZsilFieldDef;
typedef struct ZsilTypeDef ZsilTypeDef;

typedef enum {
    ZSIL_CLASS_INTERPRETED = 0,
    ZSIL_CLASS_HOST,
    ZSIL_CLASS_BUILTIN,
    ZSIL_CLASS_ARRAY,
} ZsilClassKind;

typedef enum {
    ZSIL_BUILTIN_NONE = 0,
    ZSIL_BUILTIN_OBJECT,
    ZSIL_BUILTIN_VALUE_TYPE,
    ZSIL_BUILTIN_ENUM,
    ZSIL_BUILTIN_STRING,
    ZSIL_BUILTIN_ARRAY,
    ZSIL_BUILTIN_DELEGATE,
    ZSIL_BUILTIN_MULTICAST_DELEGATE,
    ZSIL_BUILTIN_TYPE,
    ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE,
    ZSIL_BUILTIN_EXCEPTION,
    ZSIL_BUILTIN_SYSTEM_EXCEPTION,
    ZSIL_BUILTIN_EXCEPTION_CLASS,
    ZSIL_BUILTIN_ATTRIBUTE,
    ZSIL_BUILTIN_BOOLEAN,
    ZSIL_BUILTIN_CHAR,
    ZSIL_BUILTIN_SBYTE,
    ZSIL_BUILTIN_BYTE,
    ZSIL_BUILTIN_INT16,
    ZSIL_BUILTIN_UINT16,
    ZSIL_BUILTIN_INT32,
    ZSIL_BUILTIN_UINT32,
    ZSIL_BUILTIN_INT64,
    ZSIL_BUILTIN_UINT64,
    ZSIL_BUILTIN_SINGLE,
    ZSIL_BUILTIN_DOUBLE,
    ZSIL_BUILTIN_INTPTR,
    ZSIL_BUILTIN_UINTPTR,
    ZSIL_BUILTIN_COUNT
} ZsilBuiltinId;

struct ZsilType {
    uint8_t et;
    uint8_t pad[3];
    uint32_t token;
    ZsilType *elem;
    ZsilType *genericDef;
    ZsilType **args;
    uint32_t argCount;
    uint32_t paramIndex;
    uint32_t rank;
    uint32_t *sizes;
    uint32_t *loBounds;
    uint32_t sizeCount;
};

struct ZsilRtType {
    uint8_t kind;
    uint8_t pad[3];
    ZsilClass *cls;
    ZsilRtType *elem;
    uint32_t paramIndex;
    uint32_t size;
    ZsilClass *boxedClass;
    ZsilRtType *next;
};

typedef struct ZsilEhClause {
    uint32_t flags;
    uint32_t tryOffset;
    uint32_t tryLength;
    uint32_t handlerOffset;
    uint32_t handlerLength;
    uint32_t classToken;
} ZsilEhClause;

struct ZsilMethodDef {
    ZsilAssembly *assembly;
    uint32_t rid;
    uint32_t token;
    ZsilClass *openOwner;
    const char *name;
    uint16_t flags;
    uint16_t implFlags;
    uint32_t rva;
    int parsed;
    int hasThis;
    int genericArity;
    ZsilType *returnType;
    ZsilType **paramTypes;
    int paramCount;
    const char **paramNames;
    int bodyParsed;
    uint8_t *ilCode;
    uint32_t ilSize;
    uint32_t maxStack;
    uint32_t localSigToken;
    ZsilType **localTypes;
    int localCount;
    ZsilEhClause *clauses;
    int clauseCount;
};

struct ZsilFieldDef {
    ZsilAssembly *assembly;
    uint32_t rid;
    uint32_t token;
    ZsilClass *openOwner;
    const char *name;
    uint16_t flags;
    ZsilType *typeRaw;
    int parsed;
};

struct ZsilMethod {
    ZsilVm *vm;
    ZsilClass *owner;
    ZsilMethodDef *def;
    char *name;
    uint16_t flags;
    int hasThis;
    int genericArity;
    int paramCount;
    ZsilType *returnTypeRaw;
    ZsilType **paramTypesRaw;
    ZsilAssembly *sigAssembly;
    int isGenericInst;
    void *hostHandle;
    ZsilClass *hostClass;
    int isHost;
    int isBuiltin;
    ZsilMethod *next;
};

struct ZsilMethodInst {
    ZsilVm *vm;
    ZsilMethod *method;
    ZsilRtType **methodArgs;
    int methodArgCount;
    void *hostHandle;
    int state;
    int hasThis;
    int paramCount;
    ZsilRtType *returnType;
    ZsilRtType **paramTypes;
    ZsilRtType *thisType;
    ZsilMethodInst *next;
};

struct ZsilField {
    ZsilVm *vm;
    ZsilClass *owner;
    ZsilFieldDef *def;
    char *name;
    uint16_t flags;
    int isStatic;
    uint32_t offset;
    uint32_t size;
    ZsilType *typeRaw;
    ZsilRtType *type;
    int resolved;
    void *hostHandle;
    int isHost;
    int isBuiltin;
    ZsilField *next;
};

struct ZsilClass {
    ZsilVm *vm;
    ZsilClassKind kind;
    ZsilBuiltinId builtinId;
    ZsilClass *next;
    ZsilClass *parent;
    int infoState;
    int isValueType;
    int isEnum;
    int isInterface;
    int isArray;
    int isDelegate;
    int isHostArray;
    int arrayRank;
    uint32_t flags;
    uint32_t extendsCoded;
    ZsilAssembly *assembly;
    uint32_t typeDefRid;
    int genericArity;
    ZsilClass *genericDef;
    ZsilRtType **typeArgs;
    int typeArgCount;
    int openGeneric;
    int layoutState;
    int methodsLoaded;
    uint32_t instanceSize;
    ZsilField **fields;
    uint32_t fieldCount;
    ZsilMethod **methods;
    uint32_t methodCount;
    ZsilClass **interfaces;
    uint32_t interfaceCount;
    int interfacesLoaded;
    int cctorState;
    ZsilMethod *cctor;
    uint8_t *staticData;
    uint32_t staticSize;
    void *hostHandle;
    uint32_t hostValueSize;
    ZsilRtType *arrayElem;
    int fullNameReady;
    char *fullName;
    char *typeName;
    char *typeNamespace;
    ZsilType *extendsRaw;
};

typedef struct ZsilArenaBlock {
    struct ZsilArenaBlock *next;
    size_t cap;
    size_t used;
    size_t reserved;
    uint8_t data[];
} ZsilArenaBlock;

struct ZsilVm {
    ZsilHost host;
    int hasHost;
    ZsilArenaBlock *arena;
    void *externalArena;
    ZsilAssembly *assemblies;
    ZsilAssembly *lastAssembly;
    ZsilRtType *rtTypes;
    ZsilClass *classes;
    ZsilClass *builtin[32];
    ZsilMethodInst *insts;
    int depth;
    int maxDepth;
    ZsilValue thrown;
    int hasThrown;
    char error[512];
    uint64_t stepBudget;
    uint64_t steps;
    int64_t builtinNextObject;
    ZsilClass *primBoxed[256];
    ZsilClass *stringClass;
    ZsilClass *objectClass;
    ZsilClass *valueTypeClass;
    ZsilClass *enumClass;
    ZsilClass *arrayClass;
    ZsilClass *delegateClass;
    ZsilClass *multicastDelegateClass;
    ZsilClass *typeClass;
    ZsilClass *exceptionClass;
    struct ZsilShimSlot *shimSlots;
};

typedef struct ZsilShimSlot {
    void *owner;
    ZsilField *field;
    uint8_t *data;
    struct ZsilShimSlot *next;
} ZsilShimSlot;

struct ZsilAssembly {
    ZsilVm *vm;
    ZsilMeta meta;
    char *name;
    ZsilAssembly *next;
    ZsilClass **types;
    uint32_t typeCount;
    ZsilMethodDef **methodDefs;
    uint32_t methodDefCount;
    ZsilFieldDef **fieldDefs;
    uint32_t fieldDefCount;
    uint32_t *methodOwnerTypeDef;
    ZsilClass **typeRefCache;
    uint32_t *nestedParent;
    uint32_t *fieldOwnerTypeDef;
    int nestedLoaded;
};

typedef struct ZsilFnPtr {
    ZsilVm *vm;
    ZsilClass *callerClass;
    ZsilRtType **callerMethodArgs;
    int callerMethodArgCount;
    uint32_t token;
    ZsilMethodInst *inst;
    int isVirtual;
    ZsilClass *constrainedClass;
} ZsilFnPtr;

#define ZSIL_CLASS_INTERFACE_FLAG 0x20
#define ZSIL_CLASS_ABSTRACT_FLAG 0x80
#define ZSIL_CLASS_VALUETYPE_FLAG 0x10

void zsil_set_error(ZsilVm *vm, const char *fmt, ...);
void zsil_log(ZsilVm *vm, int level, const char *fmt, ...);
void *zsil_arena_alloc(ZsilVm *vm, size_t size);
char *zsil_arena_strdup(ZsilVm *vm, const char *text);
char *zsil_arena_strndup(ZsilVm *vm, const char *text, size_t len);

uint16_t zsil_rd16(const uint8_t *p);
uint32_t zsil_rd32(const uint8_t *p);
uint64_t zsil_rd64(const uint8_t *p);
float zsil_rdfloat(const uint8_t *p);
double zsil_rddouble(const uint8_t *p);
void zsil_wr16(uint8_t *p, uint16_t v);
void zsil_wr32(uint8_t *p, uint32_t v);
void zsil_wr64(uint8_t *p, uint64_t v);
void zsil_wrfloat(uint8_t *p, float v);
void zsil_wrdouble(uint8_t *p, double v);

ZsilStatus zsil_parse_type(ZsilVm *vm, ZsilSig *sig, ZsilType **outType);
ZsilStatus zsil_parse_field_sig(ZsilVm *vm, ZsilBlob blob, ZsilType **outType);
ZsilStatus zsil_parse_method_sig(ZsilVm *vm, ZsilBlob blob, ZsilType **outReturn, ZsilType ***outParams, int *outParamCount, int *outHasThis, int *outGenericArity);
ZsilStatus zsil_parse_local_sig(ZsilVm *vm, ZsilBlob blob, ZsilType ***outTypes, int *outCount);

ZsilRtType *zsil_rt_intern(ZsilVm *vm, uint8_t kind, ZsilClass *cls, ZsilRtType *elem, uint32_t paramIndex);
ZsilRtType *zsil_rt_primitive(ZsilVm *vm, uint8_t et);
ZsilRtType *zsil_rt_for_class(ZsilVm *vm, ZsilClass *cls);
ZsilRtType *zsil_rt_byref(ZsilVm *vm, ZsilRtType *target);
ZsilRtType *zsil_rt_szarray(ZsilVm *vm, ZsilRtType *elem);
ZsilRtType *zsil_rt_resolve(ZsilVm *vm, ZsilType *type, ZsilClass *owner, ZsilAssembly *sigAssembly, ZsilRtType **methodArgs, int methodArgCount);
int zsil_type_equal_raw(const ZsilType *a, const ZsilType *b);
ZsilClass *zsil_find_external_class(ZsilVm *vm, const char *assembly, const char *namespaze, const char *name, ZsilStatus *outStatus);
enum {
    ZSIL_CI_RESOLUTIONSCOPE,
    ZSIL_CI_TYPEDEFORREF,
    ZSIL_CI_HASCONSTANT,
    ZSIL_CI_HASCUSTOMATTRIBUTE,
    ZSIL_CI_HASFIELDMARSHAL,
    ZSIL_CI_HASDECLSECURITY,
    ZSIL_CI_HASSEMANTICS,
    ZSIL_CI_METHODDEFORREF,
    ZSIL_CI_MEMBERFORWARDED,
    ZSIL_CI_IMPLEMENTATION,
    ZSIL_CI_CUSTOMATTRIBUTETYPE,
    ZSIL_CI_TYPEORMETHODDEF,
    ZSIL_CI_MEMBERREFPARENT,
};
ZsilStatus zsil_decode_coded(uint32_t value, int coded, uint16_t *outTable, uint32_t *outRid);
ZsilClass *zsil_assembly_open_class(ZsilVm *vm, ZsilAssembly *assembly, uint32_t rid);
ZsilStatus zsil_typedef_row(ZsilVm *vm, ZsilClass *cls, uint32_t *flags, const char **name, const char **ns, uint32_t *extendsCoded, uint32_t *fieldStart, uint32_t *fieldEnd, uint32_t *methodStart, uint32_t *methodEnd);
ZsilStatus zsil_class_resolve_method_token_inst(ZsilVm *vm, ZsilClass *callerClass, ZsilRtType **callerMethodArgs, int callerMethodArgCount, uint32_t token, ZsilMethodInst **outInst);
ZsilStatus zsil_class_load_interfaces(ZsilVm *vm, ZsilClass *cls);
ZsilClass *zsil_canonical_class(ZsilVm *vm, ZsilBuiltinId id, const char *namespaze, const char *name);
int zsil_rt_is_ref(const ZsilRtType *rt);
int zsil_rt_is_host_value(const ZsilVm *vm, const ZsilRtType *rt);
int zsil_rt_value_kind(const ZsilVm *vm, const ZsilRtType *rt);
ZsilClass *zsil_rt_boxed_class(ZsilVm *vm, ZsilRtType *rt);
ZsilClass *zsil_rt_host_class_for_arg(ZsilVm *vm, ZsilRtType *rt, void **outHandle);
uint32_t zsil_rt_storage_size(ZsilRtType *rt);
uint8_t zsil_builtin_prim_et(ZsilBuiltinId id);
int zsil_rt_is_void(const ZsilRtType *rt);

ZsilClass *zsil_intern_host_class(ZsilVm *vm, void *hostHandle);
ZsilClass *zsil_builtin_class(ZsilVm *vm, ZsilBuiltinId id);
ZsilStatus zsil_class_ensure_info(ZsilVm *vm, ZsilClass *cls);
ZsilClass *zsil_resolve_typeref(ZsilVm *vm, ZsilAssembly *assembly, uint32_t rid);
ZsilStatus zsil_resolve_typedef_or_ref(ZsilVm *vm, ZsilAssembly *assembly, uint32_t token, ZsilClass *owner, ZsilRtType **methodArgs, int methodArgCount, ZsilClass **outClass);
ZsilStatus zsil_class_ensure_layout(ZsilVm *vm, ZsilClass *cls);
int zsil_class_is_assignable(ZsilVm *vm, ZsilClass *source, ZsilClass *target);
int zsil_class_is_subclass_of(ZsilVm *vm, ZsilClass *cls, const char *namespaze, const char *name);
uint32_t zsil_class_size(ZsilVm *vm, ZsilClass *cls);
ZsilClass *zsil_array_class(ZsilVm *vm, ZsilRtType *elem, int rank, ZsilRtType **outArrayRt);
ZsilClass *zsil_class_of_value(ZsilVm *vm, const ZsilValue *value);
ZsilClass *zsil_class_instantiate(ZsilVm *vm, ZsilClass *openClass, ZsilRtType **args, int argCount);
void zsil_class_register(ZsilVm *vm, ZsilClass *cls);
int zsil_class_ensure_methods(ZsilVm *vm, ZsilClass *cls);
ZsilMethod *zsil_class_add_host_method(ZsilVm *vm, ZsilClass *cls, const char *name, ZsilType *ret, ZsilType **params, int paramCount, int hasThis, int genericArity, uint16_t flags);
ZsilStatus zsil_ensure_cctor(ZsilVm *vm, ZsilClass *cls);
ZsilStatus zsil_class_build_host_sig(ZsilVm *vm, ZsilMethod *method, ZsilHostSig *outSig);
ZsilClass *zsil_class_instantiate(ZsilVm *vm, ZsilClass *openClass, ZsilRtType **args, int argCount);
void zsil_class_register(ZsilVm *vm, ZsilClass *cls);
int zsil_class_ensure_methods(ZsilVm *vm, ZsilClass *cls);
ZsilMethod *zsil_class_add_host_method(ZsilVm *vm, ZsilClass *cls, const char *name, ZsilType *ret, ZsilType **params, int paramCount, int hasThis, int genericArity, uint16_t flags);
ZsilStatus zsil_ensure_cctor(ZsilVm *vm, ZsilClass *cls);
ZsilStatus zsil_class_build_host_sig(ZsilVm *vm, ZsilMethod *method, ZsilHostSig *outSig);

ZsilMethodDef *zsil_assembly_method_def(ZsilAssembly *assembly, uint32_t rid);
ZsilFieldDef *zsil_assembly_field_def(ZsilAssembly *assembly, uint32_t rid);
ZsilStatus zsil_method_def_parse(ZsilVm *vm, ZsilMethodDef *def);
ZsilStatus zsil_method_def_body(ZsilVm *vm, ZsilMethodDef *def);
ZsilMethod *zsil_class_get_method_by_def(ZsilVm *vm, ZsilClass *cls, ZsilMethodDef *def);
ZsilStatus zsil_class_find_method_def(ZsilVm *vm, ZsilClass *cls, const char *name, int paramCount, ZsilMethodDef **outDef, ZsilClass **outOwner);
ZsilStatus zsil_class_find_method_by_sig(ZsilVm *vm, ZsilClass *cls, const char *name, ZsilType *returnType, ZsilType **paramTypes, int paramCount, ZsilClass **outOwner, ZsilMethodDef **outDef, ZsilMethod **outMethod);
ZsilStatus zsil_class_find_method_vm(ZsilVm *vm, ZsilClass *cls, const char *name, int paramCount, ZsilMethod **outMethod);
ZsilStatus zsil_dispatch_virtual(ZsilVm *vm, ZsilMethodInst *baseInst, const ZsilValue *thisVal, ZsilMethodInst **outInst);
int zsil_get_array_length(ZsilVm *vm, const ZsilValue *array, uint32_t *outLen);
ZsilStatus zsil_class_get_field(ZsilVm *vm, ZsilClass *cls, ZsilFieldDef *def, ZsilField **outField);
ZsilStatus zsil_class_find_field(ZsilVm *vm, ZsilClass *cls, const char *name, ZsilField **outField);
ZsilStatus zsil_resolve_field_token(ZsilVm *vm, ZsilClass *callerClass, ZsilRtType **callerMethodArgs, int callerMethodArgCount, uint32_t token, ZsilField **outField);
ZsilStatus zsil_field_resolve(ZsilVm *vm, ZsilField *field);
ZsilStatus zsil_resolve_method_token(ZsilVm *vm, ZsilClass *callerClass, ZsilRtType **callerMethodArgs, int callerMethodArgCount, uint32_t token, ZsilMethod **outMethod, ZsilRtType ***outMethodArgs, int *outMethodArgCount);
ZsilStatus zsil_method_inst_resolve_full(ZsilVm *vm, ZsilMethodInst *inst);
ZsilMethodInst *zsil_method_inst_get(ZsilVm *vm, ZsilMethod *method, ZsilRtType **methodArgs, int methodArgCount);
int zsil_method_inst_matches_sig(ZsilVm *vm, ZsilMethodInst *inst, ZsilType *returnType, ZsilType **paramTypes, int paramCount);

ZsilStatus zsil_exec_method(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet);
ZsilStatus zsil_exec_enter(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet);
ZsilStatus zsil_value_copy(ZsilVm *vm, ZsilValue *dst, const ZsilValue *src);
void zsil_value_set_null(ZsilValue *value);
ZsilStatus zsil_value_from_address(ZsilVm *vm, ZsilRtType *rt, const void *addr, ZsilValue *out);
ZsilStatus zsil_value_to_address(ZsilVm *vm, ZsilRtType *rt, const ZsilValue *value, void *addr);
ZsilStatus zsil_array_address(ZsilVm *vm, const ZsilValue *array, ZsilRtType *arrayRt, uint32_t index, void **outAddress);
ZsilStatus zsil_object_is_instance(ZsilVm *vm, const ZsilValue *value, ZsilClass *target, int *outResult);
ZsilStatus zsil_new_managed_object(ZsilVm *vm, ZsilClass *cls, ZsilValue *out);
ZsilStatus zsil_new_managed_array(ZsilVm *vm, ZsilClass *arrayCls, uint32_t length, ZsilValue *out);
ZsilStatus zsil_new_managed_string(ZsilVm *vm, const uint16_t *chars, uint32_t length, ZsilValue *out);
ZsilStatus zsil_throw_builtin(ZsilVm *vm, const char *typeName, const char *message);
ZsilStatus zsil_new_object_for_class(ZsilVm *vm, ZsilClass *cls, ZsilValue *out);
ZsilStatus zsil_builtin_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, int *outHandled);
ZsilStatus zsil_builtin_type_object(ZsilVm *vm, ZsilClass *cls, ZsilValue *out);
ZsilStatus zsil_invoke_delegate(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet);
ZsilStatus zsil_new_delegate(ZsilVm *vm, ZsilClass *cls, const ZsilValue *target, const ZsilValue *fnptr, ZsilValue *out);
ZsilStatus zsil_host_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet);
ZsilStatus zsil_invoke_method_value(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet);
int zsil_is_fnptr(const ZsilValue *value);
int zsil_is_null(const ZsilValue *value);
ZsilClass *zsil_fnptr_call_class(ZsilVm *vm, ZsilFnPtr *fnptr, const ZsilValue *thisVal);

typedef struct ZsilManagedObject ZsilManagedObject;
struct ZsilManagedObject {
    ZsilClass *cls;
    ZsilManagedObject *next;
    uint8_t kind;
    uint8_t pad[3];
    uint32_t length;
    uint8_t data[];
};

enum {
    ZSIL_MOBJ_OBJECT = 0,
    ZSIL_MOBJ_ARRAY = 1,
    ZSIL_MOBJ_STRING = 2,
    ZSIL_MOBJ_DELEGATE = 3,
    ZSIL_MOBJ_TYPE = 4,
    ZSIL_MOBJ_EXCEPTION = 5,
};

typedef struct ZsilDelegateRecord {
    ZsilValue target;
    ZsilValue fnptr;
} ZsilDelegateRecord;

typedef struct ZsilTypeRecord {
    ZsilClass *cls;
} ZsilTypeRecord;

typedef struct ZsilExceptionRecord {
    char *typeName;
    char *message;
} ZsilExceptionRecord;

void *zsil_managed_data(ZsilManagedObject *obj);

#define ZSIL_TOKEN_TAG_TYPE 1u
#define ZSIL_TOKEN_TAG_METHOD 2u
#define ZSIL_TOKEN_TAG_FIELD 3u

int zsil_ref_uses_host(ZsilVm *vm, const ZsilRtType *rt);
int64_t zsil_value_as_i64(const ZsilValue *value);
double zsil_value_as_double(const ZsilValue *value);
int zsil_value_truthy(const ZsilValue *value);
void *zsil_tag_pointer(void *ptr, uint32_t tag);
void *zsil_untag_pointer(void *tagged, uint32_t *outTag);
uint32_t zsil_string_length(ZsilVm *vm, const ZsilValue *str);
const uint16_t *zsil_string_chars(ZsilVm *vm, const ZsilValue *str);
char *zsil_string_to_utf8(ZsilVm *vm, const ZsilValue *str);
ZsilStatus zsil_new_string_utf8(ZsilVm *vm, const char *text, ZsilValue *out);
ZsilStatus zsil_new_string_utf16(ZsilVm *vm, const uint16_t *chars, uint32_t len, ZsilValue *out);
ZsilStatus zsil_new_exception_object(ZsilVm *vm, ZsilClass *cls, const char *typeName, const char *message, ZsilValue *out);
ZsilStatus zsil_set_exception_message(ZsilVm *vm, const ZsilValue *exc, const char *message);
const char *zsil_exception_type_name(const ZsilValue *exc);
const char *zsil_exception_message(const ZsilValue *exc);
int zsil_exception_matches(ZsilVm *vm, const ZsilValue *exc, ZsilClass *target);
int zsil_get_array_info(ZsilVm *vm, const ZsilValue *array, ZsilManagedObject **outObj, ZsilClass **outCls, uint32_t *outLength);
void *zsil_fnptr_from_value(const ZsilValue *value);
ZsilStatus zsil_array_new(ZsilVm *vm, ZsilRtType *elem, uint32_t length, ZsilValue *out);

#endif
