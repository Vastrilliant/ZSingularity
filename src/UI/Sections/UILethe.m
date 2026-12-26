#import "UILethe.h"
#import "UIInternal.h"
#import "Lethe.dll.h"
#import "LetheInterpLoader.h"
#import "jit/ZSJitHelper.h"

static const CGFloat kZSLetheDeleteWidth = 72;
static const CGFloat kZSLetheDeleteGap = 8;

@interface ZSJitPairingPicker : NSObject <UIDocumentPickerDelegate>
@property (nonatomic, copy) void (^completion)(NSURL *url);
@end

@implementation ZSJitPairingPicker
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    if (self.completion && urls.firstObject) self.completion(urls.firstObject);
}
@end

@interface ZSLetheModCard : UIView <UIGestureRecognizerDelegate>
@property (nonatomic, copy) NSString *modID;
@property (nonatomic, strong) UIView *card;
@property (nonatomic, strong) UIButton *deleteButton;
@property (nonatomic, weak) UILabel *statusLabel;
@property (nonatomic, assign) BOOL open;
@end

@implementation ZSLetheModCard

- (instancetype)initWithMod:(NSDictionary *)mod {
    self = [super initWithFrame:CGRectZero];
    if (!self) return nil;
    _modID = [mod[@"id"] copy];
    self.translatesAutoresizingMaskIntoConstraints = NO;

    ZSRow *row = zs_make_switch_row(mod[@"name"], [mod[@"enabled"] boolValue]);
    zs_add_unavailable_subtext(row, [LetheMods statusForMod:mod]);
    for (UIView *view in row.subviews) {
        if ([view isKindOfClass:UILabel.class] && view != row.titleLabel) _statusLabel = (UILabel *)view;
    }
    NSString *modID = _modID;
    [row.toggle addAction:[UIAction actionWithHandler:^(__kindof UIAction *action) {
        [LetheMods setEnabled:((UISwitch *)action.sender).isOn forModID:modID];
    }] forControlEvents:UIControlEventValueChanged];

    _deleteButton = [UIButton buttonWithType:UIButtonTypeSystem];
    _deleteButton.translatesAutoresizingMaskIntoConstraints = NO;
    [_deleteButton setTitle:@"Delete" forState:UIControlStateNormal];
    [_deleteButton setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    _deleteButton.titleLabel.font = zs_mono_font(11, UIFontWeightSemibold);
    _deleteButton.backgroundColor = UIColor.systemRedColor;
    _deleteButton.layer.cornerRadius = 14;
    _deleteButton.layer.cornerCurve = kCACornerCurveContinuous;
    _deleteButton.alpha = 0;
    _deleteButton.userInteractionEnabled = NO;
    [_deleteButton addAction:[UIAction actionWithHandler:^(__kindof UIAction *action) {
        [LetheMods deleteModID:modID];
    }] forControlEvents:UIControlEventTouchUpInside];
    [self addSubview:_deleteButton];

    _card = zs_make_grouped_action_card(@[row]);
    _card.layer.borderWidth = 1;
    _card.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addSubview:_card];

    [NSLayoutConstraint activateConstraints:@[
        [_card.topAnchor constraintEqualToAnchor:self.topAnchor],
        [_card.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
        [_card.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
        [_card.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
        [_deleteButton.topAnchor constraintEqualToAnchor:self.topAnchor],
        [_deleteButton.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
        [_deleteButton.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
        [_deleteButton.widthAnchor constraintEqualToConstant:kZSLetheDeleteWidth],
    ]];

    UIPanGestureRecognizer *pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(panned:)];
    pan.delegate = self;
    [self addGestureRecognizer:pan];
    [self addGestureRecognizer:[[UILongPressGestureRecognizer alloc] initWithTarget:self action:@selector(held:)]];
    return self;
}

- (void)setOpen:(BOOL)open animated:(BOOL)animated {
    _open = open;
    self.deleteButton.userInteractionEnabled = open;
    [UIView animateWithDuration:animated ? 0.22 : 0 animations:^{
        self.deleteButton.alpha = open ? 1 : 0;
        self.card.transform = open ? CGAffineTransformMakeTranslation(-(kZSLetheDeleteWidth + kZSLetheDeleteGap), 0)
                                   : CGAffineTransformIdentity;
    }];
}

- (void)held:(UILongPressGestureRecognizer *)gesture {
    if (gesture.state != UIGestureRecognizerStateBegan) return;
    [[UIImpactFeedbackGenerator new] impactOccurred];
    [self setOpen:!self.open animated:YES];
}

- (void)panned:(UIPanGestureRecognizer *)gesture {
    CGFloat full = kZSLetheDeleteWidth + kZSLetheDeleteGap;
    CGFloat offset = MIN(0, MAX(-full, (self.open ? -full : 0) + [gesture translationInView:self].x));
    if (gesture.state == UIGestureRecognizerStateChanged) {
        self.card.transform = CGAffineTransformMakeTranslation(offset, 0);
        self.deleteButton.alpha = -offset / full;
    } else if (gesture.state == UIGestureRecognizerStateEnded || gesture.state == UIGestureRecognizerStateCancelled) {
        [self setOpen:offset < -full / 2 animated:YES];
    }
}

- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)gestureRecognizer {
    if (![gestureRecognizer isKindOfClass:UIPanGestureRecognizer.class]) return YES;
    CGPoint velocity = [(UIPanGestureRecognizer *)gestureRecognizer velocityInView:self];
    return fabs(velocity.x) > fabs(velocity.y) && (velocity.x < 0 || self.open);
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer *)gestureRecognizer shouldBeRequiredToFailByGestureRecognizer:(UIGestureRecognizer *)other {
    return [gestureRecognizer isKindOfClass:UIPanGestureRecognizer.class] && [other isKindOfClass:UIPanGestureRecognizer.class];
}

@end

@interface ZSLetheModsView () <UIDocumentPickerDelegate>
@property (nonatomic, strong) id observer;
@property (nonatomic, strong) id jitObserver;
@property (nonatomic, strong) id pairingObserver;
@property (nonatomic, strong) ZSJitPairingPicker *pairingPicker;
@property (nonatomic, strong) UIButton *jitButton;
@property (nonatomic, strong) UIButton *jitAddressButton;
@property (nonatomic, strong) UILabel *jitLabel;
@property (nonatomic, strong) UIButton *updateButton;
@property (nonatomic, strong) UILabel *updateLabel;
@property (nonatomic, copy) NSArray<NSDictionary *> *pendingUpdates;
@property (nonatomic, assign) BOOL checkingUpdates;
@end

@implementation ZSLetheModsView

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (!self) return nil;
    self.axis = UILayoutConstraintAxisVertical;
    self.spacing = 8;
    self.translatesAutoresizingMaskIntoConstraints = NO;

    self.jitButton = zs_make_grouped_action_button(@"Enable JIT", [UIColor colorWithRed:0.55 green:0.42 blue:1.0 alpha:1.0]);
    [self.jitButton addTarget:self action:@selector(enableJitTapped) forControlEvents:UIControlEventTouchUpInside];
    self.jitAddressButton = zs_make_grouped_action_button(@"JIT Device Address", [UIColor colorWithRed:0.55 green:0.42 blue:1.0 alpha:1.0]);
    [self.jitAddressButton addTarget:self action:@selector(editJitAddressTapped) forControlEvents:UIControlEventTouchUpInside];
    UIView *jitCard = zs_make_grouped_action_card(@[self.jitButton, self.jitAddressButton]);
    jitCard.layer.borderWidth = 1;
    jitCard.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addArrangedSubview:jitCard];

    UIButton *importPairingButton = zs_make_grouped_action_button(@"Import Pairing File", [UIColor colorWithRed:0.55 green:0.42 blue:1.0 alpha:1.0]);
    [importPairingButton addTarget:self action:@selector(importPairingTapped) forControlEvents:UIControlEventTouchUpInside];
    UIButton *removePairingButton = zs_make_grouped_action_button(@"Remove Pairing", [UIColor colorWithRed:0.55 green:0.42 blue:1.0 alpha:1.0]);
    [removePairingButton addTarget:self action:@selector(removePairingTapped) forControlEvents:UIControlEventTouchUpInside];
    UIView *pairingCard = zs_make_grouped_action_card(@[importPairingButton, removePairingButton]);
    pairingCard.layer.borderWidth = 1;
    pairingCard.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addArrangedSubview:pairingCard];

    ZSRow *autoJitRow = zs_make_switch_row(@"Enable JIT on startup", [LetheInterpLoader jitAutoEnable]);
    zs_add_unavailable_subtext(autoJitRow, @"Acquires JIT before any managed DLL or BepInEx component is allowed to run.");
    [autoJitRow.toggle addAction:[UIAction actionWithHandler:^(__kindof UIAction *action) {
        [LetheInterpLoader setJitAutoEnable:((UISwitch *)action.sender).isOn];
    }] forControlEvents:UIControlEventValueChanged];
    UIView *autoJitCard = zs_make_grouped_action_card(@[autoJitRow]);
    autoJitCard.layer.borderWidth = 1;
    autoJitCard.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addArrangedSubview:autoJitCard];

    UILabel *jitLabel = [[UILabel alloc] init];
    jitLabel.translatesAutoresizingMaskIntoConstraints = NO;
    jitLabel.textColor = [UIColor colorWithWhite:1 alpha:0.6];
    jitLabel.font = zs_mono_font(10, UIFontWeightRegular);
    jitLabel.numberOfLines = 0;
    self.jitLabel = jitLabel;
    [self addArrangedSubview:jitLabel];
    [self refreshJitState];

    UIButton *loadButton = zs_make_grouped_action_button(@"Load Mods", [UIColor colorWithRed:0.55 green:0.42 blue:1.0 alpha:1.0]);
    [loadButton addTarget:self action:@selector(loadTapped) forControlEvents:UIControlEventTouchUpInside];
    UIView *loadCard = zs_make_grouped_action_card(@[loadButton]);
    loadCard.layer.borderWidth = 1;
    loadCard.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addArrangedSubview:loadCard];

    ZSRow *dllRow = zs_make_switch_row(@"Load DLL mods", [LetheInterpLoader dllModsEnabled]);
    zs_add_unavailable_subtext(dllRow, @"Runs mod DLLs from custom_dlls folders or imported .dll files at launch.");
    [dllRow.toggle addAction:[UIAction actionWithHandler:^(__kindof UIAction *action) {
        [LetheInterpLoader setDllModsEnabled:((UISwitch *)action.sender).isOn];
    }] forControlEvents:UIControlEventValueChanged];
    UIView *dllCard = zs_make_grouped_action_card(@[dllRow]);
    dllCard.layer.borderWidth = 1;
    dllCard.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addArrangedSubview:dllCard];

    ZSRow *mtRow = zs_make_switch_row(@"Run MTCustomScripts", [LetheInterpLoader mTCustomScriptsEnabled]);
    zs_add_unavailable_subtext(mtRow, @"Loads MTCustomScripts.dll from mods. Needed by mods that depend on it; takes effect at launch.");
    [mtRow.toggle addAction:[UIAction actionWithHandler:^(__kindof UIAction *action) {
        [LetheInterpLoader setMTCustomScriptsEnabled:((UISwitch *)action.sender).isOn];
    }] forControlEvents:UIControlEventValueChanged];
    UIView *mtCard = zs_make_grouped_action_card(@[mtRow]);
    mtCard.layer.borderWidth = 1;
    mtCard.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addArrangedSubview:mtCard];

    self.updateButton = zs_make_grouped_action_button(@"Check DLL Updates", [UIColor colorWithRed:0.55 green:0.42 blue:1.0 alpha:1.0]);
    [self.updateButton addTarget:self action:@selector(updateButtonTapped) forControlEvents:UIControlEventTouchUpInside];
    UIView *updateCard = zs_make_grouped_action_card(@[self.updateButton]);
    updateCard.layer.borderWidth = 1;
    updateCard.layer.borderColor = [zs_accent_green_color() colorWithAlphaComponent:0.2].CGColor;
    [self addArrangedSubview:updateCard];

    UILabel *updateLabel = [[UILabel alloc] init];
    updateLabel.translatesAutoresizingMaskIntoConstraints = NO;
    updateLabel.textColor = [UIColor colorWithWhite:1 alpha:0.6];
    updateLabel.font = zs_mono_font(10, UIFontWeightRegular);
    updateLabel.numberOfLines = 0;
    updateLabel.text = @"Checks api.lethelc.site for newer Lethe, ModularSkillScripts and motions DLLs.";
    self.updateLabel = updateLabel;
    [self addArrangedSubview:updateLabel];

    __weak typeof(self) weakSelf = self;
    _observer = [NSNotificationCenter.defaultCenter addObserverForName:ZSLetheModsDidChangeNotification
                                                                object:nil
                                                                 queue:NSOperationQueue.mainQueue
                                                            usingBlock:^(NSNotification *note) {
        [weakSelf reload];
    }];
    _jitObserver = [NSNotificationCenter.defaultCenter addObserverForName:ZSJitDidChangeNotification
                                                                   object:nil
                                                                    queue:NSOperationQueue.mainQueue
                                                               usingBlock:^(NSNotification *note) {
        [weakSelf refreshJitState];
    }];
    _pairingObserver = [NSNotificationCenter.defaultCenter addObserverForName:ZSJitPairingDidChangeNotification
                                                                       object:nil
                                                                        queue:NSOperationQueue.mainQueue
                                                                   usingBlock:^(NSNotification *note) {
        [weakSelf refreshJitState];
    }];
    [self reload];
    dispatch_async(dispatch_get_main_queue(), ^{
        [weakSelf checkDllUpdates];
    });
    return self;
}

