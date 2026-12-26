#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface LetheInterpLoader : NSObject

+ (BOOL)dllModsEnabled;
+ (void)setDllModsEnabled:(BOOL)enabled;
+ (BOOL)mTCustomScriptsEnabled;
+ (void)setMTCustomScriptsEnabled:(BOOL)enabled;
+ (BOOL)loadStaticDlls;
+ (BOOL)staticAssemblyNamed:(NSString *)name;
+ (void)startDllLoading;

@end

NS_ASSUME_NONNULL_END
