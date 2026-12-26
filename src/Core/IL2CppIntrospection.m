#import "IL2CppIntrospection.h"
#import "DumpTypeRegistry.h"
#import "ZTweakLog.h"
#import <dlfcn.h>
#import <stdlib.h>
#import <string.h>

#pragma mark - IL2CppBridge

typedef void *(*il2cpp_domain_get_fn)(void);
typedef void **(*il2cpp_domain_get_assemblies_fn)(const void *domain, size_t *size);
typedef const void *(*il2cpp_assembly_get_image_fn)(const void *assembly);
typedef const char *(*il2cpp_image_get_name_fn)(const void *image);
typedef void *(*il2cpp_class_from_name_fn)(const void *image, const char *namespaze, const char *name);
typedef const void *(*il2cpp_class_get_method_from_name_fn)(void *klass, const char *name, int argsCount);
typedef void *(*il2cpp_runtime_invoke_fn)(const void *method, void *obj, void **params, void **exc);
typedef void *(*il2cpp_class_get_field_from_name_fn)(void *klass, const char *name);
typedef int32_t (*il2cpp_field_get_offset_fn)(void *field);
typedef void (*il2cpp_field_static_get_value_fn)(const void *field, void *value);
typedef void *(*il2cpp_object_get_class_fn)(void *obj);
typedef const void *(*il2cpp_class_get_type_fn)(void *klass);
typedef void *(*il2cpp_type_get_object_fn)(const void *type);
typedef int32_t (*il2cpp_string_length_fn)(void *str);
typedef uint16_t *(*il2cpp_string_chars_fn)(void *str);
typedef const void *(*il2cpp_method_get_param_fn)(const void *method, uint32_t index);
typedef void *(*il2cpp_class_from_type_fn)(const void *type);
typedef void *(*il2cpp_object_new_fn)(void *klass);
typedef void *(*il2cpp_class_get_fields_fn)(void *klass, void **iter);
typedef void *(*il2cpp_class_get_field_from_name_public_fn)(void *klass, const char *name);
typedef const char *(*il2cpp_field_get_name_fn)(void *field);
typedef uint32_t (*il2cpp_field_get_flags_fn)(void *field);
typedef const void *(*il2cpp_field_get_type_fn)(void *field);
typedef int32_t (*il2cpp_type_get_type_fn)(const void *type);
typedef void (*il2cpp_field_get_value_fn)(void *obj, void *field, void *value);
typedef void (*il2cpp_field_set_value_fn)(void *obj, void *field, void *value);
typedef void (*il2cpp_field_static_set_value_fn)(void *field, void *value);
typedef void *(*il2cpp_string_new_fn)(const char *str);
typedef const void *(*il2cpp_class_get_methods_fn)(void *klass, void **iter);
typedef const char *(*il2cpp_method_get_name_fn)(const void *method);
typedef uint32_t (*il2cpp_method_get_param_count_fn)(const void *method);
typedef int32_t (*il2cpp_class_is_valuetype_fn)(void *klass);
typedef int32_t (*il2cpp_class_is_enum_fn)(void *klass);
typedef int32_t (*il2cpp_class_is_interface_fn)(void *klass);
typedef int32_t (*il2cpp_class_value_size_fn)(void *klass, uint32_t *align);
typedef void *(*il2cpp_class_get_parent_fn)(void *klass);
typedef int32_t (*il2cpp_class_is_assignable_from_fn)(void *target, void *source);
typedef void *(*il2cpp_class_inflate_generic_class_fn)(void *genericClass, void *context);
typedef void *(*il2cpp_array_class_get_fn)(void *elementClass, uint32_t rank);
typedef const void *(*il2cpp_method_get_return_type_fn)(const void *method);
typedef void *(*il2cpp_object_unbox_fn)(void *obj);
typedef void *(*il2cpp_value_box_fn)(void *klass, void *data);
typedef void *(*il2cpp_string_new_utf16_fn)(const uint16_t *chars, int32_t length);
typedef void *(*il2cpp_array_new_specific_fn)(void *arrayClass, uintptr_t length);
typedef uint32_t (*il2cpp_array_length_fn)(void *array);
typedef void *(*il2cpp_array_addr_with_size_fn)(void *array, int32_t size, uintptr_t index);
typedef void *(*il2cpp_class_get_element_class_fn)(void *klass);
typedef const char *(*il2cpp_class_get_name_fn)(void *klass);
typedef const void *(*il2cpp_class_get_nested_types_fn)(void *klass, void **iter);
typedef void *(*il2cpp_class_from_system_type_fn)(void *type);
typedef const char *(*il2cpp_method_get_param_name_fn)(const void *method, uint32_t index);
typedef uint32_t (*il2cpp_method_get_flags_fn)(const void *method, uint32_t *iflags);

typedef struct {
    uint32_t type_argc;
    const void **type_argv;
} ZsilGenericInst;

typedef struct {
    const ZsilGenericInst *class_inst;
    const ZsilGenericInst *method_inst;
} ZsilGenericContext;