- (void)dealloc {
    if (_observer) [NSNotificationCenter.defaultCenter removeObserver:_observer];
    if (_jitObserver) [NSNotificationCenter.defaultCenter removeObserver:_jitObserver];
    if (_pairingObserver) [NSNotificationCenter.defaultCenter removeObserver:_pairingObserver];
}

- (void)refreshJitState {
    BOOL acquired = [LetheInterpLoader jitAcquired];
    [self.jitButton setTitle:acquired ? @"JIT Enabled" : @"Enable JIT" forState:UIControlStateNormal];
    [self.jitAddressButton setTitle:[NSString stringWithFormat:@"JIT Device Address: %@", [ZSJitHelper deviceAddress]] forState:UIControlStateNormal];
    NSString *error = [LetheInterpLoader jitLastError];
    NSString *pin = [ZSJitHelper pairingPin];
    if (acquired) {
        self.jitLabel.text = @"JIT: enabled";
    } else if ([ZSJitHelper pairingInProgress]) {
        self.jitLabel.text = pin.length > 0
            ? [NSString stringWithFormat:@"JIT pairing: enter code %@ in Settings > Privacy & Security > Developer Mode > Pair with ZSingularity.", pin]
            : @"JIT pairing: open Settings > Privacy & Security > Developer Mode and pair with ZSingularity.";
    } else if (error.length > 0) {
        self.jitLabel.text = [NSString stringWithFormat:@"JIT: not enabled (%@)", error];
    } else if ([ZSJitHelper hasPairing]) {
        self.jitLabel.text = @"JIT: not enabled. Pairing file stored — tap Enable JIT.";
        [self refreshVpnHint];
    } else {
        self.jitLabel.text = @"JIT: not enabled. Nothing runs until JIT is acquired.";
        [self refreshVpnHint];
    }
}

