#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

typedef void (^ZSLetheDllUpdateCompletion)(NSArray<NSDictionary *> * _Nullable updates, NSString * _Nullable error);

@interface LetheInterpLoader : NSObject

+ (BOOL)dllModsEnabled;
+ (void)setDllModsEnabled:(BOOL)enabled;
+ (BOOL)mTCustomScriptsEnabled;
+ (void)setMTCustomScriptsEnabled:(BOOL)enabled;
+ (BOOL)loadStaticDlls;
+ (BOOL)staticAssemblyNamed:(NSString *)name;
+ (void)checkForDllUpdatesWithCompletion:(ZSLetheDllUpdateCompletion)completion;
+ (void)installDllUpdatesWithCompletion:(void (^)(BOOL success, NSString *message))completion;
+ (void)startDllLoading;

@end

NS_ASSUME_NONNULL_END
