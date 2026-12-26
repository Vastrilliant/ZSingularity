#import "BinaryPatcher.h"
#import "ZTweakLog.h"
#import "IL2CppIntrospection.h"
#import "zsil_shims.h"
#import <dlfcn.h>
#import <mach-o/dyld.h>
#import <sys/stat.h>
#import <sys/mman.h>
#import <copyfile.h>
#import <fcntl.h>
#import <unistd.h>
#import <errno.h>
#import <stdint.h>
#import <stdbool.h>
#import <stdlib.h>
#import <string.h>
#import <stdio.h>

NSString * const kZSBinaryPatcherErrorDomain = @"ZSBinaryPatcher";

#pragma mark - Finders


#pragma mark - Core

static const char kZSBPIapFingerprint[] =
    "d10183ffa90167faa9025ff8a90357f6a9044ff4a9057bfd910003fdaa0203f3"
    "aa0103f49000001539549aa8370002a89000000891000108aa0003f6aa0803e0"
    "9400000090000000910000009400000090000000910000009400000090000000"
    "9100000094000000900000009100000094000000aa1603e05280002839149aa8"
    "b4000a40d280000194000000b40009e090000017910002f79000001891000318"
    "900000199100033990000016910002d6f9400008a95b8509d63f0120aa0003f5"
    "b9000ff4f94002e0910003e194000000aa0003e2f9400300aa1503e1aa1303e3"
    "d280000494000000f9400328b940e50934000389d280000194000000f94002c0"
    "b940e408340004089000001339786a6836000428f94002c0b940e408340004c8"
    "f9405c08f9400100b40005009000000891000108f9400101d2800002d2800003"
    "94000000a9457bfda9444ff4a94357f6a9425ff8a94167fa910003ffd65f03c0"
    "aa0003f3aa0803e094000000aa1303e0d280000194000000f94002c0b940e408"
    "35fffc48940000009000001339786a683707fc28900000009100000094000000"
    "5280002839386a68f94002c0b940e40835fffb8894000000f94002c0f9405c08"
    "f9400100b5fffb4094000000";

static const char kZSBPHookHex0[] =
    "6dbb23e9a9015ff8a90257f6a9034ff4a9047bfd910103fdaa0103f3aa0003f4"
    "b003fb5539652aa8370001889003d2a091072000974138489003d2a091156000"
    "97413845b003d2a0910b8000974138425280002839252aa8b40004f3b003d2b6"
    "910b82d6f9401295f94002c0b940e408340004e8aa1503e0d2800001d2800002"
    "9567913035000500f9401695f94002c0b940e408340007c8aa1503e0d2800001"
    "d280000295679127350007e0f9401a95f94002c0b940e408340008c8aa1503e0";

static const char kZSBPHookHex1[] =
    "a9bc5ff8a90157f6a9024ff4a9037bfd9100c3fdaa0203f4aa0103f5aa0003f3"
    "f003b5763959bac837000128f00390e09103e000974dd8e290038ea091144000"
    "974dd8df528000283919bac8f9406660b40008e0aa1503e1d280000297f1dd4e"
    "f9406660b4000840f00390f69103e2d6aa1403e1d280000297f1dd4e291fd275"
    "f94002c094d51080b4000720f9406668b40006e8f9415c16aa0803e0d2800001"
    "97f1dd6faa0003f7f9406660b4000600d280000197f1dd71b40005b6aa0003e2";

static const char kZSBPHookHex2[] =
    "6dbb23e9a9015ff8a90257f6a9034ff4a9047bfd910103fdaa0003f3d003f9b4"
    "39742688f003d555910462b5370002a89003d580911fe000977009cd9003d460"
    "91086000977009ca9003d4609108e000977009c79003d2e09105e000977009c4"
    "f003d54091046000977009c1f003d2e0913c2000977009be5280002839342688"
    "f94002a094f7416cb4000ee0f9413c00b4000ea09003d468910861089003d2f6"
    "9105e2d6f940010194b26f50aa0003f4f94002c0b940e4083500004897700a14";

static const char kZSBPHookHex3[] =
    "d10303ff6d0333ed6d042beb6d0523e9a9066ffca90767faa9085ff8a90957f6"
    "a90a4ff4a90b7bfd9102c3fdaa0303f5aa0203f6aa0103f9aa0003f790013f54"
    "394fba88f00117d3910ae27336000348a9027ffff9400260b940e40834000628"
    "f9405c08f9400914b4000094aa1403e0d2800001940cfa78f90017f49100a3e8"
    "a90123ff394182e87100051f54001c21f9401ee0b4001ec0d28000019401ae19"
    "340004c0b4001e59528000283900832814000027b0011a809111a00096126d4a";

static const char kZSBPHookHex4[] =
    "a9bc5ff8a90157f6a9024ff4a9037bfd9100c3fdaa0003f3f003b115396ceaa8"
    "d0038c96913822d6d0038a3491216294370001e890038a00912d0000974bab24"
    "90038a20910c2000974bab21d0038a2091216000974bab1ed0038c8091382000"
    "974bab1b52800028392ceaa8f94002c094d2e0e3aa0003f5f9400280974babc6"
    "aa0003f4f003b117396ceee8b0038a56912342d6370000c8b0038a4091234000"
    "974bab0b52800028392ceee8aa1403e0d28000019518837df94002c0974babb6";

static const char kZSBPHookHex5[] =
    "a9bc5ff8a90157f6a9024ff4a9037bfd9100c3fdaa0003f3f003b114396aa688"
    "370002a8d0038c8091382000974baaa8b0038ec091052000974baaa5d0038f00"
    "91044000974baaa2d0038f40911de000974baa9f90038ec0913ea000974baa9c"
    "b0038fa09109c000974baa9952800028392aa688940000caaa0003f4f9401a60"
    "b40018c0aa1403e1d280000297d91bb5f9401e60b4001820d0038c95913822b5"
    "aa1403e1d280000297d91baeaa1303e052800021940000edf9402274f94002a0";

static const char kZSBPHookHex6[] =
    "a9be4ff4a9017bfd910043fdaa0003f3f80b8e61aa1303e0974c6cbdf85c0260"
    "b4000100f9400261f9400008f942ad03f942b102a9417bfda8c24ff4d61f0060"
    "974c6d85";

static const char kZSBPHookHex7[] =
    "d100c3ffa9014ff4a9027bfd910083fdaa0003f3f80a0c01974c6cacaa1303e0"
    "d280000197f987c39003b2b439650e88370000c8b0038bc0912d2000974c6cbe"
    "5280002839250e88f9405660b4000380b0038bd4912d2294d2800001d2800002"
    "97d8e15cf90007e0f9400280b940e408340001a8910023e0d280000195187a26"
    "1e602008540001c5f9406261aa1303e09400004aa9427bfda9414ff49100c3ff"
    "d65f03c0974c6d0c910023e0d280000195187a191e60200854fffe84d003b448";

static const char kZSBPHookHex8[] =
    "a9bc5ff8a90157f6a9024ff4a9037bfd9100c3fdaa0103f4aa0003f3b003f3b5"
    "39511aa837000248d003cec091356000976d001ed003cec091358000976d001b"
    "d003cec09135a000976d0018b003cce0913c2000976d0015f003cf4091396000"
    "976d00125280002839111aa8aa1303e0f8058c14aa1403e1976cfff1b4000854"
    "f9403260b4000080f9400a81d28000029563f990f9403675b40001f5b9401a96"
    "b003cce8913c2108f9400100b940e40835000048976d0065aa1603e0d2800001";

static const char kZSBPHookHex9[] =
    "a9bc5ff8a90157f6a9024ff4a9037bfd9100c3fdaa0103f3aa0003f4d003b2b5"
    "3964f2a8370000c8d0038bc0913c2000974c75b2528000283924f2a8f9401280"
    "b40007a0d0038bd7913c22f7f9400261f9400008f942ad09f942b102d63f0120"
    "f9401695b9400a76f94002e0b940e40835000048974c7609aa1603e0d2800001"
    "97f0cc5eb4000595aa0003e1f94002a8f942ad09f942b102aa1503e0d63f0120"
    "f9401e95b9400e60d280000197f0cc53b4000435aa0003e1f94002a8f942ad09";

static const char kZSBPHookHex10[] =
    "d10103ffa9024ff4a9037bfd9100c3fdaa0003f4f9401000b4000240aa0103f3"
    "3dc000203d8003e0f9400828f9000be8910003e19400000cf9401680b4000120"
    "f9400261f9400008f942ad03f942b102a9437bfda9424ff4910103ffd61f0060"
    "974c7676";

static const char kZSBPHookHex11[] =
    "d10183ff6d0223e9a90357f6a9044ff4a9057bfd910143fdaa0003f39003f8d4"
    "3978da8837000428d003d18091056000976f9393b003d1a091282000976f9390"
    "b003d1e0912fc000976f938d9003d46091382000976f938ab003d760911fc000"
    "976f9387f003d6c091156000976f9384f003d7809103e000976f9381f003d700"
    "913da000976f937ed003d680913ea000976f937bd003d76091028000976f9378"
    "528000283938da88f9405a60b4001e4052800001d2800002956d04d5f9403260";

static const char *const kZSBPHookNames[] = {
    "MainUI.LowerControlUIPanelLeftMenuView.UpdateUserInfo",
    "MainUI.UserInfoCard.SetIntroductionText",
    "LoadingSceneManager.SetHintText",
    "UnityEngine.Rendering.VolumeManager.Update",
    "MainUI.SettingsPanelEtc.Open",
    "MainUI.SettingsPanelEtc.ReloadUI",
    "MainUI.ShowIntegrateCodeUIPopup.SetPublicId",
    "MainUI.ShowIntegrateCodeUIPopup.SetDataOpen",
    "StageStatisticPopupSlotScrollViewItem.SetData",
    "MainUI.SelectIntegrateAccountItemObject.SetData",
    "MainUI.AskBeforeConfirmIntegratePanel.SetData",
    "LoginSceneManager.SetLoginInfo",
};

static const char *const kZSBPHookHexes[] = {
    kZSBPHookHex0,
    kZSBPHookHex1,
    kZSBPHookHex2,
    kZSBPHookHex3,
    kZSBPHookHex4,
    kZSBPHookHex5,
    kZSBPHookHex6,
    kZSBPHookHex7,
    kZSBPHookHex8,
    kZSBPHookHex9,
    kZSBPHookHex10,
    kZSBPHookHex11,
};

#define ZSBP_HOOK_COUNT 12

typedef struct {
    const char *namespaze;
    const char *className;
    const char *methodName;
    int argCount;
} ZSBPNamedHook;

static const ZSBPNamedHook kZSBPNamedHooks[] = {
    {"", "SkillModel", "GetSkillSprite", 0},
    {"BattleUI.BattleUnit", "SkillIconUI", "SetIcon", 2},
    {"BattleUI.Operation", "OperationSkillSlot", "SetSkill", 2},
};

#define ZSBP_NAMED_COUNT ((int)(sizeof(kZSBPNamedHooks) / sizeof(kZSBPNamedHooks[0])))

static const char kZSBPLocGd[] =
    "a9bc5ff8a90157f6a9024ff4a9037bfd910003fdaa0003f39000001439400288"
    "90000015910002b536000488f94002b690000017394002e89000001491000294"
    "3600058890000017910002f7f9400280b940000834000628d280000094000000"
    "aa0003f4f94002b5f94002e0b94000083500004894000000f100029f9a9402a0"
    "f100027f9a9302c1d280000294000000aa0003f3d2800001940000007100001f"
    "9a9f1260a9437bfda9424ff4a94157f6a8c45ff8d65f03c09000000091000000"
    "940000009000000091000000940000005280002839000288f94002b690000017"
    "394002e890000014910002943707fac890000000910000009400000052800028"
    "390002e890000017910002f7f9400280b940000835fffa289400000014000000";

static const char kZSBPLocGc[] =
    "a9be4ff4a9017bfd910003fd9000001339400268900000149100029436000108"
    "f9400280b9400008340004a8d2800000a9417bfda8c24ff4d65f03c090000000"
    "9100000094000000900000009100000094000000900000009100000094000000"
    "9000000091000000940000009000000091000000940000009000000091000000"
    "9400000090000000910000009400000090000000910000009400000090000000"
    "91000000940000005280002839000268f9400280b940000835fffba894000000"
    "d2800000a9417bfda8c24ff4d65f03c0";

static const char kZSBPLocGet[] =
    "d10183ffa90357f6a9044ff4a9057bfd910003fdaa0803f390000015394002a8"
    "9000001491000294360002c8f9400280b940000834000488f94000083940010a"
    "b94000097100055f540004c13500008994000000f9400288f9400108ad400500"
    "ad0006603dc009003d800a60a9457bfda9444ff4a94357f6910003ffd65f03c0"
    "9000000091000000940000009000000091000000940000009000000091000000"
    "9400000090000000910000009400000052800028390002a8f9400280b9400008"
    "35fffbc894000000f9400280f94000083940010ab94000097100055f54fffb80"
    "3500004994000000910003e894000000ad4007e0ad0006603dc00be03d800a60"
    "f9400280b94000083500006894000000f9400280f9400008ad4007e03dc00be2"
    "ad0089013d800100f9400288f940010891000100d280000194000000a9457bfd"
    "a9444ff4a94357f6910003ffd65f03c0";

static const char kZSBPLocGbls[] =
    "d10303ffa9066ffca90767faa9085ff8a90957f6a90a4ff4a90b7bfd910003fd"
    "aa0803f390000014394002889000001b9100037b360001e8a9057ffff90003ff"
    "f9400360b9400008340005e8900000143940028836000608f9400360b9400008";

static const char kZSBPLocGfn[] =
    "a9be4ff4a9017bfd910003fdaa0003f39000001439400288370000c890000000"
    "91000000940000005280002839000288b4000513b9400268340004c890000014"
    "91000294f9400280b94000083500006894000000f9400280f9400008f9400101"
    "aa1303e0d2800002940000003100041f54000381f9400280b9400008340001a8"
    "f9400008f9400101aa1303e0d28000029400000037f801e011000401aa1303e0";

static const char kZSBPLocAdd[] =
    "b940000811000508b9000008f9400008b40001c8b9800009b940010a6b0a013f"
    "540000c21100052ab900000a8b090d00f8020c0114000000f9400048f9400108"
    "f940010214000000a9bf7bfd910003fd94000000a9bd57f6a9014ff4a9027bfd"
    "910003fdf9400008b40003a8b9800014";

static const char kZSBPLocAddopts[] =
    "d101c3ffa9016ffca90267faa9035ff8a90457f6a9054ff4a9067bfd910183fd"
    "aa0103f4aa0003f3b0012e15396c72a8370001e8900108a0911ae00096091668"
    "b0010860912cc00096091665b0010860912ce00096091662b001070091308000"
    "9609165f52800028392c72a8b4000934b9401a887100051f540007ab52800015"
    "b0010879912ce339b001071a9130835a4f03f6003d8003e0900108bb911ae37b";

static const char kZSBPLocUchars[] =
    "d10283ffa9046ffca90567faa9065ff8a90757f6a9084ff4a9097bfd910243fd"
    "aa0003f49003c356397cb6c8d0039b9391232273f0039db5912d02b5370002a8"
    "f0039da0912d200097540828f0039da0912d000097540825d0039b8091232000"
    "9754082290039c20910ea0009754081fb0039c60910da0009754081cb003a100"
    "911360009754081952800028393cb6c8";
typedef struct {
    const uint8_t *p;
    uint64_t n;
} ZSBPBuf;

typedef struct {
    bool ok;
    uint64_t start;
    uint64_t size;
    uint64_t base;
    uint64_t vmaddr;
    uint64_t fileoff;
} ZSBPText;

typedef struct {
    uint64_t offset;
    uint8_t *bytes;
    size_t length;
} ZSBPPatch;

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} ZSBPList;

typedef struct {
    char status[24];
    char stage[24];
    char dropdown[24];
    long count;
    uint64_t offset;
    ZSBPPatch *patches;
    size_t patchCount;
    size_t patchCapacity;
    ZSBPList applied;
    ZSBPList already;
    ZSBPList problems;
} ZSBPResult;