- (void)refreshVpnHint {
    if ([LetheInterpLoader jitAcquired] || [ZSJitHelper pairingInProgress] || [LetheInterpLoader jitLastError].length > 0) return;
    __weak typeof(self) weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *detail = nil;
        ZSJitLoopbackStatus vpn = [ZSJitHelper loopbackVPNStatusWithDetail:&detail];
        dispatch_async(dispatch_get_main_queue(), ^{
            ZSLetheModsView *strongSelf = weakSelf;
            if (!strongSelf || [LetheInterpLoader jitAcquired] || [ZSJitHelper pairingInProgress]) return;
            if (vpn == ZSJitLoopbackStatusMissing) {
                strongSelf.jitLabel.text = [NSString stringWithFormat:@"JIT: not enabled — LocalDevVPN is not routing %@ (%@). Connect LocalDevVPN; on iOS 26.4+ set LocalDevVPN's IPs inside your Wi-Fi subnet.", [ZSJitHelper deviceAddress], detail ?: @"unreachable"];
            } else if (vpn == ZSJitLoopbackStatusBlocked) {
                strongSelf.jitLabel.text = [NSString stringWithFormat:@"JIT: not enabled — LocalDevVPN is present, but connecting to %@ was blocked (%@). On iOS 26.4+ set LocalDevVPN's device and tunnel IPs inside your Wi-Fi subnet (same mask as your router) and enter the tunnel IP in JIT Device Address.", [ZSJitHelper deviceAddress], detail ?: @"unknown"];
            }
        });
    });
}

