#import "ZSPerf.h"
#import "UIInternal.h"
#import "Hook.h"
#import "Engine.h"
#import "IL2CppIntrospection.h"
#import <QuartzCore/CAMetalLayer.h>
#import <mach/mach.h>
#import <mach-o/dyld.h>
#import <mach-o/loader.h>
#import <os/proc.h>
#import <os/lock.h>
#import <pthread.h>
#import <dlfcn.h>
#import <sys/utsname.h>
#import <stdatomic.h>

#define ZSPERF_MAX_FRAMES 72000
#define ZSPERF_MAX_DEPTH 32
#define ZSPERF_MAX_IMAGES 128

typedef struct {
    uintptr_t start;
    uintptr_t end;
    const struct mach_header_64 *header;
    intptr_t slide;
    const char *name;
    uintptr_t *functions;
    size_t functionCount;
} ZSPerfImage;

static ZSPerfImage g_images[ZSPERF_MAX_IMAGES];
static int g_imageCount;

static atomic_bool g_active;
static atomic_bool g_sampling;
static BOOL g_busy;
static BOOL g_writing;
static os_unfair_lock g_lock = OS_UNFAIR_LOCK_INIT;

static float g_frameMs[ZSPERF_MAX_FRAMES];
static float g_frameAt[ZSPERF_MAX_FRAMES];
static size_t g_frameCount;
static CFTimeInterval g_startTime;
static CFTimeInterval g_lastPresent;
static double g_gpuSeconds;
static double g_gpuEnd;
static float g_lastFrameMs;
static atomic_uint g_frameSerial;
static NSCountedSet *g_slowSelf;
static NSCountedSet *g_slowInclusive;
static NSUInteger g_slowSamples;
static uint64_t g_commandBuffers;
static uint64_t g_renderPasses;
static uint64_t g_computePasses;
static uint64_t g_blitPasses;
static NSCountedSet *g_passes;
static NSUInteger g_drawableWidth;
static NSUInteger g_drawableHeight;
static __weak CAMetalLayer *g_layer;
static id<MTLDevice> g_device;

static NSCountedSet *g_inclusive;
static NSCountedSet *g_stacks;
static NSMutableDictionary<NSString *, NSCountedSet *> *g_self;
static NSCountedSet *g_threadSamples;
static NSMutableDictionary<NSNumber *, NSString *> *g_labels;
static dispatch_semaphore_t g_samplerDone;

static NSMutableDictionary<NSNumber *, NSNumber *> *g_threadCPULast;
static NSMutableDictionary<NSString *, NSNumber *> *g_threadCPUTotal;
static dispatch_source_t g_timer;
static NSMutableString *g_timeline;
static CFTimeInterval g_tickTime;
static size_t g_tickFrames;
static double g_tickGPU;
static uint64_t g_tickPasses;
static int64_t g_gcLast;
static double g_gcAllocated;
static int g_gcDrops;
static double g_footprintStart;
static double g_footprintPeak;
static double g_duration;
static int g_generation;

static int64_t (*p_gc_used)(void);
static int64_t (*p_gc_heap)(void);

#define ZSPERF_HITCH_MS 100
#define ZSPERF_MAX_HITCHES 24

static NSMutableArray<NSString *> *g_hitches;
static BOOL g_censusEnabled;
static NSString *g_modsAtStart;
static atomic_bool g_censusRan;
static NSMutableString *g_census;
static NSMutableDictionary<NSNumber *, NSSet *> *g_censusPrevious;
static CFTimeInterval g_censusLast;

static IMP g_origPresent;
static IMP g_origPresentAt;
static IMP g_origPresentAfter;
static IMP g_origCommit;
static IMP g_origRender;
static IMP g_origParallel;
static IMP g_origCompute;
static IMP g_origComputeDescriptor;
static IMP g_origComputeType;
static IMP g_origBlit;
static IMP g_origBlitDescriptor;

static void zs_perf_note_present(id drawable) {
    if (!atomic_load(&g_active) || ![drawable conformsToProtocol:@protocol(CAMetalDrawable)]) return;
    id<CAMetalDrawable> metalDrawable = drawable;
    CAMetalLayer *unity = g_layer;
    if (unity && metalDrawable.layer != unity) return;
    CFTimeInterval now = CACurrentMediaTime();
    NSUInteger width = metalDrawable.texture.width;
    NSUInteger height = metalDrawable.texture.height;
    os_unfair_lock_lock(&g_lock);
    if (now - g_lastPresent < 0.002) {
        os_unfair_lock_unlock(&g_lock);
        return;
    }
    g_drawableWidth = width;
    g_drawableHeight = height;
    if (g_lastPresent > 0 && g_frameCount < ZSPERF_MAX_FRAMES) {
        g_frameMs[g_frameCount] = (float)((now - g_lastPresent) * 1000.0);
        g_frameAt[g_frameCount] = (float)(now - g_startTime);
        g_lastFrameMs = g_frameMs[g_frameCount];
        g_frameCount++;
        atomic_fetch_add(&g_frameSerial, 1);
    }
    g_lastPresent = now;
    os_unfair_lock_unlock(&g_lock);
}

static void zs_perf_present(id self, SEL _cmd, id drawable) {
    zs_perf_note_present(drawable);
    ((void (*)(id, SEL, id))g_origPresent)(self, _cmd, drawable);
}

static void zs_perf_present_at(id self, SEL _cmd, id drawable, CFTimeInterval time) {
    zs_perf_note_present(drawable);
    ((void (*)(id, SEL, id, CFTimeInterval))g_origPresentAt)(self, _cmd, drawable, time);
}

static void zs_perf_present_after(id self, SEL _cmd, id drawable, CFTimeInterval duration) {
    zs_perf_note_present(drawable);
    ((void (*)(id, SEL, id, CFTimeInterval))g_origPresentAfter)(self, _cmd, drawable, duration);
}

static void zs_perf_commit(id self, SEL _cmd) {
    if (atomic_load(&g_active)) {
        [(id<MTLCommandBuffer>)self addCompletedHandler:^(id<MTLCommandBuffer> buffer) {
            double start = buffer.GPUStartTime;
            double end = buffer.GPUEndTime;
            if (!atomic_load(&g_active) || end <= start) return;
            os_unfair_lock_lock(&g_lock);
            g_gpuSeconds += MAX(0, end - MAX(start, g_gpuEnd));
            g_gpuEnd = MAX(g_gpuEnd, end);
            g_commandBuffers++;
            os_unfair_lock_unlock(&g_lock);
        }];
    }
    ((void (*)(id, SEL))g_origCommit)(self, _cmd);
}