static void zsbp_set(char *dst, const char *src) {
    strncpy(dst, src, 23);
    dst[23] = 0;
}

static void zsbp_result_init(ZSBPResult *r, const char *status) {
    memset(r, 0, sizeof(*r));
    zsbp_set(r->status, status);
}

static void zsbp_list_add(ZSBPList *l, const char *s) {
    if (l->count == l->capacity) {
        size_t cap = l->capacity ? l->capacity * 2 : 8;
        char **grown = realloc(l->items, cap * sizeof(char *));
        if (!grown) return;
        l->items = grown;
        l->capacity = cap;
    }
    char *copy = strdup(s);
    if (copy) l->items[l->count++] = copy;
}

static void zsbp_list_free(ZSBPList *l) {
    for (size_t i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
    memset(l, 0, sizeof(*l));
}

static void zsbp_result_add_patch(ZSBPResult *r, uint64_t offset, const uint8_t *bytes, size_t length) {
    if (r->patchCount == r->patchCapacity) {
        size_t cap = r->patchCapacity ? r->patchCapacity * 2 : 16;
        ZSBPPatch *grown = realloc(r->patches, cap * sizeof(ZSBPPatch));
        if (!grown) return;
        r->patches = grown;
        r->patchCapacity = cap;
    }
    uint8_t *copy = malloc(length ? length : 1);
    if (!copy) return;
    memcpy(copy, bytes, length);
    r->patches[r->patchCount].offset = offset;
    r->patches[r->patchCount].bytes = copy;
    r->patches[r->patchCount].length = length;
    r->patchCount++;
}

static void zsbp_result_add_words(ZSBPResult *r, uint64_t offset, const uint32_t *words, size_t count) {
    zsbp_result_add_patch(r, offset, (const uint8_t *)words, count * 4);
}

static void zsbp_result_free(ZSBPResult *r) {
    for (size_t i = 0; i < r->patchCount; i++) free(r->patches[i].bytes);
    free(r->patches);
    zsbp_list_free(&r->applied);
    zsbp_list_free(&r->already);
    zsbp_list_free(&r->problems);
    memset(r, 0, sizeof(*r));
}

static int zsbp_patch_compare(const void *a, const void *b) {
    const ZSBPPatch *x = a;
    const ZSBPPatch *y = b;
    if (x->offset < y->offset) return -1;
    if (x->offset > y->offset) return 1;
    return 0;
}

static void zsbp_result_sort(ZSBPResult *r) {
    if (r->patchCount > 1) qsort(r->patches, r->patchCount, sizeof(ZSBPPatch), zsbp_patch_compare);
}

static inline bool zsbp_has(ZSBPBuf b, uint64_t off, uint64_t len) {
    return off <= b.n && len <= b.n - off;
}

static inline uint32_t zsbp_u32(ZSBPBuf b, uint64_t off) {
    uint32_t v = 0;
    if (zsbp_has(b, off, 4)) memcpy(&v, b.p + off, 4);
    return v;
}

static inline uint64_t zsbp_u64(ZSBPBuf b, uint64_t off) {
    uint64_t v = 0;
    if (zsbp_has(b, off, 8)) memcpy(&v, b.p + off, 8);
    return v;
}

static inline uint32_t zsbp_u32be(ZSBPBuf b, uint64_t off) {
    return __builtin_bswap32(zsbp_u32(b, off));
}

static inline uint64_t zsbp_u64be(ZSBPBuf b, uint64_t off) {
    return __builtin_bswap64(zsbp_u64(b, off));
}

static const uint32_t *zsbp_words(ZSBPBuf b, uint64_t off, uint64_t bytes) {
    if ((off & 3) != 0 || !zsbp_has(b, off, bytes & ~(uint64_t)3)) return NULL;
    return (const uint32_t *)(const void *)(b.p + off);
}

static inline int64_t zsbp_sext(uint64_t v, int bits) {
    uint64_t m = 1ull << (bits - 1);
    return (int64_t)((v ^ m) - m);
}

static uint32_t zsbp_mask(uint32_t w) {
    uint32_t top = w >> 26;
    if (top == 37 || top == 5) return w & 0xfc000000u;
    if ((w & 0x9f000000u) == 0x90000000u) return w & 0x9f00001fu;
    if ((w & 0xff800000u) == 0x91000000u) return w & 0xffc003ffu;
    if ((w & 0x3b000000u) == 0x39000000u) return w & 0xffc003ffu;
    return w;
}

static uint32_t zsbp_mask_strict(uint32_t w) {
    uint32_t top = w >> 26;
    if (top == 37 || top == 5) return w & 0xfc000000u;
    if ((w & 0x9f000000u) == 0x90000000u) return w & 0x9f00001fu;
    if ((w & 0xff800000u) == 0x91000000u) return w & 0xffc003ffu;
    return w;
}

static uint32_t *zsbp_hex_words(const char *hex, size_t *count) {
    size_t n = strlen(hex) / 8;
    uint32_t *out = malloc((n ? n : 1) * sizeof(uint32_t));
    if (!out) {
        *count = 0;
        return NULL;
    }
    for (size_t i = 0; i < n; i++) {
        char chunk[9];
        memcpy(chunk, hex + i * 8, 8);
        chunk[8] = 0;
        out[i] = (uint32_t)strtoul(chunk, NULL, 16);
    }
    *count = n;
    return out;
}

static uint32_t *zsbp_masked_copy(const uint32_t *words, size_t count, bool strict) {
    uint32_t *out = malloc((count ? count : 1) * sizeof(uint32_t));
    if (!out) return NULL;
    for (size_t i = 0; i < count; i++) out[i] = strict ? zsbp_mask_strict(words[i]) : zsbp_mask(words[i]);
    return out;
}

#define ZSBP_ARM64 0x0100000cu
#define ZSBP_PAGE 4096u
#define ZSBP_NOP 0xd503201fu
#define ZSBP_BL_OP 37u
#define ZSBP_B_OP 5u

static ZSBPText zsbp_text_range(ZSBPBuf b) {
    ZSBPText t;
    memset(&t, 0, sizeof(t));
    if (!zsbp_has(b, 0, 8)) return t;
    uint32_t magic = zsbp_u32be(b, 0);
    uint64_t base = 0;
    if (magic == 0xcafebabeu || magic == 0xcafebabfu) {
        bool is64 = magic == 0xcafebabfu;
        uint32_t n = zsbp_u32be(b, 4);
        uint64_t stride = is64 ? 32 : 20;
        bool found = false;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t o = 8 + (uint64_t)i * stride;
            if (!zsbp_has(b, o, stride)) return t;
            if (zsbp_u32be(b, o) == ZSBP_ARM64) {
                base = is64 ? zsbp_u64be(b, o + 8) : zsbp_u32be(b, o + 8);
                found = true;
                break;
            }
        }
        if (!found) return t;
    }
    if (!zsbp_has(b, base, 32)) return t;
    if (zsbp_u32(b, base) != 0xfeedfacfu || zsbp_u32(b, base + 4) != ZSBP_ARM64) return t;
    uint32_t ncmds = zsbp_u32(b, base + 16);
    uint32_t sizeofcmds = zsbp_u32(b, base + 20);
    if (!zsbp_has(b, base + 32, sizeofcmds)) return t;
    uint64_t p = base + 32;
    uint64_t end = p + sizeofcmds;
    for (uint32_t i = 0; i < ncmds; i++) {
        if (p + 8 > end) return t;
        uint32_t cmd = zsbp_u32(b, p);
        uint32_t size = zsbp_u32(b, p + 4);
        if (size < 8 || p + size > end) return t;
        if (cmd == 0x19) {
            char name[17];
            memcpy(name, b.p + p + 8, 16);
            name[16] = 0;
            if (strcmp(name, "__TEXT") == 0) {
                t.vmaddr = zsbp_u64(b, p + 24);
                t.fileoff = zsbp_u64(b, p + 40);
                t.size = zsbp_u64(b, p + 48);
                t.start = base + t.fileoff;
                t.base = base;
                t.ok = zsbp_has(b, t.start, t.size);
                return t;
            }
        }
        p += size;
    }
    return t;
}

#define ZSBP_IAP_SITE_INDEX 80
#define ZSBP_IAP_ANCHOR_AT 1
#define ZSBP_IAP_ANCHOR_LEN 4
#define ZSBP_IAP_MAX_MISMATCH 6

typedef struct {
    uint64_t offset;
    uint32_t word;
} ZSBPIapHit;

static void zsbp_find_iap(ZSBPBuf b, ZSBPResult *r) {
    zsbp_result_init(r, "missing");
    ZSBPText t = zsbp_text_range(b);
    if (!t.ok) return;
    size_t L = 0;
    uint32_t *fp = zsbp_hex_words(kZSBPIapFingerprint, &L);
    uint32_t *m = fp ? zsbp_masked_copy(fp, L, false) : NULL;
    if (!fp || !m || L <= ZSBP_IAP_SITE_INDEX) {
        free(fp);
        free(m);
        return;
    }
    uint64_t end = t.start + (t.size - (t.size % 4));
    const uint32_t *u = zsbp_words(b, t.start, end - t.start);
    ZSBPIapHit hits[8];
    size_t hitCount = 0;
    size_t total = u ? (size_t)((end - t.start) / 4) : 0;
    if (total >= L) {
        for (size_t i = 0; i + L <= total; i++) {
            if (zsbp_mask(u[i + ZSBP_IAP_ANCHOR_AT]) != m[ZSBP_IAP_ANCHOR_AT]) continue;
            bool ok = true;
            for (int k = 1; k < ZSBP_IAP_ANCHOR_LEN; k++) {
                if (zsbp_mask(u[i + ZSBP_IAP_ANCHOR_AT + k]) != m[ZSBP_IAP_ANCHOR_AT + k]) {
                    ok = false;
                    break;
                }
            }
            if (!ok) continue;
            int miss = 0;
            for (size_t k = 0; k < L && miss <= ZSBP_IAP_MAX_MISMATCH; k++) {
                if (k != ZSBP_IAP_SITE_INDEX && zsbp_mask(u[i + k]) != m[k]) miss++;
            }
            if (miss > ZSBP_IAP_MAX_MISMATCH) continue;
            if (hitCount < 8) {
                hits[hitCount].offset = t.start + (i + ZSBP_IAP_SITE_INDEX) * 4;
                hits[hitCount].word = u[i + ZSBP_IAP_SITE_INDEX];
            }
            hitCount++;
        }
    }
    free(fp);
    free(m);
    if (hitCount == 0) return;
    if (hitCount > 4) {
        zsbp_set(r->status, "ambiguous");
        r->offset = hits[0].offset;
        return;
    }
    int already = 0;
    const char *status = "missing";
    for (size_t i = 0; i < hitCount; i++) {
        if (hits[i].word == ZSBP_NOP) {
            already++;
            continue;
        }
        if ((hits[i].word >> 26) != ZSBP_BL_OP) {
            status = "unexpected";
            continue;
        }
        uint32_t nop = ZSBP_NOP;
        zsbp_result_add_words(r, hits[i].offset, &nop, 1);
    }
    r->offset = hits[0].offset;
    if (r->patchCount) {
        zsbp_set(r->status, "patch");
        r->offset = r->patches[0].offset;
        return;
    }
    if (already) {
        zsbp_set(r->status, "already");
        return;
    }
    zsbp_set(r->status, status);
}
#define ZSBP_STUB_WORDS 3
#define ZSBP_CAVE_STRIDE 48
#define ZSBP_SLOT_SIZE 8
#define ZSBP_BR_X16 0xd61f0200u
#define ZSBP_CBZ_X16_PLUS8 0xb4000050u
#define ZSBP_LDR_X16_BASE 0xf9400210u
#define ZSBP_ADD_X16_BASE 0x91000210u
#define ZSBP_ADRP_X16_BASE 0x90000010u
#define ZSBP_HOOK_MAX_MISMATCH 2
#define ZSBP_MAX_SEGMENTS 64

typedef struct {
    char name[17];
    uint64_t vmaddr;
    uint64_t vmsize;
    uint64_t fileoff;
    uint64_t filesize;
    int32_t initprot;
    uint64_t usedEnd;
} ZSBPSegment;

typedef struct {
    ZSBPSegment seg[ZSBP_MAX_SEGMENTS];
    int count;
} ZSBPLayout;

typedef struct {
    uint64_t offset;
    bool pristine;
    int miss;
    int sMiss;
    uint32_t words[3];
} ZSBPHookHit;

typedef struct {
    ZSBPHookHit *items;
    size_t count;
    size_t capacity;
} ZSBPHookHits;

static void zsbp_hook_hits_add(ZSBPHookHits *h, ZSBPHookHit hit) {
    if (h->count == h->capacity) {
        size_t cap = h->capacity ? h->capacity * 2 : 4;
        ZSBPHookHit *grown = realloc(h->items, cap * sizeof(ZSBPHookHit));
        if (!grown) return;
        h->items = grown;
        h->capacity = cap;
    }
    h->items[h->count++] = hit;
}

static int zsbp_hook_tolerance(size_t length) {
    int t = (int)((length - ZSBP_STUB_WORDS) / 12);
    if (t < ZSBP_HOOK_MAX_MISMATCH) t = ZSBP_HOOK_MAX_MISMATCH;
    if (t > 6) t = 6;
    return t;
}

static bool zsbp_pc_independent(uint32_t w) {
    uint32_t a = w & 0x9f000000u;
    if (a == 0x90000000u || a == 0x10000000u) return false;
    if ((w & 0x3b000000u) == 0x18000000u) return false;
    uint32_t top = w >> 26;
    if (top == 5 || top == 37) return false;
    uint32_t c = w & 0x7e000000u;
    if (c == 0x34000000u || c == 0x36000000u) return false;
    if ((w & 0xff000010u) == 0x54000000u) return false;
    if ((w & 0xfe000000u) == 0xd6000000u) return false;
    return true;
}

static bool zsbp_adrp(uint32_t rd, uint64_t pc, uint64_t target, uint32_t *out) {
    int64_t delta = (int64_t)(target / ZSBP_PAGE) - (int64_t)(pc / ZSBP_PAGE);
    if (delta < -(1ll << 20) || delta >= (1ll << 20)) return false;
    uint32_t d = (uint32_t)((delta + (1ll << 21)) % (1ll << 21));
    *out = 0x90000000u + (d & 3u) * 0x20000000u + (d / 4u) * 32u + rd;
    return true;
}

static bool zsbp_stub_words(uint64_t pc, uint64_t target, uint32_t out[3]) {
    uint32_t a;
    if (!zsbp_adrp(16, pc, target, &a)) return false;
    out[0] = a;
    out[1] = ZSBP_ADD_X16_BASE | ((uint32_t)(target % ZSBP_PAGE) << 10);
    out[2] = ZSBP_BR_X16;
    return true;
}

static uint64_t zsbp_decode_adrp(uint32_t w, uint64_t pc) {
    int64_t imm = (int64_t)((((w >> 5) & 0x7ffffu) << 2) | ((w >> 29) & 3u));
    if (imm & (1ll << 20)) imm -= (1ll << 21);
    return (pc / ZSBP_PAGE) * ZSBP_PAGE + (uint64_t)(imm * (int64_t)ZSBP_PAGE);
}