- (void)showJitAlertWithTitle:(NSString *)title message:(NSString *)message {
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:title
                                                                   message:message
                                                            preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    dispatch_async(dispatch_get_main_queue(), ^{
        [zs_key_window().rootViewController presentViewController:alert animated:YES completion:nil];
    });
}

- (void)importPairingTapped {
    ZSJitPairingPicker *picker = [ZSJitPairingPicker new];
    __weak typeof(self) weakSelf = self;
    picker.completion = ^(NSURL *url) {
        BOOL scoped = [url startAccessingSecurityScopedResource];
        NSData *data = [NSData dataWithContentsOfURL:url];
        if (scoped) [url stopAccessingSecurityScopedResource];
        NSString *error = nil;
        BOOL ok = data.length > 0 && [ZSJitHelper importPairingData:data error:&error];
        [LetheInterpLoader clearJitMessage];
        [weakSelf refreshJitState];
        [weakSelf showJitAlertWithTitle:ok ? @"Pairing File Imported" : @"Pairing File Failed"
                                  message:ok ? @"The pairing file was saved. Tap Enable JIT to attach the debugger." : (error ?: @"Could not read the pairing file.")];
    };
    self.pairingPicker = picker;

    UIDocumentPickerViewController *pickerVC = nil;
    if (@available(iOS 14.0, *)) {
        pickerVC = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeData, UTTypeItem]];
    } else {
        pickerVC = [[UIDocumentPickerViewController alloc] initWithDocumentTypes:@[@"public.data", @"public.item"] inMode:UIDocumentPickerModeOpen];
    }
    pickerVC.delegate = picker;
    [zs_key_window().rootViewController presentViewController:pickerVC animated:YES completion:nil];
}

