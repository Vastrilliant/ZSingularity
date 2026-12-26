#import "motions.dll.h"
#import "Lethe.dll.h"
#import "Hook.h"
#import "IL2CppIntrospection.h"
#import "ZTweakLog.h"

#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <dlfcn.h>
#include <string.h>

static NSString * const kMotionsPrefix = @"!motions_";
static NSString * const kMotionsDefaultBase = @"10101_YiSang_BaseAppearance";

static NSMutableDictionary<NSString *, NSString *> *gAppearanceBases;
static NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *gAppearanceBundles;
static NSMutableDictionary<NSString *, NSMutableArray<NSValue *> *> *gLoadedBundles;
static NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *gMotionDefinitions;
static NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSDictionary *> *> *gMotionSpecs;
static NSMutableDictionary<NSString *, NSString *> *gAppearanceVFX;
static NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *gSpriteMotions;
static NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSDictionary *> *> *gSpriteMotionSpecs;
static NSMutableDictionary<NSString *, NSArray<NSDictionary *> *> *gProps;
static NSMutableDictionary<NSString *, NSMutableArray<NSValue *> *> *gSpriteFrames;
static NSMutableSet<NSString *> *gSpriteMotionAppearances;
static NSMutableDictionary<NSString *, NSString *> *gDashboardBundles;
static NSMutableDictionary<NSString *, NSString *> *gScreenBundles;
static NSMutableDictionary<NSString *, NSString *> *gProduceBundles;
static NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *gBuffBundles;

static void *gOrigLoadScene;
static void *gOrigEndStage;
static void *gOrigCreateSkin;

static void MotionsLoadAppearanceBundles(void);

static void MLog(NSString *message) {
    ZLog(@"[Motions] %@", message);
}

static NSString *MotionsModsRoot(void) {
    NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    return [support stringByAppendingPathComponent:@"ZSLethe/Mods"];
}

static NSArray<NSString *> *MotionsSubdirectories(NSString *path) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray<NSString *> *names = [[fm contentsOfDirectoryAtPath:path error:nil]
                                   sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
    NSMutableArray<NSString *> *dirs = [NSMutableArray array];
    for (NSString *name in names) {
        NSString *full = [path stringByAppendingPathComponent:name];
        BOOL isDir = NO;
        if ([fm fileExistsAtPath:full isDirectory:&isDir] && isDir) [dirs addObject:full];
    }
    return dirs;
}

static NSArray<NSString *> *MotionsFilesWithExtension(NSString *path, NSString *extension) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *result = [NSMutableArray array];
    for (NSString *relative in [fm enumeratorAtPath:path]) {
        if ([relative.pathExtension caseInsensitiveCompare:extension] != NSOrderedSame) continue;
        NSString *full = [path stringByAppendingPathComponent:relative];
        BOOL isDir = NO;
        if ([fm fileExistsAtPath:full isDirectory:&isDir] && !isDir) [result addObject:full];
    }
    return result;
}

static NSString *MotionsReadAppearanceBase(NSString *appearanceDir) {
    NSString *path = [appearanceDir stringByAppendingPathComponent:@"appearance.json"];
    NSData *data = [NSData dataWithContentsOfFile:path];
    if (!data) return kMotionsDefaultBase;
    id json = [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingAllowFragments error:nil];
    if (![json isKindOfClass:NSDictionary.class]) return kMotionsDefaultBase;
    NSString *base = json[@"base"];
    if (![base isKindOfClass:NSString.class] || base.length == 0) return kMotionsDefaultBase;
    return base;
}

static void MotionsRegisterNamedBundles(NSString *charDir, NSMutableDictionary<NSString *, NSString *> *into, BOOL trimExtension, NSString *label) {
    for (NSString *path in MotionsFilesWithExtension(charDir, @"bundle")) {
        NSString *bundleName = path.lastPathComponent;
        if (trimExtension && bundleName.length > @".bundle".length) bundleName = [bundleName substringToIndex:bundleName.length - @".bundle".length];
        if (into[bundleName]) {
            MLog([NSString stringWithFormat:@"[%@] duplicate bundle '%@' at %@", label, bundleName, path]);
        } else {
            into[bundleName] = path;
        }
    }
}

static void MotionsRegisterBuffBundles(NSString *charDir) {
    NSString *key = charDir.lastPathComponent;
    if (key.length <= @"MOTIONBUFF_".length) return;
    NSString *keyword = [key substringFromIndex:@"MOTIONBUFF_".length];
    NSMutableArray<NSString *> *bundles = gBuffBundles[keyword];
    if (!bundles) {
        bundles = [NSMutableArray array];
        gBuffBundles[keyword] = bundles;
    }
    for (NSString *path in MotionsFilesWithExtension(charDir, @"bundle")) [bundles addObject:path];
}

static BOOL MotionsEnumValue(const char *enumName, NSString *member, int32_t *outValue);
static int32_t MotionsInt(NSDictionary *dict, NSString *key, int32_t fallback);
static double MotionsDouble(NSDictionary *dict, NSString *key, double fallback);
static NSDictionary *MotionsParseAnimationSpec(NSString *motionDir, NSString *label);
static void MotionsLoadSpriteMotions(NSString *charDir, NSString *appearanceID);
static void MotionsParseCharacterVFX(NSString *path, NSString *appearanceID);

static void MotionsRegisterCharacter(NSString *charDir, NSString *appearanceID) {
    NSMutableArray<NSString *> *bundles = gAppearanceBundles[appearanceID];
    if (!bundles) {
        bundles = [NSMutableArray array];
        gAppearanceBundles[appearanceID] = bundles;
    }
    for (NSString *path in MotionsFilesWithExtension(charDir, @"bundle")) [bundles addObject:path];

    for (NSString *relative in [NSFileManager.defaultManager enumeratorAtPath:charDir]) {
        if ([relative.pathExtension caseInsensitiveCompare:@"json"] != NSOrderedSame) continue;
        NSString *fileName = relative.lastPathComponent;
        if ([fileName isEqualToString:@"appearance.json"] || [fileName isEqualToString:@"animation.json"]) continue;
        NSString *full = [charDir stringByAppendingPathComponent:relative];
        if ([fileName hasPrefix:@"CharacterVFX"]) {
            if (!gAppearanceVFX[appearanceID]) gAppearanceVFX[appearanceID] = full;
            continue;
        }
        NSString *parent = full.stringByDeletingLastPathComponent;
        if ([parent isEqualToString:charDir]) {
            NSMutableDictionary<NSString *, NSString *> *defs = gMotionDefinitions[appearanceID];
            if (!defs) {
                defs = [NSMutableDictionary dictionary];
                gMotionDefinitions[appearanceID] = defs;
            }
            NSString *detail = fileName.stringByDeletingPathExtension;
            if (!defs[detail]) defs[detail] = full;
        }
    }

    MotionsLoadSpriteMotions(charDir, appearanceID);
    if (gAppearanceVFX[appearanceID]) MotionsParseCharacterVFX(gAppearanceVFX[appearanceID], appearanceID);

    MLog([NSString stringWithFormat:@"registered %@: %lu bundle(s), %lu definition(s), %lu sprite motion(s), props=%lu, vfx=%@",
          appearanceID, (unsigned long)bundles.count, (unsigned long)gMotionDefinitions[appearanceID].count,
          (unsigned long)gSpriteMotionSpecs[appearanceID].count,
          (unsigned long)gProps[appearanceID].count, gAppearanceVFX[appearanceID] ? @"yes" : @"no"]);
}

static BOOL MotionsObjectAlive(void *object) {
    return object && *(void **)((uint8_t *)object + 0x10);
}

static void *MotionsInvoke(void *instance, void *klass, const char *name, int argCount, void **args) {
    const void *method = klass ? [IL2CppBridge methodOnClass:klass name:name argCount:argCount] : NULL;
    if (!method) return NULL;
    void *exception = NULL;
    void *result = [IL2CppBridge invokeMethod:method onInstance:instance args:args outException:&exception];
    return exception ? NULL : result;
}

static void MotionsRetainUnityObject(void *object) {
    if (!object) return;
    uintptr_t (*gcHandle)(void *, bool) = dlsym(RTLD_DEFAULT, "il2cpp_gchandle_new");
    if (gcHandle) gcHandle(object, false);
    int32_t hideFlags = 61;
    void *args[] = { &hideFlags };
    MotionsInvoke(object, [IL2CppBridge classOfInstance:object], "set_hideFlags", 1, args);
}

static NSMutableData *MotionsDecodePNG(NSString *path, int32_t *outWidth, int32_t *outHeight) {
    CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:path], NULL);
    if (!source) return nil;
    CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
    CFRelease(source);
    if (!image) return nil;
    size_t width = CGImageGetWidth(image);
    size_t height = CGImageGetHeight(image);
    if (!width || !height || width > 4096 || height > 4096) {
        CGImageRelease(image);
        return nil;
    }
    NSMutableData *pixels = [NSMutableData dataWithLength:width * height * 4];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(pixels.mutableBytes, width, height, 8, width * 4, space,
                                                 (CGBitmapInfo)kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(space);
    if (!context) {
        CGImageRelease(image);
        return nil;
    }
    CGContextTranslateCTM(context, 0, height);
    CGContextScaleCTM(context, 1, -1);
    CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);
    CGContextRelease(context);
    CGImageRelease(image);
    uint8_t *bytes = pixels.mutableBytes;
    for (size_t i = 0; i < width * height * 4; i += 4) {
        uint8_t alpha = bytes[i + 3];
        if (!alpha || alpha == 255) continue;
        for (size_t c = 0; c < 3; c++) {
            uint32_t unpremultiplied = (uint32_t)bytes[i + c] * 255u / alpha;
            bytes[i + c] = (uint8_t)(unpremultiplied > 255u ? 255u : unpremultiplied);
        }
    }
    if (outWidth) *outWidth = (int32_t)width;
    if (outHeight) *outHeight = (int32_t)height;
    return pixels;
}

static const void *MotionsTextureConstructor(void *textureClass) {
    void *stringClass = [IL2CppBridge classNamed:"String" inNamespace:"System" assemblyContains:"mscorlib"];
    void *iterator = NULL;
    const void *method;
    while ((method = [IL2CppBridge nextMethodOnClass:textureClass iterator:&iterator])) {
        if (strcmp([IL2CppBridge nameOfMethod:method], ".ctor") || [IL2CppBridge paramCountOfMethod:method] != 8) continue;
        const void *last = [IL2CppBridge paramTypeForMethod:method index:7];
        if (last && [IL2CppBridge classFromType:last] == stringClass) return method;
    }
    return NULL;
}