static il2cpp_domain_get_fn p_domain_get;
static il2cpp_domain_get_assemblies_fn p_domain_get_assemblies;
static il2cpp_assembly_get_image_fn p_assembly_get_image;
static il2cpp_image_get_name_fn p_image_get_name;
static il2cpp_class_from_name_fn p_class_from_name;
static il2cpp_class_get_method_from_name_fn p_class_get_method_from_name;
static il2cpp_runtime_invoke_fn p_runtime_invoke;
static il2cpp_class_get_field_from_name_fn p_class_get_field_from_name;
static il2cpp_field_get_offset_fn p_field_get_offset;
static il2cpp_field_static_get_value_fn p_field_static_get_value;
static il2cpp_object_get_class_fn p_object_get_class;
static il2cpp_class_get_type_fn p_class_get_type;
static il2cpp_type_get_object_fn p_type_get_object;
static il2cpp_string_length_fn p_string_length;
static il2cpp_string_chars_fn p_string_chars;
static il2cpp_method_get_param_fn p_method_get_param;
static il2cpp_class_from_type_fn p_class_from_type;
static il2cpp_object_new_fn p_object_new;
static il2cpp_class_get_fields_fn p_class_get_fields;
static il2cpp_field_get_name_fn p_field_get_name;
static il2cpp_field_get_flags_fn p_field_get_flags;
static il2cpp_field_get_type_fn p_field_get_type;
static il2cpp_type_get_type_fn p_type_get_type;
static il2cpp_field_get_value_fn p_field_get_value;
static il2cpp_field_set_value_fn p_field_set_value;
static il2cpp_field_static_set_value_fn p_field_static_set_value;
static il2cpp_string_new_fn p_string_new;
static il2cpp_class_get_methods_fn p_class_get_methods;
static il2cpp_method_get_name_fn p_method_get_name;
static il2cpp_method_get_param_count_fn p_method_get_param_count;
static il2cpp_class_is_valuetype_fn p_class_is_valuetype;
static il2cpp_class_is_enum_fn p_class_is_enum;
static il2cpp_class_is_interface_fn p_class_is_interface;
static il2cpp_class_value_size_fn p_class_value_size;
static il2cpp_class_get_parent_fn p_class_get_parent;
static il2cpp_class_is_assignable_from_fn p_class_is_assignable_from;
static il2cpp_class_inflate_generic_class_fn p_class_inflate_generic_class;
static il2cpp_array_class_get_fn p_array_class_get;
static il2cpp_method_get_return_type_fn p_method_get_return_type;
static il2cpp_object_unbox_fn p_object_unbox;
static il2cpp_value_box_fn p_value_box;
static il2cpp_string_new_utf16_fn p_string_new_utf16;
static il2cpp_array_new_specific_fn p_array_new_specific;
static il2cpp_array_length_fn p_array_length;
static il2cpp_array_addr_with_size_fn p_array_addr_with_size;
static il2cpp_class_get_element_class_fn p_class_get_element_class;
static il2cpp_class_get_name_fn p_class_get_name;
static il2cpp_class_get_nested_types_fn p_class_get_nested_types;
static il2cpp_class_from_system_type_fn p_class_from_system_type;
static il2cpp_method_get_param_name_fn p_method_get_param_name;
static il2cpp_method_get_flags_fn p_method_get_flags;

static BOOL g_resolved = NO;
static BOOL g_resolveOk = NO;

@interface IL2CppBridge ()
+ (void *)inflateGenericClassByReflection:(void *)genericDef typeArgs:(const void **)types count:(int)count;
@end

@implementation IL2CppBridge