static bool zsbp_layout(ZSBPBuf b, ZSBPLayout *out) {
    memset(out, 0, sizeof(*out));
    if (!zsbp_has(b, 0, 8)) return false;
    uint32_t magic = zsbp_u32be(b, 0);
    uint64_t base = 0;
    if (magic == 0xcafebabeu || magic == 0xcafebabfu) {
        bool is64 = magic == 0xcafebabfu;
        uint32_t n = zsbp_u32be(b, 4);
        uint64_t stride = is64 ? 32 : 20;
        bool found = false;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t o = 8 + (uint64_t)i * stride;
            if (!zsbp_has(b, o, stride)) return false;
            if (zsbp_u32be(b, o) == ZSBP_ARM64) {
                base = is64 ? zsbp_u64be(b, o + 8) : zsbp_u32be(b, o + 8);
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    if (!zsbp_has(b, base, 32)) return false;
    if (zsbp_u32(b, base) != 0xfeedfacfu || zsbp_u32(b, base + 4) != ZSBP_ARM64) return false;
    uint32_t ncmds = zsbp_u32(b, base + 16);
    uint32_t sizeofcmds = zsbp_u32(b, base + 20);
    if (!zsbp_has(b, base + 32, sizeofcmds)) return false;
    uint64_t p = base + 32;
    uint64_t end = p + sizeofcmds;
    for (uint32_t i = 0; i < ncmds; i++) {
        if (p + 8 > end) return false;
        uint32_t cmd = zsbp_u32(b, p);
        uint32_t size = zsbp_u32(b, p + 4);
        if (size < 8 || p + size > end) return false;
        if (cmd == 0x19) {
            if (size < 72 || out->count >= ZSBP_MAX_SEGMENTS) return false;
            ZSBPSegment *s = &out->seg[out->count];
            memcpy(s->name, b.p + p + 8, 16);
            s->name[16] = 0;
            s->vmaddr = zsbp_u64(b, p + 24);
            s->vmsize = zsbp_u64(b, p + 32);
            s->fileoff = base + zsbp_u64(b, p + 40);
            s->filesize = zsbp_u64(b, p + 48);
            s->initprot = (int32_t)zsbp_u32(b, p + 60);
            uint32_t nsects = zsbp_u32(b, p + 64);
            if (72 + (uint64_t)nsects * 80 > size) return false;
            s->usedEnd = s->vmaddr;
            uint64_t q = p + 72;
            for (uint32_t k = 0; k < nsects; k++) {
                uint64_t saddr = zsbp_u64(b, q + 32);
                uint64_t ssize = zsbp_u64(b, q + 40);
                if (saddr + ssize > s->usedEnd) s->usedEnd = saddr + ssize;
                q += 80;
            }
            out->count++;
        }
        p += size;
    }
    return true;
}

static bool zsbp_va_to_off(const ZSBPLayout *l, uint64_t va, uint64_t *off) {
    for (int i = 0; i < l->count; i++) {
        const ZSBPSegment *s = &l->seg[i];
        uint64_t span = s->vmsize < s->filesize ? s->vmsize : s->filesize;
        if (s->vmaddr <= va && va < s->vmaddr + span) {
            *off = s->fileoff + (va - s->vmaddr);
            return true;
        }
    }
    return false;
}

static bool zsbp_existing_cave(ZSBPBuf b, const ZSBPLayout *l, const ZSBPSegment *text, uint64_t off) {
    if (!zsbp_has(b, off, 12)) return false;
    uint32_t w0 = zsbp_u32(b, off);
    uint32_t w1 = zsbp_u32(b, off + 4);
    uint32_t w2 = zsbp_u32(b, off + 8);
    uint64_t va = text->vmaddr + (off - text->fileoff);
    uint64_t caveVa = 0;
    if ((w0 & 0xFC000000u) == 0x14000000u) {
        int64_t imm = (int64_t)(w0 & 0x03FFFFFFu);
        if (imm & (1 << 25)) imm -= (1 << 26);
        caveVa = va + (uint64_t)(imm * 4);
    } else if ((w0 & 0x9f00001fu) == ZSBP_ADRP_X16_BASE && (w1 & 0xffc003ffu) == ZSBP_ADD_X16_BASE && w2 == ZSBP_BR_X16) {
        caveVa = zsbp_decode_adrp(w0, va) + ((w1 >> 10) & 0xfffu);
    } else {
        return false;
    }
    uint64_t caveOff;
    if (!zsbp_va_to_off(l, caveVa, &caveOff)) return false;
    if (!zsbp_has(b, caveOff, 16)) return false;
    uint32_t c0 = zsbp_u32(b, caveOff);
    uint32_t c1 = zsbp_u32(b, caveOff + 4);
    if ((c0 & 0x9f00001fu) != ZSBP_ADRP_X16_BASE || (c1 & 0xffc003ffu) != ZSBP_LDR_X16_BASE) return false;
    return zsbp_u32(b, caveOff + 8) == ZSBP_CBZ_X16_PLUS8 && zsbp_u32(b, caveOff + 12) == ZSBP_BR_X16;
}

static void zsbp_add_problem(ZSBPResult *r, const char *name, const char *text) {
    char line[256];
    snprintf(line, sizeof(line), "%s: %s", name, text);
    zsbp_list_add(&r->problems, line);
}

static void zsbp_resolve_named(uintptr_t *addresses) {
    void (^resolve)(void) = ^{
        for (int i = 0; i < ZSBP_NAMED_COUNT; i++) {
            const ZSBPNamedHook *hook = &kZSBPNamedHooks[i];
            void *klass = [IL2CppBridge classNamed:hook->className
                                       inNamespace:hook->namespaze
                                  assemblyContains:"Assembly-CSharp"];
            const void *method = klass ? [IL2CppBridge methodOnClass:klass name:hook->methodName argCount:hook->argCount] : NULL;
            addresses[i] = method ? (uintptr_t)*(void * const *)method : 0;
        }
    };
    if (NSThread.isMainThread) resolve();
    else dispatch_sync(dispatch_get_main_queue(), resolve);
}

static bool zsbp_named_hit(ZSBPBuf b, const ZSBPLayout *layout, const ZSBPSegment *text, uintptr_t address, ZSBPHookHit *hit) {
    Dl_info info;
    if (!address || !dladdr((const void *)address, &info) || !info.dli_fname || !info.dli_fbase) return false;
    const char *slash = strrchr(info.dli_fname, '/');
    if (strcmp(slash ? slash + 1 : info.dli_fname, "UnityFramework") != 0) return false;
    uint64_t offset;
    if (!zsbp_va_to_off(layout, text->vmaddr + (address - (uintptr_t)info.dli_fbase), &offset)) return false;
    if (!zsbp_has(b, offset, ZSBP_STUB_WORDS * 4)) return false;
    bool patched = zsbp_existing_cave(b, layout, text, offset);
    if (!patched && memcmp(b.p + offset, (const void *)address, ZSBP_STUB_WORDS * 4) != 0) return false;
    memset(hit, 0, sizeof(*hit));
    hit->offset = offset;
    hit->pristine = !patched;
    for (int k = 0; k < ZSBP_STUB_WORDS; k++) hit->words[k] = zsbp_u32(b, offset + k * 4);
    return true;
}

static void zsbp_find_hooks(ZSBPBuf b, ZSBPResult *r) {
    zsbp_result_init(r, "missing");
    ZSBPLayout *layout = malloc(sizeof(ZSBPLayout));
    if (!layout) return;
    if (!zsbp_layout(b, layout)) {
        free(layout);
        return;
    }
    const ZSBPSegment *text = NULL;
    const ZSBPSegment *data = NULL;
    for (int i = 0; i < layout->count; i++) {
        if (!text && strcmp(layout->seg[i].name, "__TEXT") == 0) text = &layout->seg[i];
        if (!data && strcmp(layout->seg[i].name, "__DATA") == 0) data = &layout->seg[i];
    }
    if (!text || !data || !(data->initprot & 2)) {
        zsbp_set(r->status, "layout");
        free(layout);
        return;
    }

    uint32_t *targets[ZSBP_HOOK_COUNT] = {0};
    uint32_t *masked[ZSBP_HOOK_COUNT] = {0};
    uint32_t *strict[ZSBP_HOOK_COUNT] = {0};
    size_t lengths[ZSBP_HOOK_COUNT] = {0};
    int tolerances[ZSBP_HOOK_COUNT] = {0};
    ZSBPHookHits hits[ZSBP_HOOK_COUNT];
    memset(hits, 0, sizeof(hits));
    size_t longest = 0;
    bool failed = false;
    for (int t = 0; t < ZSBP_HOOK_COUNT; t++) {
        targets[t] = zsbp_hex_words(kZSBPHookHexes[t], &lengths[t]);
        masked[t] = targets[t] ? zsbp_masked_copy(targets[t], lengths[t], false) : NULL;
        strict[t] = targets[t] ? zsbp_masked_copy(targets[t], lengths[t], true) : NULL;
        if (!targets[t] || !masked[t] || !strict[t] || lengths[t] < ZSBP_STUB_WORDS + 2) failed = true;
        tolerances[t] = zsbp_hook_tolerance(lengths[t]);
        if (lengths[t] > longest) longest = lengths[t];
    }

    if (!failed) {
        uint64_t end = text->fileoff + (text->filesize - (text->filesize % 4));
        const uint32_t *u = zsbp_words(b, text->fileoff, end - text->fileoff);
        size_t total = u ? (size_t)((end - text->fileoff) / 4) : 0;
        if (total >= longest) {
            for (size_t i = 0; i + longest <= total; i++) {
                uint32_t m = zsbp_mask(u[i + ZSBP_STUB_WORDS]);
                uint32_t m2 = zsbp_mask(u[i + ZSBP_STUB_WORDS + 1]);
                for (int t = 0; t < ZSBP_HOOK_COUNT; t++) {
                    const uint32_t *fp = masked[t];
                    if (m != fp[ZSBP_STUB_WORDS] || m2 != fp[ZSBP_STUB_WORDS + 1]) continue;
                    int miss = 0;
                    for (size_t k = ZSBP_STUB_WORDS + 2; k < lengths[t]; k++) {
                        if (zsbp_mask(u[i + k]) != fp[k] && ++miss > tolerances[t]) break;
                    }
                    if (miss > tolerances[t]) continue;
                    int sMiss = 0;
                    for (size_t k = ZSBP_STUB_WORDS; k < lengths[t]; k++) {
                        if (zsbp_mask_strict(u[i + k]) != strict[t][k]) sMiss++;
                    }
                    bool pristine = true;
                    for (int k = 0; k < ZSBP_STUB_WORDS; k++) {
                        if (u[i + k] != targets[t][k]) pristine = false;
                    }
                    ZSBPHookHit hit;
                    hit.offset = text->fileoff + i * 4;
                    hit.pristine = pristine;
                    hit.miss = miss;
                    hit.sMiss = sMiss;
                    hit.words[0] = u[i];
                    hit.words[1] = u[i + 1];
                    hit.words[2] = u[i + 2];
                    zsbp_hook_hits_add(&hits[t], hit);
                }
            }
        }

        uint64_t caveVa = (text->usedEnd + 15) / 16 * 16;
        uint64_t caveLimit = text->vmaddr + (text->vmsize < text->filesize ? text->vmsize : text->filesize);
        uint64_t slotVa = (data->usedEnd + 7) / 8 * 8;
        uint64_t slotLimit = data->vmaddr + data->vmsize;
        while (caveVa + ZSBP_CAVE_STRIDE <= caveLimit) {
            uint64_t usedOff;
            if (!zsbp_va_to_off(layout, caveVa, &usedOff)) break;
            if (!zsbp_has(b, usedOff, ZSBP_CAVE_STRIDE)) break;
            bool allZero = true;
            for (int k = 0; k < ZSBP_CAVE_STRIDE; k++) {
                if (b.p[usedOff + k] != 0) {
                    allZero = false;
                    break;
                }
            }
            if (allZero) break;
            uint32_t u0 = zsbp_u32(b, usedOff);
            uint32_t u1 = zsbp_u32(b, usedOff + 4);
            if ((u0 & 0x9f00001fu) != ZSBP_ADRP_X16_BASE || (u1 & 0xffc003ffu) != ZSBP_LDR_X16_BASE) break;
            uint64_t candidate = zsbp_decode_adrp(u0, caveVa) + (((u1 >> 10) & 0xfffu) << 3) + ZSBP_SLOT_SIZE;
            if (candidate > slotVa) slotVa = candidate;
            caveVa += ZSBP_CAVE_STRIDE;
        }

        uintptr_t addresses[ZSBP_NAMED_COUNT] = {0};
        zsbp_resolve_named(addresses);

        int pendingCount = zsil_pending_hook_count();
        if (pendingCount > 256) pendingCount = 256;
        if (pendingCount > 0) ZLog(@"[BinaryPatcher] pending Harmony hooks: %d", pendingCount);
        ZsilPendingHook pending[256];
        memset(pending, 0, sizeof(pending));
        for (int pi = 0; pi < pendingCount; pi++) {
            if (zsil_pending_hook_at(pi, &pending[pi]) != ZSIL_OK) {
                pending[pi].function = NULL;
                pending[pi].label = NULL;
            }
        }
        int totalTargets = ZSBP_HOOK_COUNT + ZSBP_NAMED_COUNT + pendingCount;

        for (int t = 0; t < totalTargets; t++) {
            int named = t - ZSBP_HOOK_COUNT;
            int pendingIndex = t - (ZSBP_HOOK_COUNT + ZSBP_NAMED_COUNT);
            int stubWords = pendingIndex >= 0 ? 1 : ZSBP_STUB_WORDS;
            char label[512];
            const char *name = NULL;
            if (pendingIndex >= 0) {
                snprintf(label, sizeof(label), "Harmony %s", (pending[pendingIndex].label && pending[pendingIndex].label[0]) ? pending[pendingIndex].label : "?");
                name = label;
            } else if (named >= 0) {
                snprintf(label, sizeof(label), "%s.%s", kZSBPNamedHooks[named].className, kZSBPNamedHooks[named].methodName);
                name = label;
            } else {
                name = kZSBPHookNames[t];
            }
            ZSBPHookHit hit;
            if (pendingIndex >= 0) {
                if (!pending[pendingIndex].function || !zsbp_named_hit(b, layout, text, (uintptr_t)pending[pendingIndex].function, &hit)) {
                    zsbp_add_problem(r, name, "not found in the running game");
                    continue;
                }
            } else if (named >= 0) {
                if (!zsbp_named_hit(b, layout, text, addresses[named], &hit)) {
                    zsbp_add_problem(r, name, "not found in the running game");
                    continue;
                }
            } else {
                ZSBPHookHit *found = malloc((hits[t].count ? hits[t].count : 1) * sizeof(ZSBPHookHit));
                size_t foundCount = 0;
                if (!found) continue;
                for (size_t h = 0; h < hits[t].count; h++) {
                    ZSBPHookHit *hit = &hits[t].items[h];
                    if (hit->pristine || zsbp_existing_cave(b, layout, text, hit->offset)) found[foundCount++] = *hit;
                }
                if (foundCount > 1) {
                    int best = found[0].miss * 1000 + found[0].sMiss;
                    for (size_t h = 1; h < foundCount; h++) {
                        int rank = found[h].miss * 1000 + found[h].sMiss;
                        if (rank < best) best = rank;
                    }
                    size_t kept = 0;
                    for (size_t h = 0; h < foundCount; h++) {
                        if (found[h].miss * 1000 + found[h].sMiss == best) found[kept++] = found[h];
                    }
                    foundCount = kept;
                }
                if (foundCount == 0) {
                    zsbp_add_problem(r, name, "not found");
                    free(found);
                    continue;
                }
                if (foundCount > 1) {
                    zsbp_add_problem(r, name, "ambiguous");
                    free(found);
                    continue;
                }
                hit = found[0];
                free(found);
            }
            if (!hit.pristine) {
                zsbp_list_add(&r->already, name);
                continue;
            }
            bool independent = true;
            for (int k = 0; k < stubWords; k++) {
                if (!zsbp_pc_independent(hit.words[k])) independent = false;
            }
            if (!independent) {
                zsbp_add_problem(r, name, "entry instructions are position dependent");
                continue;
            }
            if (caveVa + ZSBP_CAVE_STRIDE > caveLimit) {
                zsbp_add_problem(r, name, "no room for a trampoline");
                continue;
            }
            if (slotVa + ZSBP_SLOT_SIZE > slotLimit) {
                zsbp_add_problem(r, name, "no room for a hook slot");
                continue;
            }
            uint64_t funcVa = text->vmaddr + (hit.offset - text->fileoff);
            uint32_t entry[3] = {0};
            uint64_t caveOff;
            bool haveEntry = false;
            if (stubWords == 1) {
                int64_t delta = (int64_t)caveVa - (int64_t)funcVa;
                if (delta >= -(128LL << 20) && delta < (128LL << 20) && (delta & 3) == 0) {
                    entry[0] = 0x14000000u | ((uint32_t)(delta >> 2) & 0x03FFFFFFu);
                    haveEntry = true;
                }
            } else {
                haveEntry = zsbp_stub_words(funcVa, caveVa, entry);
            }
            if (!haveEntry || !zsbp_va_to_off(layout, caveVa, &caveOff)) {
                zsbp_add_problem(r, name, "trampoline out of range");
                continue;
            }
            if (!zsbp_has(b, caveOff, ZSBP_CAVE_STRIDE)) {
                zsbp_add_problem(r, name, "trampoline out of range");
                continue;
            }
            bool empty = true;
            for (int k = 0; k < ZSBP_CAVE_STRIDE; k++) {
                if (b.p[caveOff + k] != 0) {
                    empty = false;
                    break;
                }
            }
            if (!empty) {
                zsbp_add_problem(r, name, "trampoline area is not empty");
                continue;
            }
            uint32_t back[3];
            uint32_t slotAdrp;
            bool haveBack = zsbp_stub_words(caveVa + 16 + (uint64_t)stubWords * 4, funcVa + (uint64_t)stubWords * 4, back);
            bool haveSlot = zsbp_adrp(16, caveVa, slotVa, &slotAdrp);
            if (!haveBack || !haveSlot) {
                zsbp_add_problem(r, name, "trampoline out of range");
                continue;
            }
            uint32_t cave[10];
            memset(cave, 0, sizeof(cave));
            cave[0] = slotAdrp;
            cave[1] = ZSBP_LDR_X16_BASE | ((uint32_t)((slotVa % ZSBP_PAGE) >> 3) << 10);
            cave[2] = ZSBP_CBZ_X16_PLUS8;
            cave[3] = ZSBP_BR_X16;
            for (int k = 0; k < stubWords; k++) cave[4 + k] = hit.words[k];
            cave[4 + stubWords] = back[0];
            cave[5 + stubWords] = back[1];
            cave[6 + stubWords] = back[2];
            zsbp_result_add_words(r, caveOff, cave, (size_t)(7 + stubWords));
            zsbp_result_add_words(r, hit.offset, entry, (size_t)stubWords);
            zsbp_list_add(&r->applied, name);
            caveVa += ZSBP_CAVE_STRIDE;
            slotVa += ZSBP_SLOT_SIZE;
        }
        zsbp_result_sort(r);
        if (r->patchCount) {
            zsbp_set(r->status, "patch");
            r->offset = r->patches[0].offset;
        } else if (r->already.count) {
            zsbp_set(r->status, "already");
        } else {
            zsbp_set(r->status, "missing");
        }
    }

    for (int t = 0; t < ZSBP_HOOK_COUNT; t++) {
        free(targets[t]);
        free(masked[t]);
        free(strict[t]);
        free(hits[t].items);
    }
    free(layout);
}
#define ZSBP_SITE_INDEX 23
#define ZSBP_GETTER_WORDS 60
#define ZSBP_ICALL_ADRP_INDEX 26
#define ZSBP_SCAN_SPAN 0x4000
#define ZSBP_CELL_LIST 7
#define ZSBP_CELL_CTOR 5
#define ZSBP_CELL_ADD 3
#define ZSBP_NOP_RET0 0x52800000u
#define ZSBP_RET1 0x52800020u
#define ZSBP_MOV_X0_0 0xd2800000u
#define ZSBP_LDP_FP_LR 0xa9417bfdu
#define ZSBP_RET 0xd65f03c0u
#define ZSBP_OBJNEW_WINDOW 0x600
#define ZSBP_CAVE_MAX_FUNCS 6
#define ZSBP_SEL_INTERACTABLE 0xd8
#define ZSBP_SEL_GROUPS_ALLOW 0xe8
#define ZSBP_COND_EQ 0
#define ZSBP_COND_NE 1
#define ZSBP_COND_GE 10
#define ZSBP_DROPDOWN_FIELD 0xf9401660u
#define ZSBP_HOOK_STR_OPTIONS 0xf8010e95u
#define ZSBP_ASM_CAP 160
#define ZSBP_ASM_FIXES 40
#define ZSBP_ASM_LABELS 10

static const char kZSBPDataPathIcall[] = "UnityEngine.Application::get_dataPath";
static const char kZSBPPersistentPathIcall[] = "UnityEngine.Application::get_persistentDataPath";

typedef struct {
    void **items;
    size_t count;
    size_t capacity;
} ZSBPArena;

static void *zsbp_arena_alloc(ZSBPArena *a, size_t bytes) {
    void *p = calloc(1, bytes ? bytes : 1);
    if (!p) return NULL;
    if (a->count == a->capacity) {
        size_t cap = a->capacity ? a->capacity * 2 : 32;
        void **grown = realloc(a->items, cap * sizeof(void *));
        if (!grown) {
            free(p);
            return NULL;
        }
        a->items = grown;
        a->capacity = cap;
    }
    a->items[a->count++] = p;
    return p;
}

static void zsbp_arena_free(ZSBPArena *a) {
    for (size_t i = 0; i < a->count; i++) free(a->items[i]);
    free(a->items);
    memset(a, 0, sizeof(*a));
}

typedef struct {
    uint64_t *v;
    size_t n;
    size_t cap;
} ZSBPOffsets;

static void zsbp_offsets_add(ZSBPOffsets *o, uint64_t v) {
    if (o->n == o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 8;
        uint64_t *grown = realloc(o->v, cap * sizeof(uint64_t));
        if (!grown) return;
        o->v = grown;
        o->cap = cap;
    }
    o->v[o->n++] = v;
}

typedef struct {
    uint64_t offset;
    int miss;
} ZSBPScanHit;

typedef struct {
    uint32_t *fp;
    size_t length;
    int wild[3];
    int wildCount;
    int tolerance;
    ZSBPScanHit *hits;
    size_t hitCount;
    size_t hitCap;
} ZSBPSpec;

typedef struct {
    uint64_t *v;
    size_t n;
} ZSBPStarts;

static inline uint32_t e_sub_sp(uint32_t n) { return 0xd10003ffu | (n << 10); }
static inline uint32_t e_add_sp(uint32_t n) { return 0x910003ffu | (n << 10); }
static inline uint32_t e_movz(uint32_t r) { return 0xd2800000u | r; }
static inline uint32_t e_mov(uint32_t d, uint32_t m) { return 0xaa0003e0u | (m << 16) | d; }
static inline uint32_t e_add(uint32_t d, uint32_t n, uint32_t i) { return 0x91000000u | (i << 10) | (n << 5) | d; }
static inline uint32_t e_addw1(uint32_t d, uint32_t n) { return 0x11000400u | (n << 5) | d; }
static inline uint32_t e_ldrx(uint32_t t, uint32_t n, uint32_t i) { return 0xf9400000u | ((i / 8) << 10) | (n << 5) | t; }
static inline uint32_t e_ldrw(uint32_t t, uint32_t n, uint32_t i) { return 0xb9400000u | ((i / 4) << 10) | (n << 5) | t; }
static inline uint32_t e_strw(uint32_t t, uint32_t n, uint32_t i) { return 0xb9000000u | ((i / 4) << 10) | (n << 5) | t; }
static inline uint32_t e_ldrx_lsl3(uint32_t t, uint32_t n, uint32_t m) { return 0xf8607800u | (m << 16) | (n << 5) | t; }
static inline uint32_t e_cmpw(uint32_t n, uint32_t m) { return 0x6b00001fu | (m << 16) | (n << 5); }
static inline uint32_t e_stp(uint32_t rt, uint32_t rt2, uint32_t off) { return 0xa9000000u | (((off / 8) & 0x7fu) << 15) | (rt2 << 10) | (31u << 5) | rt; }
static inline uint32_t e_ldp(uint32_t rt, uint32_t rt2, uint32_t off) { return 0xa9400000u | (((off / 8) & 0x7fu) << 15) | (rt2 << 10) | (31u << 5) | rt; }
static inline uint32_t e_movw0(uint32_t r) { return 0x52800000u | r; }
static inline uint32_t e_strb(uint32_t t, uint32_t n, uint32_t i) { return 0x39000000u | (i << 10) | (n << 5) | t; }
static inline uint32_t e_movw(uint32_t d, uint32_t m) { return 0x2a0003e0u | (m << 16) | d; }
static inline uint32_t e_subw1(uint32_t d, uint32_t n) { return 0x51000400u | (n << 5) | d; }
static inline uint32_t e_ldrh_post2(uint32_t t, uint32_t n) { return 0x78402400u | (n << 5) | t; }

static inline uint32_t e_adrp(uint32_t r, uint64_t pc, uint64_t va) {
    int64_t imm = (int64_t)(va / 4096) - (int64_t)(pc / 4096);
    uint32_t immu = (uint32_t)(int32_t)imm;
    return 0x90000000u | ((immu & 3u) << 29) | (((immu >> 2) & 0x7ffffu) << 5) | r;
}

static inline uint32_t zsbp_branch_imm26(uint64_t pc, uint64_t va) {
    int32_t d = (int32_t)((int64_t)va - (int64_t)pc);
    return (uint32_t)(d >> 2) & 0x3ffffffu;
}

static inline uint32_t zsbp_branch_imm19(uint64_t pc, uint64_t va) {
    int32_t d = (int32_t)((int64_t)va - (int64_t)pc);
    return (uint32_t)(d >> 2) & 0x7ffffu;
}

static inline uint32_t e_bl(uint64_t pc, uint64_t va) { return 0x94000000u | zsbp_branch_imm26(pc, va); }
static inline uint32_t e_b(uint64_t pc, uint64_t va) { return 0x14000000u | zsbp_branch_imm26(pc, va); }
static inline uint32_t e_cbz(uint32_t rt, uint64_t pc, uint64_t va) { return 0xb4000000u | (zsbp_branch_imm19(pc, va) << 5) | rt; }
static inline uint32_t e_cbzw(uint32_t rt, uint64_t pc, uint64_t va) { return 0x34000000u | (zsbp_branch_imm19(pc, va) << 5) | rt; }
static inline uint32_t e_blt(uint64_t pc, uint64_t va) { return 0x5400000bu | (zsbp_branch_imm19(pc, va) << 5); }
static inline uint32_t e_bcond(uint32_t cond, uint64_t pc, uint64_t va) { return 0x54000000u | (zsbp_branch_imm19(pc, va) << 5) | cond; }

typedef enum {
    ZSBP_FIX_CBZX,
    ZSBP_FIX_CBZW,
    ZSBP_FIX_BCOND,
    ZSBP_FIX_B,
} ZSBPFixKind;

typedef enum {
    ZSBP_LBL_DONE,
    ZSBP_LBL_SETV,
    ZSBP_LBL_LOOP,
    ZSBP_LBL_NOTFOUND,
    ZSBP_LBL_NEXT,
    ZSBP_LBL_CMP,
    ZSBP_LBL_OUT,
} ZSBPLabel;

typedef struct {
    uint64_t base;
    uint32_t w[ZSBP_ASM_CAP];
    size_t n;
    bool overflow;
    struct {
        size_t index;
        int label;
        ZSBPFixKind kind;
        uint32_t arg;
    } fix[ZSBP_ASM_FIXES];
    size_t fixCount;
    uint64_t labels[ZSBP_ASM_LABELS];
    bool labelSet[ZSBP_ASM_LABELS];
} ZSBPAsm;

static void zsbp_asm_init(ZSBPAsm *a, uint64_t base) {
    memset(a, 0, sizeof(*a));
    a->base = base;
}

static inline uint64_t zsbp_asm_pc(const ZSBPAsm *a) {
    return a->base + a->n * 4;
}

static void zsbp_asm_emit(ZSBPAsm *a, uint32_t x) {
    if (a->n >= ZSBP_ASM_CAP) {
        a->overflow = true;
        return;
    }
    a->w[a->n++] = x;
}

static void zsbp_asm_label(ZSBPAsm *a, int label) {
    a->labels[label] = zsbp_asm_pc(a);
    a->labelSet[label] = true;
}

static void zsbp_asm_ref(ZSBPAsm *a, int label, ZSBPFixKind kind, uint32_t arg) {
    if (a->fixCount >= ZSBP_ASM_FIXES) {
        a->overflow = true;
        return;
    }
    a->fix[a->fixCount].index = a->n;
    a->fix[a->fixCount].label = label;
    a->fix[a->fixCount].kind = kind;
    a->fix[a->fixCount].arg = arg;
    a->fixCount++;
    zsbp_asm_emit(a, 0);
}

static bool zsbp_asm_done(ZSBPAsm *a) {
    if (a->overflow) return false;
    for (size_t i = 0; i < a->fixCount; i++) {
        size_t index = a->fix[i].index;
        uint64_t at = a->base + index * 4;
        int label = a->fix[i].label;
        if (!a->labelSet[label]) return false;
        uint64_t va = a->labels[label];
        uint32_t arg = a->fix[i].arg;
        switch (a->fix[i].kind) {
            case ZSBP_FIX_CBZX: a->w[index] = e_cbz(arg, at, va); break;
            case ZSBP_FIX_CBZW: a->w[index] = e_cbzw(arg, at, va); break;
            case ZSBP_FIX_BCOND: a->w[index] = e_bcond(arg, at, va); break;
            case ZSBP_FIX_B: a->w[index] = e_b(at, va); break;
        }
    }
    return true;
}

typedef struct {
    uint64_t dirs;
    uint64_t noneKey;
    uint64_t objNew;
    uint64_t ctor;
    uint64_t add;
    uint64_t fileName;
    uint64_t listClass;
    uint64_t ctorInfo;
    uint64_t addInfo;
    uint64_t epilogue;
} ZSBPCaveTargets;

static void zsbp_load_cell(ZSBPAsm *a, uint32_t reg, uint64_t va) {
    zsbp_asm_emit(a, e_adrp(8, zsbp_asm_pc(a), va));
    zsbp_asm_emit(a, e_add(8, 8, (uint32_t)(va & 0xfff)));
    zsbp_asm_emit(a, e_ldrx(reg, 8, 0));
}

static bool zsbp_build_cave(ZSBPAsm *a, uint64_t base, const ZSBPCaveTargets *t) {
    zsbp_asm_init(a, base);
    zsbp_asm_emit(a, e_sub_sp(0x20));
    zsbp_asm_emit(a, e_movz(0));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->dirs));
    zsbp_asm_emit(a, e_mov(20, 0));
    zsbp_load_cell(a, 0, t->listClass);
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->objNew));
    zsbp_asm_emit(a, e_mov(19, 0));
    zsbp_load_cell(a, 1, t->ctorInfo);
    zsbp_asm_emit(a, e_mov(0, 19));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->ctor));
    size_t fixCbz = a->n;
    zsbp_asm_emit(a, 0);
    zsbp_asm_emit(a, e_ldrw(8, 20, 0x18));
    size_t fixCbzw = a->n;
    zsbp_asm_emit(a, 0);
    zsbp_asm_emit(a, e_strw(8, 31, 8));
    zsbp_asm_emit(a, e_movz(0));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->noneKey));
    zsbp_asm_emit(a, e_mov(1, 0));
    zsbp_asm_emit(a, e_mov(0, 19));
    zsbp_load_cell(a, 2, t->addInfo);
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->add));
    zsbp_asm_emit(a, e_strw(31, 31, 0));
    uint64_t loop = zsbp_asm_pc(a);
    zsbp_asm_emit(a, e_ldrw(9, 31, 0));
    zsbp_asm_emit(a, e_add(8, 20, 0x20));
    zsbp_asm_emit(a, e_ldrx_lsl3(0, 8, 9));
    zsbp_asm_emit(a, e_movz(1));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->fileName));
    zsbp_asm_emit(a, e_mov(1, 0));
    zsbp_asm_emit(a, e_mov(0, 19));
    zsbp_load_cell(a, 2, t->addInfo);
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->add));
    zsbp_asm_emit(a, e_ldrw(9, 31, 0));
    zsbp_asm_emit(a, e_addw1(9, 9));
    zsbp_asm_emit(a, e_strw(9, 31, 0));
    zsbp_asm_emit(a, e_ldrw(8, 31, 8));
    zsbp_asm_emit(a, e_cmpw(9, 8));
    zsbp_asm_emit(a, e_blt(zsbp_asm_pc(a), loop));
    uint64_t done = zsbp_asm_pc(a);
    zsbp_asm_emit(a, e_mov(0, 19));
    zsbp_asm_emit(a, e_add_sp(0x20));
    zsbp_asm_emit(a, e_b(zsbp_asm_pc(a), t->epilogue));
    if (a->overflow) return false;
    a->w[fixCbz] = e_cbz(20, base + fixCbz * 4, done);
    a->w[fixCbzw] = e_cbzw(8, base + fixCbzw * 4, done);
    return true;
}

