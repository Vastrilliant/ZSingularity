#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const ZSJitPairingDidChangeNotification;

@interface ZSJitHelper : NSObject

+ (BOOL)helperAvailable;
+ (NSArray<NSString *> *)helperBundleIdentifiers;
+ (BOOL)pairingAvailable;
+ (BOOL)hasPairing;
+ (nullable NSData *)pairingData;
+ (BOOL)storePairingData:(NSData *)data;
+ (void)clearPairing;
+ (BOOL)pairingInProgress;
+ (nullable NSString *)pairingPin;
+ (BOOL)loopbackVPNPresentWithDetail:(NSString * _Nullable * _Nullable)outDetail;
+ (void)beginPairingWithCompletion:(void (^)(BOOL success, NSString *message))completion;
+ (void)cancelPairing;
+ (void)enableJitWithCompletion:(void (^)(BOOL success, NSString *message))completion;

@end

NS_ASSUME_NONNULL_END