- (void)removePairingTapped {
    [ZSJitHelper clearPairing];
    [LetheInterpLoader clearJitMessage];
    [self refreshJitState];
    [self showJitAlertWithTitle:@"Pairing Removed" message:@"The stored pairing was removed. The next Enable JIT will ask you to pair again."];
}

- (void)enableJitTapped {
    if ([LetheInterpLoader jitAcquired]) return;
    self.jitButton.enabled = NO;
    [self.jitButton setTitle:@"Enabling JIT..." forState:UIControlStateNormal];
    __weak typeof(self) weakSelf = self;
    [LetheInterpLoader acquireJitWithCompletion:^(BOOL acquired) {
        ZSLetheModsView *strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf.jitButton.enabled = YES;
        [strongSelf refreshJitState];
    }];
}

- (void)editJitAddressTapped {
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"JIT Device Address"
                                                                   message:@"The loopback VPN address StikJIT connects to (default 10.7.0.1). On iOS 26.4+, set LocalDevVPN's device and tunnel IPs inside your Wi-Fi subnet and enter the tunnel IP here."
                                                            preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField *textField) {
        textField.text = [ZSJitHelper deviceAddress];
        textField.keyboardType = UIKeyboardTypeNumbersAndPunctuation;
        textField.autocorrectionType = UITextAutocorrectionTypeNo;
    }];
    __weak typeof(self) weakSelf = self;
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Save" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        NSString *address = alert.textFields.firstObject.text;
        if (![ZSJitHelper isValidIPv4Address:address]) {
            [weakSelf showJitAlertWithTitle:@"Invalid Address" message:@"Enter an IPv4 address such as 10.7.0.1."];
            return;
        }
        [ZSJitHelper setDeviceAddress:address];
        [LetheInterpLoader clearJitMessage];
        [weakSelf refreshJitState];
    }]];
    dispatch_async(dispatch_get_main_queue(), ^{
        [zs_key_window().rootViewController presentViewController:alert animated:YES completion:nil];
    });
}

- (void)checkDllUpdates {
    if (self.checkingUpdates) return;
    self.checkingUpdates = YES;
    self.updateButton.enabled = NO;
    [self.updateButton setTitle:@"Checking DLL updates..." forState:UIControlStateNormal];
    __weak typeof(self) weakSelf = self;
    [LetheInterpLoader checkForDllUpdatesWithCompletion:^(NSArray<NSDictionary *> *updates, NSString *error) {
        ZSLetheModsView *strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf.checkingUpdates = NO;
        strongSelf.updateButton.enabled = YES;
        strongSelf.pendingUpdates = updates ?: @[];
        NSMutableArray<NSString *> *available = [NSMutableArray array];
        NSMutableArray<NSString *> *failures = [NSMutableArray array];
        for (NSDictionary *entry in strongSelf.pendingUpdates) {
            if (entry[@"error"]) {
                [failures addObject:[NSString stringWithFormat:@"%@: %@", entry[@"name"], entry[@"error"]]];
                continue;
            }
            if (![entry[@"needsUpdate"] boolValue]) continue;
            BOOL installed = [entry[@"installed"] boolValue];
            [available addObject:installed ? entry[@"name"] : [NSString stringWithFormat:@"%@ (not installed)", entry[@"name"]]];
        }
        if (available.count > 0) {
            [strongSelf.updateButton setTitle:[NSString stringWithFormat:@"Install DLL Updates (%lu)", (unsigned long)available.count]
                                      forState:UIControlStateNormal];
            strongSelf.updateLabel.text = [NSString stringWithFormat:@"Update available: %@", [available componentsJoinedByString:@", "]];
            if (failures.count > 0) {
                strongSelf.updateLabel.text = [strongSelf.updateLabel.text stringByAppendingFormat:@"\n%@", [failures componentsJoinedByString:@"\n"]];
            }
            return;
        }
        [strongSelf.updateButton setTitle:@"Check DLL Updates" forState:UIControlStateNormal];
        if (failures.count > 0) {
            strongSelf.updateLabel.text = [NSString stringWithFormat:@"Update check failed: %@", [failures componentsJoinedByString:@"; "]];
        } else if (error.length > 0) {
            strongSelf.updateLabel.text = [NSString stringWithFormat:@"Update check failed: %@", error];
        } else {
            strongSelf.updateLabel.text = @"All DLLs are up to date.";
        }
    }];
}