static void *MotionsCreateSpriteFromPixels(NSMutableData *pixels, int32_t width, int32_t height, float ppu, float pivotX, float pivotY, NSString *filter) {
    void *textureClass = [IL2CppBridge classNamed:"Texture2D" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    void *spriteClass = [IL2CppBridge classNamed:"Sprite" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    if (!pixels || !textureClass || !spriteClass) return NULL;
    const void *constructor = MotionsTextureConstructor(textureClass);
    void *texture = constructor ? [IL2CppBridge newObjectForClass:textureClass] : NULL;
    if (!texture) return NULL;
    int32_t format = 4, mipCount = 1;
    uint8_t linear = 0, uninitialized = 0, ignoreLimit = 1;
    void *ctorArgs[] = { &width, &height, &format, &mipCount, &linear, &uninitialized, &ignoreLimit, NULL };
    void *exception = NULL;
    [IL2CppBridge invokeMethod:constructor onInstance:texture args:ctorArgs outException:&exception];
    if (exception || !MotionsObjectAlive(texture)) return NULL;
    MotionsRetainUnityObject(texture);

    void *data = pixels.mutableBytes;
    int32_t size = (int32_t)pixels.length;
    void *loadArgs[] = { &data, &size };
    MotionsInvoke(texture, textureClass, "LoadRawTextureData", 2, loadArgs);
    MotionsInvoke(texture, textureClass, "Apply", 0, NULL);
    int32_t filterMode = ([filter isKindOfClass:NSString.class] && [filter caseInsensitiveCompare:@"point"] == NSOrderedSame) ? 0 : 1;
    void *filterArgs[] = { &filterMode };
    MotionsInvoke(texture, textureClass, "set_filterMode", 1, filterArgs);
    int32_t wrapMode = 1;
    void *wrapArgs[] = { &wrapMode };
    MotionsInvoke(texture, textureClass, "set_wrapMode", 1, wrapArgs);

    float rect[4] = { 0, 0, (float)width, (float)height };
    float pivot[2] = { pivotX, pivotY };
    uint32_t extrude = 0;
    void *spriteArgs[] = { texture, rect, pivot, &ppu, &extrude };
    void *sprite = MotionsInvoke(NULL, spriteClass, "Create", 5, spriteArgs);
    if (sprite) MotionsRetainUnityObject(sprite);
    return sprite;
}

static double MotionsDoubleFromArray(NSArray *array, NSUInteger index) {
    if (!array || index >= array.count) return 0.0;
    id value = array[index];
    return [value isKindOfClass:NSNumber.class] ? [value doubleValue] : 0.0;
}

static NSArray<NSValue *> *MotionsLoadSpriteFrames(NSString *motionDir, NSString *label, NSDictionary *spec) {
    NSArray *frames = [spec[@"frames"] isKindOfClass:NSArray.class] ? spec[@"frames"] : @[];
    double ppu = MotionsDouble(spec, @"ppu", 200.0);
    if (ppu <= 0.0) ppu = 200.0;
    NSString *filter = [spec[@"filter"] isKindOfClass:NSString.class] ? spec[@"filter"] : @"";
    NSMutableArray<NSValue *> *sprites = [NSMutableArray array];
    for (NSDictionary *frame in frames) {
        if (![frame isKindOfClass:NSDictionary.class]) continue;
        NSString *relative = [frame[@"sprite"] isKindOfClass:NSString.class] ? frame[@"sprite"] : @"";
        if (relative.length == 0) continue;
        NSString *framePath = [motionDir stringByAppendingPathComponent:relative];
        if (![NSFileManager.defaultManager fileExistsAtPath:framePath]) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@' frame '%@' not found, skipping", label, relative]);
            continue;
        }
        double scale = MotionsDouble(frame, @"scale", 1.0);
        double effectivePpu = scale <= 0.0 ? ppu : ppu / scale;
        NSArray *offset = [frame[@"offset"] isKindOfClass:NSArray.class] ? frame[@"offset"] : @[];
        double offsetX = offset.count > 0 ? MotionsDoubleFromArray(offset, 0) : 0.0;
        double offsetY = offset.count > 1 ? MotionsDoubleFromArray(offset, 1) : 0.0;
        int32_t width = 0, height = 0;
        NSMutableData *pixels = MotionsDecodePNG(framePath, &width, &height);
        if (!pixels) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@' frame '%@' could not be decoded, skipping", label, relative]);
            continue;
        }
        float pivotX = width > 0 ? (float)(0.5 - offsetX * effectivePpu / (double)width) : 0.5f;
        float pivotY = height > 0 ? (float)((0.0 - offsetY) * effectivePpu / (double)height) : 0.0f;
        void *sprite = MotionsCreateSpriteFromPixels(pixels, width, height, (float)effectivePpu, pivotX, pivotY, filter);
        if (sprite) [sprites addObject:[NSValue valueWithPointer:sprite]];
    }
    return sprites;
}

static void MotionsLoadSpriteMotions(NSString *charDir, NSString *appearanceID) {
    NSString *motionsDir = [charDir stringByAppendingPathComponent:@"motions"];
    NSMutableDictionary<NSString *, NSDictionary *> *specs = [NSMutableDictionary dictionary];
    for (NSString *dir in MotionsSubdirectories(motionsDir)) {
        NSString *folderName = dir.lastPathComponent;
        NSString *detailName = folderName;
        int32_t variant = 0;
        int32_t probe = 0;
        if (!MotionsEnumValue("MOTION_DETAIL", folderName, &probe)) {
            NSRange underscore = [folderName rangeOfString:@"_" options:NSBackwardsSearch];
            if (underscore.location != NSNotFound && underscore.location > 0 && underscore.location + 1 < folderName.length) {
                NSString *suffix = [folderName substringFromIndex:underscore.location + 1];
                NSCharacterSet *nonDigits = [NSCharacterSet.decimalDigitCharacterSet invertedSet];
                if ([suffix rangeOfCharacterFromSet:nonDigits].location == NSNotFound) {
                    detailName = [folderName substringToIndex:underscore.location];
                    variant = suffix.intValue;
                }
            }
        }
        int32_t detailValue = 0;
        if (!MotionsEnumValue("MOTION_DETAIL", detailName, &detailValue)) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@' is not a known motion name, skipping", folderName]);
            continue;
        }
        if (variant > 0 && ![[detailName substringToIndex:1].lowercaseString isEqualToString:@"s"]) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@' - variants are bundle-only, skipping", folderName]);
            continue;
        }
        NSDictionary *spec = MotionsParseAnimationSpec(dir, folderName);
        if (!spec) continue;
        NSArray<NSValue *> *sprites = MotionsLoadSpriteFrames(dir, folderName, spec);
        if (sprites.count == 0) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@' produced no usable frames. Falling back to bundle.", folderName]);
            continue;
        }
        NSMutableDictionary *stored = [spec mutableCopy];
        stored[@"sprites"] = sprites;
        specs[folderName] = stored;
        [gSpriteMotionAppearances addObject:appearanceID];
        if (!gSpriteFrames[appearanceID]) gSpriteFrames[appearanceID] = [NSMutableArray array];
        for (NSValue *box in sprites) [gSpriteFrames[appearanceID] addObject:box];
        MLog([NSString stringWithFormat:@"[SpriteMotion] Loaded '%@' for %@: %lu frames, %.2fs, %lu sfx",
              folderName, appearanceID, (unsigned long)sprites.count, [spec[@"duration"] doubleValue],
              (unsigned long)[spec[@"sfx"] count]]);
    }
    if (specs.count) gSpriteMotionSpecs[appearanceID] = specs;
}

static int MotionsNaturalCompare(NSString *a, NSString *b) {
    if (!a || !b) return a ? 1 : (b ? -1 : 0);
    NSUInteger i = 0, j = 0;
    NSUInteger alen = a.length, blen = b.length;
    NSCharacterSet *digits = NSCharacterSet.decimalDigitCharacterSet;
    while (i < alen && j < blen) {
        unichar ca = [a characterAtIndex:i];
        unichar cb = [b characterAtIndex:j];
        if ([digits characterIsMember:ca] && [digits characterIsMember:cb]) {
            NSUInteger i0 = i, j0 = j;
            while (i < alen && [digits characterIsMember:[a characterAtIndex:i]]) i++;
            while (j < blen && [digits characterIsMember:[b characterAtIndex:j]]) j++;
            NSString *na = [a substringWithRange:NSMakeRange(i0, i - i0)];
            NSString *nb = [b substringWithRange:NSMakeRange(j0, j - j0)];
            NSUInteger za = 0, zb = 0;
            while (za < na.length && [na characterAtIndex:za] == '0') za++;
            while (zb < nb.length && [nb characterAtIndex:zb] == '0') zb++;
            NSString *ta = [na substringFromIndex:za];
            NSString *tb = [nb substringFromIndex:zb];
            if (ta.length != tb.length) return ta.length < tb.length ? -1 : 1;
            NSComparisonResult r = [ta compare:tb options:NSLiteralSearch];
            if (r != NSOrderedSame) return r == NSOrderedAscending ? -1 : 1;
        } else {
            if (ca != cb) return ca < cb ? -1 : 1;
            i++;
            j++;
        }
    }
    return (int)(alen - i) - (int)(blen - j);
}

static NSDictionary *MotionsDefaultAnimationSpec(NSArray<NSString *> *pngNames) {
    NSArray<NSString *> *sorted = [pngNames sortedArrayUsingComparator:^NSComparisonResult(NSString *a, NSString *b) {
        int r = MotionsNaturalCompare(a, b);
        return r < 0 ? NSOrderedAscending : (r > 0 ? NSOrderedDescending : NSOrderedSame);
    }];
    NSMutableArray<NSDictionary *> *frames = [NSMutableArray array];
    for (NSUInteger i = 0; i < sorted.count; i++) {
        [frames addObject:@{@"t": @((double)i / 12.0), @"sprite": sorted[i], @"scale": @1.0, @"offset": @[@0, @0]}];
    }
    return @{@"duration": @((double)sorted.count / 12.0), @"ppu": @200.0, @"frames": frames, @"sfx": @[]};
}

