#import "LetheAuth.h"
#import "ZTweakLog.h"

#import <UIKit/UIKit.h>
#import <Security/Security.h>
#import <dlfcn.h>

static NSString * const kLetheAuthBase = @"https://api.lethelc.site/auth";
static const NSInteger kLetheAuthAttempts = 120;

@interface UIViewController (LetheSafari)
- (instancetype)initWithURL:(NSURL *)url;
@end

static NSDictionary *LAKeychainQuery(void) {
    return @{(__bridge id)kSecClass: (__bridge id)kSecClassGenericPassword,
             (__bridge id)kSecAttrService: @"ZSingularity.Lethe",
             (__bridge id)kSecAttrAccount: @"token"};
}

static BOOL LAStoreToken(NSString *token) {
    SecItemDelete((__bridge CFDictionaryRef)LAKeychainQuery());
    NSMutableDictionary *item = [LAKeychainQuery() mutableCopy];
    item[(__bridge id)kSecValueData] = [token dataUsingEncoding:NSUTF8StringEncoding];
    item[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly;
    OSStatus status = SecItemAdd((__bridge CFDictionaryRef)item, NULL);
    if (status != errSecSuccess) ZLog(@"[Lethe] token not saved, keychain status %d", (int)status);
    return status == errSecSuccess;
}

static BOOL LAIsExpired(NSString *token) {
    NSArray<NSString *> *parts = [token componentsSeparatedByString:@"."];
    if (parts.count != 3) return YES;
    NSString *payload = [[parts[1] stringByReplacingOccurrencesOfString:@"-" withString:@"+"]
                         stringByReplacingOccurrencesOfString:@"_" withString:@"/"];
    while (payload.length % 4) payload = [payload stringByAppendingString:@"="];
    NSData *data = [[NSData alloc] initWithBase64EncodedString:payload options:0];
    if (!data) return YES;
    NSDictionary *claims = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    if (![claims isKindOfClass:NSDictionary.class]) return YES;
    NSNumber *expiry = claims[@"exp"];
    return [expiry isKindOfClass:NSNumber.class] && expiry.doubleValue <= NSDate.date.timeIntervalSince1970;
}

static UIViewController *LATopController(void) {
    UIWindow *window = nil;
    for (UIScene *scene in UIApplication.sharedApplication.connectedScenes) {
        if (![scene isKindOfClass:UIWindowScene.class]) continue;
        for (UIWindow *candidate in ((UIWindowScene *)scene).windows) {
            if (candidate.isKeyWindow) window = candidate;
        }
    }
    UIViewController *controller = window.rootViewController;
    while (controller.presentedViewController) controller = controller.presentedViewController;
    return controller;
}

static void LAPoll(NSString *sessionID, NSInteger attempt, UIViewController *browser, void (^completion)(BOOL, NSString *)) {
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:
        [NSURL URLWithString:[kLetheAuthBase stringByAppendingString:@"/token/poll"]]];
    request.HTTPMethod = @"POST";
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    request.HTTPBody = [NSJSONSerialization dataWithJSONObject:@{@"session_id": sessionID} options:0 error:nil];

    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        NSDictionary *json = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        NSString *token = [json isKindOfClass:NSDictionary.class] ? json[@"token"] : nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            if ([token isKindOfClass:NSString.class] && token.length) {
                BOOL saved = LAStoreToken(token);
                NSString *message = saved ? @"Signed in to Lethe, restart the game" : @"Could not save the Lethe sign-in";
                if (browser.presentingViewController) {
                    [browser dismissViewControllerAnimated:YES completion:^{ completion(saved, message); }];
                } else {
                    completion(saved, message);
                }
            } else if (!browser.presentingViewController) {
                completion(NO, @"Lethe sign-in cancelled");
            } else if (attempt >= kLetheAuthAttempts) {
                [browser dismissViewControllerAnimated:YES completion:^{ completion(NO, @"Lethe sign-in timed out"); }];
            } else {
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
                    LAPoll(sessionID, attempt + 1, browser, completion);
                });
            }
        });
    }] resume];
}

@implementation LetheAuth

+ (NSString *)token {
    NSMutableDictionary *query = [LAKeychainQuery() mutableCopy];
    query[(__bridge id)kSecReturnData] = @YES;
    CFTypeRef result = NULL;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)query, &result) != errSecSuccess) return nil;
    NSString *token = [[NSString alloc] initWithData:(__bridge_transfer NSData *)result encoding:NSUTF8StringEncoding];
    return LAIsExpired(token) ? nil : token;
}

+ (void)signInWithCompletion:(void (^)(BOOL, NSString *))completion {
    dlopen("/System/Library/Frameworks/SafariServices.framework/SafariServices", RTLD_LAZY);
    Class browserClass = NSClassFromString(@"SFSafariViewController");
    UIViewController *top = LATopController();
    if (!browserClass || !top) {
        completion(NO, @"Could not open the sign-in page");
        return;
    }

    NSString *sessionID = NSUUID.UUID.UUIDString;
    NSURL *url = [NSURL URLWithString:[NSString stringWithFormat:@"%@/login?session_id=%@&launcher=true", kLetheAuthBase, sessionID]];
    UIViewController *browser = [(UIViewController *)[browserClass alloc] initWithURL:url];
    [top presentViewController:browser animated:YES completion:nil];
    LAPoll(sessionID, 0, browser, completion);
}

@end
