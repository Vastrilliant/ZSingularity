#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const ZSJitPairingDidChangeNotification;

typedef NS_ENUM(NSInteger, ZSJitLoopbackStatus) {
    ZSJitLoopbackStatusMissing = 0,
    ZSJitLoopbackStatusReachable = 1,
    ZSJitLoopbackStatusBlocked = 2,
};

@interface ZSJitHelper : NSObject

+ (BOOL)helperAvailable;
+ (NSArray<NSString *> *)helperBundleIdentifiers;
+ (BOOL)pairingAvailable;
+ (BOOL)hasPairing;
+ (nullable NSData *)pairingData;
+ (BOOL)storePairingData:(NSData *)data;
+ (BOOL)isValidPairingData:(NSData *)data;
+ (BOOL)importPairingData:(NSData *)data error:(NSString * _Nullable * _Nullable)outError;
+ (void)clearPairing;
+ (BOOL)pairingInProgress;
+ (nullable NSString *)pairingPin;
+ (NSString *)deviceAddress;
+ (void)setDeviceAddress:(NSString *)address;
+ (BOOL)isValidIPv4Address:(NSString *)address;
+ (ZSJitLoopbackStatus)loopbackVPNStatusWithDetail:(NSString * _Nullable * _Nullable)outDetail;
+ (BOOL)loopbackVPNPresentWithDetail:(NSString * _Nullable * _Nullable)outDetail;
+ (void)beginPairingWithCompletion:(void (^)(BOOL success, NSString *message))completion;
+ (void)cancelPairing;
+ (void)enableJitWithCompletion:(void (^)(BOOL success, NSString *message))completion;

@end

NS_ASSUME_NONNULL_END