static NSDictionary *MotionsParseAnimationSpec(NSString *motionDir, NSString *label) {
    NSString *jsonPath = [motionDir stringByAppendingPathComponent:@"animation.json"];
    if ([NSFileManager.defaultManager fileExistsAtPath:jsonPath]) {
        NSData *data = [NSData dataWithContentsOfFile:jsonPath];
        id json = data ? [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingAllowFragments error:nil] : nil;
        if (![json isKindOfClass:NSDictionary.class]) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@/animation.json' rejected - malformed JSON. Falling back to bundle.", label]);
            return nil;
        }
        NSDictionary *spec = json;
        double duration = MotionsDouble(spec, @"duration", 0);
        double ppu = MotionsDouble(spec, @"ppu", 200.0);
        NSArray *frames = [spec[@"frames"] isKindOfClass:NSArray.class] ? spec[@"frames"] : @[];
        if (frames.count == 0) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@/animation.json' rejected - no frames. Falling back to bundle.", label]);
            return nil;
        }
        if (duration <= 0.0) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@/animation.json' rejected - duration must be > 0. Falling back to bundle.", label]);
            return nil;
        }
        if (ppu <= 0.0) {
            MLog([NSString stringWithFormat:@"[SpriteMotion] '%@/animation.json' rejected - ppu must be > 0. Falling back to bundle.", label]);
            return nil;
        }
        NSMutableArray<NSDictionary *> *cleanFrames = [NSMutableArray array];
        for (id rawFrame in frames) {
            if (![rawFrame isKindOfClass:NSDictionary.class]) continue;
            NSDictionary *frame = rawFrame;
            NSString *sprite = [frame[@"sprite"] isKindOfClass:NSString.class] ? frame[@"sprite"] : @"";
            if (sprite.length == 0) {
                MLog([NSString stringWithFormat:@"[SpriteMotion] '%@/animation.json' rejected - a frame has no sprite. Falling back to bundle.", label]);
                return nil;
            }
            double scale = MotionsDouble(frame, @"scale", 1.0);
            if (scale <= 0.0) scale = 1.0;
            NSArray *offset = [frame[@"offset"] isKindOfClass:NSArray.class] && [frame[@"offset"] count] >= 2 ? frame[@"offset"] : @[@0, @0];
            [cleanFrames addObject:@{@"t": @(MotionsDouble(frame, @"t", 0)), @"sprite": sprite, @"scale": @(scale), @"offset": offset}];
        }
        [cleanFrames sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) {
            double ta = [a[@"t"] doubleValue], tb = [b[@"t"] doubleValue];
            return ta < tb ? NSOrderedAscending : (ta > tb ? NSOrderedDescending : NSOrderedSame);
        }];
        NSArray *sfx = [spec[@"sfx"] isKindOfClass:NSArray.class] ? spec[@"sfx"] : @[];
        NSString *filter = [spec[@"filter"] isKindOfClass:NSString.class] ? spec[@"filter"] : @"";
        return @{@"duration": @(duration), @"ppu": @(ppu), @"filter": filter, @"frames": cleanFrames, @"sfx": sfx};
    }
    NSArray<NSString *> *names = [[NSFileManager.defaultManager contentsOfDirectoryAtPath:motionDir error:nil]
                                   filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(NSString *name, NSDictionary *bindings) {
        return [name.pathExtension caseInsensitiveCompare:@"png"] == NSOrderedSame;
    }]];
    if (names.count == 0) return nil;
    MLog([NSString stringWithFormat:@"[SpriteMotion] '%@' has no animation.json; using %lu PNGs at 12.0fps", label, (unsigned long)names.count]);
    return MotionsDefaultAnimationSpec(names);
}

static BOOL MotionsIsLiteral(NSString *value, NSString *literal) {
    return [value isKindOfClass:NSString.class] && [value caseInsensitiveCompare:literal] == NSOrderedSame;
}

static NSString *MotionsValidateAction(NSDictionary *action, BOOL worldAnchored) {
    if (![action isKindOfClass:NSDictionary.class]) return @"an action is null";
    NSString *motion = action[@"motion"];
    if (![motion isKindOfClass:NSString.class] || motion.length == 0) return @"an action has no 'motion'";
    NSString *slot = [action[@"slot"] isKindOfClass:NSString.class] ? action[@"slot"] : @"next";
    if (slot.length > 0 && !MotionsIsLiteral(slot, @"all") && !MotionsIsLiteral(slot, @"next")) {
        NSCharacterSet *nonDigits = [NSCharacterSet.decimalDigitCharacterSet invertedSet];
        if ([slot rangeOfCharacterFromSet:nonDigits].location != NSNotFound) {
            return [NSString stringWithFormat:@"action on motion '%@' has slot '%@' - use \"all\", \"next\", or a 0-based index", motion, slot];
        }
    }
    NSString *kind = [action[@"do"] isKindOfClass:NSString.class] ? action[@"do"] : @"strike";
    NSString *park = [action[@"park"] isKindOfClass:NSString.class] ? action[@"park"] : @"";
    if (MotionsIsLiteral(kind, @"strike")) {
        if (worldAnchored) return [NSString stringWithFormat:@"action on motion '%@' is a strike, but the entry is world-anchored", motion];
        if (park.length == 0) return nil;
        if (!MotionsIsLiteral(park, @"ring") && !MotionsIsLiteral(park, @"hold") && !MotionsIsLiteral(park, @"stack")) {
            return [NSString stringWithFormat:@"unknown park mode '%@' - use \"ring\", \"hold\" or \"stack\"", park];
        }
        double returnAt = MotionsDouble(action, @"returnAt", -1.0);
        if (returnAt >= 0.0) return [NSString stringWithFormat:@"action on motion '%@' sets both 'park' and 'returnAt', which are two different endings - drop one", motion];
        return nil;
    }
    if (MotionsIsLiteral(kind, @"plant")) {
        if (park.length > 0) return [NSString stringWithFormat:@"action on motion '%@' is a plant, and only a strike can park", motion];
        return nil;
    }
    return [NSString stringWithFormat:@"action on motion '%@' has do '%@' - use \"strike\", \"plant\"", motion, kind];
}

static NSString *MotionsValidateProp(NSDictionary *entry, BOOL *outWorld) {
    if (outWorld) *outWorld = NO;
    if (![entry isKindOfClass:NSDictionary.class]) return @"entry is null";
    NSString *folder = [entry[@"folder"] isKindOfClass:NSString.class] ? entry[@"folder"] : @"";
    NSString *prefab = [entry[@"prefab"] isKindOfClass:NSString.class] ? entry[@"prefab"] : @"";
    if (folder.length == 0 && prefab.length == 0) return @"neither 'folder' nor 'prefab' is set";
    NSString *anchor = [entry[@"anchor"] isKindOfClass:NSString.class] ? entry[@"anchor"] : @"unit";
    BOOL world = MotionsIsLiteral(anchor, @"world");
    BOOL target = MotionsIsLiteral(anchor, @"target");
    BOOL unit = anchor.length == 0 || MotionsIsLiteral(anchor, @"unit");
    if (outWorld) *outWorld = world;
    if (!world && !target && !unit) return [NSString stringWithFormat:@"unknown anchor '%@' - use \"unit\", \"world\" or \"target\"", anchor];
    NSArray *actions = [entry[@"actions"] isKindOfClass:NSArray.class] ? entry[@"actions"] : @[];
    if (target && actions.count > 0) return @"a target-anchored entry takes no actions - its rings follow the keyword, not the motion clock";
    NSString *parkUntil = [entry[@"parkUntil"] isKindOfClass:NSString.class] ? entry[@"parkUntil"] : @"battle";
    if (parkUntil.length > 0 && !MotionsIsLiteral(parkUntil, @"battle") && !MotionsIsLiteral(parkUntil, @"round")) {
        return [NSString stringWithFormat:@"unknown parkUntil '%@' - use \"battle\" or \"round\"", parkUntil];
    }
    for (id action in actions) {
        NSString *problem = MotionsValidateAction(action, world);
        if (problem) return problem;
    }
    return nil;
}

static void MotionsParseCharacterVFX(NSString *path, NSString *appearanceID) {
    NSData *data = [NSData dataWithContentsOfFile:path];
    id json = data ? [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingAllowFragments error:nil] : nil;
    if (![json isKindOfClass:NSDictionary.class]) {
        MLog([NSString stringWithFormat:@"[CharVFXParse] Failed to deserialize '%@'", path]);
        return;
    }
    NSDictionary *characterVFX = json;
    NSArray *allVFX = [characterVFX[@"allVFX"] isKindOfClass:NSArray.class] ? characterVFX[@"allVFX"] : @[];
    MLog([NSString stringWithFormat:@"[CharVFXParse] Loaded %lu character VFX entries for %@", (unsigned long)allVFX.count, appearanceID]);
    NSArray *rawProps = [characterVFX[@"props"] isKindOfClass:NSArray.class] ? characterVFX[@"props"] : @[];
    NSMutableArray<NSDictionary *> *props = [NSMutableArray array];
    for (id rawProp in rawProps) {
        if (![rawProp isKindOfClass:NSDictionary.class]) continue;
        BOOL world = NO;
        NSString *problem = MotionsValidateProp(rawProp, &world);
        if (problem) {
            MLog([NSString stringWithFormat:@"[Props] %@: prop rejected - %@. Skipping.", appearanceID, problem]);
            continue;
        }
        NSMutableDictionary *normalized = [rawProp mutableCopy];
        normalized[@"anchor"] = [rawProp[@"anchor"] isKindOfClass:NSString.class] ? rawProp[@"anchor"] : @"unit";
        normalized[@"parkUntil"] = [rawProp[@"parkUntil"] isKindOfClass:NSString.class] ? rawProp[@"parkUntil"] : @"battle";
        double scale = MotionsDouble(rawProp, @"scale", 1.0);
        normalized[@"scale"] = @(scale <= 0.0 ?
1.0 : scale);
        int32_t maxCount = MotionsInt(rawProp, @"maxCount", 16);
        normalized[@"maxCount"] = @(maxCount);
        [props addObject:normalized];
    }
    if (props.count) {
        gProps[appearanceID] = props;
        MLog([NSString stringWithFormat:@"[Props] Loaded %lu prop(s) for %@", (unsigned long)props.count, appearanceID]);
    }
}

static void MotionsLoadMod(NSString *modDir) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *appearancesRoot = [modDir stringByAppendingPathComponent:@"motion_appearances"];
    for (NSString *dir in MotionsSubdirectories(appearancesRoot)) {
        NSString *name = dir.lastPathComponent;
        if ([name containsString:@"Appearance"]) {
            MLog([NSString stringWithFormat:@"[Appearance] folder '%@' cannot contain \"Appearance\" in its name", name]);
            continue;
        }
        NSString *appearanceID = [kMotionsPrefix stringByAppendingString:name];
        gAppearanceBases[appearanceID] = MotionsReadAppearanceBase(dir);
        MotionsRegisterCharacter(dir, appearanceID);
    }

    NSString *charactersRoot = [modDir stringByAppendingPathComponent:@"custom_motions"];
    if (![fm fileExistsAtPath:charactersRoot]) return;
    for (NSString *dir in MotionsSubdirectories(charactersRoot)) {
        NSString *name = dir.lastPathComponent;
        if ([name containsString:@"DASHBOARD"]) {
            MotionsRegisterNamedBundles(dir, gDashboardBundles, NO, @"dashboard");
        } else if ([name containsString:@"CUSTOMSCREEN"]) {
            MotionsRegisterNamedBundles(dir, gScreenBundles, YES, @"screeneffect");
        } else if ([name containsString:@"PRODUCE"]) {
            MotionsRegisterNamedBundles(dir, gProduceBundles, YES, @"produce");
        } else if ([name hasPrefix:@"MOTIONBUFF_"]) {
            MotionsRegisterBuffBundles(dir);
        } else {
            MotionsRegisterCharacter(dir, name);
        }
    }
}

static NSDictionary *MotionsParseSkillData(NSString *path) {
    NSData *data = [NSData dataWithContentsOfFile:path];
    id json = data ? [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingAllowFragments error:nil] : nil;
    if (![json isKindOfClass:NSDictionary.class]) return nil;
    NSArray *coins = [json[@"coins"] isKindOfClass:NSArray.class] ? json[@"coins"] : nil;
    if (!coins) return nil;
    return @{@"path": path, @"coins": coins};
}

