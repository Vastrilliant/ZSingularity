#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface LetheRedirect : NSObject

+ (BOOL)isLoggingEnabled;
+ (void)setLoggingEnabled:(BOOL)enabled;

@end

NS_ASSUME_NONNULL_END