+ (BOOL)resolveSymbols {
    if (g_resolved) return g_resolveOk;

    p_domain_get = (il2cpp_domain_get_fn)dlsym(RTLD_DEFAULT, "il2cpp_domain_get");
    p_domain_get_assemblies = (il2cpp_domain_get_assemblies_fn)dlsym(RTLD_DEFAULT, "il2cpp_domain_get_assemblies");
    p_assembly_get_image = (il2cpp_assembly_get_image_fn)dlsym(RTLD_DEFAULT, "il2cpp_assembly_get_image");
    p_image_get_name = (il2cpp_image_get_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_image_get_name");
    p_class_from_name = (il2cpp_class_from_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_from_name");
    p_class_get_method_from_name = (il2cpp_class_get_method_from_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_method_from_name");
    p_runtime_invoke = (il2cpp_runtime_invoke_fn)dlsym(RTLD_DEFAULT, "il2cpp_runtime_invoke");
    p_class_get_field_from_name = (il2cpp_class_get_field_from_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_field_from_name");
    p_field_get_offset = (il2cpp_field_get_offset_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_get_offset");
    p_field_static_get_value = (il2cpp_field_static_get_value_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_static_get_value");
    p_object_get_class = (il2cpp_object_get_class_fn)dlsym(RTLD_DEFAULT, "il2cpp_object_get_class");
    p_class_get_type = (il2cpp_class_get_type_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_type");
    p_type_get_object = (il2cpp_type_get_object_fn)dlsym(RTLD_DEFAULT, "il2cpp_type_get_object");

    p_string_length = (il2cpp_string_length_fn)dlsym(RTLD_DEFAULT, "il2cpp_string_length");
    p_string_chars = (il2cpp_string_chars_fn)dlsym(RTLD_DEFAULT, "il2cpp_string_chars");
    p_string_new = (il2cpp_string_new_fn)dlsym(RTLD_DEFAULT, "il2cpp_string_new");

    p_method_get_param = (il2cpp_method_get_param_fn)dlsym(RTLD_DEFAULT, "il2cpp_method_get_param");
    p_class_get_methods = (il2cpp_class_get_methods_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_methods");
    p_method_get_name = (il2cpp_method_get_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_method_get_name");
    p_method_get_param_count = (il2cpp_method_get_param_count_fn)dlsym(RTLD_DEFAULT, "il2cpp_method_get_param_count");
    p_class_from_type = (il2cpp_class_from_type_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_from_type");
    p_object_new = (il2cpp_object_new_fn)dlsym(RTLD_DEFAULT, "il2cpp_object_new");
    p_class_get_fields = (il2cpp_class_get_fields_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_fields");
    p_field_get_name = (il2cpp_field_get_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_get_name");
    p_field_get_flags = (il2cpp_field_get_flags_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_get_flags");
    p_field_get_type = (il2cpp_field_get_type_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_get_type");
    p_type_get_type = (il2cpp_type_get_type_fn)dlsym(RTLD_DEFAULT, "il2cpp_type_get_type");
    p_field_get_value = (il2cpp_field_get_value_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_get_value");
    p_field_set_value = (il2cpp_field_set_value_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_set_value");
    p_field_static_set_value = (il2cpp_field_static_set_value_fn)dlsym(RTLD_DEFAULT, "il2cpp_field_static_set_value");

    p_class_is_valuetype = (il2cpp_class_is_valuetype_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_is_valuetype");
    p_class_is_enum = (il2cpp_class_is_enum_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_is_enum");
    p_class_is_interface = (il2cpp_class_is_interface_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_is_interface");
    p_class_value_size = (il2cpp_class_value_size_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_value_size");
    p_class_get_parent = (il2cpp_class_get_parent_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_parent");
    p_class_is_assignable_from = (il2cpp_class_is_assignable_from_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_is_assignable_from");
    p_class_inflate_generic_class = (il2cpp_class_inflate_generic_class_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_inflate_generic_class");
    p_array_class_get = (il2cpp_array_class_get_fn)dlsym(RTLD_DEFAULT, "il2cpp_array_class_get");
    p_method_get_return_type = (il2cpp_method_get_return_type_fn)dlsym(RTLD_DEFAULT, "il2cpp_method_get_return_type");
    p_object_unbox = (il2cpp_object_unbox_fn)dlsym(RTLD_DEFAULT, "il2cpp_object_unbox");
    p_value_box = (il2cpp_value_box_fn)dlsym(RTLD_DEFAULT, "il2cpp_value_box");
    p_string_new_utf16 = (il2cpp_string_new_utf16_fn)dlsym(RTLD_DEFAULT, "il2cpp_string_new_utf16");
    p_array_new_specific = (il2cpp_array_new_specific_fn)dlsym(RTLD_DEFAULT, "il2cpp_array_new_specific");
    p_array_length = (il2cpp_array_length_fn)dlsym(RTLD_DEFAULT, "il2cpp_array_length");
    p_array_addr_with_size = (il2cpp_array_addr_with_size_fn)dlsym(RTLD_DEFAULT, "il2cpp_array_addr_with_size");
    p_class_get_element_class = (il2cpp_class_get_element_class_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_element_class");
    p_class_get_name = (il2cpp_class_get_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_name");
    p_class_get_nested_types = (il2cpp_class_get_nested_types_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_get_nested_types");
    p_class_from_system_type = (il2cpp_class_from_system_type_fn)dlsym(RTLD_DEFAULT, "il2cpp_class_from_system_type");
    p_method_get_param_name = (il2cpp_method_get_param_name_fn)dlsym(RTLD_DEFAULT, "il2cpp_method_get_param_name");
    p_method_get_flags = (il2cpp_method_get_flags_fn)dlsym(RTLD_DEFAULT, "il2cpp_method_get_flags");

    g_resolveOk = p_domain_get && p_domain_get_assemblies && p_assembly_get_image && p_image_get_name &&
                  p_class_from_name && p_class_get_method_from_name && p_runtime_invoke &&
                  p_class_get_field_from_name && p_field_get_offset &&
                  p_object_get_class && p_class_get_type && p_type_get_object;
    g_resolved = g_resolveOk;
    ZLog(@"IL2CppBridge symbol resolution %@", g_resolveOk ? @"succeeded" : @"FAILED - il2cpp API unavailable");
    return g_resolveOk;
}

+ (void *)classNamed:(const char *)className
          inNamespace:(const char *)namespaze
     assemblyContains:(const char *)assemblySubstring {
    if (![self resolveSymbols]) return NULL;

    void *domain = p_domain_get();
    if (!domain) return NULL;

    size_t count = 0;
    void **assemblies = p_domain_get_assemblies(domain, &count);
    if (!assemblies || count == 0) return NULL;

    for (size_t i = 0; i < count; i++) {
        const void *image = p_assembly_get_image(assemblies[i]);
        if (!image) continue;
        const char *name = p_image_get_name(image);
        if (!name || !strstr(name, assemblySubstring)) continue;

        void *klass = p_class_from_name(image, namespaze, className);
        if (klass) return klass;
    }
    return NULL;
}

+ (const void *)methodOnClass:(void *)klass
                          name:(const char *)methodName
                      argCount:(int)argCount {
    if (!g_resolveOk || !klass) return NULL;
    const void *method = p_class_get_method_from_name(klass, methodName, argCount);
    return method;
}

+ (const void *)nextMethodOnClass:(void *)klass iterator:(void **)iter {
    if (!g_resolveOk || !klass || !p_class_get_methods || !iter) return NULL;
    return p_class_get_methods(klass, iter);
}

+ (const char *)nameOfMethod:(const void *)method {
    if (!method || !p_method_get_name) return NULL;
    return p_method_get_name(method);
}

+ (uint32_t)paramCountOfMethod:(const void *)method {
    if (!method || !p_method_get_param_count) return 0;
    return p_method_get_param_count(method);
}

+ (const void *)methodOnClass:(void *)klass
                          name:(const char *)methodName
                      argCount:(int)argCount
             param0ClassIs:(void *)expectedParam0Class {
    if (!g_resolveOk || !klass || !methodName) return NULL;
    if (!p_class_get_methods || !p_method_get_name || !p_method_get_param_count || !expectedParam0Class) {
        return [self methodOnClass:klass name:methodName argCount:argCount];
    }
    void *iter = NULL;
    const void *method;
    const void *fallback = NULL;
    while ((method = p_class_get_methods(klass, &iter))) {
        const char *name = p_method_get_name(method);
        if (!name || strcmp(name, methodName) != 0) continue;
        if ((int)p_method_get_param_count(method) != argCount) continue;
        if (!fallback) fallback = method;
        if (argCount == 0) return method;
        const void *param0Type = p_method_get_param ? p_method_get_param(method, 0) : NULL;
        void *param0Class = param0Type && p_class_from_type ? p_class_from_type(param0Type) : NULL;
        if (param0Class == expectedParam0Class) return method;
    }
    return fallback;
}

+ (void *)invokeMethod:(const void *)method
             onInstance:(void *)obj
                   args:(void **)args
          outException:(void **)outException {
    if (!g_resolveOk || !method) return NULL;
    void *exc = NULL;
    void *result = p_runtime_invoke(method, obj, args, &exc);
    if (exc) {
        ZLog(@"[IL2CppBridge] invokeMethod raised a managed exception (obj=%p)", obj);
    }
    if (outException) *outException = exc;

    return result;
}

+ (BOOL)copyStaticFieldOnClass:(void *)klass name:(const char *)fieldName toBuffer:(void *)buffer {
    if (!g_resolveOk || !klass || !fieldName || !buffer || !p_field_static_get_value) return NO;
    void *field = p_class_get_field_from_name(klass, fieldName);
    if (!field) {
        ZLog(@"[IL2CppBridge] copyStaticFieldOnClass: field not found: %s", fieldName);
        return NO;
    }
    p_field_static_get_value(field, buffer);
    return YES;
}

+ (int32_t)fieldOffsetOnClass:(void *)klass name:(const char *)fieldName {
    if (!g_resolveOk || !klass) return -1;
    void *field = p_class_get_field_from_name(klass, fieldName);
    if (!field) {
        ZLog(@"[IL2CppBridge] fieldOffsetOnClass: field not found: %s", fieldName);
        return -1;
    }
    return p_field_get_offset(field);
}

+ (void *)classOfInstance:(void *)obj {
    if (!g_resolveOk || !obj) return NULL;
    return p_object_get_class(obj);
}

+ (void *)reflectionTypeForClass:(void *)klass {
    if (!g_resolveOk || !klass) return NULL;
    const void *type = p_class_get_type(klass);
    if (!type) return NULL;
    return p_type_get_object(type);
}

+ (NSString *)nsStringFromIl2CppString:(void *)il2cppString {
    if (!il2cppString || !p_string_length || !p_string_chars) return nil;
    int32_t len = p_string_length(il2cppString);
    if (len <= 0) return @"";
    uint16_t *chars = p_string_chars(il2cppString);
    if (!chars) return nil;

    return [[NSString alloc] initWithBytes:chars
                                     length:(NSUInteger)len * sizeof(uint16_t)
                                   encoding:NSUTF16LittleEndianStringEncoding];
}

+ (void *)il2CppStringFromNSString:(NSString *)string {
    if (!g_resolveOk || !p_string_new || !string) return NULL;
    const char *utf8 = [string UTF8String];
    if (!utf8) return NULL;
    return p_string_new(utf8);
}

+ (const void *)paramTypeForMethod:(const void *)method index:(uint32_t)index {
    if (!method || !p_method_get_param) return NULL;
    return p_method_get_param(method, index);
}

+ (void *)classFromType:(const void *)type {
    if (!type || !p_class_from_type) return NULL;
    return p_class_from_type(type);
}

+ (void *)newObjectForClass:(void *)klass {
    if (!klass || !p_object_new) return NULL;
    return p_object_new(klass);
}

+ (void *)nativeFunctionPointerForMethod:(const void *)method {
    if (!method) return NULL;
    return *(void **)method;
}

+ (BOOL)classIsValueType:(void *)klass {
    if (!klass || !p_class_is_valuetype) return NO;
    return p_class_is_valuetype(klass) != 0;
}

+ (BOOL)classIsEnum:(void *)klass {
    if (!klass || !p_class_is_enum) return NO;
    return p_class_is_enum(klass) != 0;
}

+ (BOOL)classIsInterface:(void *)klass {
    if (!klass || !p_class_is_interface) return NO;
    return p_class_is_interface(klass) != 0;
}

+ (uint32_t)valueSizeOfClass:(void *)klass {
    if (!klass || !p_class_value_size) return 0;
    uint32_t align = 0;
    return (uint32_t)p_class_value_size(klass, &align);
}

+ (void *)parentOfClass:(void *)klass {
    if (!klass || !p_class_get_parent) return NULL;
    return p_class_get_parent(klass);
}

+ (BOOL)class:(void *)source isAssignableTo:(void *)target {
    if (!source || !target || !p_class_is_assignable_from) return NO;
    return p_class_is_assignable_from(target, source) != 0;
}

+ (void *)inflateGenericClass:(void *)genericDef withClasses:(void **)classes count:(int)count {
    if (!genericDef || count < 0) return NULL;
    if (count == 0) return genericDef;
    if (!classes || !p_class_get_type) return NULL;
    const void **types = (const void **)calloc((size_t)count, sizeof(void *));
    if (!types) return NULL;
    for (int i = 0; i < count; i++) {
        if (!classes[i]) { free(types); return NULL; }
        types[i] = p_class_get_type(classes[i]);
        if (!types[i]) { free(types); return NULL; }
    }
    void *result = NULL;
    if (p_class_inflate_generic_class) {
        ZsilGenericInst inst = { (uint32_t)count, types };
        ZsilGenericContext ctx = { &inst, NULL };
        result = p_class_inflate_generic_class(genericDef, &ctx);
    }
    if (!result) result = [self inflateGenericClassByReflection:genericDef typeArgs:types count:count];
    if (!result) {
        ZLog(@"[ZsilHost] generic inflation failed (direct=%s reflection=%s)",
             p_class_inflate_generic_class ? "present" : "missing",
             p_class_from_system_type ? "present" : "missing");
    }
    free(types);
    return result;
}

+ (void *)inflateGenericClassByReflection:(void *)genericDef typeArgs:(const void **)types count:(int)count {
    if (!genericDef || !types || count <= 0) return NULL;
    if (!p_type_get_object || !p_class_get_type || !p_class_from_system_type) return NULL;
    if (!p_object_get_class || !p_class_get_method_from_name || !p_runtime_invoke) return NULL;
    const void *defType = p_class_get_type(genericDef);
    void *defTypeObj = defType ? p_type_get_object(defType) : NULL;
    if (!defTypeObj) return NULL;
    void *typeObjCls = p_object_get_class(defTypeObj);
    if (!typeObjCls) return NULL;
    void *typeClass = NULL;
    const void *makeGeneric = NULL;
    for (void *current = typeObjCls; current; current = p_class_get_parent ? p_class_get_parent(current) : NULL) {
        if (!makeGeneric) makeGeneric = p_class_get_method_from_name(current, "MakeGenericType", 1);
        if (!typeClass && p_class_get_name && strcmp(p_class_get_name(current), "Type") == 0) typeClass = current;
        if (makeGeneric && typeClass) break;
    }
    if (!makeGeneric || !typeClass) return NULL;
    void *arrCls = p_array_class_get ? p_array_class_get(typeClass, 1) : NULL;
    if (!arrCls || !p_array_new_specific || !p_array_addr_with_size) return NULL;
    void *arr = p_array_new_specific(arrCls, (uintptr_t)count);
    if (!arr) return NULL;
    for (int i = 0; i < count; i++) {
        void *argObj = p_type_get_object(types[i]);
        if (!argObj) return NULL;
        void *slot = p_array_addr_with_size(arr, (int32_t)sizeof(void *), (uintptr_t)i);
        if (!slot) return NULL;
        memcpy(slot, &argObj, sizeof(void *));
    }
    void *invokeArgs[1] = { arr };
    void *exc = NULL;
    void *newTypeObj = p_runtime_invoke(makeGeneric, defTypeObj, invokeArgs, &exc);
    if (exc || !newTypeObj) return NULL;
    return p_class_from_system_type(newTypeObj);
}

+ (void *)arrayClassForElement:(void *)elem rank:(int)rank {
    if (!elem || rank <= 0 || !p_array_class_get) return NULL;
    return p_array_class_get(elem, (uint32_t)rank);
}

+ (const void *)returnTypeForMethod:(const void *)method {
    if (!method || !p_method_get_return_type) return NULL;
    return p_method_get_return_type(method);
}

+ (uint32_t)flagsOfMethod:(const void *)method {
    if (!method || !p_method_get_flags) return 0;
    return p_method_get_flags(method, NULL);
}

+ (void *)findMethodInClass:(void *)klass name:(const char *)name paramCount:(int)count {
    return [self methodInClass:klass name:name paramCount:count];
}

+ (const char *)nameOfParamOfMethod:(const void *)method index:(uint32_t)index {
    if (!method || !p_method_get_param_name) return NULL;
    return p_method_get_param_name(method, index);
}

+ (BOOL)isByRefType:(const void *)type {
    if (!type) return NO;
    const uint8_t *bytes = (const uint8_t *)type;
    if (bytes[10] == 0x10) return YES;
    return ((bytes[11] >> 6) & 1) != 0;
}

+ (const void *)elementTypeOfType:(const void *)type {
    if (!type) return NULL;
    int32_t et = [IL2CppBridge typeEnumOfType:type];
    if (et != 0x10 && et != 0x0F) return NULL;
    const void *elem = NULL;
    memcpy(&elem, type, sizeof(elem));
    return elem;
}

+ (void *)methodInClass:(void *)klass name:(const char *)name paramCount:(int)count {
    if (!klass || !name) return NULL;
    for (void *current = klass; current; current = p_class_get_parent ? p_class_get_parent(current) : NULL) {
        if (count == 0 && p_class_get_method_from_name) {
            const void *direct = p_class_get_method_from_name(current, name, 0);
            if (direct) return (void *)direct;
        }
        void *iter = NULL;
        const void *method;
        while ((method = p_class_get_methods ? p_class_get_methods(current, &iter) : NULL)) {
            const char *mname = p_method_get_name ? p_method_get_name(method) : NULL;
            if (!mname || strcmp(mname, name) != 0) continue;
            if (count >= 0 && p_method_get_param_count && (int)p_method_get_param_count(method) != count) continue;
            return (void *)method;
        }
    }
    return NULL;
}

+ (void *)nestedClassOfClass:(void *)klass name:(const char *)name {
    if (!klass || !name || !p_class_get_nested_types) return NULL;
    size_t nameLen = strlen(name);
    for (size_t i = 0; i < nameLen; i++) {
        if (name[i] == '`') { nameLen = i; break; }
    }
    void *iter = NULL;
    const void *nested;
    while ((nested = p_class_get_nested_types(klass, &iter))) {
        const char *nname = p_class_get_name ? p_class_get_name((void *)nested) : NULL;
        if (!nname) continue;
        if (strcmp(nname, name) == 0) return (void *)nested;
        size_t nestedLen = strlen(nname);
        for (size_t i = 0; i < nestedLen; i++) {
            if (nname[i] == '`') { nestedLen = i; break; }
        }
        if (nestedLen == nameLen && strncmp(nname, name, nameLen) == 0) return (void *)nested;
    }
    return NULL;
}

+ (int32_t)typeEnumOfType:(const void *)type {
    if (!type || !p_type_get_type) return -1;
    return p_type_get_type(type);
}

+ (int)patchVtableOfClass:(void *)baseClass method:(void *)method replacement:(void *)replacement {
    if (!baseClass || !method || !replacement) return 0;
    extern BOOL zs_hook_il2cpp_virtual(void *klass, const void *method, void *replacement, void **original);
    void *(*domainGet)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "il2cpp_domain_get");
    void **(*getAssemblies)(void *, size_t *) = (void **(*)(void *, size_t *))dlsym(RTLD_DEFAULT, "il2cpp_domain_get_assemblies");
    void *(*getImage)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "il2cpp_assembly_get_image");
    size_t (*classCount)(void *) = (size_t (*)(void *))dlsym(RTLD_DEFAULT, "il2cpp_image_get_class_count");
    void *(*classAt)(void *, size_t) = (void *(*)(void *, size_t))dlsym(RTLD_DEFAULT, "il2cpp_image_get_class");
    int32_t (*assignable)(void *, void *) = (int32_t (*)(void *, void *))dlsym(RTLD_DEFAULT, "il2cpp_class_is_assignable_from");
    if (!domainGet || !getAssemblies || !getImage || !classCount || !classAt || !assignable) return 0;
    void *domain = domainGet();
    if (!domain) return 0;
    size_t assemblyCount = 0;
    void **assemblies = getAssemblies(domain, &assemblyCount);
    if (!assemblies) return 0;
    int patched = 0;
    for (size_t i = 0; i < assemblyCount; i++) {
        void *image = getImage(assemblies[i]);
        if (!image) continue;
        size_t count = classCount(image);
        for (size_t j = 0; j < count; j++) {
            void *klass = classAt(image, j);
            if (!klass) continue;
            if (!assignable(baseClass, klass)) continue;
            if (zs_hook_il2cpp_virtual(klass, method, replacement, NULL)) patched++;
        }
    }
    return patched;
}

+ (void *)unboxObject:(void *)obj {
    if (!obj || !p_object_unbox) return NULL;
    return p_object_unbox(obj);
}

+ (void *)boxValue:(void *)data forClass:(void *)klass {
    if (!data || !klass || !p_value_box) return NULL;
    return p_value_box(klass, data);
}

+ (void *)il2CppStringFromUTF16:(const uint16_t *)chars length:(uint32_t)length {
    if (!p_string_new_utf16) return NULL;
    if (length > 0 && !chars) return NULL;
    return p_string_new_utf16(chars, (int32_t)length);
}

+ (void *)newArrayForClass:(void *)arrayClass length:(uint32_t)length {
    if (!arrayClass || !p_array_new_specific) return NULL;
    return p_array_new_specific(arrayClass, (uintptr_t)length);
}

+ (uint32_t)lengthOfArray:(void *)array {
    if (!array || !p_array_length) return 0;
    return p_array_length(array);
}

+ (void *)elementAddressOfArray:(void *)array index:(uint32_t)index elementSize:(uint32_t)size {
    if (!array || !p_array_addr_with_size || size == 0) return NULL;
    return p_array_addr_with_size(array, (int32_t)size, (uintptr_t)index);
}

+ (void *)elementClassOfArrayClass:(void *)arrayClass {
    if (!arrayClass || !p_class_get_element_class) return NULL;
    return p_class_get_element_class(arrayClass);
}

+ (const void *)typeOfField:(void *)field {
    if (!field || !p_field_get_type) return NULL;
    return p_field_get_type(field);
}

+ (int32_t)offsetOfField:(void *)field {
    if (!field || !p_field_get_offset) return -1;
    return p_field_get_offset(field);
}

+ (uint32_t)lengthOfIl2CppString:(void *)str {
    if (!str || !p_string_length) return 0;
    return (uint32_t)p_string_length(str);
}

+ (const uint16_t *)stringCharsOfIl2CppString:(void *)str {
    if (!str || !p_string_chars) return NULL;
    return p_string_chars(str);
}

+ (const char *)nameOfClass:(void *)klass {
    if (!klass || !p_class_get_name) return NULL;
    return p_class_get_name(klass);
}

+ (void *)fieldNamed:(const char *)fieldName onClass:(void *)klass {
    if (!g_resolveOk || !klass || !fieldName) return NULL;
    return p_class_get_field_from_name(klass, fieldName);
}

+ (void *)nextFieldOnClass:(void *)klass iterator:(void **)iter {
    if (!g_resolveOk || !klass || !p_class_get_fields || !iter) return NULL;
    return p_class_get_fields(klass, iter);
}

+ (const char *)nameOfField:(void *)field {
    if (!field || !p_field_get_name) return NULL;
    return p_field_get_name(field);
}

+ (uint32_t)flagsOfField:(void *)field {
    if (!field || !p_field_get_flags) return 0;
    return p_field_get_flags(field);
}

+ (int32_t)typeEnumOfField:(void *)field {
    if (!field || !p_field_get_type || !p_type_get_type) return -1;
    const void *type = p_field_get_type(field);
    if (!type) return -1;
    return p_type_get_type(type);
}

+ (BOOL)copyStaticFieldValue:(void *)field toBuffer:(void *)buffer {
    if (!g_resolveOk || !field || !buffer || !p_field_static_get_value) return NO;
    p_field_static_get_value(field, buffer);
    return YES;
}

+ (void)setStaticFieldValue:(void *)field fromBuffer:(void *)buffer {
    if (!g_resolveOk || !field || !buffer || !p_field_static_set_value) return;
    p_field_static_set_value(field, buffer);
}

+ (BOOL)copyInstanceFieldValue:(void *)field onInstance:(void *)obj toBuffer:(void *)buffer {
    if (!g_resolveOk || !field || !obj || !buffer || !p_field_get_value) return NO;
    p_field_get_value(obj, field, buffer);
    return YES;
}

+ (void)setInstanceFieldValue:(void *)field onInstance:(void *)obj fromBuffer:(void *)buffer {
    if (!g_resolveOk || !field || !obj || !buffer || !p_field_set_value) return;
    p_field_set_value(obj, field, buffer);
}

+ (void *)findFirstLiveInstanceOfClass:(void *)klass {
    ZLog(@"[IL2CppBridge] findFirstLiveInstanceOfClass called but is stubbed, returning NULL (instance-field editing unimplemented)");
    return NULL;
}

@end

#pragma mark - ZSDumpFieldBrowser

@implementation ZSLiveField
@end

static const uint32_t kZSFieldAttrStatic = 0x0010;
static const uint32_t kZSFieldAttrLiteral = 0x0040;
static const uint32_t kZSFieldAccessMask = 0x0007;
static const uint32_t kZSFieldAttrPublic = 0x0006;

NSArray<NSString *> *zs_field_browser_categories(void) {
    static NSArray<NSString *> *categories;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        categories = @[
            @"1. GRAPHICS & QUALITY SETTINGS",
            @"2. CAMERA & RENDERING",
            @"3. FRAME RATE & APPLICATION PERFORMANCE",
            @"4. MEMORY MANAGEMENT",
            @"5. ASSET LOADING & STREAMING",
            @"6. THREADING, ASYNC & JOBS",
            @"7. PARTICLES, VFX & ANIMATION",
            @"8. PHYSICS & UPDATE LOOP",
            @"9. GAME SETTINGS / OPTIONS MENU CODE",
        ];
    });
    return categories;
}

NSArray<NSDictionary *> *zs_field_browser_entries_for_category(NSString *category) {
    if (category.length == 0) return @[];
    const char *wantCategory = category.UTF8String;
    const ZSDumpTypeInfo *registry = zs_dump_type_registry();
    NSUInteger count = zs_dump_type_count();
    NSMutableArray<NSDictionary *> *entries = [NSMutableArray arrayWithCapacity:256];
    for (NSUInteger i = 0; i < count; i++) {
        if (strcmp(registry[i].category, wantCategory) != 0) continue;
        [entries addObject:@{
            @"category": @(registry[i].category),
            @"assembly": @(registry[i].assembly),
            @"namespace": @(registry[i].namespaze),
            @"kind": @(registry[i].kind),
            @"name": @(registry[i].name),
        }];
    }
    return entries;
}

NSUInteger zs_field_browser_count_for_category(NSString *category) {
    return zs_field_browser_entries_for_category(category).count;
}

static void *zs_field_browser_resolve_class(NSDictionary *entry) {
    NSString *assembly = entry[@"assembly"];
    NSString *namespaze = entry[@"namespace"];
    NSString *name = entry[@"name"];
    if (name.length == 0) return NULL;

    NSString *assemblySubstring = assembly;
    if ([assemblySubstring hasSuffix:@".cs"]) {
        assemblySubstring = [assemblySubstring substringToIndex:assemblySubstring.length - 3];
    }

    void *klass = [IL2CppBridge classNamed:name.UTF8String
                                inNamespace:namespaze.UTF8String ?: ""
                           assemblyContains:assemblySubstring.UTF8String ?: ""];
    if (!klass) {
        ZLog(@"[ZSDumpFieldBrowser] couldn't resolve class %@ (namespace=%@ assembly~=%@)", name, namespaze, assemblySubstring);
    }
    return klass;
}

static BOOL zs_field_browser_type_kind(int32_t typeEnum, ZSFieldKind *outKind) {
    switch (typeEnum) {
        case 0x02:
            *outKind = ZSFieldKindBool;
            return YES;
        case 0x04: case 0x05: case 0x06: case 0x07:
        case 0x08: case 0x09: case 0x0a: case 0x0b:
            *outKind = ZSFieldKindInteger;
            return YES;
        case 0x0c: case 0x0d:
            *outKind = ZSFieldKindFloat;
            return YES;
        default:
            return NO;
    }
}

static double zs_field_browser_read_buffer(int32_t typeEnum, uint8_t *buf) {
    switch (typeEnum) {
        case 0x02: return *(uint8_t *)buf ? 1 : 0;
        case 0x04: return *(int8_t *)buf;
        case 0x05: return *(uint8_t *)buf;
        case 0x06: return *(int16_t *)buf;
        case 0x07: return *(uint16_t *)buf;
        case 0x08: return *(int32_t *)buf;
        case 0x09: return *(uint32_t *)buf;
        case 0x0a: return (double)*(int64_t *)buf;
        case 0x0b: return (double)*(uint64_t *)buf;
        case 0x0c: return *(float *)buf;
        case 0x0d: return *(double *)buf;
        default: return 0;
    }
}

static void zs_field_browser_write_buffer(int32_t typeEnum, double value, uint8_t *buf) {
    memset(buf, 0, 8);
    switch (typeEnum) {
        case 0x02: *(uint8_t *)buf = (value != 0) ? 1 : 0; break;
        case 0x04: *(int8_t *)buf = (int8_t)value; break;
        case 0x05: *(uint8_t *)buf = (uint8_t)value; break;
        case 0x06: *(int16_t *)buf = (int16_t)value; break;
        case 0x07: *(uint16_t *)buf = (uint16_t)value; break;
        case 0x08: *(int32_t *)buf = (int32_t)value; break;
        case 0x09: *(uint32_t *)buf = (uint32_t)value; break;
        case 0x0a: *(int64_t *)buf = (int64_t)value; break;
        case 0x0b: *(uint64_t *)buf = (uint64_t)value; break;
        case 0x0c: *(float *)buf = (float)value; break;
        case 0x0d: *(double *)buf = value; break;
        default: break;
    }
}

static BOOL zs_field_browser_should_skip_field(void *field) {
    const char *name = [IL2CppBridge nameOfField:field];
    if (!name || name[0] == '<') return YES;
    uint32_t flags = [IL2CppBridge flagsOfField:field];
    if (!(flags & kZSFieldAttrStatic)) return YES;
    if (flags & kZSFieldAttrLiteral) return YES;
    if ((flags & kZSFieldAccessMask) != kZSFieldAttrPublic) return YES;
    return NO;
}

NSArray<ZSLiveField *> *zs_field_browser_fields_for_entry(NSDictionary *entry, ZSFieldBrowserResolution *outResolution) {
    if (outResolution) *outResolution = ZSFieldBrowserResolutionClassNotFound;

    NSString *kind = entry[@"kind"];
    if ([kind isEqualToString:@"enum"] || [kind isEqualToString:@"interface"]) {
        if (outResolution) *outResolution = ZSFieldBrowserResolutionNoEditableFields;
        return @[];
    }

    void *klass = zs_field_browser_resolve_class(entry);
    if (!klass) return @[];

    ZLog(@"[ZSDumpFieldBrowser] browsing live fields for %@", entry[@"name"]);
    NSMutableArray<ZSLiveField *> *fields = [NSMutableArray array];
    void *iter = NULL;
    void *field = NULL;
    while ((field = [IL2CppBridge nextFieldOnClass:klass iterator:&iter])) {
        if (zs_field_browser_should_skip_field(field)) continue;

        int32_t typeEnum = [IL2CppBridge typeEnumOfField:field];
        ZSFieldKind kindEnum;
        if (!zs_field_browser_type_kind(typeEnum, &kindEnum)) continue;

        uint8_t buf[8] = {0};
        if (![IL2CppBridge copyStaticFieldValue:field toBuffer:buf]) continue;

        ZSLiveField *liveField = [ZSLiveField new];
        liveField.name = [NSString stringWithUTF8String:[IL2CppBridge nameOfField:field]];
        liveField.kind = kindEnum;
        liveField.typeEnum = typeEnum;
        liveField.currentValue = zs_field_browser_read_buffer(typeEnum, buf);
        [fields addObject:liveField];
    }

    if (outResolution) *outResolution = fields.count > 0 ? ZSFieldBrowserResolutionOk : ZSFieldBrowserResolutionNoEditableFields;
    ZLog(@"[ZSDumpFieldBrowser] found %lu editable field(s) on %@", (unsigned long)fields.count, entry[@"name"]);
    return fields;
}

double zs_field_browser_get_value(NSDictionary *entry, NSString *fieldName, int32_t typeEnum) {
    void *klass = zs_field_browser_resolve_class(entry);
    if (!klass) return 0;
    void *field = [IL2CppBridge fieldNamed:fieldName.UTF8String onClass:klass];
    if (!field) {
        ZLog(@"[ZSDumpFieldBrowser] get: field %@ not found on %@", fieldName, entry[@"name"]);
        return 0;
    }
    uint8_t buf[8] = {0};
    if (![IL2CppBridge copyStaticFieldValue:field toBuffer:buf]) return 0;
    return zs_field_browser_read_buffer(typeEnum, buf);
}

void zs_field_browser_set_value(NSDictionary *entry, NSString *fieldName, int32_t typeEnum, double value) {
    void *klass = zs_field_browser_resolve_class(entry);
    if (!klass) return;
    void *field = [IL2CppBridge fieldNamed:fieldName.UTF8String onClass:klass];
    if (!field) {
        ZLog(@"[ZSDumpFieldBrowser] set: field %@ not found on %@", fieldName, entry[@"name"]);
        return;
    }
    ZLog(@"[ZSDumpFieldBrowser] set %@.%@ = %g", entry[@"name"], fieldName, value);
    uint8_t buf[8] = {0};
    zs_field_browser_write_buffer(typeEnum, value, buf);
    [IL2CppBridge setStaticFieldValue:field fromBuffer:buf];
}
