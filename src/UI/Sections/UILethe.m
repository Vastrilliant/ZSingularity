#import "UILethe.h"
#import "UIInternal.h"
#import "Lethe.dll.h"
#import "LetheInterpLoader.h"

static const CGFloat kZSLetheDeleteWidth = 72;
static const CGFloat kZSLetheDeleteGap = 8;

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
@end

@implementation ZSLetheModsView

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (!self) return nil;
    self.axis = UILayoutConstraintAxisVertical;
    self.spacing = 8;
    self.translatesAutoresizingMaskIntoConstraints = NO;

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

    __weak typeof(self) weakSelf = self;
    _observer = [NSNotificationCenter.defaultCenter addObserverForName:ZSLetheModsDidChangeNotification
                                                                object:nil
                                                                 queue:NSOperationQueue.mainQueue
                                                            usingBlock:^(NSNotification *note) {
        [weakSelf reload];
    }];
    [self reload];
    return self;
}

- (void)dealloc {
    if (_observer) [NSNotificationCenter.defaultCenter removeObserver:_observer];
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
