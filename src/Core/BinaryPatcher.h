#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern NSString * const kZSBinaryPatcherErrorDomain;

@interface ZSBinaryPatcher : NSObject

+ (nullable NSString *)bundledUnityFrameworkPath;

+ (void)patchBundledUnityFrameworkWithCompletion:(void (^)(BOOL applied, NSString *summary, NSError * _Nullable error))completion;

+ (BOOL)patchFileAtPath:(NSString *)path
                applied:(BOOL *)applied
                summary:(NSString * _Nullable * _Nullable)summary
                  error:(NSError * _Nullable * _Nullable)error;

@end

NS_ASSUME_NONNULL_END