typedef struct {
    uint32_t dropdownOff;
    uint64_t setOptions;
    uint64_t candidates;
    uint64_t addOptions;
    uint64_t lastSelected;
    uint64_t setValue;
    uint64_t resume;
} ZSBPOptionsTargets;

static bool zsbp_build_options_cave(ZSBPAsm *a, uint64_t base, const ZSBPOptionsTargets *t) {
    zsbp_asm_init(a, base);
    zsbp_asm_emit(a, e_sub_sp(0x40));
    zsbp_asm_emit(a, e_stp(29, 30, 0x30));
    zsbp_asm_emit(a, e_stp(26, 25, 0x20));
    zsbp_asm_emit(a, e_stp(24, 23, 0x10));
    zsbp_asm_emit(a, e_ldrx(0, 19, t->dropdownOff));
    zsbp_asm_emit(a, e_ldrx(1, 20, 0));
    zsbp_asm_emit(a, e_movz(2));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->setOptions));
    zsbp_asm_emit(a, e_ldrx(0, 19, t->dropdownOff));
    zsbp_asm_emit(a, 0x52800028u);
    zsbp_asm_emit(a, e_strb(8, 0, ZSBP_SEL_INTERACTABLE));
    zsbp_asm_emit(a, e_strb(8, 0, ZSBP_SEL_GROUPS_ALLOW));
    zsbp_asm_emit(a, e_movz(0));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->candidates));
    zsbp_asm_emit(a, e_mov(23, 0));
    zsbp_asm_ref(a, ZSBP_LBL_DONE, ZSBP_FIX_CBZX, 23);
    zsbp_asm_emit(a, e_ldrx(0, 19, t->dropdownOff));
    zsbp_asm_emit(a, e_mov(1, 23));
    zsbp_asm_emit(a, e_movz(2));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->addOptions));
    zsbp_asm_emit(a, e_movz(0));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->lastSelected));
    zsbp_asm_emit(a, e_mov(24, 0));
    zsbp_asm_emit(a, e_movw0(25));
    zsbp_asm_ref(a, ZSBP_LBL_SETV, ZSBP_FIX_CBZX, 24);
    zsbp_asm_emit(a, e_ldrw(26, 23, 0x18));
    zsbp_asm_label(a, ZSBP_LBL_LOOP);
    zsbp_asm_emit(a, e_cmpw(25, 26));
    zsbp_asm_ref(a, ZSBP_LBL_NOTFOUND, ZSBP_FIX_BCOND, ZSBP_COND_GE);
    zsbp_asm_emit(a, e_ldrx(8, 23, 0x10));
    zsbp_asm_emit(a, e_add(8, 8, 0x20));
    zsbp_asm_emit(a, e_ldrx_lsl3(9, 8, 25));
    zsbp_asm_emit(a, e_ldrw(10, 9, 0x10));
    zsbp_asm_emit(a, e_ldrw(11, 24, 0x10));
    zsbp_asm_emit(a, e_cmpw(10, 11));
    zsbp_asm_ref(a, ZSBP_LBL_NEXT, ZSBP_FIX_BCOND, ZSBP_COND_NE);
    zsbp_asm_emit(a, e_add(12, 9, 0x14));
    zsbp_asm_emit(a, e_add(13, 24, 0x14));
    zsbp_asm_label(a, ZSBP_LBL_CMP);
    zsbp_asm_ref(a, ZSBP_LBL_SETV, ZSBP_FIX_CBZW, 10);
    zsbp_asm_emit(a, e_ldrh_post2(14, 12));
    zsbp_asm_emit(a, e_ldrh_post2(15, 13));
    zsbp_asm_emit(a, e_subw1(10, 10));
    zsbp_asm_emit(a, e_cmpw(14, 15));
    zsbp_asm_ref(a, ZSBP_LBL_CMP, ZSBP_FIX_BCOND, ZSBP_COND_EQ);
    zsbp_asm_label(a, ZSBP_LBL_NEXT);
    zsbp_asm_emit(a, e_addw1(25, 25));
    zsbp_asm_ref(a, ZSBP_LBL_LOOP, ZSBP_FIX_B, 0);
    zsbp_asm_label(a, ZSBP_LBL_NOTFOUND);
    zsbp_asm_emit(a, e_movw0(25));
    zsbp_asm_label(a, ZSBP_LBL_SETV);
    zsbp_asm_emit(a, e_ldrx(0, 19, t->dropdownOff));
    zsbp_asm_emit(a, e_movw(1, 25));
    zsbp_asm_emit(a, e_movz(2));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->setValue));
    zsbp_asm_label(a, ZSBP_LBL_DONE);
    zsbp_asm_emit(a, e_ldp(24, 23, 0x10));
    zsbp_asm_emit(a, e_ldp(26, 25, 0x20));
    zsbp_asm_emit(a, e_ldp(29, 30, 0x30));
    zsbp_asm_emit(a, e_add_sp(0x40));
    zsbp_asm_emit(a, e_b(zsbp_asm_pc(a), t->resume));
    return zsbp_asm_done(a);
}