- (void)updateButtonTapped {
    NSMutableArray<NSString *> *needed = [NSMutableArray array];
    for (NSDictionary *entry in self.pendingUpdates) {
        if (!entry[@"error"] && [entry[@"needsUpdate"] boolValue]) [needed addObject:entry[@"name"]];
    }
    if (needed.count == 0) {
        [self checkDllUpdates];
        return;
    }
    if (self.checkingUpdates) return;
    self.checkingUpdates = YES;
    self.updateButton.enabled = NO;
    [self.updateButton setTitle:@"Installing DLL updates..." forState:UIControlStateNormal];
    __weak typeof(self) weakSelf = self;
    [LetheInterpLoader installDllUpdatesWithCompletion:^(BOOL success, NSString *message) {
        ZSLetheModsView *strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf.checkingUpdates = NO;
        strongSelf.updateButton.enabled = YES;
        strongSelf.pendingUpdates = @[];
        [strongSelf.updateButton setTitle:@"Check DLL Updates" forState:UIControlStateNormal];
        strongSelf.updateLabel.text = message;
        UIAlertController *alert = [UIAlertController alertControllerWithTitle:success ? @"DLL Updates Installed" : @"DLL Update Failed"
                                                                       message:message
                                                                preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        dispatch_async(dispatch_get_main_queue(), ^{
            [zs_key_window().rootViewController presentViewController:alert animated:YES completion:nil];
        });
    }];
}

- (NSArray<ZSLetheModCard *> *)cards {
    return [self.arrangedSubviews filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(id view, NSDictionary *bindings) {
        return [view isKindOfClass:ZSLetheModCard.class];
    }]];
}

- (void)reload {
    NSArray<NSDictionary *> *mods = [LetheMods mods];
    NSArray<ZSLetheModCard *> *cards = [self cards];
    if ([[cards valueForKey:@"modID"] isEqualToArray:[mods valueForKey:@"id"]]) {
        for (NSUInteger i = 0; i < cards.count; i++) cards[i].statusLabel.text = [LetheMods statusForMod:mods[i]];
        return;
    }
    for (ZSLetheModCard *card in cards) [card removeFromSuperview];
    for (NSDictionary *mod in mods) [self addArrangedSubview:[[ZSLetheModCard alloc] initWithMod:mod]];
}

- (void)loadTapped {
    UIDocumentPickerViewController *picker = nil;
    if (@available(iOS 14.0, *)) {
        UTType *dllType = [UTType typeWithFilenameExtension:@"dll"];
        NSMutableArray<UTType *> *types = [NSMutableArray arrayWithObjects:UTTypeZIP, UTTypeFolder, UTTypeData, nil];
        if (dllType && ![types containsObject:dllType]) [types addObject:dllType];
        picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types];
    } else {
        picker = [[UIDocumentPickerViewController alloc] initWithDocumentTypes:@[@"public.zip-archive", @"public.folder", @"public.data"]
                                                                        inMode:UIDocumentPickerModeOpen];
    }
    picker.delegate = self;
    picker.allowsMultipleSelection = YES;
    [zs_key_window().rootViewController presentViewController:picker animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    for (NSURL *url in urls) [lines addObjectsFromArray:[LetheMods importModsAtURL:url]];
    if (!lines.count) return;

    UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"Lethe Mods"
                                                                   message:[lines componentsJoinedByString:@"\n"]
                                                            preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    dispatch_async(dispatch_get_main_queue(), ^{
        [zs_key_window().rootViewController presentViewController:alert animated:YES completion:nil];
    });
}

@end
