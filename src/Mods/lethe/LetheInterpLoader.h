#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const ZSJitDidChangeNotification;

typedef void (^ZSLetheDllUpdateCompletion)(NSArray<NSDictionary *> * _Nullable updates, NSString * _Nullable error);

@interface LetheInterpLoader : NSObject

+ (BOOL)dllModsEnabled;
+ (void)setDllModsEnabled:(BOOL)enabled;
+ (BOOL)mTCustomScriptsEnabled;
+ (void)setMTCustomScriptsEnabled:(BOOL)enabled;
+ (BOOL)jitAcquired;
+ (BOOL)jitAutoEnable;
+ (void)setJitAutoEnable:(BOOL)enabled;
+ (BOOL)acquireJit;
+ (void)acquireJitWithCompletion:(void (^)(BOOL acquired))completion;
+ (void)startJitIfNeeded;
+ (NSString *)jitLastError;
+ (void)clearJitMessage;
+ (BOOL)loadStaticDlls;
+ (void)prepareManagedRuntimeWithCompletion:(void (^)(BOOL ready))completion;
+ (BOOL)staticAssemblyNamed:(NSString *)name;
+ (void)checkForDllUpdatesWithCompletion:(ZSLetheDllUpdateCompletion)completion;
+ (void)installDllUpdatesWithCompletion:(void (^)(BOOL success, NSString *message))completion;
+ (void)startDllLoading;

@end

NS_ASSUME_NONNULL_END