typedef struct {
    uint32_t dropdownOff;
    uint32_t optionsOff;
    uint32_t valueOff;
    uint64_t applyChoice;
    uint64_t close;
} ZSBPOkTargets;

static bool zsbp_build_ok_cave(ZSBPAsm *a, uint64_t base, const ZSBPOkTargets *t) {
    zsbp_asm_init(a, base);
    zsbp_asm_emit(a, e_sub_sp(0x20));
    zsbp_asm_emit(a, e_stp(19, 30, 0x10));
    zsbp_asm_emit(a, e_mov(19, 0));
    zsbp_asm_emit(a, e_ldrx(8, 19, t->dropdownOff));
    zsbp_asm_ref(a, ZSBP_LBL_OUT, ZSBP_FIX_CBZX, 8);
    zsbp_asm_emit(a, e_ldrx(0, 8, t->optionsOff));
    zsbp_asm_ref(a, ZSBP_LBL_OUT, ZSBP_FIX_CBZX, 0);
    zsbp_asm_emit(a, e_ldrw(1, 8, t->valueOff));
    zsbp_asm_emit(a, e_movz(2));
    zsbp_asm_emit(a, e_bl(zsbp_asm_pc(a), t->applyChoice));
    zsbp_asm_label(a, ZSBP_LBL_OUT);
    zsbp_asm_emit(a, e_mov(0, 19));
    zsbp_asm_emit(a, e_movz(1));
    zsbp_asm_emit(a, e_ldp(19, 30, 0x10));
    zsbp_asm_emit(a, e_add_sp(0x20));
    zsbp_asm_emit(a, e_b(zsbp_asm_pc(a), t->close));
    return zsbp_asm_done(a);
}

static bool zsbp_bl_in(const uint32_t *u, size_t i, uint64_t at, uint64_t *target) {
    uint32_t w = u[i];
    if ((w >> 26) != ZSBP_BL_OP) return false;
    *target = at + i * 4 + (uint64_t)(zsbp_sext(w & 0x3ffffffu, 26) * 4);
    return true;
}

static bool zsbp_bl_is(const uint32_t *u, size_t i, uint64_t at, uint64_t want) {
    uint64_t target;
    return zsbp_bl_in(u, i, at, &target) && target == want;
}

static bool zsbp_icall_name(ZSBPBuf b, const ZSBPText *t, uint64_t func, char out[97]) {
    uint64_t at = func + ZSBP_ICALL_ADRP_INDEX * 4;
    if (!zsbp_has(b, at, 8)) return false;
    uint32_t adrp = zsbp_u32(b, at);
    uint32_t add = zsbp_u32(b, at + 4);
    if ((adrp & 0x9f000000u) != 0x90000000u || (add & 0xff800000u) != 0x91000000u) return false;
    int64_t pc = (int64_t)t->vmaddr + ((int64_t)at - (int64_t)t->fileoff - (int64_t)t->base);
    int64_t imm = zsbp_sext((((adrp >> 5) & 0x7ffffu) << 2) | ((adrp >> 29) & 3u), 21) * 4096;
    int64_t shift = ((add >> 22) & 1u) ? 4096 : 1;
    int64_t va = pc - (pc % 4096) + imm + (int64_t)((add >> 10) & 0xfffu) * shift;
    int64_t off = va - (int64_t)t->vmaddr + (int64_t)t->fileoff + (int64_t)t->base;
    if (off < (int64_t)t->start || off + 96 > (int64_t)(t->start + t->size)) return false;
    if (!zsbp_has(b, (uint64_t)off, 96)) return false;
    size_t len = 0;
    while (len < 96 && b.p[off + len] != 0) {
        out[len] = (char)b.p[off + len];
        len++;
    }
    out[len] = 0;
    return true;
}

static bool zsbp_starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static size_t zsbp_find_persistent_getter(ZSBPBuf b, const ZSBPText *t, uint64_t getter, uint64_t *first) {
    int64_t room = (int64_t)(t->start + t->size) - (int64_t)getter;
    int64_t span = ZSBP_SCAN_SPAN + ZSBP_GETTER_WORDS * 4;
    if (room < span) span = room;
    if (span < 0) return 0;
    const uint32_t *u = zsbp_words(b, getter, (uint64_t)span);
    if (!u) return 0;
    int64_t length = span >> 2;
    int64_t last = length - ZSBP_GETTER_WORDS;
    if (last < 1) return 0;
    uint32_t shape[ZSBP_GETTER_WORDS];
    for (int k = 0; k < ZSBP_GETTER_WORDS; k++) shape[k] = zsbp_mask(u[k]);
    size_t found = 0;
    for (int64_t i = 1; i <= last; i++) {
        bool ok = true;
        for (int k = 0; k < ZSBP_GETTER_WORDS; k++) {
            if (zsbp_mask(u[i + k]) != shape[k]) {
                ok = false;
                break;
            }
        }
        if (!ok) continue;
        char name[97];
        uint64_t at = getter + (uint64_t)i * 4;
        if (zsbp_icall_name(b, t, at, name) && zsbp_starts_with(name, kZSBPPersistentPathIcall)) {
            if (found == 0) *first = at;
            found++;
        }
    }
    return found;
}

static void zsbp_path_patch(ZSBPBuf b, const ZSBPText *t, uint64_t hit, ZSBPResult *r) {
    zsbp_result_init(r, "unexpected");
    uint64_t site = hit + ZSBP_SITE_INDEX * 4;
    r->offset = site;
    if (!zsbp_has(b, site, 4)) return;
    uint32_t word = zsbp_u32(b, site);
    if ((word >> 26) != ZSBP_BL_OP) return;
    uint64_t target = site + (uint64_t)(zsbp_sext(word & 0x3ffffffu, 26) * 4);
    char name[97];
    bool named = zsbp_icall_name(b, t, target, name);
    if (named && zsbp_starts_with(name, kZSBPPersistentPathIcall)) {
        zsbp_set(r->status, "already");
        return;
    }
    if (!named || !zsbp_starts_with(name, kZSBPDataPathIcall)) return;
    uint64_t getter = 0;
    size_t count = zsbp_find_persistent_getter(b, t, target, &getter);
    if (count != 1) {
        zsbp_set(r->status, count ? "ambiguous" : "missing");
        r->count = (long)count;
        return;
    }
    int64_t delta = ((int64_t)getter - (int64_t)site) / 4;
    if (delta < -(1ll << 25) || delta >= (1ll << 25)) return;
    uint32_t bl = 0x94000000u | ((uint32_t)delta & 0x3ffffffu);
    zsbp_set(r->status, "patch");
    zsbp_result_add_words(r, site, &bl, 1);
}

static void zsbp_scan_specs(ZSBPBuf b, const ZSBPText *t, ZSBPSpec *specs, size_t specCount) {
    uint64_t end = t->start + (t->size - (t->size % 4));
    const uint32_t *u = zsbp_words(b, t->start, end - t->start);
    if (!u) return;
    size_t total = (size_t)((end - t->start) / 4);
    for (size_t i = 0; i + 2 < total; i++) {
        uint32_t m1 = zsbp_mask(u[i + 1]);
        uint32_t m2 = zsbp_mask(u[i + 2]);
        for (size_t s = 0; s < specCount; s++) {
            ZSBPSpec *sp = &specs[s];
            if (i + sp->length > total) continue;
            if (m1 != sp->fp[1] || m2 != sp->fp[2]) continue;
            int miss = 0;
            for (size_t k = 0; k < sp->length; k++) {
                bool skip = false;
                for (int w = 0; w < sp->wildCount; w++) {
                    if (sp->wild[w] == (int)k) skip = true;
                }
                if (skip) continue;
                if (zsbp_mask(u[i + k]) != sp->fp[k] && ++miss > sp->tolerance) break;
            }
            if (miss > sp->tolerance) continue;
            if (sp->hitCount == sp->hitCap) {
                size_t cap = sp->hitCap ? sp->hitCap * 2 : 8;
                ZSBPScanHit *grown = realloc(sp->hits, cap * sizeof(ZSBPScanHit));
                if (!grown) continue;
                sp->hits = grown;
                sp->hitCap = cap;
            }
            sp->hits[sp->hitCount].offset = t->start + i * 4;
            sp->hits[sp->hitCount].miss = miss;
            sp->hitCount++;
        }
    }
}
static bool zsbp_function_starts(ZSBPBuf b, const ZSBPText *t, ZSBPArena *arena, ZSBPStarts *out) {
    memset(out, 0, sizeof(*out));
    if (!zsbp_has(b, t->base, 32)) return false;
    uint32_t ncmds = zsbp_u32(b, t->base + 16);
    uint32_t sizeofcmds = zsbp_u32(b, t->base + 20);
    if (!zsbp_has(b, t->base + 32, sizeofcmds)) return false;
    uint64_t p = t->base + 32;
    uint64_t end = p + sizeofcmds;
    uint32_t dataoff = 0;
    uint32_t datasize = 0;
    for (uint32_t i = 0; i < ncmds; i++) {
        if (p + 8 > end) return false;
        uint32_t cmd = zsbp_u32(b, p);
        uint32_t size = zsbp_u32(b, p + 4);
        if (size < 8 || p + size > end) return false;
        if (cmd == 0x26) {
            dataoff = zsbp_u32(b, p + 8);
            datasize = zsbp_u32(b, p + 12);
            break;
        }
        p += size;
    }
    if (!datasize) return false;
    uint64_t rawOff = t->base + dataoff;
    if (!zsbp_has(b, rawOff, datasize)) return false;
    const uint8_t *raw = b.p + rawOff;
    uint64_t *starts = zsbp_arena_alloc(arena, ((size_t)datasize + 1) * sizeof(uint64_t));
    if (!starts) return false;
    size_t count = 0;
    uint64_t va = t->vmaddr;
    for (size_t i = 0; i < datasize;) {
        uint64_t delta = 0;
        uint64_t mul = 1;
        for (;;) {
            if (i >= datasize) return false;
            uint8_t byte = raw[i++];
            delta += (uint64_t)(byte & 0x7f) * mul;
            mul *= 128;
            if (!(byte & 0x80)) break;
        }
        if (delta == 0) break;
        va += delta;
        uint64_t off = va - t->vmaddr + t->fileoff + t->base;
        if (off >= t->start && off < t->start + t->size) starts[count++] = off;
    }
    if (!count) return false;
    out->v = starts;
    out->n = count;
    return true;
}