static NSArray *MotionsCoinArray(NSString *key, NSDictionary *dict) {
    id value = dict[key];
    return [value isKindOfClass:NSArray.class] ? value : @[];
}

static float MotionsFloat(NSDictionary *dict, NSString *key, float fallback) {
    id value = dict[key];
    return [value isKindOfClass:NSNumber.class] ? [value floatValue] : fallback;
}

static double MotionsDouble(NSDictionary *dict, NSString *key, double fallback) {
    id value = dict[key];
    return [value isKindOfClass:NSNumber.class] ? [value doubleValue] : fallback;
}

static int32_t MotionsInt(NSDictionary *dict, NSString *key, int32_t fallback) {
    id value = dict[key];
    return [value isKindOfClass:NSNumber.class] ? [value intValue] : fallback;
}

static BOOL MotionsBool(NSDictionary *dict, NSString *key, BOOL fallback) {
    id value = dict[key];
    return [value isKindOfClass:NSNumber.class] ? [value boolValue] : fallback;
}

static NSString *MotionsString(NSDictionary *dict, NSString *key, NSString *fallback) {
    id value = dict[key];
    return [value isKindOfClass:NSString.class] ? value : fallback;
}

static NSUInteger MotionsValidateDefinitions(void) {
    NSUInteger valid = 0;
    NSUInteger invalid = 0;
    NSUInteger coinCount = 0;
    NSUInteger phaseCount = 0;
    [gMotionSpecs removeAllObjects];
    for (NSString *appearanceID in gMotionDefinitions.allKeys) {
        NSDictionary<NSString *, NSString *> *defs = gMotionDefinitions[appearanceID];
        NSMutableDictionary<NSString *, NSDictionary *> *specs = [NSMutableDictionary dictionary];
        for (NSString *detail in defs) {
            NSString *path = defs[detail];
            NSDictionary *spec = MotionsParseSkillData(path);
            if (spec) {
                valid++;
                specs[detail] = spec;
                NSArray *coins = spec[@"coins"];
                coinCount += coins.count;
                for (NSDictionary *coin in coins) phaseCount += MotionsCoinArray(@"phases", coin).count;
            } else {
                invalid++;
                MLog([NSString stringWithFormat:@"invalid motion definition %@ (%@)", path, detail]);
            }
        }
        if (specs.count) gMotionSpecs[appearanceID] = specs;
    }
    if (invalid > 0) MLog([NSString stringWithFormat:@"%lu of %lu motion definition(s) could not be parsed", (unsigned long)invalid, (unsigned long)(valid + invalid)]);
    if (valid > 0) MLog([NSString stringWithFormat:@"parsed %lu coin timeline(s) with %lu phase(s) from %lu motion definition(s)", (unsigned long)coinCount, (unsigned long)phaseCount, (unsigned long)valid]);
    return valid;
}

static void MotionsLoadAll(void) {
    [gLoadedBundles removeAllObjects];
    [gMotionSpecs removeAllObjects];
    [gSpriteMotionSpecs removeAllObjects];
    [gSpriteFrames removeAllObjects];
    [gProps removeAllObjects];
    [gSpriteMotionAppearances removeAllObjects];
    [gSpriteMotions removeAllObjects];
    [gAppearanceBases removeAllObjects];
    [gAppearanceBundles removeAllObjects];
    [gMotionDefinitions removeAllObjects];
    [gAppearanceVFX removeAllObjects];
    [gSpriteMotions removeAllObjects];
    [gDashboardBundles removeAllObjects];
    [gScreenBundles removeAllObjects];
    [gProduceBundles removeAllObjects];
    [gBuffBundles removeAllObjects];

    NSUInteger modCount = 0;
    for (NSDictionary *mod in [LetheMods mods]) {
        if (![mod[@"enabled"] boolValue]) continue;
        NSString *modID = mod[@"id"];
        if (![modID isKindOfClass:NSString.class] || modID.length == 0) continue;
        NSString *modDir = [MotionsModsRoot() stringByAppendingPathComponent:modID];
        MotionsLoadMod(modDir);
        modCount++;
    }
    MotionsLoadAppearanceBundles();
    NSUInteger definitionCount = 0;
    for (NSDictionary *defs in gMotionDefinitions.allValues) definitionCount += defs.count;
    NSUInteger validDefinitions = MotionsValidateDefinitions();
    MLog([NSString stringWithFormat:@"loaded from %lu mod(s): %lu appearance(s), %lu definition(s) (%lu valid), %lu dashboard, %lu screeneffect, %lu produce, %lu buff bundle group(s), %lu sprite motion(s)",
          (unsigned long)modCount, (unsigned long)gAppearanceBundles.count, (unsigned long)definitionCount,
          (unsigned long)validDefinitions,
          (unsigned long)gDashboardBundles.count, (unsigned long)gScreenBundles.count,
          (unsigned long)gProduceBundles.count, (unsigned long)gBuffBundles.count,
          (unsigned long)gSpriteMotions.count]);
}

static void MotionsUnloadAll(void) {
    [gLoadedBundles removeAllObjects];
    [gMotionSpecs removeAllObjects];
    [gSpriteMotionSpecs removeAllObjects];
    [gSpriteFrames removeAllObjects];
    [gProps removeAllObjects];
    [gSpriteMotionAppearances removeAllObjects];
    [gSpriteMotions removeAllObjects];
    [gAppearanceBases removeAllObjects];
    [gAppearanceBundles removeAllObjects];
    [gMotionDefinitions removeAllObjects];
    [gAppearanceVFX removeAllObjects];
    [gSpriteMotions removeAllObjects];
    [gDashboardBundles removeAllObjects];
    [gScreenBundles removeAllObjects];
    [gProduceBundles removeAllObjects];
    [gBuffBundles removeAllObjects];
}

static void MotionsHookLoadScene(void *self, int32_t state, void *onLoadScene, const void *method) {
    if (state == 1) MotionsLoadAll();
    else MotionsUnloadAll();
    if (gOrigLoadScene) ((void (*)(void *, int32_t, void *, const void *))gOrigLoadScene)(self, state, onLoadScene, method);
}

static void MotionsHookEndStage(void *self, const void *method) {
    if (gOrigEndStage) ((void (*)(void *, const void *))gOrigEndStage)(self, method);
    MotionsUnloadAll();
}

static void MotionsAttachCustomMotion(void *appearance, NSString *appearanceID);

static void *MotionsHookCreateSkin(void *view, void *appearanceID, void *parent, void *handlePtr, const void *method) {
    void *effectiveID = appearanceID;
    NSString *text = appearanceID ? [IL2CppBridge nsStringFromIl2CppString:appearanceID] : nil;
    if (text && [text hasPrefix:kMotionsPrefix]) {
        NSString *base = gAppearanceBases[text];
        if (base.length) {
            void *baseString = [IL2CppBridge il2CppStringFromNSString:base];
            if (baseString) {
                effectiveID = baseString;
                MLog([NSString stringWithFormat:@"%@: using donor appearance %@", text, base]);
            }
        } else {
            MLog([NSString stringWithFormat:@"%@: no registered donor appearance", text]);
        }
    }
    void *result = NULL;
    if (gOrigCreateSkin) {
        result = ((void *(*)(void *, void *, void *, void *, const void *))gOrigCreateSkin)(view, effectiveID, parent, handlePtr, method);
    }
    if (result && text && [text hasPrefix:kMotionsPrefix]) {
        MotionsAttachCustomMotion(result, text);
    }
    return result;
}

typedef struct {
    float x;
    float y;
    float z;
} MotionsVector;

static void *MotionsClass(const char *name, const char *ns, const char *asmSub) {
    void *klass = [IL2CppBridge classNamed:name inNamespace:ns assemblyContains:asmSub ? asmSub : ""];
    if (!klass && asmSub && asmSub[0]) klass = [IL2CppBridge classNamed:name inNamespace:ns assemblyContains:""];
    return klass;
}

static void *MotionsTypeOf(void *klass) {
    return klass ? [IL2CppBridge reflectionTypeForClass:klass] : NULL;
}

static const void *MotionsFindMethod(void *klass, const char *name, int argCount, void *param0Class) {
    for (void *current = klass; current; current = [IL2CppBridge parentOfClass:current]) {
        const void *method = param0Class
            ? [IL2CppBridge methodOnClass:current name:name argCount:argCount param0ClassIs:param0Class]
            : [IL2CppBridge methodOnClass:current name:name argCount:argCount];
        if (method) return method;
    }
    return NULL;
}

static void *MotionsNewObjectClass(void *klass) {
    if (!klass) return NULL;
    void *obj = [IL2CppBridge newObjectForClass:klass];
    if (!obj) return NULL;
    const void *ctor = [IL2CppBridge methodOnClass:klass name:".ctor" argCount:0];
    if (ctor) {
        void *exception = NULL;
        [IL2CppBridge invokeMethod:ctor onInstance:obj args:NULL outException:&exception];
        if (exception) return NULL;
    }
    return obj;
}

static BOOL MotionsSetField(void *obj, void *klass, const char *fieldName, const void *value) {
    if (!obj || !klass || !fieldName || !value) return NO;
    void *field = [IL2CppBridge fieldNamed:fieldName onClass:klass];
    if (!field) return NO;
    [IL2CppBridge setInstanceFieldValue:field onInstance:obj fromBuffer:(void *)value];
    return YES;
}

static BOOL MotionsSetFloat(void *obj, void *klass, const char *fieldName, float value) {
    return MotionsSetField(obj, klass, fieldName, &value);
}

static BOOL MotionsSetInt(void *obj, void *klass, const char *fieldName, int32_t value) {
    return MotionsSetField(obj, klass, fieldName, &value);
}

static BOOL MotionsSetBool(void *obj, void *klass, const char *fieldName, BOOL value) {
    uint8_t flag = value ? 1 : 0;
    return MotionsSetField(obj, klass, fieldName, &flag);
}

static MotionsVector MotionsVectorFromJSON(id json) {
    MotionsVector v = {0, 0, 0};
    if (![json isKindOfClass:NSDictionary.class]) return v;
    v.x = MotionsFloat(json, @"x", 0);
    v.y = MotionsFloat(json, @"y", 0);
    v.z = MotionsFloat(json, @"z", 0);
    return v;
}

static BOOL MotionsEnumValue(const char *enumName, NSString *member, int32_t *outValue) {
    if (!member.length) return NO;
    void *klass = MotionsClass(enumName, "", "Assembly-CSharp");
    if (!klass) klass = MotionsClass(enumName, "", "");
    void *type = MotionsTypeOf(klass);
    void *enumClass = MotionsClass("Enum", "System", "mscorlib");
    void *typeClass = MotionsClass("Type", "System", "mscorlib");
    const void *parse = [IL2CppBridge methodOnClass:enumClass name:"Parse" argCount:2 param0ClassIs:typeClass];
    if (!type || !parse) return NO;
    void *args[] = { type, [IL2CppBridge il2CppStringFromNSString:member] };
    void *exception = NULL;
    void *boxed = [IL2CppBridge invokeMethod:parse onInstance:NULL args:args outException:&exception];
    if (!boxed || exception) return NO;
    *outValue = *(int32_t *)((uint8_t *)boxed + 0x10);
    return YES;
}

