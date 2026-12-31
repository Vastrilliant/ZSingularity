#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

typedef void (^ZSLetheDllUpdateCompletion)(NSArray<NSDictionary *> * _Nullable updates, NSString * _Nullable error);

@interface LetheInterpLoader : NSObject

+ (BOOL)dllModsEnabled;
+ (void)setDllModsEnabled:(BOOL)enabled;
+ (BOOL)mTCustomScriptsEnabled;
+ (void)setMTCustomScriptsEnabled:(BOOL)enabled;
+ (BOOL)jitAcquired;
+ (void)startJitCheck;
+ (void)whenJitAcquired:(dispatch_block_t)block;
+ (void)showJitPrompt;
+ (NSString *)jitLastError;
+ (BOOL)loadStaticDlls;
+ (void)prepareManagedRuntimeWithCompletion:(void (^)(BOOL ready))completion;
+ (BOOL)staticAssemblyNamed:(NSString *)name;
+ (void)checkForDllUpdatesWithCompletion:(ZSLetheDllUpdateCompletion)completion;
+ (void)installDllUpdatesWithCompletion:(void (^)(BOOL success, NSString *message))completion;
+ (void)startDllLoading;
+ (NSArray<NSString *> *)dllStatusLinesForMod:(NSDictionary *)mod;

@end

NS_ASSUME_NONNULL_END