static int64_t zsbp_start_index(const ZSBPStarts *s, uint64_t off) {
    int64_t lo = 0;
    int64_t hi = (int64_t)s->n - 1;
    while (lo <= hi) {
        int64_t mid = (lo + hi) >> 1;
        if (s->v[mid] == off) return mid;
        if (s->v[mid] < off) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

static uint64_t zsbp_fn_end(const ZSBPStarts *s, uint64_t off) {
    int64_t i = zsbp_start_index(s, off);
    if (i < 0 || (size_t)(i + 1) >= s->n) return 0;
    return s->v[i + 1];
}

static const uint32_t *zsbp_fn_words(ZSBPBuf b, const ZSBPStarts *s, uint64_t off, size_t *count) {
    uint64_t end = zsbp_fn_end(s, off);
    *count = 0;
    if (end <= off) return NULL;
    const uint32_t *w = zsbp_words(b, off, end - off);
    if (w) *count = (size_t)((end - off) / 4);
    return w;
}

static bool zsbp_is_adrp_add(uint32_t a, uint32_t b, uint32_t rd) {
    return (a & 0x9f00001fu) == (0x90000000u | rd) && (b & 0xffc003ffu) == (0x91000000u | (rd << 5) | rd);
}

static bool zsbp_match_objnew(const uint32_t *u, size_t length, size_t i, uint64_t at, uint64_t *objNew, uint64_t *ctor) {
    if (i + 16 > length) return false;
    uint32_t a = u[i] & 31;
    uint32_t bb = u[i + 7] & 31;
    uint32_t c = u[i + 12] & 31;
    if (!zsbp_is_adrp_add(u[i], u[i + 1], a) || u[i + 2] != (0xf9400000u | (a << 5))) return false;
    if (!zsbp_is_adrp_add(u[i + 7], u[i + 8], bb) || u[i + 9] != (0xf9400000u | (bb << 5))) return false;
    if (!zsbp_is_adrp_add(u[i + 12], u[i + 13], c) || u[i + 14] != (0xf9400001u | (c << 5))) return false;
    if ((u[i + 4] & 0xffffffe0u) != 0xaa0003e0u || (u[i + 11] & 0xffffffe0u) != 0xaa0003e0u) return false;
    if (u[i + 5] != 0xd2800001u) return false;
    uint64_t o1, c0, o2, c1;
    if (!zsbp_bl_in(u, i + 3, at, &o1) || !zsbp_bl_in(u, i + 6, at, &c0)) return false;
    if (!zsbp_bl_in(u, i + 10, at, &o2) || !zsbp_bl_in(u, i + 15, at, &c1)) return false;
    if (o1 != o2 || c1 == c0) return false;
    *objNew = o1;
    *ctor = c1;
    return true;
}

typedef struct {
    ZSBPOffsets callers;
    ZSBPOffsets stray;
    ZSBPOffsets extraStray;
} ZSBPBranchScan;

static void zsbp_scan_branches(ZSBPBuf b, const ZSBPText *t, uint64_t gc, uint64_t cave, uint64_t caveEnd, uint64_t gcEnd, bool hasExtra, uint64_t extraStart, uint64_t extraEnd, ZSBPBranchScan *out) {
    memset(out, 0, sizeof(*out));
    uint64_t end = t->start + (t->size - (t->size % 4));
    const uint32_t *u = zsbp_words(b, t->start, end - t->start);
    if (!u) return;
    size_t total = (size_t)((end - t->start) / 4);
    for (size_t i = 0; i < total; i++) {
        uint32_t top = u[i] >> 26;
        if (top != ZSBP_BL_OP && top != ZSBP_B_OP) continue;
        uint64_t at = t->start + i * 4;
        uint64_t target = at + (uint64_t)(zsbp_sext(u[i] & 0x3ffffffu, 26) * 4);
        if (top == ZSBP_BL_OP && target == gc) zsbp_offsets_add(&out->callers, at);
        if (hasExtra && target >= extraStart && target < extraEnd && !(at >= extraStart && at < extraEnd)) zsbp_offsets_add(&out->extraStray, at);
        if (target >= cave && target < caveEnd && !(at >= cave && at < caveEnd)) {
            if (!(target == cave && at >= gc && at < gcEnd)) zsbp_offsets_add(&out->stray, at);
        }
    }
}

static void zsbp_branch_scan_free(ZSBPBranchScan *s) {
    free(s->callers.v);
    free(s->stray.v);
    free(s->extraStray.v);
}

static size_t zsbp_init_cells(const uint32_t *words, size_t count, uint64_t base, const ZSBPText *t, uint64_t *cells, size_t cap) {
    size_t n = 0;
    for (size_t i = 0; i + 2 < count; i++) {
        uint32_t a = words[i];
        uint32_t b = words[i + 1];
        uint32_t c = words[i + 2];
        if ((a & 0x9f00001fu) == 0x90000000u && (b & 0xffc003ffu) == 0x91000000u && (c >> 26) == ZSBP_BL_OP) {
            int64_t pc = (int64_t)t->vmaddr + ((int64_t)(base + i * 4) - (int64_t)t->fileoff - (int64_t)t->base);
            int64_t imm = zsbp_sext((((a >> 5) & 0x7ffffu) << 2) | ((a >> 29) & 3u), 21) * 4096;
            int64_t shift = ((b >> 22) & 1u) ? 4096 : 1;
            if (n < cap) cells[n] = (uint64_t)(pc - (pc % 4096) + imm + (int64_t)((b >> 10) & 0xfffu) * shift);
            n++;
        }
    }
    return n;
}

static inline uint64_t zsbp_to_va(const ZSBPText *t, uint64_t off) {
    return t->vmaddr + (off - t->fileoff - t->base);
}

typedef struct {
    ZSBPBuf b;
    const ZSBPText *text;
    const ZSBPStarts *starts;
    int64_t idxGbls;
    int64_t idxGc;
    int64_t idxGet;
    uint64_t gd;
    uint64_t gc;
    uint64_t get;
    uint64_t gbls;
    uint64_t addopts;
    uint64_t uchars;
    const uint64_t *multiAddopts;
    size_t multiAddoptsCount;
    size_t extraStrayCount;
    uint64_t cells[9];
} ZSBPDropCtx;

typedef struct {
    uint64_t off;
    const uint32_t *words;
    size_t count;
} ZSBPFn;

static bool zsbp_fn_calls(const ZSBPFn *f, uint64_t target) {
    for (size_t i = 0; i < f->count; i++) {
        if (zsbp_bl_is(f->words, i, f->off, target)) return true;
    }
    return false;
}

static void zsbp_skip(ZSBPResult *r, const char *stage) {
    zsbp_result_init(r, "skip");
    zsbp_set(r->stage, stage);
}

static void zsbp_plan_dropdown(const ZSBPDropCtx *c, ZSBPResult *r) {
    const ZSBPStarts *starts = c->starts;
    ZSBPBuf b = c->b;
    const ZSBPText *t = c->text;
    uint64_t addopts = c->addopts;
    if (!addopts && c->multiAddoptsCount) {
        uint64_t want = c->cells[6];
        uint64_t pick = 0;
        size_t picked = 0;
        for (size_t h = 0; h < c->multiAddoptsCount; h++) {
            size_t count;
            const uint32_t *words = zsbp_fn_words(b, starts, c->multiAddopts[h], &count);
            if (!words) {
                zsbp_skip(r, "error");
                return;
            }
            uint64_t cells[64];
            size_t n = zsbp_init_cells(words, count, c->multiAddopts[h], t, cells, 64);
            if (n > 64) n = 64;
            bool contains = false;
            for (size_t k = 0; k < n; k++) {
                if (cells[k] == want) contains = true;
            }
            if (contains) {
                pick = c->multiAddopts[h];
                picked++;
            }
        }
        if (picked == 1) addopts = pick;
    }
    if (!addopts) {
        zsbp_skip(r, "addoptions");
        return;
    }
    if (!c->uchars) {
        zsbp_skip(r, "space");
        return;
    }
    uint64_t uc = c->uchars;
    uint64_t ucEnd = zsbp_fn_end(starts, uc);
    if (c->extraStrayCount) {
        zsbp_skip(r, "space-live");
        return;
    }
    if (ucEnd <= uc || ucEnd - uc < 0x180) {
        zsbp_skip(r, "space-size");
        return;
    }

    int64_t lo = c->idxGet - 4;
    if (lo < 0) lo = 0;
    int64_t hi = (int64_t)starts->n - 2;
    if (c->idxGet + 14 < hi) hi = c->idxGet + 14;
    if (hi < lo || hi - lo > 64) {
        zsbp_skip(r, "error");
        return;
    }
    ZSBPFn funcs[80];
    size_t funcCount = 0;
    for (int64_t k = lo; k <= hi; k++) {
        ZSBPFn *f = &funcs[funcCount++];
        f->off = starts->v[k];
        f->words = zsbp_fn_words(b, starts, f->off, &f->count);
        if (!f->words) {
            zsbp_skip(r, "error");
            return;
        }
    }

    const ZSBPFn *sls = NULL;
    size_t slsCount = 0;
    for (size_t k = 0; k < funcCount; k++) {
        if (funcs[k].off != c->get && funcs[k].off != c->gbls && zsbp_fn_calls(&funcs[k], c->gbls)) {
            sls = &funcs[k];
            slsCount++;
        }
    }
    if (slsCount != 1) {
        zsbp_skip(r, "select-fn");
        return;
    }
    const ZSBPFn *b0 = NULL;
    size_t b0Count = 0;
    for (size_t k = 0; k < funcCount; k++) {
        if (funcs[k].off != sls->off && zsbp_fn_calls(&funcs[k], sls->off)) {
            b0 = &funcs[k];
            b0Count++;
        }
    }
    if (b0Count != 1) {
        zsbp_skip(r, "changed-fn");
        return;
    }

    const ZSBPFn *sdo = NULL;
    for (size_t k = 0; k < funcCount; k++) {
        const ZSBPFn *f = &funcs[k];
        for (size_t i = 0; i + 1 < f->count; i++) {
            if (zsbp_bl_is(f->words, i, f->off, c->get) && zsbp_bl_is(f->words, i + 1, f->off, c->gc)) {
                if (sdo) {
                    zsbp_skip(r, "setdata-dup");
                    return;
                }
                sdo = f;
            }
        }
    }
    if (!sdo) {
        zsbp_skip(r, "setdata");
        return;
    }
    const uint32_t *w = sdo->words;
    size_t wn = sdo->count;
    int64_t hook = -1;
    bool hooked = false;
    for (size_t i = 4; i + 10 <= wn; i++) {
        bool rest =
            w[i - 4] == ZSBP_HOOK_STR_OPTIONS &&
            w[i] == ZSBP_DROPDOWN_FIELD &&
            (w[i + 1] & 0xff00001fu) == 0xb4000000u &&
            w[i + 3] == 0xd2800002u &&
            (w[i + 4] >> 26) == ZSBP_BL_OP &&
            w[i + 5] == ZSBP_DROPDOWN_FIELD &&
            (w[i + 6] & 0xff00001fu) == 0xb4000000u &&
            w[i + 7] == 0x52800001u &&
            w[i + 8] == 0xd2800002u &&
            (w[i + 9] >> 26) == ZSBP_BL_OP;
        if (!rest) continue;
        if (w[i + 2] == 0xf9400281u) {
            hook = (int64_t)i;
            break;
        }
        if ((w[i + 2] >> 26) == ZSBP_B_OP) {
            hook = (int64_t)i;
            hooked = true;
            break;
        }
    }
    if (hook < 0) {
        zsbp_skip(r, "setdata-shape");
        return;
    }
    if (hooked) {
        zsbp_result_init(r, "already");
        return;
    }

    uint64_t setOptions, setValue;
    if (!zsbp_bl_in(w, (size_t)hook + 4, sdo->off, &setOptions) || !zsbp_bl_in(w, (size_t)hook + 9, sdo->off, &setValue)) {
        zsbp_skip(r, "error");
        return;
    }
    const uint32_t *so = zsbp_words(b, setOptions, 24);
    if (!so) {
        zsbp_skip(r, "error");
        return;
    }
    int32_t optionsOff = (int32_t)(((so[4] >> 10) & 0xfffu) * 8);
    if ((so[4] & 0xffc003ffu) != 0xf9400000u || optionsOff < 0x20 || optionsOff > 0x400) {
        zsbp_skip(r, "options-field");
        return;
    }
    const uint32_t *gv = zsbp_words(b, setValue - 8, 8);
    if (!gv) {
        zsbp_skip(r, "error");
        return;
    }
    uint32_t valueOff = ((gv[0] >> 10) & 0xfffu) * 4;
    if ((gv[0] & 0xffc003ffu) != 0xb9400000u || gv[1] != ZSBP_RET || valueOff < 0x20 || valueOff > 0x400) {
        zsbp_skip(r, "value-field");
        return;
    }

    if (c->idxGbls < 1 || (size_t)(c->idxGc + 3) >= starts->n) {
        zsbp_skip(r, "error");
        return;
    }
    uint64_t gls = starts->v[c->idxGbls - 1];
    size_t glsCount;
    const uint32_t *glsWords = zsbp_fn_words(b, starts, gls, &glsCount);
    if (!glsWords) {
        zsbp_skip(r, "error");
        return;
    }
    uint64_t glsSize = glsCount * 4;
    bool hasField = false;
    bool hasRet = false;
    for (size_t i = 0; i < glsCount; i++) {
        if (glsWords[i] == 0xf9400800u) hasField = true;
        if (glsWords[i] == ZSBP_RET) hasRet = true;
    }
    for (size_t i = 0; i < glsCount && !hasField; i++) {
        if ((glsWords[i] >> 26) != ZSBP_B_OP) continue;
        uint64_t target = gls + i * 4 + (uint64_t)(zsbp_sext(glsWords[i] & 0x3ffffffu, 26) * 4);
        size_t calleeCount;
        const uint32_t *callee = zsbp_fn_words(b, starts, target, &calleeCount);
        if (!callee || calleeCount > 16) continue;
        for (size_t k = 0; k < calleeCount; k++) {
            if (callee[k] == 0xf9400800u) hasField = true;
        }
    }
    if (glsSize < 0x40 || glsSize > 0xc0 || glsWords[0] != 0xa9be4ff4u || !hasField || !hasRet) {
        zsbp_skip(r, "last-selected");
        return;
    }

    uint64_t okFn = starts->v[c->idxGc + 2];
    uint64_t closeFn = starts->v[c->idxGc + 3];
    uint64_t okEnd = zsbp_fn_end(starts, okFn);
    if (okEnd < okFn || okEnd - okFn != 4 || zsbp_u32(b, okFn) != ZSBP_RET) {
        zsbp_skip(r, "ok-fn");
        return;
    }
    uint64_t midStart = starts->v[c->idxGc + 1];
    uint64_t midEnd = zsbp_fn_end(starts, midStart);
    uint64_t closeEnd = zsbp_fn_end(starts, closeFn);
    if (midEnd < midStart || midEnd - midStart != 8 || closeEnd < closeFn || closeEnd - closeFn < 0x40) {
        zsbp_skip(r, "close-fn");
        return;
    }

    uint64_t base = zsbp_to_va(t, uc);
    ZSBPOptionsTargets optT;
    optT.dropdownOff = 0x28;
    optT.setOptions = zsbp_to_va(t, setOptions);
    optT.candidates = zsbp_to_va(t, c->gc);
    optT.addOptions = zsbp_to_va(t, addopts);
    optT.lastSelected = zsbp_to_va(t, gls);
    optT.setValue = zsbp_to_va(t, setValue);
    optT.resume = zsbp_to_va(t, sdo->off + ((size_t)hook + 10) * 4);
    ZSBPAsm *opt = malloc(sizeof(ZSBPAsm));
    ZSBPAsm *ok = malloc(sizeof(ZSBPAsm));
    if (!opt || !ok) {
        free(opt);
        free(ok);
        zsbp_skip(r, "error");
        return;
    }
    if (!zsbp_build_options_cave(opt, base, &optT)) {
        free(opt);
        free(ok);
        zsbp_skip(r, "error");
        return;
    }
    uint64_t okBase = base + opt->n * 4;
    ZSBPOkTargets okT;
    okT.dropdownOff = 0x28;
    okT.optionsOff = (uint32_t)optionsOff;
    okT.valueOff = valueOff;
    okT.applyChoice = zsbp_to_va(t, b0->off);
    okT.close = zsbp_to_va(t, closeFn);
    if (!zsbp_build_ok_cave(ok, okBase, &okT)) {
        free(opt);
        free(ok);
        zsbp_skip(r, "error");
        return;
    }
    if ((opt->n + ok->n) * 4 > ucEnd - uc) {
        free(opt);
        free(ok);
        zsbp_skip(r, "space-fit");
        return;
    }
    uint32_t combined[ZSBP_ASM_CAP * 2];
    memcpy(combined, opt->w, opt->n * 4);
    memcpy(combined + opt->n, ok->w, ok->n * 4);
    size_t combinedCount = opt->n + ok->n;
    free(opt);
    free(ok);

    uint64_t hookAt = sdo->off + ((size_t)hook + 2) * 4;
    zsbp_result_init(r, "patch");
    zsbp_result_add_words(r, uc, combined, combinedCount);
    uint32_t hookWord = e_b(zsbp_to_va(t, hookAt), base);
    zsbp_result_add_words(r, hookAt, &hookWord, 1);
    uint32_t okWord = e_b(zsbp_to_va(t, okFn), okBase);
    zsbp_result_add_words(r, okFn, &okWord, 1);
}

static void zsbp_unexpected(ZSBPResult *r, const char *stage, uint64_t offset) {
    zsbp_result_init(r, "unexpected");
    zsbp_set(r->stage, stage);
    r->offset = offset;
}

static void zsbp_find_localize_inner(ZSBPBuf b, ZSBPResult *r, ZSBPArena *arena) {
    zsbp_result_init(r, "missing");
    ZSBPText t = zsbp_text_range(b);
    if (!t.ok) return;

    enum { SPEC_GD, SPEC_GC, SPEC_GET, SPEC_GBLS, SPEC_GFN, SPEC_ADD, SPEC_ADDOPTS, SPEC_UCHARS, SPEC_COUNT };
    static const char *const ids[SPEC_COUNT] = {"gd", "gc", "get", "gbls", "gfn", "add", "addopts", "uchars"};
    const char *hex[SPEC_COUNT] = {kZSBPLocGd, kZSBPLocGc, kZSBPLocGet, kZSBPLocGbls, kZSBPLocGfn, kZSBPLocAdd, kZSBPLocAddopts, kZSBPLocUchars};
    ZSBPSpec specs[SPEC_COUNT];
    memset(specs, 0, sizeof(specs));
    for (int s = 0; s < SPEC_COUNT; s++) {
        size_t n = 0;
        uint32_t *raw = zsbp_hex_words(hex[s], &n);
        if (!raw) return;
        uint32_t *masked = zsbp_masked_copy(raw, n, false);
        free(raw);
        if (!masked) return;
        specs[s].fp = masked;
        specs[s].length = n;
        specs[s].tolerance = (int)(n / 16 < 6 ? n / 16 : 6);
        if (s == SPEC_GC) {
            specs[s].wild[0] = 11;
            specs[s].wild[1] = 48;
            specs[s].wildCount = 2;
        }
        if (s == SPEC_GBLS) {
            specs[s].wild[0] = 13;
            specs[s].wild[1] = 18;
            specs[s].wild[2] = 21;
            specs[s].wildCount = 3;
        }
    }

    zsbp_scan_specs(b, &t, specs, SPEC_COUNT);

    uint64_t one[SPEC_COUNT] = {0};
    bool have[SPEC_COUNT] = {false};
    ZSBPOffsets multiAddopts;
    memset(&multiAddopts, 0, sizeof(multiAddopts));
    bool done = false;
    for (int s = 0; s < SPEC_COUNT && !done; s++) {
        bool optional = s == SPEC_ADDOPTS || s == SPEC_UCHARS;
        ZSBPOffsets best;
        memset(&best, 0, sizeof(best));
        if (specs[s].hitCount) {
            int bestMiss = specs[s].hits[0].miss;
            for (size_t h = 1; h < specs[s].hitCount; h++) {
                if (specs[s].hits[h].miss < bestMiss) bestMiss = specs[s].hits[h].miss;
            }
            for (size_t h = 0; h < specs[s].hitCount; h++) {
                if (specs[s].hits[h].miss == bestMiss) zsbp_offsets_add(&best, specs[s].hits[h].offset);
            }
        }
        if (best.n == 0) {
            if (!optional) {
                zsbp_result_init(r, "missing");
                zsbp_set(r->stage, ids[s]);
                done = true;
            }
        } else if (best.n > 1) {
            if (optional) {
                if (s == SPEC_ADDOPTS) {
                    multiAddopts = best;
                    best.v = NULL;
                }
            } else {
                zsbp_result_init(r, "ambiguous");
                zsbp_set(r->stage, ids[s]);
                r->count = (long)best.n;
                done = true;
            }
        } else {
            one[s] = best.v[0];
            have[s] = true;
        }
        free(best.v);
    }

    ZSBPResult path;
    memset(&path, 0, sizeof(path));
    ZSBPBranchScan scan;
    memset(&scan, 0, sizeof(scan));
    bool pathInit = false;
    bool scanInit = false;

    do {
        if (done) break;
        zsbp_path_patch(b, &t, one[SPEC_GD], &path);
        pathInit = true;
        if (strcmp(path.status, "patch") != 0 && strcmp(path.status, "already") != 0) {
            ZSBPResult copy = path;
            memset(&path, 0, sizeof(path));
            pathInit = false;
            zsbp_result_free(r);
            *r = copy;
            break;
        }

        ZSBPStarts starts;
        if (!zsbp_function_starts(b, &t, arena, &starts)) {
            zsbp_unexpected(r, "funcstarts", 0);
            break;
        }
        int64_t idxGd = zsbp_start_index(&starts, one[SPEC_GD]);
        int64_t idxGc = zsbp_start_index(&starts, one[SPEC_GC]);
        int64_t idxGet = zsbp_start_index(&starts, one[SPEC_GET]);
        int64_t idxGbls = zsbp_start_index(&starts, one[SPEC_GBLS]);
        if (idxGd < 0) { zsbp_unexpected(r, "start-gd", one[SPEC_GD]); break; }
        if (idxGc < 0) { zsbp_unexpected(r, "start-gc", one[SPEC_GC]); break; }
        if (idxGet < 0) { zsbp_unexpected(r, "start-get", one[SPEC_GET]); break; }
        if (idxGbls < 0) { zsbp_unexpected(r, "start-gbls", one[SPEC_GBLS]); break; }

        uint64_t gc = one[SPEC_GC];
        uint64_t gcEnd = zsbp_fn_end(&starts, gc);
        size_t gcCount = 0;
        const uint32_t *gcWords = zsbp_fn_words(b, &starts, gc, &gcCount);
        if (!gcWords) { zsbp_unexpected(r, "cells", gc); break; }
        uint64_t cells[9];
        size_t cellCount = zsbp_init_cells(gcWords, gcCount, gc, &t, cells, 9);
        if (cellCount != 9) { zsbp_unexpected(r, "cells", gc); break; }

        if (idxGbls < 4) { zsbp_unexpected(r, "dirs", one[SPEC_GBLS]); break; }
        uint64_t noneKey = starts.v[idxGbls - 2];
        uint64_t dirs = starts.v[idxGbls - 3];
        int64_t headIdx = idxGbls - 4;
        uint64_t head = starts.v[headIdx];
        if (noneKey <= dirs) { zsbp_unexpected(r, "dirs", dirs); break; }
        const uint32_t *dirsWords = zsbp_words(b, dirs, noneKey - dirs);
        if (!dirsWords) { zsbp_unexpected(r, "dirs", dirs); break; }
        size_t dirsCalls = 0;
        for (size_t i = 0; i < (noneKey - dirs) / 4; i++) {
            if (zsbp_bl_is(dirsWords, i, dirs, one[SPEC_GD])) dirsCalls++;
        }
        if (dirsCalls < 1) { zsbp_unexpected(r, "dirs", dirs); break; }
        if (starts.v[idxGbls - 1] - noneKey > 0x100 || noneKey - dirs < 0x20) { zsbp_unexpected(r, "nonekey", noneKey); break; }
        uint32_t headOrig = zsbp_u32(b, head);
        uint64_t headEnd = zsbp_fn_end(&starts, head);
        if (headEnd < head || headEnd - head != 8 || (headOrig != ZSBP_NOP_RET0 && headOrig != ZSBP_RET1) || zsbp_u32(b, head + 4) != ZSBP_RET) {
            zsbp_unexpected(r, "isrunning", head);
            break;
        }

        ZSBPAsm *probe = malloc(sizeof(ZSBPAsm));
        ZSBPAsm *caveAsm = malloc(sizeof(ZSBPAsm));
        if (!probe || !caveAsm) {
            free(probe);
            free(caveAsm);
            zsbp_unexpected(r, "cave", head);
            break;
        }
        ZSBPCaveTargets zero;
        memset(&zero, 0, sizeof(zero));
        bool probed = zsbp_build_cave(probe, 0, &zero);
        size_t needBytes = probe->n * 4;
        free(probe);
        if (!probed) {
            free(caveAsm);
            zsbp_unexpected(r, "cave", head);
            break;
        }
        int64_t caveIdx = headIdx;
        bool caveFound = true;
        while (head - starts.v[caveIdx] < needBytes) {
            caveIdx--;
            if (caveIdx < 0 || headIdx - caveIdx > ZSBP_CAVE_MAX_FUNCS) {
                caveFound = false;
                break;
            }
        }
        if (!caveFound) {
            free(caveAsm);
            zsbp_unexpected(r, "cave", head);
            break;
        }
        uint64_t cave = starts.v[caveIdx];
        size_t caveWords = (size_t)((head - cave) >> 2);

        uint64_t sites[64];
        size_t siteCount = 0;
        uint64_t epilogueAt = 0;
        bool haveEpilogue = false;
        for (size_t i = 0; i + 1 < gcCount; i++) {
            uint32_t w = gcWords[i];
            bool isSite = w == ZSBP_MOV_X0_0 || ((w >> 26) == ZSBP_B_OP && gc + i * 4 + (uint64_t)(zsbp_sext(w & 0x3ffffffu, 26) * 4) == cave);
            if (isSite && gcWords[i + 1] == ZSBP_LDP_FP_LR) {
                if (siteCount < 64) sites[siteCount] = gc + i * 4;
                siteCount++;
                if (!haveEpilogue) {
                    epilogueAt = gc + (i + 1) * 4;
                    haveEpilogue = true;
                }
            }
        }
        if (!siteCount || siteCount > 64 || !haveEpilogue) {
            free(caveAsm);
            zsbp_unexpected(r, "isrunning-sites", gc);
            break;
        }

        bool hasExtra = have[SPEC_UCHARS];
        uint64_t extraStart = hasExtra ? one[SPEC_UCHARS] : 0;
        uint64_t extraEnd = hasExtra ? zsbp_fn_end(&starts, one[SPEC_UCHARS]) : 0;
        zsbp_scan_branches(b, &t, gc, cave, head, gcEnd, hasExtra, extraStart, extraEnd, &scan);
        scanInit = true;
        if (scan.stray.n) {
            free(caveAsm);
            zsbp_unexpected(r, "cave-live", scan.stray.v[0]);
            break;
        }

        uint64_t objNews[32];
        uint64_t ctors[32];
        size_t blockCount = 0;
        for (size_t cidx = 0; cidx < scan.callers.n; cidx++) {
            uint64_t caller = scan.callers.v[cidx];
            if (!zsbp_has(b, caller, 4)) continue;
            uint64_t avail = b.n - caller;
            uint64_t window = avail < ZSBP_OBJNEW_WINDOW ? avail : ZSBP_OBJNEW_WINDOW;
            const uint32_t *u = zsbp_words(b, caller, window);
            if (!u) continue;
            size_t length = (size_t)(window / 4);
            for (size_t i = 0; i + 16 <= length; i++) {
                uint64_t objNew, ctor;
                if (!zsbp_match_objnew(u, length, i, caller, &objNew, &ctor)) continue;
                bool seen = false;
                for (size_t k = 0; k < blockCount; k++) {
                    if (objNews[k] == objNew && ctors[k] == ctor) seen = true;
                }
                if (!seen && blockCount < 32) {
                    objNews[blockCount] = objNew;
                    ctors[blockCount] = ctor;
                    blockCount++;
                }
            }
        }
        if (blockCount != 1) {
            free(caveAsm);
            zsbp_result_init(r, blockCount ? "ambiguous" : "missing");
            zsbp_set(r->stage, "objnew");
            r->count = (long)blockCount;
            break;
        }
        uint64_t objNew = objNews[0];
        uint64_t ctor = ctors[0];

        uint64_t get = one[SPEC_GET];
        size_t getCount = 0;
        const uint32_t *getWords = zsbp_fn_words(b, &starts, get, &getCount);
        if (!getWords) {
            free(caveAsm);
            zsbp_unexpected(r, "get", get);
            break;
        }
        uint64_t getSites[8];
        size_t getSiteCount = 0;
        for (size_t i = 0; i + 1 < getCount; i++) {
            if ((getWords[i] & 0xffc003ffu) == 0x910003e8u && (getWords[i + 1] >> 26) == ZSBP_BL_OP) {
                if (getSiteCount < 8) getSites[getSiteCount] = get + (i + 1) * 4;
                getSiteCount++;
            }
        }
        if (getSiteCount != 1) {
            free(caveAsm);
            zsbp_unexpected(r, "get", get);
            break;
        }
        uint64_t getSite = getSites[0];
        uint64_t emptyInited = 0;
        bool haveEmpty = zsbp_bl_in(getWords, (getSite - get) / 4, get, &emptyInited);
        size_t gblsCount = 0;
        const uint32_t *gblsWords = zsbp_fn_words(b, &starts, one[SPEC_GBLS], &gblsCount);
        bool gblsOk = false;
        if (gblsWords && haveEmpty) {
            for (size_t i = 0; i < gblsCount; i++) {
                if (zsbp_bl_is(gblsWords, i, one[SPEC_GBLS], emptyInited)) gblsOk = true;
            }
        }
        bool alreadyGet = haveEmpty && emptyInited == one[SPEC_GBLS];
        if (!alreadyGet && !gblsOk) {
            free(caveAsm);
            zsbp_unexpected(r, "get", getSite);
            break;
        }

        ZSBPCaveTargets ct;
        ct.dirs = zsbp_to_va(&t, dirs);
        ct.noneKey = zsbp_to_va(&t, noneKey);
        ct.objNew = zsbp_to_va(&t, objNew);
        ct.ctor = zsbp_to_va(&t, ctor);
        ct.add = zsbp_to_va(&t, one[SPEC_ADD]);
        ct.fileName = zsbp_to_va(&t, one[SPEC_GFN]);
        ct.listClass = cells[ZSBP_CELL_LIST];
        ct.ctorInfo = cells[ZSBP_CELL_CTOR];
        ct.addInfo = cells[ZSBP_CELL_ADD];
        ct.epilogue = zsbp_to_va(&t, epilogueAt);
        if (!zsbp_build_cave(caveAsm, zsbp_to_va(&t, cave), &ct) || caveAsm->n > caveWords) {
            free(caveAsm);
            zsbp_unexpected(r, "cave", cave);
            break;
        }
        uint32_t *caveBytes = zsbp_arena_alloc(arena, caveWords * 4);
        if (!caveBytes) {
            free(caveAsm);
            zsbp_unexpected(r, "cave", cave);
            break;
        }
        memcpy(caveBytes, caveAsm->w, caveAsm->n * 4);
        for (size_t i = caveAsm->n; i < caveWords; i++) caveBytes[i] = 0xd4200000u;
        free(caveAsm);

        ZSBPResult wanted;
        zsbp_result_init(&wanted, "patch");
        zsbp_result_add_words(&wanted, cave, caveBytes, caveWords);
        for (size_t i = 0; i < siteCount; i++) {
            uint32_t word = e_b(zsbp_to_va(&t, sites[i]), zsbp_to_va(&t, cave));
            zsbp_result_add_words(&wanted, sites[i], &word, 1);
        }
        uint32_t ret1 = ZSBP_RET1;
        zsbp_result_add_words(&wanted, head, &ret1, 1);
        uint32_t getWord = e_bl(zsbp_to_va(&t, getSite), zsbp_to_va(&t, one[SPEC_GBLS]));
        zsbp_result_add_words(&wanted, getSite, &getWord, 1);
        if (strcmp(path.status, "patch") == 0) {
            for (size_t i = 0; i < path.patchCount; i++) zsbp_result_add_patch(&wanted, path.patches[i].offset, path.patches[i].bytes, path.patches[i].length);
        }

        ZSBPResult dropdown;
        zsbp_skip(&dropdown, "space");
        if (hasExtra) {
            ZSBPDropCtx ctx;
            memset(&ctx, 0, sizeof(ctx));
            ctx.b = b;
            ctx.text = &t;
            ctx.starts = &starts;
            ctx.idxGbls = idxGbls;
            ctx.idxGc = idxGc;
            ctx.idxGet = idxGet;
            ctx.gd = one[SPEC_GD];
            ctx.gc = gc;
            ctx.get = get;
            ctx.gbls = one[SPEC_GBLS];
            ctx.addopts = have[SPEC_ADDOPTS] ? one[SPEC_ADDOPTS] : 0;
            ctx.uchars = one[SPEC_UCHARS];
            ctx.multiAddopts = multiAddopts.v;
            ctx.multiAddoptsCount = multiAddopts.n;
            ctx.extraStrayCount = scan.extraStray.n;
            memcpy(ctx.cells, cells, sizeof(cells));
            zsbp_result_free(&dropdown);
            zsbp_plan_dropdown(&ctx, &dropdown);
        }
        bool dropdownPatched = strcmp(dropdown.status, "patch") == 0;
        if (dropdownPatched) {
            for (size_t i = 0; i < dropdown.patchCount; i++) zsbp_result_add_patch(&wanted, dropdown.patches[i].offset, dropdown.patches[i].bytes, dropdown.patches[i].length);
        }
        char dropdownLabel[24];
        if (dropdownPatched) zsbp_set(dropdownLabel, "applied");
        else if (dropdown.stage[0]) zsbp_set(dropdownLabel, dropdown.stage);
        else zsbp_set(dropdownLabel, dropdown.status);
        zsbp_result_free(&dropdown);

        zsbp_result_init(r, "already");
        r->offset = gc;
        zsbp_set(r->dropdown, dropdownLabel);
        for (size_t i = 0; i < wanted.patchCount; i++) {
            ZSBPPatch *p = &wanted.patches[i];
            if (!zsbp_has(b, p->offset, p->length) || memcmp(b.p + p->offset, p->bytes, p->length) != 0) {
                zsbp_result_add_patch(r, p->offset, p->bytes, p->length);
            }
        }
        zsbp_result_free(&wanted);
        if (r->patchCount) {
            zsbp_set(r->status, "patch");
            zsbp_result_sort(r);
        }
    } while (0);

    for (int s = 0; s < SPEC_COUNT; s++) {
        free(specs[s].fp);
        free(specs[s].hits);
    }
    free(multiAddopts.v);
    if (pathInit) zsbp_result_free(&path);
    if (scanInit) zsbp_branch_scan_free(&scan);
}

static void zsbp_find_localize(ZSBPBuf b, ZSBPResult *r) {
    ZSBPArena arena;
    memset(&arena, 0, sizeof(arena));
    zsbp_find_localize_inner(b, r, &arena);
    zsbp_arena_free(&arena);
}

#pragma mark - File patching

static NSError *zs_bp_error(NSString *message) {
    return [NSError errorWithDomain:kZSBinaryPatcherErrorDomain code:1 userInfo:@{NSLocalizedDescriptionKey: message}];
}

static NSString *zs_bp_state(const ZSBPResult *r) {
    if (strcmp(r->status, "patch") == 0) return @"patched";
    return @(r->status);
}

static NSString *zs_bp_join(const ZSBPList *l) {
    NSMutableArray<NSString *> *items = [NSMutableArray array];
    for (size_t i = 0; i < l->count; i++) [items addObject:@(l->items[i])];
    return [items componentsJoinedByString:@"; "];
}

static void zs_bp_log_simple(NSString *label, const ZSBPResult *r) {
    if (strcmp(r->status, "patch") == 0) {
        NSMutableArray<NSString *> *offsets = [NSMutableArray array];
        for (size_t i = 0; i < r->patchCount; i++) [offsets addObject:[NSString stringWithFormat:@"0x%llx", (unsigned long long)r->patches[i].offset]];
        ZLog(@"[BinaryPatcher] %@ patch applied @ %@", label, [offsets componentsJoinedByString:@", "]);
    } else if (strcmp(r->status, "already") == 0) {
        ZLog(@"[BinaryPatcher] %@ patch already present", label);
    } else {
        ZLog(@"[BinaryPatcher] %@ patch not applied: %s%s%s", label, r->status, r->stage[0] ? " at stage " : "", r->stage);
    }
}

static void zs_bp_log_hooks(const ZSBPResult *r) {
    for (size_t i = 0; i < r->applied.count; i++) ZLog(@"[BinaryPatcher] event hook site installed: %s", r->applied.items[i]);
    for (size_t i = 0; i < r->already.count; i++) ZLog(@"[BinaryPatcher] event hook site already present: %s", r->already.items[i]);
    for (size_t i = 0; i < r->problems.count; i++) ZLog(@"[BinaryPatcher] event hook site skipped: %s", r->problems.items[i]);
    if (strcmp(r->status, "patch") != 0 && strcmp(r->status, "already") != 0) ZLog(@"[BinaryPatcher] event hooks not applied: %s", r->status);
}

static BOOL zs_bp_is_macho(NSData *data) {
    if (data.length < 32) return NO;
    uint32_t magic;
    memcpy(&magic, data.bytes, 4);
    magic = CFSwapInt32BigToHost(magic);
    return magic == 0xcffaedfeu || magic == 0xcafebabeu || magic == 0xcafebabfu || magic == 0xfeedfacfu;
}

static BOOL zs_bp_write(NSString *path, const ZSBPPatch *patches, size_t count, NSError **error) {
    NSString *directory = path.stringByDeletingLastPathComponent;
    if (access(directory.fileSystemRepresentation, W_OK) != 0) {
        if (error) *error = zs_bp_error(@"The app bundle is read-only here. /patchbinary only works when the app runs inside LiveContainer.");
        return NO;
    }
    struct stat st;
    if (stat(path.fileSystemRepresentation, &st) != 0) {
        if (error) *error = zs_bp_error([NSString stringWithFormat:@"Couldn't stat UnityFramework (%s).", strerror(errno)]);
        return NO;
    }
    NSString *temp = [directory stringByAppendingPathComponent:[@".zspatch-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    if (copyfile(path.fileSystemRepresentation, temp.fileSystemRepresentation, NULL, COPYFILE_DATA | COPYFILE_CLONE) != 0) {
        int code = errno;
        unlink(temp.fileSystemRepresentation);
        if (error) *error = zs_bp_error([NSString stringWithFormat:@"Couldn't stage a copy of UnityFramework (%s).", strerror(code)]);
        return NO;
    }
    int fd = open(temp.fileSystemRepresentation, O_RDWR);
    if (fd < 0) {
        int code = errno;
        unlink(temp.fileSystemRepresentation);
        if (error) *error = zs_bp_error([NSString stringWithFormat:@"Couldn't open the staged copy (%s).", strerror(code)]);
        return NO;
    }
    BOOL ok = YES;
    for (size_t i = 0; i < count && ok; i++) {
        ssize_t written = pwrite(fd, patches[i].bytes, patches[i].length, (off_t)patches[i].offset);
        if (written != (ssize_t)patches[i].length) ok = NO;
    }
    if (ok && fsync(fd) != 0) ok = NO;
    for (size_t i = 0; i < count && ok; i++) {
        uint8_t check[256];
        if (patches[i].length > sizeof(check)) {
            uint8_t *big = malloc(patches[i].length);
            ssize_t got = big ? pread(fd, big, patches[i].length, (off_t)patches[i].offset) : -1;
            if (got != (ssize_t)patches[i].length || memcmp(big, patches[i].bytes, patches[i].length) != 0) ok = NO;
            free(big);
        } else {
            ssize_t got = pread(fd, check, patches[i].length, (off_t)patches[i].offset);
            if (got != (ssize_t)patches[i].length || memcmp(check, patches[i].bytes, patches[i].length) != 0) ok = NO;
        }
    }
    close(fd);
    if (!ok) {
        unlink(temp.fileSystemRepresentation);
        if (error) *error = zs_bp_error(@"Writing the patched UnityFramework failed, the device may be out of space.");
        return NO;
    }
    chmod(temp.fileSystemRepresentation, st.st_mode & 07777);
    if (rename(temp.fileSystemRepresentation, path.fileSystemRepresentation) != 0) {
        int code = errno;
        unlink(temp.fileSystemRepresentation);
        if (error) *error = zs_bp_error([NSString stringWithFormat:@"Couldn't replace UnityFramework (%s).", strerror(code)]);
        return NO;
    }
    return YES;
}

static NSString *zs_bp_title(NSString *key) {
    if ([key isEqualToString:@"iap"]) return @"purchase popup";
    if ([key isEqualToString:@"localize"]) return @"custom localize";
    return @"event hooks";
}

@implementation ZSBinaryPatcher

+ (NSString *)bundledUnityFrameworkPath {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *directory = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Frameworks/UnityFramework.framework"];
    NSString *executable = [NSBundle bundleWithPath:directory].executablePath;
    if (executable.length && [fm fileExistsAtPath:executable]) return executable;
    NSString *fallback = [directory stringByAppendingPathComponent:@"UnityFramework"];
    if ([fm fileExistsAtPath:fallback]) return fallback;
    uint32_t count = _dyld_image_count();
    for (uint32_t i = 0; i < count; i++) {
        const char *name = _dyld_get_image_name(i);
        if (!name) continue;
        NSString *path = @(name);
        if ([path hasSuffix:@"/UnityFramework.framework/UnityFramework"] && [fm fileExistsAtPath:path]) return path;
    }
    return nil;
}

+ (BOOL)patchFileAtPath:(NSString *)path
                applied:(BOOL *)applied
                summary:(NSString **)summary
                  error:(NSError **)error {
    if (applied) *applied = NO;
    NSError *readError = nil;
    NSData *data = [NSData dataWithContentsOfFile:path options:NSDataReadingMappedAlways error:&readError];
    if (!data) {
        if (error) *error = readError ?: zs_bp_error(@"Couldn't read UnityFramework.");
        return NO;
    }
    if (!zs_bp_is_macho(data)) {
        if (error) *error = zs_bp_error(@"UnityFramework isn't a Mach-O binary.");
        return NO;
    }
    ZLog(@"[BinaryPatcher] scanning %@ (%llu bytes)", path, (unsigned long long)data.length);

    ZSBPBuf buf = {data.bytes, data.length};
    ZSBPResult results[3];
    NSArray<NSString *> *ids = @[@"iap", @"localize", @"hooks"];
    zsbp_find_iap(buf, &results[0]);
    zsbp_find_localize(buf, &results[1]);
    zsbp_find_hooks(buf, &results[2]);

    zs_bp_log_simple(@"purchase popup", &results[0]);
    zs_bp_log_simple(@"custom localize", &results[1]);
    if (results[1].dropdown[0] && strcmp(results[1].dropdown, "applied") != 0) ZLog(@"[BinaryPatcher] custom localize dropdown stage: %s", results[1].dropdown);
    zs_bp_log_hooks(&results[2]);

    size_t total = 0;
    for (int i = 0; i < 3; i++) {
        if (strcmp(results[i].status, "patch") == 0) total += results[i].patchCount;
    }
    ZSBPPatch *all = calloc(total ? total : 1, sizeof(ZSBPPatch));
    size_t n = 0;
    for (int i = 0; i < 3; i++) {
        if (strcmp(results[i].status, "patch") != 0) continue;
        for (size_t k = 0; k < results[i].patchCount; k++) all[n++] = results[i].patches[k];
    }
    if (n > 1) qsort(all, n, sizeof(ZSBPPatch), zsbp_patch_compare);

    NSMutableArray<NSString *> *patched = [NSMutableArray array];
    NSMutableArray<NSString *> *already = [NSMutableArray array];
    NSMutableArray<NSString *> *skipped = [NSMutableArray array];
    for (int i = 0; i < 3; i++) {
        NSString *state = zs_bp_state(&results[i]);
        NSString *title = zs_bp_title(ids[i]);
        if ([state isEqualToString:@"patched"]) [patched addObject:title];
        else if ([state isEqualToString:@"already"]) [already addObject:title];
        else [skipped addObject:title];
    }

    BOOL success = YES;
    NSError *failure = nil;
    for (size_t i = 1; i < n && success; i++) {
        if (all[i].offset < all[i - 1].offset + all[i - 1].length) {
            failure = zs_bp_error([NSString stringWithFormat:@"Overlapping patches at 0x%llx, refusing to write.", (unsigned long long)all[i].offset]);
            success = NO;
        }
    }
    for (size_t i = 0; i < n && success; i++) {
        if (all[i].offset + all[i].length > data.length) {
            failure = zs_bp_error(@"A patch falls outside the binary, refusing to write.");
            success = NO;
        }
    }
    if (success && n > 0) {
        ZLog(@"[BinaryPatcher] writing %lu patch(es)", (unsigned long)n);
        success = zs_bp_write(path, all, n, &failure);
    }
    free(all);
    for (int i = 0; i < 3; i++) zsbp_result_free(&results[i]);

    if (!success) {
        if (error) *error = failure;
        return NO;
    }

    NSString *text;
    if (patched.count) {
        text = [NSString stringWithFormat:@"Patched UnityFramework (%@). Relaunch the app to apply.", [patched componentsJoinedByString:@", "]];
        if (skipped.count) text = [text stringByAppendingFormat:@" Not applied: %@.", [skipped componentsJoinedByString:@", "]];
        if (applied) *applied = YES;
    } else if (already.count) {
        text = @"UnityFramework is already patched.";
        if (skipped.count) text = [text stringByAppendingFormat:@" Not applied: %@.", [skipped componentsJoinedByString:@", "]];
    } else {
        text = @"No patch matched. This build's UnityFramework differs from the expected layout.";
    }
    ZLog(@"[BinaryPatcher] %@", text);
    if (summary) *summary = text;
    return YES;
}

+ (void)patchBundledUnityFrameworkWithCompletion:(void (^)(BOOL, NSString *, NSError *))completion {
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    static int32_t running = 0;
    dispatch_once(&once, ^{
        queue = dispatch_queue_create("com.120F.BinaryPatcher", DISPATCH_QUEUE_SERIAL);
    });
    if (!__sync_bool_compare_and_swap(&running, 0, 1)) {
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(NO, @"A binary patch is already running.", nil);
        });
        return;
    }
    dispatch_async(queue, ^{
        NSString *path = [self bundledUnityFrameworkPath];
        BOOL applied = NO;
        NSString *summary = nil;
        NSError *error = nil;
        if (!path) {
            error = zs_bp_error(@"UnityFramework was not found in the app bundle.");
        } else {
            [self patchFileAtPath:path applied:&applied summary:&summary error:&error];
        }
        if (error) ZLog(@"[BinaryPatcher] failed: %@", error.localizedDescription);
        __sync_bool_compare_and_swap(&running, 1, 0);
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(applied, summary ?: error.localizedDescription ?: @"Unknown error.", error);
        });
    });
}

@end