static void *MotionsNewList(void *elemCls) {
    void *listDef = MotionsClass("List`1", "System.Collections.Generic", "mscorlib");
    if (!listDef || !elemCls) return NULL;
    void *classes[1] = { elemCls };
    void *listCls = [IL2CppBridge inflateGenericClass:listDef withClasses:classes count:1];
    if (!listCls) return NULL;
    void *list = MotionsNewObjectClass(listCls);
    return list;
}

static void *MotionsCreateTrack(void *timeline, void *timelineCls, void *trackCls, void *typeCls, NSString *trackName, int *outError) {
    if (outError) *outError = 0;
    const void *createTrack = MotionsFindMethod(timelineCls, "CreateTrack", 3, NULL);
    void *trackType = MotionsTypeOf(trackCls);
    void *nameStr = [IL2CppBridge il2CppStringFromNSString:trackName ?: @""];
    if (!createTrack || !trackType || !nameStr) {
        if (outError) *outError = 1;
        return NULL;
    }
    void *args[] = { trackType, NULL, nameStr };
    void *exception = NULL;
    void *track = [IL2CppBridge invokeMethod:createTrack onInstance:timeline args:args outException:&exception];
    if (exception || !track) {
        if (outError) *outError = 2;
        return NULL;
    }
    return track;
}

static void *MotionsAddMarker(void *track, void *trackCls, void *typeCls, void *markerCls, double time) {
    if (!track || !trackCls || !markerCls) return NULL;
    const void *createMarker = MotionsFindMethod(trackCls, "CreateMarker", 2, typeCls);
    void *markerType = MotionsTypeOf(markerCls);
    if (!createMarker || !markerType) return NULL;
    void *args[] = { markerType, &time };
    void *exception = NULL;
    void *marker = [IL2CppBridge invokeMethod:createMarker onInstance:track args:args outException:&exception];
    if (exception) return NULL;
    return marker;
}

static void *MotionsAddClip(void *track, void *trackCls, void *typeCls, void *clipCls, double start, double duration) {
    if (!track || !trackCls || !clipCls) return NULL;
    const void *createClip = MotionsFindMethod(trackCls, "CreateClip", 1, typeCls);
    void *clipType = MotionsTypeOf(clipCls);
    if (!createClip || !clipType) return NULL;
    void *args[] = { clipType };
    void *exception = NULL;
    void *clip = [IL2CppBridge invokeMethod:createClip onInstance:track args:args outException:&exception];
    if (exception || !clip) return NULL;
    void *clipClsInstance = [IL2CppBridge classOfInstance:clip];
    const void *setStart = MotionsFindMethod(clipClsInstance, "set_start", 1, NULL);
    const void *setDuration = MotionsFindMethod(clipClsInstance, "set_duration", 1, NULL);
    if (setStart) {
        void *startArg[] = { &start };
        [IL2CppBridge invokeMethod:setStart onInstance:clip args:startArg outException:NULL];
    }
    if (setDuration) {
        void *durArg[] = { &duration };
        [IL2CppBridge invokeMethod:setDuration onInstance:clip args:durArg outException:NULL];
    }
    return clip;
}

static void MotionsSetEase(void *obj, void *klass, const char *fieldName, NSString *easingType) {
    if (![easingType isKindOfClass:NSString.class] || easingType.length == 0 || [easingType isEqualToString:@"Unset"]) return;
    int32_t ease = 0;
    if (MotionsEnumValue("Ease", easingType, &ease)) MotionsSetInt(obj, klass, fieldName, ease);
}

static void MotionsAddPhaseMarker(void *track, void *trackCls, void *typeCls, NSDictionary *phase, double time) {
    NSString *type = MotionsString(phase, @"type", @"");
    if ([type isEqualToString:@"Relative"] || [type isEqualToString:@"MoveEnemy"]) {
        void *markerCls = MotionsClass("SkillGiveTiming_TweenMove_Relative", "", "Assembly-CSharp");
        void *infoCls = MotionsClass("TweenMoveInfo_Relative", "", "Assembly-CSharp");
        if (!markerCls || !infoCls) return;
        void *marker = MotionsAddMarker(track, trackCls, typeCls, markerCls, time);
        if (!marker) return;
        if ([type isEqualToString:@"MoveEnemy"]) {
            const void *setName = MotionsFindMethod([IL2CppBridge classOfInstance:marker], "set_name", 1, NULL);
            if (setName) {
                void *nameStr = [IL2CppBridge il2CppStringFromNSString:@"MoveEnemy"];
                void *nameArgs[] = { nameStr };
                [IL2CppBridge invokeMethod:setName onInstance:marker args:nameArgs outException:NULL];
            }
        }
        void *info = MotionsNewObjectClass(infoCls);
        if (!info) return;
        MotionsVector move = MotionsVectorFromJSON(phase[@"move"]);
        MotionsSetField(info, infoCls, "movePos", &move);
        float phaseDuration = MotionsFloat(phase, @"duration", 0);
        MotionsSetFloat(info, infoCls, "duration", phaseDuration != 0 ?
phaseDuration : 0.066f);
        MotionsSetBool(info, infoCls, "isRefreshDir", MotionsBool(phase, @"isRefreshDir", NO));
        MotionsSetEase(info, infoCls, "ease", phase[@"easingType"]);
        MotionsSetField(marker, [IL2CppBridge classOfInstance:marker], "moveInfo", &info);
        return;
    }
    if ([type isEqualToString:@"ToTarget"] || [type isEqualToString:@"ToTargetWide"]) {
        BOOL wide = [type isEqualToString:@"ToTargetWide"];
        void *markerCls = MotionsClass(wide ?
"SkillGiveTiming_TweenMove_ToTarget_Wide" : "SkillGiveTiming_TweenMove_ToTarget", "", "Assembly-CSharp");
        void *infoCls = MotionsClass("TweenMoveInfo_ToTarget", "", "Assembly-CSharp");
        if (!markerCls || !infoCls) return;
        void *marker = MotionsAddMarker(track, trackCls, typeCls, markerCls, time);
        if (!marker) return;
        void *info = MotionsNewObjectClass(infoCls);
        if (!info) return;
        MotionsVector move = MotionsVectorFromJSON(phase[@"move"]);
        MotionsSetFloat(info, infoCls, "arriveRadius", move.x);
        float phaseDuration = MotionsFloat(phase, @"duration", 0);
        MotionsSetFloat(info, infoCls, "duration", phaseDuration != 0 ?
phaseDuration : 0.066f);
        MotionsSetBool(info, infoCls, "isInclude_attakcerRadius", MotionsBool(phase, @"attackerRadius", NO));
        MotionsSetBool(info, infoCls, "isInclude_targetRadius", MotionsBool(phase, @"targetRadius", NO));
        MotionsSetEase(info, infoCls, "ease", phase[@"easingType"]);
        MotionsSetField(marker, [IL2CppBridge classOfInstance:marker], "moveInfo", &info);
        if (wide) {
            void *wideCls = MotionsClass("TweenMoveInfo_ToTarget_Wide", "", "Assembly-CSharp");
            void *wideInfo = MotionsNewObjectClass(wideCls);
            if (wideInfo) {
                MotionsSetField(wideInfo, wideCls, "arriveRadius_Vector", &move);
                MotionsSetField(marker, [IL2CppBridge classOfInstance:marker], "moveInfo_wide", &wideInfo);
            }
        }
        return;
    }
    if ([type isEqualToString:@"GiveDamage"]) {
        void *markerCls = MotionsClass("SkillGiveTiming_GiveDamage", "", "Assembly-CSharp");
        if (!markerCls) return;
        void *marker = MotionsAddMarker(track, trackCls, typeCls, markerCls, time);
        if (!marker) return;
        void *markerInstanceCls = [IL2CppBridge classOfInstance:marker];
        float ratio = MotionsFloat(phase, @"damageRatio", 0);
        MotionsSetFloat(marker, markerInstanceCls, "ratios", ratio > 0 ?
ratio : 1.0f);

        NSDictionary *damage = [phase[@"damage"] isKindOfClass:NSDictionary.class] ?
phase[@"damage"] : nil;
        void *dmgCls = MotionsClass("OnGiveDamageInfo", "", "Assembly-CSharp");
        void *dmg = MotionsNewObjectClass(dmgCls);
        if (dmg) {
            MotionsSetInt(dmg, dmgCls, "multiHit", damage ?
MotionsInt(damage, @"multiHit", 1) : 1);
            MotionsSetBool(dmg, dmgCls, "isUpAttack", damage ?
MotionsBool(damage, @"isUpAttack", YES) : NO);
            MotionsSetFloat(dmg, dmgCls, "multiHitDuration", damage ?
MotionsFloat(damage, @"multiHitDuration", 0) : 0);
            MotionsSetField(marker, markerInstanceCls, "info", &dmg);
        }

        void *sturnCls = MotionsClass("OnGiveSturnInfo", "", "Assembly-CSharp");
        void *sturn = MotionsNewObjectClass(sturnCls);
        if (sturn) {
            NSDictionary *sd = [phase[@"sturn"] isKindOfClass:NSDictionary.class] ?
phase[@"sturn"] : nil;
            if (!sd) {
                MotionsSetInt(sturn, sturnCls, "sturnType", 2);
                MotionsSetInt(sturn, sturnCls, "sturnDir", 3);
                MotionsSetInt(sturn, sturnCls, "sturnTiming", 3);
                MotionsSetFloat(sturn, sturnCls, "forcePower", 5.0f);
                MotionsSetFloat(sturn, sturnCls, "randomPower", 5.0f);
            } else {
                int32_t enumValue = 2;
                if (MotionsEnumValue("STURN_TYPE", MotionsString(sd, @"sturnType", @"KNOCKBACK"), &enumValue)) MotionsSetInt(sturn, sturnCls, "sturnType", enumValue);
                enumValue = 3;
                if (MotionsEnumValue("STURN_DIR", MotionsString(sd, @"sturnDir", @"DIR_TOTARGET"), &enumValue)) MotionsSetInt(sturn, sturnCls, "sturnDir", enumValue);
                enumValue = 3;
                if (MotionsEnumValue("STURN_TIMING", MotionsString(sd, @"sturnTiming", @"ALL"), &enumValue)) MotionsSetInt(sturn, sturnCls, "sturnTiming", enumValue);
                MotionsSetFloat(sturn, sturnCls, "forcePower", MotionsFloat(sd, @"forcePower", 5.0f));
                MotionsSetFloat(sturn, sturnCls, "randomPower", MotionsFloat(sd, @"randomPower", 5.0f));
                MotionsSetFloat(sturn, sturnCls, "airborneAngle", MotionsFloat(sd, @"airborneAngle", 0));
                MotionsSetBool(sturn, sturnCls, "isRotateTarget", MotionsBool(sd, @"isRotateTarget", NO));
                MotionsSetFloat(sturn, sturnCls, "targetRotateAngle", MotionsFloat(sd, @"targetRotateAngle", 0));
            }
            MotionsSetField(marker, markerInstanceCls, "sturnInfo", &sturn);
        }
    }
}