static void zs_perf_note_pass(MTLRenderPassDescriptor *pass) {
    if (!atomic_load(&g_active)) return;
    id<MTLTexture> color = pass.colorAttachments[0].texture;
    id<MTLTexture> depth = pass.depthAttachment.texture;
    id<MTLTexture> any = color ?: depth;
    NSMutableString *key = [NSMutableString stringWithFormat:@"%lux%lu s%lu",
                            (unsigned long)any.width, (unsigned long)any.height, (unsigned long)any.sampleCount];
    for (NSUInteger i = 0; i < 4; i++) {
        MTLRenderPassColorAttachmentDescriptor *attachment = pass.colorAttachments[i];
        if (!attachment.texture) continue;
        [key appendFormat:@" c%lu:f%lu,L%lu,S%lu", (unsigned long)i, (unsigned long)attachment.texture.pixelFormat,
         (unsigned long)attachment.loadAction, (unsigned long)attachment.storeAction];
    }
    if (depth) {
        [key appendFormat:@" d:f%lu,L%lu,S%lu%@", (unsigned long)depth.pixelFormat,
         (unsigned long)pass.depthAttachment.loadAction, (unsigned long)pass.depthAttachment.storeAction,
         depth.storageMode == MTLStorageModeMemoryless ? @",memless" : @""];
    }
    os_unfair_lock_lock(&g_lock);
    g_renderPasses++;
    [g_passes addObject:key];
    os_unfair_lock_unlock(&g_lock);
}

static void zs_perf_count(uint64_t *counter) {
    if (!atomic_load(&g_active)) return;
    os_unfair_lock_lock(&g_lock);
    (*counter)++;
    os_unfair_lock_unlock(&g_lock);
}

static id zs_perf_render(id self, SEL _cmd, id descriptor) {
    zs_perf_note_pass(descriptor);
    return ((id (*)(id, SEL, id))g_origRender)(self, _cmd, descriptor);
}

static id zs_perf_parallel(id self, SEL _cmd, id descriptor) {
    zs_perf_note_pass(descriptor);
    return ((id (*)(id, SEL, id))g_origParallel)(self, _cmd, descriptor);
}

static id zs_perf_compute(id self, SEL _cmd) {
    zs_perf_count(&g_computePasses);
    return ((id (*)(id, SEL))g_origCompute)(self, _cmd);
}

static id zs_perf_compute_descriptor(id self, SEL _cmd, id descriptor) {
    zs_perf_count(&g_computePasses);
    return ((id (*)(id, SEL, id))g_origComputeDescriptor)(self, _cmd, descriptor);
}

static id zs_perf_compute_type(id self, SEL _cmd, NSUInteger type) {
    zs_perf_count(&g_computePasses);
    return ((id (*)(id, SEL, NSUInteger))g_origComputeType)(self, _cmd, type);
}

static id zs_perf_blit(id self, SEL _cmd) {
    zs_perf_count(&g_blitPasses);
    return ((id (*)(id, SEL))g_origBlit)(self, _cmd);
}

static id zs_perf_blit_descriptor(id self, SEL _cmd, id descriptor) {
    zs_perf_count(&g_blitPasses);
    return ((id (*)(id, SEL, id))g_origBlitDescriptor)(self, _cmd, descriptor);
}

static BOOL zs_perf_install_metal(id<MTLDevice> device) {
    static BOOL installed;
    if (installed) return YES;
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLCommandBuffer> probe = [queue commandBuffer];
    if (!probe) return NO;
    Class cls = object_getClass(probe);
    [probe commit];
    zs_hook_swizzle_instance(cls, @selector(presentDrawable:), (IMP)zs_perf_present, &g_origPresent);
    zs_hook_swizzle_instance(cls, @selector(presentDrawable:atTime:), (IMP)zs_perf_present_at, &g_origPresentAt);
    zs_hook_swizzle_instance(cls, @selector(presentDrawable:afterMinimumDuration:), (IMP)zs_perf_present_after, &g_origPresentAfter);
    zs_hook_swizzle_instance(cls, @selector(commit), (IMP)zs_perf_commit, &g_origCommit);
    zs_hook_swizzle_instance(cls, @selector(renderCommandEncoderWithDescriptor:), (IMP)zs_perf_render, &g_origRender);
    zs_hook_swizzle_instance(cls, @selector(parallelRenderCommandEncoderWithDescriptor:), (IMP)zs_perf_parallel, &g_origParallel);
    zs_hook_swizzle_instance(cls, @selector(computeCommandEncoder), (IMP)zs_perf_compute, &g_origCompute);
    zs_hook_swizzle_instance(cls, @selector(computeCommandEncoderWithDescriptor:), (IMP)zs_perf_compute_descriptor, &g_origComputeDescriptor);
    zs_hook_swizzle_instance(cls, @selector(computeCommandEncoderWithDispatchType:), (IMP)zs_perf_compute_type, &g_origComputeType);
    zs_hook_swizzle_instance(cls, @selector(blitCommandEncoder), (IMP)zs_perf_blit, &g_origBlit);
    zs_hook_swizzle_instance(cls, @selector(blitCommandEncoderWithDescriptor:), (IMP)zs_perf_blit_descriptor, &g_origBlitDescriptor);
    installed = YES;
    return YES;
}

