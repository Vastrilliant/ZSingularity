#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const ZSLetheModsDidChangeNotification;

@interface LetheMods : NSObject

+ (NSArray<NSDictionary *> *)mods;
+ (NSArray<NSString *> *)importModsAtURL:(NSURL *)url;
+ (void)linkStaticMods;
+ (void)setEnabled:(BOOL)enabled forModID:(NSString *)modID;
+ (void)deleteModID:(NSString *)modID;
+ (NSString *)statusForMod:(NSDictionary *)mod;
+ (void)startContentLoading;
+ (void)syncWithUserAuth:(NSDictionary *)userAuth completion:(dispatch_block_t)completion;

@end

NS_ASSUME_NONNULL_END