static void *MotionsLoadBundle(NSString *path) {
    void *bundleCls = MotionsClass("AssetBundle", "UnityEngine", "UnityEngine.CoreModule");
    if (!bundleCls) return NULL;
    const void *loadFromFile = MotionsFindMethod(bundleCls, "LoadFromFile", 1, NULL);
    if (!loadFromFile) return NULL;
    void *pathStr = [IL2CppBridge il2CppStringFromNSString:path];
    if (!pathStr) return NULL;
    void *args[] = { pathStr };
    void *exception = NULL;
    void *bundle = [IL2CppBridge invokeMethod:loadFromFile onInstance:NULL args:args outException:&exception];
    if (exception || !bundle) {
        MLog([NSString stringWithFormat:@"could not load bundle %@", path.lastPathComponent]);
        return NULL;
    }
    return bundle;
}

static void MotionsLoadAppearanceBundles(void) {
    [gLoadedBundles removeAllObjects];
    NSUInteger loaded = 0;
    for (NSString *appearanceID in gAppearanceBundles.allKeys) {
        NSMutableArray<NSValue *> *objects = [NSMutableArray array];
        for (NSString *path in gAppearanceBundles[appearanceID]) {
            void *bundle = MotionsLoadBundle(path);
            if (bundle) {
                [objects addObject:[NSValue valueWithPointer:bundle]];
                loaded++;
            }
        }
        if (objects.count) gLoadedBundles[appearanceID] = objects;
    }
    if (loaded > 0) MLog([NSString stringWithFormat:@"loaded %lu asset bundle(s) for %lu appearance(s)", (unsigned long)loaded, (unsigned long)gLoadedBundles.count]);
}

static void *MotionsFindBundleTimeline(NSString *appearanceID, NSString *detail) {
    NSArray<NSValue *> *bundles = gLoadedBundles[appearanceID];
    if (!bundles.count || !detail.length) return NULL;
    void *timelineCls = MotionsClass("TimelineAsset", "UnityEngine.Timeline", "Unity.Timeline");
    void *timelineType = MotionsTypeOf(timelineCls);
    void *stringCls = MotionsClass("String", "System", "mscorlib");
    if (!timelineType) return NULL;
    NSString *want = detail.lowercaseString;
    for (NSValue *box in bundles) {
        void *bundle = box.pointerValue;
        void *bundleCls = [IL2CppBridge classOfInstance:bundle];
        const void *getAllAssetNames = MotionsFindMethod(bundleCls, "GetAllAssetNames", 0, NULL);
        const void *loadAsset = MotionsFindMethod(bundleCls, "LoadAsset", 2, stringCls);
        if (!getAllAssetNames || !loadAsset) continue;
        void *exception = NULL;
        void *names = [IL2CppBridge invokeMethod:getAllAssetNames onInstance:bundle args:NULL outException:&exception];
        if (!names || exception) continue;
        uint32_t count = [IL2CppBridge lengthOfArray:names];
        for (uint32_t i = 0; i < count; i++) {
            void **slot = (void **)[IL2CppBridge elementAddressOfArray:names index:i elementSize:sizeof(void *)];
            if (!slot || !*slot) continue;
            NSString *assetName = [IL2CppBridge nsStringFromIl2CppString:*slot];
            if (!assetName) continue;
            NSString *lower = assetName.lowercaseString;
            if (!([lower isEqualToString:want] || [lower hasSuffix:[@"/" stringByAppendingString:want]] ||
                  [lower hasPrefix:[want stringByAppendingString:@"."]] ||
                  [lower containsString:[NSString stringWithFormat:@"/%@.", want]] ||
                  [lower hasSuffix:[@"." stringByAppendingString:want]])) continue;
            void *nameStr = [IL2CppBridge il2CppStringFromNSString:assetName];
            void *args[] = { nameStr, timelineType };
            exception = NULL;
            void *timeline = [IL2CppBridge invokeMethod:loadAsset onInstance:bundle args:args outException:&exception];
            if (timeline && !exception) return timeline;
        }
    }
    return NULL;
}

static double MotionsBoxedDouble(void *boxed) {
    if (!boxed) return 0.0;
    double value = 0.0;
    memcpy(&value, (uint8_t *)boxed + 0x10, sizeof(value));
    return value;
}

static void *MotionsCopyClip(void *track, void *trackCls, void *typeCls, void *assetType, void *assetObj, double start, double duration, void *displayName) {
    if (!track || !trackCls || !assetType) return NULL;
    const void *createClip = MotionsFindMethod(trackCls, "CreateClip", 1, typeCls);
    if (!createClip) return NULL;
    void *args[] = { assetType };
    void *exception = NULL;
    void *clip = [IL2CppBridge invokeMethod:createClip onInstance:track args:args outException:&exception];
    if (!clip || exception) return NULL;
    void *clipCls = [IL2CppBridge classOfInstance:clip];
    const void *setStart = MotionsFindMethod(clipCls, "set_start", 1, NULL);
    const void *setDuration = MotionsFindMethod(clipCls, "set_duration", 1, NULL);
    const void *setAsset = MotionsFindMethod(clipCls, "set_asset", 1, NULL);
    const void *setDisplayName = MotionsFindMethod(clipCls, "set_displayName", 1, NULL);
    if (setStart) { void *a[] = { &start }; [IL2CppBridge invokeMethod:setStart onInstance:clip args:a outException:NULL]; }
    if (setDuration) { void *a[] = { &duration }; [IL2CppBridge invokeMethod:setDuration onInstance:clip args:a outException:NULL]; }
    if (setAsset && assetObj) { void *a[] = { assetObj }; [IL2CppBridge invokeMethod:setAsset onInstance:clip args:a outException:NULL]; }
    if (setDisplayName && displayName) { void *a[] = { displayName }; [IL2CppBridge invokeMethod:setDisplayName onInstance:clip args:a outException:NULL]; }
    return clip;
}

static int MotionsCopyBundleTracks(void *intoTimeline, void *timelineCls, void *trackCls, void *typeCls, void *bundleTimeline, int *outVfxTracks) {
    if (outVfxTracks) *outVfxTracks = 0;
    if (!intoTimeline || !bundleTimeline) return 0;
    void *timelineInstCls = [IL2CppBridge classOfInstance:bundleTimeline];
    const void *getTracks = MotionsFindMethod(timelineInstCls, "get_flattenedTracks", 0, NULL);
    if (!getTracks) return 0;
    void *exception = NULL;
    void *tracks = [IL2CppBridge invokeMethod:getTracks onInstance:bundleTimeline args:NULL outException:&exception];
    if (!tracks || exception) return 0;
    uint32_t trackCount = [IL2CppBridge lengthOfArray:tracks];
    int copiedTracks = 0;
    int copiedVfx = 0;
    for (uint32_t t = 0; t < trackCount; t++) {
        void **trackSlot = (void **)[IL2CppBridge elementAddressOfArray:tracks index:t elementSize:sizeof(void *)];
        if (!trackSlot || !*trackSlot) continue;
        void *sourceTrack = *trackSlot;
        void *sourceTrackCls = [IL2CppBridge classOfInstance:sourceTrack];
        const void *getClips = MotionsFindMethod(sourceTrackCls, "get_clips", 0, NULL);
        if (!getClips) continue;
        exception = NULL;
        void *clips = [IL2CppBridge invokeMethod:getClips onInstance:sourceTrack args:NULL outException:&exception];
        if (!clips || exception) continue;
        uint32_t clipCount = [IL2CppBridge lengthOfArray:clips];
        if (clipCount == 0) continue;
        const char *trackClassName = [IL2CppBridge nameOfClass:sourceTrackCls];
        BOOL isAnimation = trackClassName && strstr(trackClassName, "AnimationTrack") != NULL;
        const void *getTrackName = MotionsFindMethod(sourceTrackCls, "get_name", 0, NULL);
        void *trackNameObj = getTrackName ? [IL2CppBridge invokeMethod:getTrackName onInstance:sourceTrack args:NULL outException:NULL] : NULL;
        NSString *trackName = trackNameObj ? [IL2CppBridge nsStringFromIl2CppString:trackNameObj] : @"Track";
        int trackError = 0;
        void *newTrack = MotionsCreateTrack(intoTimeline, timelineCls, sourceTrackCls, typeCls, trackName, &trackError);
        if (!newTrack) continue;
        int copiedClips = 0;
        BOOL trackIsVfx = NO;
        for (uint32_t k = 0; k < clipCount; k++) {
            void **clipSlot = (void **)[IL2CppBridge elementAddressOfArray:clips index:k elementSize:sizeof(void *)];
            if (!clipSlot || !*clipSlot) continue;
            void *clip = *clipSlot;
            void *clipCls = [IL2CppBridge classOfInstance:clip];
            const void *getStart = MotionsFindMethod(clipCls, "get_start", 0, NULL);
            const void *getDuration = MotionsFindMethod(clipCls, "get_duration", 0, NULL);
            const void *getAsset = MotionsFindMethod(clipCls, "get_asset", 0, NULL);
            const void *getDisplayName = MotionsFindMethod(clipCls, "get_displayName", 0, NULL);
            double start = getStart ? MotionsBoxedDouble([IL2CppBridge invokeMethod:getStart onInstance:clip args:NULL outException:NULL]) : 0.0;
            double duration = getDuration ? MotionsBoxedDouble([IL2CppBridge invokeMethod:getDuration onInstance:clip args:NULL outException:NULL]) : 0.0;
            void *asset = getAsset ? [IL2CppBridge invokeMethod:getAsset onInstance:clip args:NULL outException:NULL] : NULL;
            void *displayName = getDisplayName ? [IL2CppBridge invokeMethod:getDisplayName onInstance:clip args:NULL outException:NULL] : NULL;
            if (asset) {
                const char *assetClassName = [IL2CppBridge nameOfClass:[IL2CppBridge classOfInstance:asset]];
                if (assetClassName && strstr(assetClassName, "EffectActivate")) trackIsVfx = YES;
            }
            void *assetType = NULL;
            if (isAnimation) {
                void *animAssetCls = MotionsClass("AnimationPlayableAsset", "UnityEngine.Timeline", "Unity.Timeline");
                assetType = MotionsTypeOf(animAssetCls);
            } else if (asset) {
                assetType = MotionsTypeOf([IL2CppBridge classOfInstance:asset]);
            }
            if (!assetType) continue;
            if (MotionsCopyClip(newTrack, trackCls, typeCls, assetType, isAnimation ?
NULL : asset, start, duration, displayName)) copiedClips++;
        }
        if (copiedClips > 0) {
            copiedTracks++;
            if (trackIsVfx) copiedVfx++;
        }
    }
    if (outVfxTracks) *outVfxTracks = copiedVfx;
    return copiedTracks;
}