static int zs_perf_compare_address(const void *a, const void *b) {
    uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static void zs_perf_load_functions(ZSPerfImage *image) {
    const struct segment_command_64 *linkedit = NULL;
    const struct linkedit_data_command *starts = NULL;
    const uint8_t *cursor = (const uint8_t *)(image->header + 1);
    for (uint32_t i = 0; i < image->header->ncmds; i++) {
        const struct load_command *command = (const struct load_command *)cursor;
        if (command->cmd == LC_SEGMENT_64 && strcmp(((const struct segment_command_64 *)command)->segname, SEG_LINKEDIT) == 0) {
            linkedit = (const struct segment_command_64 *)command;
        } else if (command->cmd == LC_FUNCTION_STARTS) {
            starts = (const struct linkedit_data_command *)command;
        }
        cursor += command->cmdsize;
    }
    if (!linkedit || !starts || !starts->datasize) return;
    const uint8_t *p = (const uint8_t *)(image->slide + linkedit->vmaddr - linkedit->fileoff + starts->dataoff);
    const uint8_t *end = p + starts->datasize;
    image->functions = malloc(sizeof(uintptr_t) * starts->datasize);
    if (!image->functions) return;
    uintptr_t address = (uintptr_t)image->header;
    while (p < end) {
        uint64_t delta = 0;
        int shift = 0;
        uint8_t byte;
        do {
            byte = *p++;
            delta |= (uint64_t)(byte & 0x7F) << shift;
            shift += 7;
        } while ((byte & 0x80) && p < end);
        if (!delta) break;
        address += delta;
        image->functions[image->functionCount++] = address;
    }
    qsort(image->functions, image->functionCount, sizeof(uintptr_t), zs_perf_compare_address);
}

static ZSPerfImage *zs_perf_image(const struct mach_header_64 *header, const char *path) {
    for (int i = 0; i < g_imageCount; i++) {
        if (g_images[i].header == header) return &g_images[i];
    }
    if (g_imageCount >= ZSPERF_MAX_IMAGES || header->magic != MH_MAGIC_64) return NULL;
    ZSPerfImage image = {0};
    image.header = header;
    const char *slash = strrchr(path, '/');
    image.name = slash ? slash + 1 : path;
    const uint8_t *cursor = (const uint8_t *)(header + 1);
    for (uint32_t c = 0; c < header->ncmds; c++) {
        const struct load_command *command = (const struct load_command *)cursor;
        if (command->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *segment = (const struct segment_command_64 *)command;
            if (strcmp(segment->segname, SEG_TEXT) == 0) {
                image.slide = (intptr_t)header - (intptr_t)segment->vmaddr;
                image.start = (uintptr_t)header;
                image.end = (uintptr_t)header + segment->vmsize;
            }
        }
        cursor += command->cmdsize;
    }
    if (!image.end) return NULL;
    zs_perf_load_functions(&image);
    g_images[g_imageCount] = image;
    return &g_images[g_imageCount++];
}

static NSString *zs_perf_label(uintptr_t pc) {
    NSNumber *key = @(pc);
    NSString *label = g_labels[key];
    if (label) return label;
    Dl_info info;
    if (dladdr((const void *)pc, &info) && info.dli_fname && info.dli_fbase) {
        const char *slash = strrchr(info.dli_fname, '/');
        const char *file = slash ? slash + 1 : info.dli_fname;
        BOOL system = strncmp(info.dli_fname, "/System/", 8) == 0 || strncmp(info.dli_fname, "/usr/", 5) == 0;
        ZSPerfImage *image = system ? NULL : zs_perf_image((const struct mach_header_64 *)info.dli_fbase, info.dli_fname);
        if (image) {
            size_t low = 0, high = image->functionCount;
            while (low < high) {
                size_t mid = (low + high) / 2;
                if (image->functions[mid] <= pc) low = mid + 1; else high = mid;
            }
            uintptr_t function = low ? image->functions[low - 1] : pc;
            NSString *name = strcmp(image->name, "UnityFramework") == 0 ? @"UF" : @(image->name);
            label = [NSString stringWithFormat:@"%@+0x%lx", name, (unsigned long)(function - image->start)];
        } else {
            label = info.dli_sname
                ? [NSString stringWithFormat:@"%s`%.80s", file, info.dli_sname]
                : [NSString stringWithFormat:@"%s+0x%lx", file, (unsigned long)(pc - (uintptr_t)info.dli_fbase)];
        }
    } else {
        label = @"?";
    }
    g_labels[key] = label;
    return label;
}

static NSString *zs_perf_thread_name(thread_t thread, BOOL isMain) {
    if (isMain) return @"main";
    char name[64] = {0};
    pthread_t handle = pthread_from_mach_thread_np(thread);
    if (handle && pthread_getname_np(handle, name, sizeof(name)) == 0 && name[0]) return @(name);
    thread_identifier_info_data_t info;
    mach_msg_type_number_t count = THREAD_IDENTIFIER_INFO_COUNT;
    if (thread_info(thread, THREAD_IDENTIFIER_INFO, (thread_info_t)&info, &count) != KERN_SUCCESS) return @"unnamed";
    return [NSString stringWithFormat:@"tid-%llu", info.thread_id];
}

static void zs_perf_release_threads(thread_act_array_t threads, mach_msg_type_number_t count) {
    for (mach_msg_type_number_t i = 0; i < count; i++) mach_port_deallocate(mach_task_self(), threads[i]);
    vm_deallocate(mach_task_self(), (vm_address_t)threads, sizeof(thread_t) * count);
}

static void *zs_census_invoke(const void *method, void *obj, void **args) {
    if (!method) return NULL;
    void *exception = NULL;
    void *result = [IL2CppBridge invokeMethod:method onInstance:obj args:args outException:&exception];
    return exception ? NULL : result;
}

static void *zs_census_call(void *klass, const char *name, void *obj, void **args, int argc) {
    const void *method = klass ? [IL2CppBridge methodOnClass:klass name:name argCount:argc] : NULL;
    return zs_census_invoke(method, obj, args);
}

static NSUInteger zs_census_length(void *array) {
    return array ? *(uintptr_t *)((uint8_t *)array + 0x18) : 0;
}

static void **zs_census_items(void *array) {
    return (void **)((uint8_t *)array + 0x20);
}

static NSString *zs_census_path(void *component, void *componentClass, void *transformClass, void *objectClass) {
    NSMutableArray *parts = [NSMutableArray array];
    void *transform = zs_census_call(componentClass, "get_transform", component, NULL, 0);
    for (int depth = 0; transform && depth < 4; depth++) {
        void *name = zs_census_call(objectClass, "get_name", transform, NULL, 0);
        [parts insertObject:name ? [IL2CppBridge nsStringFromIl2CppString:name] : @"?" atIndex:0];
        transform = zs_census_call(transformClass, "get_parent", transform, NULL, 0);
    }
    return [parts componentsJoinedByString:@"/"];
}

static NSString *zs_census_visibility(void *canvas, void *renderers, void *componentClass, void *transformClass,
                                      void *groupClass, void *rendererClass, const void *componentOfType) {
    float alpha = 1;
    void *transform = zs_census_call(componentClass, "get_transform", canvas, NULL, 0);
    float scale = 1;
    void *lossy = transform ? zs_census_call(transformClass, "get_lossyScale", transform, NULL, 0) : NULL;
    if (lossy) scale = fabsf(*(float *)((uint8_t *)lossy + 0x10));
    for (int depth = 0; groupClass && componentOfType && transform && depth < 24; depth++) {
        void *args[] = { [IL2CppBridge reflectionTypeForClass:groupClass] };
        void *group = zs_census_invoke(componentOfType, transform, args);
        if (group) {
            void *value = zs_census_call(groupClass, "get_alpha", group, NULL, 0);
            if (value) alpha *= *(float *)((uint8_t *)value + 0x10);
            void *ignore = zs_census_call(groupClass, "get_ignoreParentGroups", group, NULL, 0);
            if (ignore && *((uint8_t *)ignore + 0x10)) break;
        }
        transform = zs_census_call(transformClass, "get_parent", transform, NULL, 0);
    }

    NSUInteger drawn = 0;
    for (NSUInteger i = 0; i < zs_census_length(renderers); i++) {
        void *renderer = zs_census_items(renderers)[i];
        void *cull = zs_census_call(rendererClass, "get_cull", renderer, NULL, 0);
        if (cull && *((uint8_t *)cull + 0x10)) continue;
        void *inherited = zs_census_call(rendererClass, "GetInheritedAlpha", renderer, NULL, 0);
        if (inherited && *(float *)((uint8_t *)inherited + 0x10) <= 0.001f) continue;
        void *own = zs_census_call(rendererClass, "GetAlpha", renderer, NULL, 0);
        if (own && *(float *)((uint8_t *)own + 0x10) <= 0.001f) continue;
        drawn++;
    }
    return [NSString stringWithFormat:@"alpha=%.2f scale=%.3f drawn=%lu", alpha, scale, (unsigned long)drawn];
}

static void zs_perf_census(void) {
    if (!zs_unity_is_ready()) return;
    void *canvas = [IL2CppBridge classNamed:"Canvas" inNamespace:"UnityEngine" assemblyContains:"UIModule"];
    void *renderer = [IL2CppBridge classNamed:"CanvasRenderer" inNamespace:"UnityEngine" assemblyContains:"UIModule"];
    void *transform = [IL2CppBridge classNamed:"Transform" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    void *component = [IL2CppBridge classNamed:"Component" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    void *behaviour = [IL2CppBridge classNamed:"Behaviour" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    void *object = [IL2CppBridge classNamed:"Object" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    void *resources = [IL2CppBridge classNamed:"Resources" inNamespace:"UnityEngine" assemblyContains:"CoreModule"];
    void *text = [IL2CppBridge classNamed:"TMP_Text" inNamespace:"TMPro" assemblyContains:"TextMeshPro"];
    if (!canvas || !renderer || !transform || !component || !behaviour || !object || !resources) return;
    void *type = [IL2CppBridge classNamed:"Type" inNamespace:"System" assemblyContains:"mscorlib"];
    const void *childrenOfType = [IL2CppBridge methodOnClass:component name:"GetComponentsInChildren" argCount:2 param0ClassIs:type];
    if (!type || !childrenOfType) return;
    void *group = [IL2CppBridge classNamed:"CanvasGroup" inNamespace:"UnityEngine" assemblyContains:"UIModule"];
    const void *componentOfType = [IL2CppBridge methodOnClass:component name:"GetComponent" argCount:1 param0ClassIs:type];

    CFTimeInterval begin = CACurrentMediaTime();
    void *canvasType = [IL2CppBridge reflectionTypeForClass:canvas];
    void *findArgs[] = { canvasType };
    void *canvases = zs_census_call(resources, "FindObjectsOfTypeAll", NULL, findArgs, 1);
    if (!canvases) {
        [g_census appendString:@"census failed: no canvas list\n"];
        return;
    }

    NSMutableDictionary *current = [NSMutableDictionary dictionary];
    NSMutableArray<NSArray *> *rows = [NSMutableArray array];
    for (NSUInteger i = 0; i < zs_census_length(canvases); i++) {
        void *item = zs_census_items(canvases)[i];
        void *enabled = item ? zs_census_call(behaviour, "get_isActiveAndEnabled", item, NULL, 0) : NULL;
        if (!enabled || !*((uint8_t *)enabled + 0x10)) continue;

        BOOL includeInactive = NO;
        void *transformArgs[] = { [IL2CppBridge reflectionTypeForClass:transform], &includeInactive };
        void *children = zs_census_invoke(childrenOfType, item, transformArgs);
        void *rendererArgs[] = { [IL2CppBridge reflectionTypeForClass:renderer], &includeInactive };
        void *renderers = zs_census_invoke(childrenOfType, item, rendererArgs);
        void *texts = NULL;
        if (text) {
            void *textArgs[] = { [IL2CppBridge reflectionTypeForClass:text], &includeInactive };
            texts = zs_census_invoke(childrenOfType, item, textArgs);
        }

        NSMutableSet *members = [NSMutableSet set];
        for (NSUInteger c = 0; c < zs_census_length(children); c++) {
            [members addObject:@((uintptr_t)zs_census_items(children)[c])];
        }
        NSNumber *key = @((uintptr_t)item);
        NSSet *previous = g_censusPrevious[key];
        NSUInteger added = 0, removed = 0;
        if (previous) {
            NSMutableSet *difference = [members mutableCopy];
            [difference minusSet:previous];
            added = difference.count;
            difference = [previous mutableCopy];
            [difference minusSet:members];
            removed = difference.count;
        }
        current[key] = members;

        NSString *visibility = zs_census_visibility(item, renderers, component, transform, group, renderer, componentOfType);
        NSString *row = [NSString stringWithFormat:@"%@ objects=%lu renderers=%lu texts=%lu +%lu -%lu%@ %@",
                         visibility, (unsigned long)members.count, (unsigned long)zs_census_length(renderers),
                         (unsigned long)zs_census_length(texts), (unsigned long)added, (unsigned long)removed,
                         previous ? @"" : @" new", zs_census_path(item, component, transform, object)];
        [rows addObject:@[@(members.count), row]];
    }
    g_censusPrevious = current;
    [rows sortUsingComparator:^NSComparisonResult(NSArray *a, NSArray *b) {
        return [b[0] compare:a[0]];
    }];

    [g_census appendFormat:@"t=%.0f active=%lu cost=%.0fms\n", begin - g_startTime,
     (unsigned long)rows.count, (CACurrentMediaTime() - begin) * 1000.0];
    for (NSUInteger i = 0; i < MIN((NSUInteger)15, rows.count); i++) {
        [g_census appendFormat:@"  %@\n", rows[i][1]];
    }
}

static void zs_perf_record_hitch(float frameMs, CFTimeInterval at, double usedBefore, double heapBefore,
                                 double usedAfter, double heapAfter, NSArray<NSString *> *samples,
                                 NSArray<NSString *> *chains, BOOL census) {
    if (g_hitches.count >= ZSPERF_MAX_HITCHES) return;
    NSMutableString *entry = [NSMutableString stringWithFormat:@"t=%.1f ms=%.0f gcUsed=%.0f->%.0f gcHeap=%.0f->%.0f samples=%lu%@\n",
                              at, frameMs, usedBefore, usedAfter, heapBefore, heapAfter,
                              (unsigned long)samples.count, census ? @" (includes census)" : @""];
    NSCountedSet *leaves = [[NSCountedSet alloc] initWithArray:samples];
    NSCountedSet *stacks = [[NSCountedSet alloc] initWithArray:chains];
    for (NSArray *group in @[@[leaves, @8, @(samples.count)], @[stacks, @4, @(chains.count)]]) {
        NSCountedSet *set = group[0];
        NSArray *keys = [set.allObjects sortedArrayUsingComparator:^NSComparisonResult(id a, id b) {
            NSUInteger x = [set countForObject:a], y = [set countForObject:b];
            return x > y ? NSOrderedAscending : (x < y ? NSOrderedDescending : NSOrderedSame);
        }];
        for (NSUInteger i = 0; i < MIN([group[1] unsignedIntegerValue], keys.count); i++) {
            [entry appendFormat:@"  %lu/%@ %@\n", (unsigned long)[set countForObject:keys[i]], group[2], keys[i]];
        }
    }
    [g_hitches addObject:entry];
}

static void *zs_perf_sampler(void *unused) {
    (void)unused;
    pthread_setname_np("zs-perf-sampler");
    thread_t own = mach_thread_self();
    thread_act_array_t threads = NULL;
    mach_msg_type_number_t threadCount = 0;
    NSMutableArray<NSString *> *names = [NSMutableArray array];
    CFTimeInterval refreshed = 0;
    NSMutableArray<NSString *> *pendingSelf = [NSMutableArray array];
    NSMutableArray<NSSet *> *pendingInclusive = [NSMutableArray array];
    unsigned int serial = atomic_load(&g_frameSerial);
    NSMutableArray<NSString *> *mainChains = [NSMutableArray array];
    double gcUsed = 0, gcHeap = 0;

    while (atomic_load(&g_sampling)) {
        @autoreleasepool {
            if (CACurrentMediaTime() - refreshed > 1.0) {
                if (threads) zs_perf_release_threads(threads, threadCount);
                threads = NULL;
                threadCount = 0;
                [names removeAllObjects];
                if (task_threads(mach_task_self(), &threads, &threadCount) == KERN_SUCCESS) {
                    for (mach_msg_type_number_t i = 0; i < threadCount; i++) [names addObject:zs_perf_thread_name(threads[i], i == 0)];
                }
                refreshed = CACurrentMediaTime();
            }

            unsigned int current = atomic_load(&g_frameSerial);
            if (current != serial) {
                os_unfair_lock_lock(&g_lock);
                float frameMs = g_lastFrameMs;
                CFTimeInterval frameEnd = g_lastPresent;
                os_unfair_lock_unlock(&g_lock);
                double usedNow = 0, heapNow = 0;
                if (p_gc_used && p_gc_heap && zs_unity_is_ready()) {
                    usedNow = p_gc_used() / 1048576.0;
                    heapNow = p_gc_heap() / 1048576.0;
                }
                BOOL census = atomic_exchange(&g_censusRan, false);
                if (frameMs > ZSPERF_HITCH_MS) {
                    zs_perf_record_hitch(frameMs, frameEnd - g_startTime, gcUsed, gcHeap, usedNow, heapNow,
                                         pendingSelf, mainChains, census);
                }
                gcUsed = usedNow;
                gcHeap = heapNow;
                if (frameMs > 18) {
                    NSUInteger onCPU = 0;
                    for (NSString *label in pendingSelf) {
                        if ([label hasPrefix:@"main(waiting) "]) continue;
                        [g_slowSelf addObject:label];
                        onCPU++;
                    }
                    for (NSSet *set in pendingInclusive) {
                        for (NSString *label in set) [g_slowInclusive addObject:label];
                    }
                    g_slowSamples += onCPU;
                }
                [pendingSelf removeAllObjects];
                [pendingInclusive removeAllObjects];
                [mainChains removeAllObjects];
                serial = current;
            }

            os_unfair_lock_lock(&g_lock);
            BOOL stalled = g_lastPresent > 0 && CACurrentMediaTime() - g_lastPresent > 0.05;
            os_unfair_lock_unlock(&g_lock);

            for (mach_msg_type_number_t i = 0; i < threadCount; i++) {
                thread_t thread = threads[i];
                if (thread == own) continue;
                thread_basic_info_data_t basic;
                mach_msg_type_number_t basicCount = THREAD_BASIC_INFO_COUNT;
                if (thread_info(thread, THREAD_BASIC_INFO, (thread_info_t)&basic, &basicCount) != KERN_SUCCESS) continue;
                BOOL running = basic.run_state == TH_STATE_RUNNING && !(basic.flags & TH_FLAGS_IDLE);
                if (!running && !(stalled && i == 0)) continue;
                if (thread_suspend(thread) != KERN_SUCCESS) continue;

                uintptr_t frames[ZSPERF_MAX_DEPTH];
                int depth = 0;
                arm_thread_state64_t state;
                mach_msg_type_number_t stateCount = ARM_THREAD_STATE64_COUNT;
                if (thread_get_state(thread, ARM_THREAD_STATE64, (thread_state_t)&state, &stateCount) == KERN_SUCCESS) {
                    frames[depth++] = (uintptr_t)arm_thread_state64_get_pc(state) & 0x0000000FFFFFFFFFULL;
                    uintptr_t fp = (uintptr_t)arm_thread_state64_get_fp(state) & 0x0000000FFFFFFFFFULL;
                    while (fp && !(fp & 7) && depth < ZSPERF_MAX_DEPTH) {
                        uintptr_t pair[2];
                        vm_size_t got = 0;
                        if (vm_read_overwrite(mach_task_self(), fp, sizeof(pair), (vm_address_t)pair, &got) != KERN_SUCCESS) break;
                        uintptr_t next = pair[0] & 0x0000000FFFFFFFFFULL;
                        uintptr_t ret = pair[1] & 0x0000000FFFFFFFFFULL;
                        if (ret < 4) break;
                        frames[depth++] = ret - 4;
                        if (next <= fp) break;
                        fp = next;
                    }
                }
                thread_resume(thread);
                if (!depth) continue;

                NSString *threadName = names[i];
                if (i == 0) {
                    NSMutableArray *hitchChain = [NSMutableArray array];
                    for (int d = 0; d < MIN(depth, 14); d++) [hitchChain addObject:zs_perf_label(frames[d])];
                    [mainChains addObject:[hitchChain componentsJoinedByString:@" < "]];
                }
                if (!running) {
                    [pendingSelf addObject:[NSString stringWithFormat:@"main(waiting) %@", zs_perf_label(frames[0])]];
                    continue;
                }
                [g_threadSamples addObject:threadName];
                NSCountedSet *own_set = g_self[threadName];
                if (!own_set) g_self[threadName] = own_set = [NSCountedSet set];
                [own_set addObject:zs_perf_label(frames[0])];

                NSMutableSet *seen = [NSMutableSet set];
                NSMutableArray *chain = [NSMutableArray array];
                for (int d = 0; d < depth; d++) {
                    NSString *label = zs_perf_label(frames[d]);
                    if ([label hasPrefix:@"UF+"]) [seen addObject:label];
                    if (d < 10) [chain addObject:label];
                }
                for (NSString *label in seen) [g_inclusive addObject:label];
                [pendingSelf addObject:[NSString stringWithFormat:@"%@ %@", threadName, zs_perf_label(frames[0])]];
                [pendingInclusive addObject:seen];
                if (i == 0) [g_stacks addObject:[chain componentsJoinedByString:@" < "]];
            }
        }
        usleep(5000);
    }

    if (threads) zs_perf_release_threads(threads, threadCount);
    mach_port_deallocate(mach_task_self(), own);
    dispatch_semaphore_signal(g_samplerDone);
    return NULL;
}

static double zs_perf_cpu_delta(NSMutableDictionary<NSString *, NSNumber *> *totals) {
    thread_act_array_t threads = NULL;
    mach_msg_type_number_t count = 0;
    double sum = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) return 0;
    for (mach_msg_type_number_t i = 0; i < count; i++) {
        thread_basic_info_data_t basic;
        mach_msg_type_number_t basicCount = THREAD_BASIC_INFO_COUNT;
        thread_identifier_info_data_t identity;
        mach_msg_type_number_t identityCount = THREAD_IDENTIFIER_INFO_COUNT;
        if (thread_info(threads[i], THREAD_BASIC_INFO, (thread_info_t)&basic, &basicCount) != KERN_SUCCESS) continue;
        if (thread_info(threads[i], THREAD_IDENTIFIER_INFO, (thread_info_t)&identity, &identityCount) != KERN_SUCCESS) continue;
        double now = basic.user_time.seconds + basic.system_time.seconds +
                     (basic.user_time.microseconds + basic.system_time.microseconds) / 1e6;
        NSNumber *key = @(identity.thread_id);
        NSNumber *last = g_threadCPULast[key];
        g_threadCPULast[key] = @(now);
        if (!last || !totals) continue;
        double delta = MAX(0, now - last.doubleValue);
        sum += delta;
        NSString *name = zs_perf_thread_name(threads[i], i == 0);
        totals[name] = @(totals[name].doubleValue + delta);
    }
    zs_perf_release_threads(threads, count);
    return sum;
}

static task_vm_info_data_t zs_perf_memory(void) {
    task_vm_info_data_t info = {0};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count);
    return info;
}

static const char *zs_perf_thermal(void) {
    switch (NSProcessInfo.processInfo.thermalState) {
        case NSProcessInfoThermalStateNominal: return "0";
        case NSProcessInfoThermalStateFair: return "1";
        case NSProcessInfoThermalStateSerious: return "2";
        default: return "3";
    }
}

static void zs_perf_tick(void) {
    CFTimeInterval now = CACurrentMediaTime();
    double elapsed = now - g_tickTime;
    if (elapsed <= 0) return;
    os_unfair_lock_lock(&g_lock);
    size_t frames = g_frameCount;
    double gpu = g_gpuSeconds;
    uint64_t passes = g_renderPasses;
    os_unfair_lock_unlock(&g_lock);

    size_t n = frames - g_tickFrames;
    float worst = 0;
    for (size_t i = g_tickFrames; i < frames; i++) worst = MAX(worst, g_frameMs[i]);
    double mainBefore = g_threadCPUTotal[@"main"].doubleValue;
    double gfxBefore = g_threadCPUTotal[@"UnityGfxDeviceWorker"].doubleValue;
    double cpu = zs_perf_cpu_delta(g_threadCPUTotal) / elapsed * 100.0;
    double mainCPU = (g_threadCPUTotal[@"main"].doubleValue - mainBefore) / elapsed * 100.0;
    double gfxCPU = (g_threadCPUTotal[@"UnityGfxDeviceWorker"].doubleValue - gfxBefore) / elapsed * 100.0;
    task_vm_info_data_t memory = zs_perf_memory();
    double footprint = memory.phys_footprint / 1048576.0;
    g_footprintPeak = MAX(g_footprintPeak, footprint);

    double gcUsed = 0, gcHeap = 0;
    if (p_gc_used && p_gc_heap && zs_unity_is_ready()) {
        int64_t used = p_gc_used();
        gcHeap = p_gc_heap() / 1048576.0;
        gcUsed = used / 1048576.0;
        if (g_gcLast >= 0) {
            if (used > g_gcLast) g_gcAllocated += (used - g_gcLast) / 1048576.0;
            else if (g_gcLast - used > 1048576) g_gcDrops++;
        }
        g_gcLast = used;
    }

    int32_t scene = -1;
    NSString *sceneName = ZSGlobalScene_Current(&scene) ? ZSGlobalSceneState_Name(scene) : @"?";

    [g_timeline appendFormat:@"%.0f %.1f %.1f %.0f/%.0f/%.0f %.1f %.1f %.0f %.0f %.0f/%.0f %s %@%@\n",
     now - g_startTime, n / elapsed, worst, cpu, mainCPU, gfxCPU,
     n ? (gpu - g_tickGPU) * 1000.0 / n : 0, n ? (double)(passes - g_tickPasses) / n : 0,
     footprint, os_proc_available_memory() / 1048576.0, gcUsed, gcHeap, zs_perf_thermal(),
     sceneName, [FPS120Controller shared].isInBattle ? @"*" : @""];

    if (g_censusEnabled && now - g_censusLast >= 10) {
        g_censusLast = now;
        atomic_store(&g_censusRan, true);
        zs_perf_census();
    }

    g_tickTime = now;
    g_tickFrames = frames;
    g_tickGPU = gpu;
    g_tickPasses = passes;
}

static void zs_perf_append_top(NSMutableString *out, NSCountedSet *set, NSUInteger limit, NSUInteger total) {
    NSArray *keys = [set.allObjects sortedArrayUsingComparator:^NSComparisonResult(id a, id b) {
        NSUInteger x = [set countForObject:a], y = [set countForObject:b];
        return x > y ? NSOrderedAscending : (x < y ? NSOrderedDescending : NSOrderedSame);
    }];
    for (NSUInteger i = 0; i < MIN(limit, keys.count); i++) {
        [out appendFormat:@"%5.1f%% %@\n", total ? [set countForObject:keys[i]] * 100.0 / total : 0, keys[i]];
    }
}

static int zs_perf_compare_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static NSString *zs_perf_report(double seconds) {
    NSMutableString *out = [NSMutableString string];
    struct utsname system;
    uname(&system);
    size_t n = g_frameCount;

    [out appendFormat:@"ZSPerf v2\ndevice=%s ios=%@ app=%@ drawable=%lux%lu lowPower=%d duration=%.1fs\n",
     system.machine, NSProcessInfo.processInfo.operatingSystemVersionString,
     [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"],
     (unsigned long)g_drawableWidth, (unsigned long)g_drawableHeight,
     NSProcessInfo.processInfo.lowPowerModeEnabled, seconds];
    for (int i = 0; i < g_imageCount; i++) {
        if (strcmp(g_images[i].name, "UnityFramework") != 0) continue;
        const uint8_t *cursor = (const uint8_t *)(g_images[i].header + 1);
        for (uint32_t c = 0; c < g_images[i].header->ncmds; c++) {
            const struct load_command *command = (const struct load_command *)cursor;
            if (command->cmd == LC_UUID) {
                NSUUID *uuid = [[NSUUID alloc] initWithUUIDBytes:((const struct uuid_command *)command)->uuid];
                [out appendFormat:@"UnityFramework=%@\n", uuid.UUIDString];
            }
            cursor += command->cmdsize;
        }
    }

    float *sorted = malloc(sizeof(float) * MAX(n, (size_t)1));
    if (sorted && n) {
        memcpy(sorted, g_frameMs, sizeof(float) * n);
        qsort(sorted, n, sizeof(float), zs_perf_compare_float);
        double sum = 0;
        NSUInteger over18 = 0, over34 = 0, over100 = 0;
        for (size_t i = 0; i < n; i++) {
            sum += sorted[i];
            if (sorted[i] > 18) over18++;
            if (sorted[i] > 34) over34++;
            if (sorted[i] > 100) over100++;
        }
        [out appendFormat:@"\n[frames] n=%zu fps=%.1f ms p50=%.1f p95=%.1f p99=%.1f max=%.1f >18ms=%lu >34ms=%lu >100ms=%lu\n",
         n, n * 1000.0 / sum, sorted[n / 2], sorted[n * 95 / 100], sorted[n * 99 / 100], sorted[n - 1],
         (unsigned long)over18, (unsigned long)over34, (unsigned long)over100];
        [out appendString:@"worst(t:ms)"];
        float floorMs = sorted[n > 10 ? n - 10 : 0];
        int listed = 0;
        for (size_t i = 0; i < n && listed < 10; i++) {
            if (g_frameMs[i] >= floorMs) {
                [out appendFormat:@" %.1f:%.0f", g_frameAt[i], g_frameMs[i]];
                listed++;
            }
        }
        [out appendString:@"\n"];
    } else {
        [out appendString:@"\n[frames] none captured\n"];
    }
    free(sorted);

    [out appendFormat:@"\n[gpu] busy=%.1f%% msPerFrame=%.2f cmdBuffersPerFrame=%.1f render/compute/blit per frame=%.1f/%.1f/%.1f metalAllocMB=%.0f\n",
     g_gpuSeconds / seconds * 100.0, n ? g_gpuSeconds * 1000.0 / n : 0, n ? (double)g_commandBuffers / n : 0,
     n ? (double)g_renderPasses / n : 0, n ? (double)g_computePasses / n : 0, n ? (double)g_blitPasses / n : 0,
     g_device.currentAllocatedSize / 1048576.0];
    [out appendString:@"[passes] perFrame | size samples attachments(f=MTLPixelFormat L=load S=store)\n"];
    NSArray *passKeys = [g_passes.allObjects sortedArrayUsingComparator:^NSComparisonResult(id a, id b) {
        NSUInteger x = [g_passes countForObject:a], y = [g_passes countForObject:b];
        return x > y ? NSOrderedAscending : (x < y ? NSOrderedDescending : NSOrderedSame);
    }];
    for (NSUInteger i = 0; i < MIN((NSUInteger)30, passKeys.count); i++) {
        [out appendFormat:@"%6.2f %@\n", n ? (double)[g_passes countForObject:passKeys[i]] / n : 0, passKeys[i]];
    }

    task_vm_info_data_t memory = zs_perf_memory();
    [out appendFormat:@"\n[memory] footprintMB start=%.0f end=%.0f peak=%.0f internal=%.0f compressed=%.0f gcAllocMB/s>=%.2f gcCollections>=%d\n",
     g_footprintStart, memory.phys_footprint / 1048576.0, g_footprintPeak, memory.internal / 1048576.0,
     memory.compressed / 1048576.0, g_gcAllocated / seconds, g_gcDrops];

    [out appendString:@"\n[cpu] %ofOneCore thread\n"];
    NSArray *threadNames = [g_threadCPUTotal keysSortedByValueUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) {
        return [b compare:a];
    }];
    for (NSUInteger i = 0; i < MIN((NSUInteger)10, threadNames.count); i++) {
        [out appendFormat:@"%5.1f%% %@\n", g_threadCPUTotal[threadNames[i]].doubleValue / seconds * 100.0, threadNames[i]];
    }

    NSUInteger total = 0;
    for (NSString *name in g_threadSamples) total += [g_threadSamples countForObject:name];
    NSArray *sampled = [g_threadSamples.allObjects sortedArrayUsingComparator:^NSComparisonResult(id a, id b) {
        NSUInteger x = [g_threadSamples countForObject:a], y = [g_threadSamples countForObject:b];
        return x > y ? NSOrderedAscending : (x < y ? NSOrderedDescending : NSOrderedSame);
    }];
    for (NSUInteger i = 0; i < MIN((NSUInteger)4, sampled.count); i++) {
        NSUInteger count = [g_threadSamples countForObject:sampled[i]];
        [out appendFormat:@"\n[self %@] samples=%lu\n", sampled[i], (unsigned long)count];
        zs_perf_append_top(out, g_self[sampled[i]], i == 0 ? 25 : 12, count);
    }
    [out appendFormat:@"\n[inclusive UF] %%ofAllSamples=%lu\n", (unsigned long)total];
    zs_perf_append_top(out, g_inclusive, 40, total);
    [out appendFormat:@"\n[slow frames >18ms: self] samples=%lu\n", (unsigned long)g_slowSamples];
    zs_perf_append_top(out, g_slowSelf, 25, g_slowSamples);
    [out appendString:@"\n[slow frames >18ms: inclusive UF]\n"];
    zs_perf_append_top(out, g_slowInclusive, 30, g_slowSamples);
    [out appendString:@"\n[main stacks] leaf < caller\n"];
    zs_perf_append_top(out, g_stacks, 15, [g_threadSamples countForObject:@"main"]);

    [out appendFormat:@"\n[mods at start] %@\n[mods at end] %@\n", g_modsAtStart, zs_performance_mods_summary(NO)];
    [out appendString:@"\n[hitches >100ms]\n"];
    for (NSString *hitch in g_hitches) [out appendString:hitch];
    if (g_censusEnabled) {
        [out appendString:@"\n[canvas census] objects/renderers/texts include nested canvases; +/- since previous census\n"];
        [out appendString:g_census];
    }
    [out appendString:@"\n[timeline] t fps worstMs cpu%total/main/gfx gpuMs passes footMB availMB gcUsed/HeapMB therm scene(*=battle)\n"];
    [out appendString:g_timeline];
    return out;
}

static void zs_perf_share(NSURL *url) {
    UIViewController *presenter = zs_key_window().rootViewController;
    while (presenter.presentedViewController) presenter = presenter.presentedViewController;
    if (!presenter) return;
    UIActivityViewController *activity = [[UIActivityViewController alloc] initWithActivityItems:@[url] applicationActivities:nil];
    activity.popoverPresentationController.sourceView = presenter.view;
    activity.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(presenter.view.bounds), CGRectGetMidY(presenter.view.bounds), 1, 1);
    [presenter presentViewController:activity animated:YES completion:nil];
}

static void zs_perf_finish(void) {
    if (!atomic_load(&g_active)) {
        g_generation++;
        g_busy = NO;
        return;
    }
    zs_perf_tick();
    atomic_store(&g_active, false);
    atomic_store(&g_sampling, false);
    dispatch_source_cancel(g_timer);
    g_timer = nil;
    g_writing = YES;
    double seconds = MAX(0.001, CACurrentMediaTime() - g_startTime);

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        dispatch_semaphore_wait(g_samplerDone, DISPATCH_TIME_FOREVER);
        NSString *report = zs_perf_report(seconds);
        NSString *folder = [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"ZSPerf"];
        [NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
        NSDateFormatter *formatter = [NSDateFormatter new];
        formatter.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        formatter.dateFormat = @"yyyyMMdd-HHmmss";
        NSString *path = [folder stringByAppendingPathComponent:[NSString stringWithFormat:@"perf-%@.txt", [formatter stringFromDate:NSDate.date]]];
        NSError *error = nil;
        BOOL written = [report writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:&error];
        ZLog(@"[ZSPerf] %@", written ? path : error.localizedDescription);
        dispatch_async(dispatch_get_main_queue(), ^{
            g_busy = NO;
            g_writing = NO;
            if (written) zs_perf_share([NSURL fileURLWithPath:path]);
        });
    });
}

static void zs_perf_begin(void) {
    UIView *view = zs_unity_view();
    CAMetalLayer *layer = [view.layer isKindOfClass:[CAMetalLayer class]] ? (CAMetalLayer *)view.layer : nil;
    g_layer = layer;
    g_device = layer.device ?: MTLCreateSystemDefaultDevice();
    if (!zs_perf_install_metal(g_device)) ZLog(@"[ZSPerf] Metal instrumentation unavailable");

    p_gc_used = (int64_t (*)(void))dlsym(RTLD_DEFAULT, "il2cpp_gc_get_used_size");
    p_gc_heap = (int64_t (*)(void))dlsym(RTLD_DEFAULT, "il2cpp_gc_get_heap_size");

    os_unfair_lock_lock(&g_lock);
    g_frameCount = 0;
    g_lastPresent = 0;
    g_gpuSeconds = 0;
    g_gpuEnd = 0;
    g_lastFrameMs = 0;
    g_commandBuffers = g_renderPasses = g_computePasses = g_blitPasses = 0;
    g_passes = [NSCountedSet set];
    g_drawableWidth = g_drawableHeight = 0;
    os_unfair_lock_unlock(&g_lock);

    g_inclusive = [NSCountedSet set];
    g_slowSelf = [NSCountedSet set];
    g_slowInclusive = [NSCountedSet set];
    g_slowSamples = 0;
    g_stacks = [NSCountedSet set];
    g_self = [NSMutableDictionary dictionary];
    g_threadSamples = [NSCountedSet set];
    g_labels = [NSMutableDictionary dictionary];
    g_threadCPULast = [NSMutableDictionary dictionary];
    g_threadCPUTotal = [NSMutableDictionary dictionary];
    g_timeline = [NSMutableString string];
    g_samplerDone = dispatch_semaphore_create(0);
    g_hitches = [NSMutableArray array];
    g_census = [NSMutableString string];
    g_censusPrevious = [NSMutableDictionary dictionary];
    g_censusLast = 0;
    atomic_store(&g_censusRan, false);
    g_gcLast = -1;
    g_gcAllocated = 0;
    g_gcDrops = 0;
    g_tickFrames = 0;
    g_tickGPU = 0;
    g_tickPasses = 0;
    g_footprintStart = g_footprintPeak = zs_perf_memory().phys_footprint / 1048576.0;
    zs_perf_cpu_delta(nil);
    g_startTime = g_tickTime = CACurrentMediaTime();

    atomic_store(&g_active, true);
    atomic_store(&g_sampling, true);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INTERACTIVE, 0);
    pthread_t sampler;
    if (pthread_create(&sampler, &attributes, zs_perf_sampler, NULL) == 0) pthread_detach(sampler);
    else dispatch_semaphore_signal(g_samplerDone);
    pthread_attr_destroy(&attributes);

    uint64_t interval = (uint64_t)(MAX(1.0, ceil(g_duration / 60.0)) * NSEC_PER_SEC);
    g_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(g_timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)interval), interval, NSEC_PER_SEC / 20);
    dispatch_source_set_event_handler(g_timer, ^{ zs_perf_tick(); });
    dispatch_resume(g_timer);

    int generation = g_generation;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(g_duration * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (generation == g_generation && atomic_load(&g_active)) zs_perf_finish();
    });
}

NSString *zs_perf_command(NSString *arguments) {
    if ([arguments.lowercaseString isEqualToString:@"stop"]) {
        if (!g_busy) return @"No capture running";
        if (g_writing) return @"Writing report...";
        g_generation++;
        BOOL wasRecording = atomic_load(&g_active);
        zs_perf_finish();
        return wasRecording ? @"Writing report..." : @"Capture cancelled";
    }
    if (g_busy) return @"Capture already running: /perf stop";
    g_censusEnabled = [arguments.lowercaseString containsString:@"canvas"];
    g_modsAtStart = zs_performance_mods_summary(YES);
    double seconds = arguments.doubleValue > 0 ? arguments.doubleValue : 60;
    g_duration = MIN(600, MAX(5, seconds));
    g_busy = YES;
    int generation = ++g_generation;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (generation == g_generation) zs_perf_begin();
    });
    return [NSString stringWithFormat:@"Recording %.0fs in 5s, close the menu", g_duration];
}
