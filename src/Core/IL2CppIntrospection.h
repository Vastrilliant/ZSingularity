
#import <Foundation/Foundation.h>
#import <stdint.h>

NS_ASSUME_NONNULL_BEGIN

@interface IL2CppBridge : NSObject

+ (BOOL)resolveSymbols;

+ (void *)classNamed:(const char *)className
          inNamespace:(const char *)namespaze
     assemblyContains:(const char *)assemblySubstring;

+ (const void *)methodOnClass:(void *)klass
                          name:(const char *)methodName
                      argCount:(int)argCount;

+ (const void *)methodOnClass:(void *)klass
                          name:(const char *)methodName
                      argCount:(int)argCount
                 param0ClassIs:(void *)expectedParam0Class;

+ (const void *)nextMethodOnClass:(void *)klass iterator:(void **)iter;
+ (const char *)nameOfMethod:(const void *)method;
+ (uint32_t)paramCountOfMethod:(const void *)method;

+ (void *)invokeMethod:(const void *)method
             onInstance:(nullable void *)obj
                   args:(void * _Nullable * _Nullable)args
          outException:(void * _Nullable * _Nullable)outException;

+ (int32_t)fieldOffsetOnClass:(void *)klass name:(const char *)fieldName;
+ (BOOL)copyStaticFieldOnClass:(void *)klass name:(const char *)fieldName toBuffer:(void *)buffer;

+ (void *)fieldNamed:(const char *)fieldName onClass:(void *)klass;
+ (void *)nextFieldOnClass:(void *)klass iterator:(void **)iter;
+ (const char *)nameOfField:(void *)field;
+ (uint32_t)flagsOfField:(void *)field;
+ (int32_t)typeEnumOfField:(void *)field;
+ (BOOL)copyStaticFieldValue:(void *)field toBuffer:(void *)buffer;
+ (void)setStaticFieldValue:(void *)field fromBuffer:(void *)buffer;
+ (BOOL)copyInstanceFieldValue:(void *)field onInstance:(void *)obj toBuffer:(void *)buffer;
+ (void)setInstanceFieldValue:(void *)field onInstance:(void *)obj fromBuffer:(void *)buffer;

+ (void *)findFirstLiveInstanceOfClass:(void *)klass;

+ (void *)classOfInstance:(void *)obj;

+ (void *)reflectionTypeForClass:(void *)klass;

+ (NSString *)nsStringFromIl2CppString:(void *)il2cppString;

+ (void *)il2CppStringFromNSString:(NSString *)string;

+ (const void *)paramTypeForMethod:(const void *)method index:(uint32_t)index;

+ (void *)classFromType:(const void *)type;

+ (void *)newObjectForClass:(void *)klass;

+ (void *)nativeFunctionPointerForMethod:(const void *)method;

+ (BOOL)classIsValueType:(void *)klass;
+ (BOOL)classIsEnum:(void *)klass;
+ (BOOL)classIsInterface:(void *)klass;
+ (uint32_t)valueSizeOfClass:(void *)klass;
+ (void *)parentOfClass:(void *)klass;
+ (BOOL)class:(void *)source isAssignableTo:(void *)target;
+ (void *)inflateGenericClass:(void *)genericDef withClasses:(void * _Nullable * _Nullable)classes count:(int)count;
+ (void *)arrayClassForElement:(void *)elem rank:(int)rank;
+ (void *)newArrayForClass:(void *)arrayClass length:(uint32_t)length;
+ (uint32_t)lengthOfArray:(void *)array;
+ (void *)elementAddressOfArray:(void *)array index:(uint32_t)index elementSize:(uint32_t)size;
+ (void *)elementClassOfArrayClass:(void *)arrayClass;
+ (const void *)typeOfField:(void *)field;
+ (int32_t)offsetOfField:(void *)field;
+ (uint32_t)lengthOfIl2CppString:(void *)str;
+ (const uint16_t *)stringCharsOfIl2CppString:(void *)str;
+ (const char *)nameOfClass:(void *)klass;
+ (const void *)returnTypeForMethod:(const void *)method;
+ (uint32_t)flagsOfMethod:(const void *)method;
+ (void *)findMethodInClass:(void *)klass name:(const char *)name paramCount:(int)count;
+ (int)patchVtableOfClass:(void *)baseClass method:(void *)method replacement:(void *)replacement;
+ (const char *)nameOfParamOfMethod:(const void *)method index:(uint32_t)index;
+ (BOOL)isByRefType:(const void *)type;
+ (const void *)elementTypeOfType:(const void *)type;
+ (void *)methodInClass:(void *)klass name:(const char *)name paramCount:(int)count;
+ (void *)nestedClassOfClass:(void *)klass name:(const char *)name;
+ (int32_t)typeEnumOfType:(const void *)type;
+ (void *)unboxObject:(void *)obj;
+ (void *)boxValue:(void *)data forClass:(void *)klass;
+ (void *)il2CppStringFromUTF16:(const uint16_t *)chars length:(uint32_t)length;

@end

typedef NS_ENUM(NSInteger, ZSFieldKind) {
    ZSFieldKindBool,
    ZSFieldKindInteger,
    ZSFieldKindFloat,
};

@interface ZSLiveField : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic, assign) ZSFieldKind kind;
@property (nonatomic, assign) double currentValue;
@property (nonatomic, assign) int32_t typeEnum;
@end

FOUNDATION_EXPORT NSArray<NSString *> *zs_field_browser_categories(void);
FOUNDATION_EXPORT NSArray<NSDictionary *> *zs_field_browser_entries_for_category(NSString *category);
FOUNDATION_EXPORT NSUInteger zs_field_browser_count_for_category(NSString *category);

typedef NS_ENUM(NSInteger, ZSFieldBrowserResolution) {
    ZSFieldBrowserResolutionOk,
    ZSFieldBrowserResolutionClassNotFound,
    ZSFieldBrowserResolutionNoEditableFields,
};

FOUNDATION_EXPORT NSArray<ZSLiveField *> *zs_field_browser_fields_for_entry(NSDictionary *entry, ZSFieldBrowserResolution *outResolution);

FOUNDATION_EXPORT double zs_field_browser_get_value(NSDictionary *entry, NSString *fieldName, int32_t typeEnum);
FOUNDATION_EXPORT void zs_field_browser_set_value(NSDictionary *entry, NSString *fieldName, int32_t typeEnum, double value);

NS_ASSUME_NONNULL_END