static void *MotionsPrepareClipTemplate(void *asset, void *behaviourCls) {
    if (!asset) return NULL;
    void *assetCls = [IL2CppBridge classOfInstance:asset];
    void *template = NULL;
    void *templateField = [IL2CppBridge fieldNamed:"template" onClass:assetCls];
    if (templateField) {
        [IL2CppBridge copyInstanceFieldValue:templateField onInstance:asset toBuffer:&template];
        if (!template) {
            template = MotionsNewObjectClass(behaviourCls);
            if (template) [IL2CppBridge setInstanceFieldValue:templateField onInstance:asset fromBuffer:&template];
        }
    } else {
        template = MotionsNewObjectClass(behaviourCls);
    }
    return template;
}

static void *MotionsClipAsset(void *clip) {
    if (!clip) return NULL;
    const void *getAsset = MotionsFindMethod([IL2CppBridge classOfInstance:clip], "get_asset", 0, NULL);
    return getAsset ? [IL2CppBridge invokeMethod:getAsset onInstance:clip args:NULL outException:NULL] : NULL;
}

static void MotionsAddZoomClips(void *timeline, void *timelineCls, void *trackCls, void *typeCls, NSArray *zooms, double duration) {
    if (!zooms.count) return;
    void *zoomTrackCls = MotionsClass("OnBattleCamZoomTrack_Transform", "", "Assembly-CSharp");
    void *zoomClipCls = MotionsClass("OnBattleCamZoomClip", "", "Assembly-CSharp");
    void *zoomBehaviourCls = MotionsClass("OnBattleCamZoomBehaviour", "", "Assembly-CSharp");
    void *zoomInfoCls = MotionsClass("OnBattleCamZoomInfo", "", "Assembly-CSharp");
    if (!zoomTrackCls || !zoomClipCls || !zoomBehaviourCls || !zoomInfoCls) {
        MLog(@"camera zoom classes unavailable");
        return;
    }
    void *track = MotionsCreateTrack(timeline, timelineCls, zoomTrackCls, typeCls, @"On Battle Cam Zoom Track", NULL);
    if (!track) return;
    int added = 0;
    for (NSDictionary *zd in zooms) {
        if (![zd isKindOfClass:NSDictionary.class]) continue;
        double start = duration * MotionsDouble(zd, @"start", 0);
        double clipDuration = MotionsDouble(zd, @"duration", 0);
        if (clipDuration <= 0) continue;
        void *clip = MotionsAddClip(track, trackCls, typeCls, zoomClipCls, start, clipDuration);
        if (!clip) continue;
        void *template = MotionsPrepareClipTemplate(MotionsClipAsset(clip), zoomBehaviourCls);
        if (!template) continue;
        void *info = MotionsNewObjectClass(zoomInfoCls);
        if (!info) continue;
        MotionsSetBool(info, zoomInfoCls, "SetZoomAttacker", MotionsBool(zd, @"attacker", YES));
        MotionsSetBool(info, zoomInfoCls, "SetZoomTargets", MotionsBool(zd, @"targets", YES));
        MotionsSetFloat(info, zoomInfoCls, "SetZoomBetweenPoint", MotionsFloat(zd, @"between", 0));
        MotionsSetFloat(info, zoomInfoCls, "AxizY", MotionsFloat(zd, @"axisY", 0));
        MotionsSetFloat(info, zoomInfoCls, "size", MotionsFloat(zd, @"size", -2));
        MotionsSetFloat(info, zoomInfoCls, "duration", MotionsFloat(zd, @"zoomDuration", -1));
        MotionsSetBool(info, zoomInfoCls, "isRelative", MotionsBool(zd, @"isRelative", YES));
        MotionsSetFloat(info, zoomInfoCls, "focusSpeed", MotionsFloat(zd, @"focusSpeed", 0.2f));
        MotionsSetEase(info, zoomInfoCls, "easeType", MotionsString(zd, @"easeType", @"Unset"));
        MotionsSetField(template, [IL2CppBridge classOfInstance:template], "zoomInfo", &info);
        added++;
    }
    if (added > 0) MLog([NSString stringWithFormat:@"added %d camera zoom clip(s)", added]);
}

static void MotionsAddRotateClips(void *timeline, void *timelineCls, void *trackCls, void *typeCls, NSArray *rotates, double duration) {
    if (!rotates.count) return;
    void *rotateTrackCls = MotionsClass("OnBattleCamRotateTrack", "", "Assembly-CSharp");
    void *rotateClipCls = MotionsClass("OnBattleCamRotateClip", "", "Assembly-CSharp");
    void *rotateBehaviourCls = MotionsClass("OnBattleCamRotateBehaviour", "", "Assembly-CSharp");
    void *rotateInfoCls = MotionsClass("OnBattleCamRotateInfo", "", "Assembly-CSharp");
    if (!rotateTrackCls || !rotateClipCls || !rotateBehaviourCls || !rotateInfoCls) {
        MLog(@"camera rotate classes unavailable");
        return;
    }
    void *track = MotionsCreateTrack(timeline, timelineCls, rotateTrackCls, typeCls, @"On Battle Cam Rotate Track", NULL);
    if (!track) return;
    int added = 0;
    for (NSDictionary *rd in rotates) {
        if (![rd isKindOfClass:NSDictionary.class]) continue;
        double start = duration * MotionsDouble(rd, @"start", 0);
        double clipDuration = MotionsDouble(rd, @"duration", 0);
        if (clipDuration <= 0) continue;
        void *clip = MotionsAddClip(track, trackCls, typeCls, rotateClipCls, start, clipDuration);
        if (!clip) continue;
        void *template = MotionsPrepareClipTemplate(MotionsClipAsset(clip), rotateBehaviourCls);
        if (!template) continue;
        void *info = MotionsNewObjectClass(rotateInfoCls);
        if (!info) continue;
        MotionsVector angle = MotionsVectorFromJSON(rd[@"targetAngle"]);
        MotionsSetField(info, rotateInfoCls, "targetAngle", &angle);
        MotionsSetFloat(info, rotateInfoCls, "duration", (float)clipDuration);
        MotionsSetFloat(info, rotateInfoCls, "focusRotateSpeed", MotionsFloat(rd, @"focusRotateSpeed", 0));
        MotionsSetEase(info, rotateInfoCls, "easeType", MotionsString(rd, @"easeType", @"Unset"));
        MotionsSetField(template, [IL2CppBridge classOfInstance:template], "rotateInfo", &info);
        added++;
    }
    if (added > 0) MLog([NSString stringWithFormat:@"added %d camera rotate clip(s)", added]);
}

static void *MotionsBuildTimeline(NSString *name, NSDictionary *coin, NSString *appearanceID, NSString *detail) {
    void *timelineCls = MotionsClass("TimelineAsset", "UnityEngine.Timeline", "Unity.Timeline");
    void *soCls = MotionsClass("ScriptableObject", "UnityEngine", "UnityEngine.CoreModule");
    void *typeCls = MotionsClass("Type", "System", "mscorlib");
    void *trackCls = MotionsClass("TrackAsset", "UnityEngine.Timeline", "Unity.Timeline");
    void *animTrackCls = MotionsClass("AnimationTrack", "UnityEngine.Timeline", "Unity.Timeline");
    void *animAssetCls = MotionsClass("AnimationPlayableAsset", "UnityEngine.Timeline", "Unity.Timeline");
    if (!timelineCls || !soCls || !typeCls || !trackCls || !animTrackCls || !animAssetCls) {
        MLog(@"timeline classes unavailable");
        return NULL;
    }
    const void *createInstance = [IL2CppBridge methodOnClass:soCls name:"CreateInstance" argCount:1 param0ClassIs:typeCls];
    if (!createInstance) {
        MLog(@"timeline methods unavailable");
        return NULL;
    }
    void *timelineType = MotionsTypeOf(timelineCls);
    if (!timelineType) return NULL;
    void *exception = NULL;
    void *typeArg[] = { timelineType };
    void *timeline = [IL2CppBridge invokeMethod:createInstance onInstance:NULL args:typeArg outException:&exception];
    if (!timeline || exception) {
        MLog(@"TimelineAsset creation failed");
        return NULL;
    }

    double duration = MotionsDouble(coin, @"totalDuration", 0);
    if (duration <= 0) duration = 1.0;

    int trackError = 0;
    int copiedTracks = 0;
    void *bundleTimeline = MotionsFindBundleTimeline(appearanceID, detail);
    if (bundleTimeline) {
        int copiedVfx = 0;
        copiedTracks = MotionsCopyBundleTracks(timeline, timelineCls, trackCls, typeCls, bundleTimeline, &copiedVfx);
        if (copiedTracks > 0) MLog([NSString stringWithFormat:@"%@/%@: copied %d track(s) (%d VFX) from bundle timeline", appearanceID, detail, copiedTracks, copiedVfx]);
    }
    if (copiedTracks == 0) {
        void *animTrack = MotionsCreateTrack(timeline, timelineCls, animTrackCls, typeCls, @"Animation Track 0", &trackError);
        if (animTrack) MotionsAddClip(animTrack, trackCls, typeCls, animAssetCls, 0.0, duration);
    }

    NSArray *hitCheckers = MotionsCoinArray(@"hitCheckers", coin);
    NSArray *shakes = MotionsCoinArray(@"shakes", coin);
    void *appearanceTrackCls = MotionsClass("CharacterAppearanceTimelineTrack", "", "Assembly-CSharp");
    void *hitMarkerCls = MotionsClass("CharacterAppearanceMarker_HitCheaker", "", "Assembly-CSharp");
    void *hitInfoCls = MotionsClass("HitCheakerInfo", "", "Assembly-CSharp");
    void *shakeMarkerCls = MotionsClass("CharacterAppearanceMarker_CameraShaker", "", "Assembly-CSharp");
    if (appearanceTrackCls && (hitCheckers.count || shakes.count)) {
        void *appearanceTrack = MotionsCreateTrack(timeline, timelineCls, appearanceTrackCls, typeCls, @"Appearance Track", &trackError);
        if (appearanceTrack) {
            for (NSDictionary *hc in hitCheckers) {
                if (![hc isKindOfClass:NSDictionary.class]) continue;
                double time = duration * MotionsDouble(hc, @"time", 0);
                void *marker = MotionsAddMarker(appearanceTrack, trackCls, typeCls, hitMarkerCls, time);
                if (!marker || !hitInfoCls) continue;
                void *info = MotionsNewObjectClass(hitInfoCls);
                if (!info) continue;
                MotionsSetFloat(info, hitInfoCls, "isNextMotionCoinDelay", MotionsFloat(hc, @"isNextMotionCoinDelay", 0));
                MotionsSetBool(info, hitInfoCls, "isCanNextMotion", NO);
                MotionsSetField(marker, [IL2CppBridge classOfInstance:marker], "hitCheakerInfo", &info);
            }
            for (NSDictionary *sh in shakes) {
                if (![sh isKindOfClass:NSDictionary.class]) continue;
                double time = duration * MotionsDouble(sh, @"start", 0);
                void *marker = MotionsAddMarker(appearanceTrack, trackCls, typeCls, shakeMarkerCls, time);
                if (!marker) continue;
                void *mcls = [IL2CppBridge classOfInstance:marker];
                MotionsSetFloat(marker, mcls, "duration", MotionsFloat(sh, @"duration", 0));
                MotionsSetFloat(marker, mcls, "strength", MotionsFloat(sh, @"strength", 0.25f));
                MotionsSetInt(marker, mcls, "vibrato", MotionsInt(sh, @"vibrato", 120));
                MotionsSetFloat(marker, mcls, "randomness", MotionsFloat(sh, @"randomness", 90));
                MotionsSetBool(marker, mcls, "fadeOut", MotionsBool(sh, @"fadeOut", YES));
            }
        }
    }

    NSArray *phases = MotionsCoinArray(@"phases", coin);
    void *skillTrackCls = MotionsClass("SkillGiveTimingTrack", "", "Assembly-CSharp");
    if (skillTrackCls && phases.count) {
        void *skillTrack = MotionsCreateTrack(timeline, timelineCls, skillTrackCls, typeCls, @"Skill Timing Track", &trackError);
        if (skillTrack) {
            for (NSDictionary *phase in phases) {
                if (![phase isKindOfClass:NSDictionary.class]) continue;
                int32_t steps = MotionsInt(phase, @"steps", 1);
                if (steps < 1) steps = 1;
                double start = MotionsDouble(phase, @"start", 0);
                double end = MotionsDouble(phase, @"end", 0);
                for (int32_t step = 0; step < steps; step++) {
                    double fraction = steps == 1 ?
0.0 : (double)step / (double)(steps - 1);
                    double time = duration * (start + (end - start) * fraction);
                    MotionsAddPhaseMarker(skillTrack, trackCls, typeCls, phase, time);
                }
            }
        }
    }

    MotionsAddZoomClips(timeline, timelineCls, trackCls, typeCls, MotionsCoinArray(@"zooms", coin), duration);
    MotionsAddRotateClips(timeline, timelineCls, trackCls, typeCls, MotionsCoinArray(@"rotates", coin), duration);

    int32_t durationMode = 1;
    const void *setDurationMode = MotionsFindMethod(timelineCls, "set_durationMode", 1, NULL);
    if (setDurationMode) {
        void *modeArg[] = { &durationMode };
        [IL2CppBridge invokeMethod:setDurationMode onInstance:timeline args:modeArg outException:NULL];
    }
    const void *setFixedDuration = MotionsFindMethod(timelineCls, "set_fixedDuration", 1, NULL);
    if (setFixedDuration) {
        void *durArg[] = { &duration };
        [IL2CppBridge invokeMethod:setFixedDuration onInstance:timeline args:durArg outException:NULL];
    }
    const void *setName = MotionsFindMethod(timelineCls, "set_name", 1, NULL);
    if (setName) {
        void *nameStr = [IL2CppBridge il2CppStringFromNSString:name];
        void *nameArg[] = { nameStr };
        [IL2CppBridge invokeMethod:setName onInstance:timeline args:nameArg outException:NULL];
    }
    return timeline;
}

