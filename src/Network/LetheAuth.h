#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface LetheAuth : NSObject

+ (nullable NSString *)token;
+ (void)signInWithCompletion:(void (^)(NSString *message))completion;

@end

NS_ASSUME_NONNULL_END