static void MotionsAttachCustomMotion(void *appearance, NSString *appearanceID) {
    NSDictionary<NSString *, NSDictionary *> *specs = gMotionSpecs[appearanceID];
    if (!appearance || !specs.count) return;
    void *timelineCls = MotionsClass("TimelineAsset", "UnityEngine.Timeline", "Unity.Timeline");
    void *gameObjectCls = MotionsClass("GameObject", "UnityEngine", "UnityEngine.CoreModule");
    if (!timelineCls || !gameObjectCls) return;
    void *objects = MotionsNewList(gameObjectCls);
    if (!objects) return;
    int attached = 0;
    for (NSString *detail in specs) {
        int32_t detailValue = 0;
        if (!MotionsEnumValue("MOTION_DETAIL", detail, &detailValue)) {
            MLog([NSString stringWithFormat:@"unknown MOTION_DETAIL '%@'", detail]);
            continue;
        }
        NSDictionary *spec = specs[detail];
        NSDictionary *firstCoin = [spec[@"coins"] firstObject];
        if (![firstCoin isKindOfClass:NSDictionary.class]) firstCoin = @{};
        NSString *timelineName = [NSString stringWithFormat:@"Custom_Created_%@_Coin_0", detail];
        void *timeline = MotionsBuildTimeline(timelineName, firstCoin, appearanceID, detail);
        if (!timeline) continue;
        void *timelines = MotionsNewList(timelineCls);
        if (!timelines) continue;
        void *listCls = [IL2CppBridge classOfInstance:timelines];
        const void *add = MotionsFindMethod(listCls, "Add", 1, NULL);
        if (!add) continue;
        void *addArgs[] = { timeline };
        void *exception = NULL;
        [IL2CppBridge invokeMethod:add onInstance:timelines args:addArgs outException:&exception];
        if (exception) continue;
        void *appearanceCls = [IL2CppBridge classOfInstance:appearance];
        const void *addMotion = MotionsFindMethod(appearanceCls, "AddMotion", 3, NULL);
        if (!addMotion) {
            MLog(@"SD.CharacterAppearance.AddMotion not found");
            return;
        }
        void *motionArgs[] = { &detailValue, timelines, objects };
        exception = NULL;
        [IL2CppBridge invokeMethod:addMotion onInstance:appearance args:motionArgs outException:&exception];
        if (exception) {
            MLog([NSString stringWithFormat:@"AddMotion failed for %@/%@", appearanceID, detail]);
        } else {
            attached++;
        }
    }
    if (attached > 0) MLog([NSString stringWithFormat:@"attached %d custom timeline(s) to %@", attached, appearanceID]);
    NSArray<NSDictionary *> *props = gProps[appearanceID];
    if (props.count) {
        NSUInteger resolved = 0;
        NSString *vfxDir = gAppearanceVFX[appearanceID] ? gAppearanceVFX[appearanceID].stringByDeletingLastPathComponent : @"";
        for (NSDictionary *entry in props) {
            NSString *folder = [entry[@"folder"] isKindOfClass:NSString.class] ? entry[@"folder"] : @"";
            NSString *prefab = [entry[@"prefab"] isKindOfClass:NSString.class] ? entry[@"prefab"] : @"";
            BOOL found = NO;
            if (folder.length && vfxDir.length) {
                found = [NSFileManager.defaultManager fileExistsAtPath:[vfxDir stringByAppendingPathComponent:folder]];
            }
            if (!found && prefab.length) found = YES;
            if (found) resolved++;
            else MLog([NSString stringWithFormat:@"[Props] %@: folder '%@' not found, skipping", appearanceID, folder]);
        }
        MLog([NSString stringWithFormat:@"[Props] %@: %lu/%lu prop(s) resolved (prop rig playback requires IL2CPP class injection)", appearanceID, (unsigned long)resolved, (unsigned long)props.count]);
    }
}

static void MotionsProbeTimelineApi(void) {
    void *timelineCls = [IL2CppBridge classNamed:"TimelineAsset" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *trackCls = [IL2CppBridge classNamed:"TrackAsset" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *animationTrackCls = [IL2CppBridge classNamed:"AnimationTrack" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *animationAssetCls = [IL2CppBridge classNamed:"AnimationPlayableAsset" inNamespace:"UnityEngine.Timeline" assemblyContains:"Unity.Timeline"];
    void *appearanceCls = [IL2CppBridge classNamed:"CharacterAppearance" inNamespace:"SD" assemblyContains:"Assembly-CSharp"];
    void *skinCls = [IL2CppBridge classNamed:"Skin" inNamespace:"SD" assemblyContains:"Assembly-CSharp"];
    void *listCls = [IL2CppBridge classNamed:"List`1" inNamespace:"System.Collections.Generic" assemblyContains:"mscorlib"];
    const void *createTrack = timelineCls ? [IL2CppBridge methodOnClass:timelineCls name:"CreateTrack" argCount:3] : NULL;
    const void *createClip = trackCls ? [IL2CppBridge methodOnClass:trackCls name:"CreateClip" argCount:1] : NULL;
    const void *createMarker = trackCls ? [IL2CppBridge methodOnClass:trackCls name:"CreateMarker" argCount:2] : NULL;
    const void *addMotion = appearanceCls ? [IL2CppBridge methodOnClass:appearanceCls name:"AddMotion" argCount:3] : NULL;
    const void *removeMotion = appearanceCls ? [IL2CppBridge methodOnClass:appearanceCls name:"RemoveMotion" argCount:1] : NULL;
    const void *createSkin = skinCls ? [IL2CppBridge methodOnClass:skinCls name:"CreateSkin" argCount:4] : NULL;
    MLog([NSString stringWithFormat:@"timeline api: TimelineAsset=%p TrackAsset=%p AnimationTrack=%p AnimationPlayableAsset=%p CreateTrack/3=%p CreateClip/1=%p CreateMarker/2=%p List`1=%p",
          timelineCls, trackCls, animationTrackCls, animationAssetCls, (void *)createTrack, (void *)createClip, (void *)createMarker, listCls]);
    MLog([NSString stringWithFormat:@"skin api: SD.Skin=%p CreateSkin/4=%p SD.CharacterAppearance=%p AddMotion/3=%p RemoveMotion/1=%p",
          skinCls, (void *)createSkin, appearanceCls, (void *)addMotion, (void *)removeMotion]);
}

void zs_motions_install(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        gAppearanceBases = [NSMutableDictionary dictionary];
        gAppearanceBundles = [NSMutableDictionary dictionary];
        gLoadedBundles = [NSMutableDictionary dictionary];
        gMotionDefinitions = [NSMutableDictionary dictionary];
        gMotionSpecs = [NSMutableDictionary dictionary];
        gAppearanceVFX = [NSMutableDictionary dictionary];
        gSpriteMotions = [NSMutableDictionary dictionary];
        gSpriteMotionSpecs = [NSMutableDictionary dictionary];
        gSpriteFrames = [NSMutableDictionary dictionary];
        gProps = [NSMutableDictionary dictionary];
        gSpriteMotionAppearances = [NSMutableSet set];
        gDashboardBundles = [NSMutableDictionary dictionary];
        gScreenBundles = [NSMutableDictionary dictionary];
        gProduceBundles = [NSMutableDictionary dictionary];
        gBuffBundles = [NSMutableDictionary dictionary];

        MotionsLoadAll();
        MotionsProbeTimelineApi();

        if (!zs_hook_il2cpp_named("", "GlobalGameManager", "Assembly-CSharp", "LoadScene", 2,
                                  (void *)MotionsHookLoadScene, &gOrigLoadScene)) {
            MLog(@"GlobalGameManager.LoadScene was not hooked; motion content stays loaded");
        }
        if (!zs_hook_il2cpp_named("", "StageController", "Assembly-CSharp", "EndStage", 0,
                                  (void *)MotionsHookEndStage, &gOrigEndStage)) {
            MLog(@"StageController.EndStage was not hooked");
        }
        if (!zs_hook_il2cpp_named("SD", "Skin", "Assembly-CSharp", "CreateSkin", 4,
                                  (void *)MotionsHookCreateSkin, &gOrigCreateSkin)) {
            MLog(@"SD.Skin.CreateSkin(BattleUnitView, string, Transform, out DelegateEvent) was not hooked");
        }
    });
}
