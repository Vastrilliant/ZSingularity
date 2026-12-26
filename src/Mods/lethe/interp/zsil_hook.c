#include "zsil_hook.h"
#include "zsil_shims.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <pthread.h>
#endif

static ZsilHookInstallerFn gSiteInstaller;
static ZsilHookInstallerFn gPointerInstaller;
static ZsilHookInstallerFn gInlineInstaller;
static int gInlineEnabled = 1;

void *zsil_hook_records[ZSIL_HOOK_STUB_COUNT];

void zsil_hook_set_installers(ZsilHookInstallerFn siteInstaller, ZsilHookInstallerFn pointerInstaller) {
    gSiteInstaller = siteInstaller;
    gPointerInstaller = pointerInstaller;
}

void zsil_hook_set_inline_installer(ZsilHookInstallerFn inlineInstaller) {
    gInlineInstaller = inlineInstaller;
}

void zsil_hook_set_inline_enabled(int enabled) {
    gInlineEnabled = enabled != 0;
}

int zsil_hook_is_patched(void *methodInfo) {
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        ZsilHookRecord *rec = (ZsilHookRecord *)zsil_hook_records[i];
        if (rec && rec->methodInfo == methodInfo) return 1;
    }
    return 0;
}

int zsil_hook_uses_site(void *methodInfo) {
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        ZsilHookRecord *rec = (ZsilHookRecord *)zsil_hook_records[i];
        if (rec && rec->methodInfo == methodInfo) return rec->mode == 2;
    }
    return 0;
}

static int hook_patch_list_contains(ZsilMethod **list, int count, ZsilMethod *method) {
    for (int i = 0; i < count; i++) {
        if (list[i] == method) return 1;
    }
    return 0;
}

int zsil_hook_add_patches(void *methodInfo, ZsilMethod **prefixes, int prefixCount, ZsilMethod **postfixes, int postfixCount) {
    if (!methodInfo) return 0;
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        ZsilHookRecord *rec = (ZsilHookRecord *)zsil_hook_records[i];
        if (!rec || rec->methodInfo != methodInfo) continue;
        int added = 0;
        for (int k = 0; k < prefixCount && rec->prefixCount < ZSIL_HOOK_MAX_PATCHES; k++) {
            if (hook_patch_list_contains(rec->prefixes, rec->prefixCount, prefixes[k])) continue;
            rec->prefixes[rec->prefixCount++] = prefixes[k];
            added++;
        }
        for (int k = 0; k < postfixCount && rec->postfixCount < ZSIL_HOOK_MAX_PATCHES; k++) {
            if (hook_patch_list_contains(rec->postfixes, rec->postfixCount, postfixes[k])) continue;
            rec->postfixes[rec->postfixCount++] = postfixes[k];
            added++;
        }
        return added;
    }
    return 0;
}

static int gHookSlotCount;

#if defined(__APPLE__) && defined(__aarch64__)

void zsil_hook_stub_0(void);
void zsil_hook_stub_1(void);
void zsil_hook_stub_2(void);
void zsil_hook_stub_3(void);
void zsil_hook_stub_4(void);
void zsil_hook_stub_5(void);
void zsil_hook_stub_6(void);
void zsil_hook_stub_7(void);
void zsil_hook_stub_8(void);
void zsil_hook_stub_9(void);
void zsil_hook_stub_10(void);
void zsil_hook_stub_11(void);
void zsil_hook_stub_12(void);
void zsil_hook_stub_13(void);
void zsil_hook_stub_14(void);
void zsil_hook_stub_15(void);
void zsil_hook_stub_16(void);
void zsil_hook_stub_17(void);
void zsil_hook_stub_18(void);
void zsil_hook_stub_19(void);
void zsil_hook_stub_20(void);
void zsil_hook_stub_21(void);
void zsil_hook_stub_22(void);
void zsil_hook_stub_23(void);
void zsil_hook_stub_24(void);
void zsil_hook_stub_25(void);
void zsil_hook_stub_26(void);
void zsil_hook_stub_27(void);
void zsil_hook_stub_28(void);
void zsil_hook_stub_29(void);
void zsil_hook_stub_30(void);
void zsil_hook_stub_31(void);
void zsil_hook_stub_32(void);
void zsil_hook_stub_33(void);
void zsil_hook_stub_34(void);
void zsil_hook_stub_35(void);
void zsil_hook_stub_36(void);
void zsil_hook_stub_37(void);
void zsil_hook_stub_38(void);
void zsil_hook_stub_39(void);
void zsil_hook_stub_40(void);
void zsil_hook_stub_41(void);
void zsil_hook_stub_42(void);
void zsil_hook_stub_43(void);
void zsil_hook_stub_44(void);
void zsil_hook_stub_45(void);
void zsil_hook_stub_46(void);
void zsil_hook_stub_47(void);
void zsil_hook_stub_48(void);
void zsil_hook_stub_49(void);
void zsil_hook_stub_50(void);
void zsil_hook_stub_51(void);
void zsil_hook_stub_52(void);
void zsil_hook_stub_53(void);
void zsil_hook_stub_54(void);
void zsil_hook_stub_55(void);
void zsil_hook_stub_56(void);
void zsil_hook_stub_57(void);
void zsil_hook_stub_58(void);
void zsil_hook_stub_59(void);
void zsil_hook_stub_60(void);
void zsil_hook_stub_61(void);
void zsil_hook_stub_62(void);
void zsil_hook_stub_63(void);
void zsil_hook_stub_64(void);
void zsil_hook_stub_65(void);
void zsil_hook_stub_66(void);
void zsil_hook_stub_67(void);
void zsil_hook_stub_68(void);
void zsil_hook_stub_69(void);
void zsil_hook_stub_70(void);
void zsil_hook_stub_71(void);
void zsil_hook_stub_72(void);
void zsil_hook_stub_73(void);
void zsil_hook_stub_74(void);
void zsil_hook_stub_75(void);
void zsil_hook_stub_76(void);
void zsil_hook_stub_77(void);
void zsil_hook_stub_78(void);
void zsil_hook_stub_79(void);
void zsil_hook_stub_80(void);
void zsil_hook_stub_81(void);
void zsil_hook_stub_82(void);
void zsil_hook_stub_83(void);
void zsil_hook_stub_84(void);
void zsil_hook_stub_85(void);
void zsil_hook_stub_86(void);
void zsil_hook_stub_87(void);
void zsil_hook_stub_88(void);
void zsil_hook_stub_89(void);
void zsil_hook_stub_90(void);
void zsil_hook_stub_91(void);
void zsil_hook_stub_92(void);
void zsil_hook_stub_93(void);
void zsil_hook_stub_94(void);
void zsil_hook_stub_95(void);
void zsil_hook_stub_96(void);
void zsil_hook_stub_97(void);
void zsil_hook_stub_98(void);
void zsil_hook_stub_99(void);
void zsil_hook_stub_100(void);
void zsil_hook_stub_101(void);
void zsil_hook_stub_102(void);
void zsil_hook_stub_103(void);
void zsil_hook_stub_104(void);
void zsil_hook_stub_105(void);
void zsil_hook_stub_106(void);
void zsil_hook_stub_107(void);
void zsil_hook_stub_108(void);
void zsil_hook_stub_109(void);
void zsil_hook_stub_110(void);
void zsil_hook_stub_111(void);
void zsil_hook_stub_112(void);
void zsil_hook_stub_113(void);
void zsil_hook_stub_114(void);
void zsil_hook_stub_115(void);
void zsil_hook_stub_116(void);
void zsil_hook_stub_117(void);
void zsil_hook_stub_118(void);
void zsil_hook_stub_119(void);
void zsil_hook_stub_120(void);
void zsil_hook_stub_121(void);
void zsil_hook_stub_122(void);
void zsil_hook_stub_123(void);
void zsil_hook_stub_124(void);
void zsil_hook_stub_125(void);
void zsil_hook_stub_126(void);
void zsil_hook_stub_127(void);
void zsil_hook_stub_128(void);
void zsil_hook_stub_129(void);
void zsil_hook_stub_130(void);
void zsil_hook_stub_131(void);
void zsil_hook_stub_132(void);
void zsil_hook_stub_133(void);
void zsil_hook_stub_134(void);
void zsil_hook_stub_135(void);
void zsil_hook_stub_136(void);
void zsil_hook_stub_137(void);
void zsil_hook_stub_138(void);
void zsil_hook_stub_139(void);
void zsil_hook_stub_140(void);
void zsil_hook_stub_141(void);
void zsil_hook_stub_142(void);
void zsil_hook_stub_143(void);
void zsil_hook_stub_144(void);
void zsil_hook_stub_145(void);
void zsil_hook_stub_146(void);
void zsil_hook_stub_147(void);
void zsil_hook_stub_148(void);
void zsil_hook_stub_149(void);
void zsil_hook_stub_150(void);
void zsil_hook_stub_151(void);
void zsil_hook_stub_152(void);
void zsil_hook_stub_153(void);
void zsil_hook_stub_154(void);
void zsil_hook_stub_155(void);
void zsil_hook_stub_156(void);
void zsil_hook_stub_157(void);
void zsil_hook_stub_158(void);
void zsil_hook_stub_159(void);
void zsil_hook_stub_160(void);
void zsil_hook_stub_161(void);
void zsil_hook_stub_162(void);
void zsil_hook_stub_163(void);
void zsil_hook_stub_164(void);
void zsil_hook_stub_165(void);
void zsil_hook_stub_166(void);
void zsil_hook_stub_167(void);
void zsil_hook_stub_168(void);
void zsil_hook_stub_169(void);
void zsil_hook_stub_170(void);
void zsil_hook_stub_171(void);
void zsil_hook_stub_172(void);
void zsil_hook_stub_173(void);
void zsil_hook_stub_174(void);
void zsil_hook_stub_175(void);
void zsil_hook_stub_176(void);
void zsil_hook_stub_177(void);
void zsil_hook_stub_178(void);
void zsil_hook_stub_179(void);
void zsil_hook_stub_180(void);
void zsil_hook_stub_181(void);
void zsil_hook_stub_182(void);
void zsil_hook_stub_183(void);
void zsil_hook_stub_184(void);
void zsil_hook_stub_185(void);
void zsil_hook_stub_186(void);
void zsil_hook_stub_187(void);
void zsil_hook_stub_188(void);
void zsil_hook_stub_189(void);
void zsil_hook_stub_190(void);
void zsil_hook_stub_191(void);
void zsil_hook_stub_192(void);
void zsil_hook_stub_193(void);
void zsil_hook_stub_194(void);
void zsil_hook_stub_195(void);
void zsil_hook_stub_196(void);
void zsil_hook_stub_197(void);
void zsil_hook_stub_198(void);
void zsil_hook_stub_199(void);
void zsil_hook_stub_200(void);
void zsil_hook_stub_201(void);
void zsil_hook_stub_202(void);
void zsil_hook_stub_203(void);
void zsil_hook_stub_204(void);
void zsil_hook_stub_205(void);
void zsil_hook_stub_206(void);
void zsil_hook_stub_207(void);
void zsil_hook_stub_208(void);
void zsil_hook_stub_209(void);
void zsil_hook_stub_210(void);
void zsil_hook_stub_211(void);
void zsil_hook_stub_212(void);
void zsil_hook_stub_213(void);
void zsil_hook_stub_214(void);
void zsil_hook_stub_215(void);
void zsil_hook_stub_216(void);
void zsil_hook_stub_217(void);
void zsil_hook_stub_218(void);
void zsil_hook_stub_219(void);
void zsil_hook_stub_220(void);
void zsil_hook_stub_221(void);
void zsil_hook_stub_222(void);
void zsil_hook_stub_223(void);
void zsil_hook_stub_224(void);
void zsil_hook_stub_225(void);
void zsil_hook_stub_226(void);
void zsil_hook_stub_227(void);
void zsil_hook_stub_228(void);
void zsil_hook_stub_229(void);
void zsil_hook_stub_230(void);
void zsil_hook_stub_231(void);
void zsil_hook_stub_232(void);
void zsil_hook_stub_233(void);
void zsil_hook_stub_234(void);
void zsil_hook_stub_235(void);
void zsil_hook_stub_236(void);
void zsil_hook_stub_237(void);
void zsil_hook_stub_238(void);
void zsil_hook_stub_239(void);
void zsil_hook_stub_240(void);
void zsil_hook_stub_241(void);
void zsil_hook_stub_242(void);
void zsil_hook_stub_243(void);
void zsil_hook_stub_244(void);
void zsil_hook_stub_245(void);
void zsil_hook_stub_246(void);
void zsil_hook_stub_247(void);
void zsil_hook_stub_248(void);
void zsil_hook_stub_249(void);
void zsil_hook_stub_250(void);
void zsil_hook_stub_251(void);
void zsil_hook_stub_252(void);
void zsil_hook_stub_253(void);
void zsil_hook_stub_254(void);
void zsil_hook_stub_255(void);

static void *const gHookStubs[ZSIL_HOOK_STUB_COUNT] = {
    (void *)&zsil_hook_stub_0, (void *)&zsil_hook_stub_1, (void *)&zsil_hook_stub_2, (void *)&zsil_hook_stub_3,
    (void *)&zsil_hook_stub_4, (void *)&zsil_hook_stub_5, (void *)&zsil_hook_stub_6, (void *)&zsil_hook_stub_7,
    (void *)&zsil_hook_stub_8, (void *)&zsil_hook_stub_9, (void *)&zsil_hook_stub_10, (void *)&zsil_hook_stub_11,
    (void *)&zsil_hook_stub_12, (void *)&zsil_hook_stub_13, (void *)&zsil_hook_stub_14, (void *)&zsil_hook_stub_15,
    (void *)&zsil_hook_stub_16, (void *)&zsil_hook_stub_17, (void *)&zsil_hook_stub_18, (void *)&zsil_hook_stub_19,
    (void *)&zsil_hook_stub_20, (void *)&zsil_hook_stub_21, (void *)&zsil_hook_stub_22, (void *)&zsil_hook_stub_23,
    (void *)&zsil_hook_stub_24, (void *)&zsil_hook_stub_25, (void *)&zsil_hook_stub_26, (void *)&zsil_hook_stub_27,
    (void *)&zsil_hook_stub_28, (void *)&zsil_hook_stub_29, (void *)&zsil_hook_stub_30, (void *)&zsil_hook_stub_31,
    (void *)&zsil_hook_stub_32, (void *)&zsil_hook_stub_33, (void *)&zsil_hook_stub_34, (void *)&zsil_hook_stub_35,
    (void *)&zsil_hook_stub_36, (void *)&zsil_hook_stub_37, (void *)&zsil_hook_stub_38, (void *)&zsil_hook_stub_39,
    (void *)&zsil_hook_stub_40, (void *)&zsil_hook_stub_41, (void *)&zsil_hook_stub_42, (void *)&zsil_hook_stub_43,
    (void *)&zsil_hook_stub_44, (void *)&zsil_hook_stub_45, (void *)&zsil_hook_stub_46, (void *)&zsil_hook_stub_47,
    (void *)&zsil_hook_stub_48, (void *)&zsil_hook_stub_49, (void *)&zsil_hook_stub_50, (void *)&zsil_hook_stub_51,
    (void *)&zsil_hook_stub_52, (void *)&zsil_hook_stub_53, (void *)&zsil_hook_stub_54, (void *)&zsil_hook_stub_55,
    (void *)&zsil_hook_stub_56, (void *)&zsil_hook_stub_57, (void *)&zsil_hook_stub_58, (void *)&zsil_hook_stub_59,
    (void *)&zsil_hook_stub_60, (void *)&zsil_hook_stub_61, (void *)&zsil_hook_stub_62, (void *)&zsil_hook_stub_63,
    (void *)&zsil_hook_stub_64, (void *)&zsil_hook_stub_65, (void *)&zsil_hook_stub_66, (void *)&zsil_hook_stub_67,
    (void *)&zsil_hook_stub_68, (void *)&zsil_hook_stub_69, (void *)&zsil_hook_stub_70, (void *)&zsil_hook_stub_71,
    (void *)&zsil_hook_stub_72, (void *)&zsil_hook_stub_73, (void *)&zsil_hook_stub_74, (void *)&zsil_hook_stub_75,
    (void *)&zsil_hook_stub_76, (void *)&zsil_hook_stub_77, (void *)&zsil_hook_stub_78, (void *)&zsil_hook_stub_79,
    (void *)&zsil_hook_stub_80, (void *)&zsil_hook_stub_81, (void *)&zsil_hook_stub_82, (void *)&zsil_hook_stub_83,
    (void *)&zsil_hook_stub_84, (void *)&zsil_hook_stub_85, (void *)&zsil_hook_stub_86, (void *)&zsil_hook_stub_87,
    (void *)&zsil_hook_stub_88, (void *)&zsil_hook_stub_89, (void *)&zsil_hook_stub_90, (void *)&zsil_hook_stub_91,
    (void *)&zsil_hook_stub_92, (void *)&zsil_hook_stub_93, (void *)&zsil_hook_stub_94, (void *)&zsil_hook_stub_95,
    (void *)&zsil_hook_stub_96, (void *)&zsil_hook_stub_97, (void *)&zsil_hook_stub_98, (void *)&zsil_hook_stub_99,
    (void *)&zsil_hook_stub_100, (void *)&zsil_hook_stub_101, (void *)&zsil_hook_stub_102, (void *)&zsil_hook_stub_103,
    (void *)&zsil_hook_stub_104, (void *)&zsil_hook_stub_105, (void *)&zsil_hook_stub_106, (void *)&zsil_hook_stub_107,
    (void *)&zsil_hook_stub_108, (void *)&zsil_hook_stub_109, (void *)&zsil_hook_stub_110, (void *)&zsil_hook_stub_111,
    (void *)&zsil_hook_stub_112, (void *)&zsil_hook_stub_113, (void *)&zsil_hook_stub_114, (void *)&zsil_hook_stub_115,
    (void *)&zsil_hook_stub_116, (void *)&zsil_hook_stub_117, (void *)&zsil_hook_stub_118, (void *)&zsil_hook_stub_119,
    (void *)&zsil_hook_stub_120, (void *)&zsil_hook_stub_121, (void *)&zsil_hook_stub_122, (void *)&zsil_hook_stub_123,
    (void *)&zsil_hook_stub_124, (void *)&zsil_hook_stub_125, (void *)&zsil_hook_stub_126, (void *)&zsil_hook_stub_127,
    (void *)&zsil_hook_stub_128, (void *)&zsil_hook_stub_129, (void *)&zsil_hook_stub_130, (void *)&zsil_hook_stub_131,
    (void *)&zsil_hook_stub_132, (void *)&zsil_hook_stub_133, (void *)&zsil_hook_stub_134, (void *)&zsil_hook_stub_135,
    (void *)&zsil_hook_stub_136, (void *)&zsil_hook_stub_137, (void *)&zsil_hook_stub_138, (void *)&zsil_hook_stub_139,
    (void *)&zsil_hook_stub_140, (void *)&zsil_hook_stub_141, (void *)&zsil_hook_stub_142, (void *)&zsil_hook_stub_143,
    (void *)&zsil_hook_stub_144, (void *)&zsil_hook_stub_145, (void *)&zsil_hook_stub_146, (void *)&zsil_hook_stub_147,
    (void *)&zsil_hook_stub_148, (void *)&zsil_hook_stub_149, (void *)&zsil_hook_stub_150, (void *)&zsil_hook_stub_151,
    (void *)&zsil_hook_stub_152, (void *)&zsil_hook_stub_153, (void *)&zsil_hook_stub_154, (void *)&zsil_hook_stub_155,
    (void *)&zsil_hook_stub_156, (void *)&zsil_hook_stub_157, (void *)&zsil_hook_stub_158, (void *)&zsil_hook_stub_159,
    (void *)&zsil_hook_stub_160, (void *)&zsil_hook_stub_161, (void *)&zsil_hook_stub_162, (void *)&zsil_hook_stub_163,
    (void *)&zsil_hook_stub_164, (void *)&zsil_hook_stub_165, (void *)&zsil_hook_stub_166, (void *)&zsil_hook_stub_167,
    (void *)&zsil_hook_stub_168, (void *)&zsil_hook_stub_169, (void *)&zsil_hook_stub_170, (void *)&zsil_hook_stub_171,
    (void *)&zsil_hook_stub_172, (void *)&zsil_hook_stub_173, (void *)&zsil_hook_stub_174, (void *)&zsil_hook_stub_175,
    (void *)&zsil_hook_stub_176, (void *)&zsil_hook_stub_177, (void *)&zsil_hook_stub_178, (void *)&zsil_hook_stub_179,
    (void *)&zsil_hook_stub_180, (void *)&zsil_hook_stub_181, (void *)&zsil_hook_stub_182, (void *)&zsil_hook_stub_183,
    (void *)&zsil_hook_stub_184, (void *)&zsil_hook_stub_185, (void *)&zsil_hook_stub_186, (void *)&zsil_hook_stub_187,
    (void *)&zsil_hook_stub_188, (void *)&zsil_hook_stub_189, (void *)&zsil_hook_stub_190, (void *)&zsil_hook_stub_191,
    (void *)&zsil_hook_stub_192, (void *)&zsil_hook_stub_193, (void *)&zsil_hook_stub_194, (void *)&zsil_hook_stub_195,
    (void *)&zsil_hook_stub_196, (void *)&zsil_hook_stub_197, (void *)&zsil_hook_stub_198, (void *)&zsil_hook_stub_199,
    (void *)&zsil_hook_stub_200, (void *)&zsil_hook_stub_201, (void *)&zsil_hook_stub_202, (void *)&zsil_hook_stub_203,
    (void *)&zsil_hook_stub_204, (void *)&zsil_hook_stub_205, (void *)&zsil_hook_stub_206, (void *)&zsil_hook_stub_207,
    (void *)&zsil_hook_stub_208, (void *)&zsil_hook_stub_209, (void *)&zsil_hook_stub_210, (void *)&zsil_hook_stub_211,
    (void *)&zsil_hook_stub_212, (void *)&zsil_hook_stub_213, (void *)&zsil_hook_stub_214, (void *)&zsil_hook_stub_215,
    (void *)&zsil_hook_stub_216, (void *)&zsil_hook_stub_217, (void *)&zsil_hook_stub_218, (void *)&zsil_hook_stub_219,
    (void *)&zsil_hook_stub_220, (void *)&zsil_hook_stub_221, (void *)&zsil_hook_stub_222, (void *)&zsil_hook_stub_223,
    (void *)&zsil_hook_stub_224, (void *)&zsil_hook_stub_225, (void *)&zsil_hook_stub_226, (void *)&zsil_hook_stub_227,
    (void *)&zsil_hook_stub_228, (void *)&zsil_hook_stub_229, (void *)&zsil_hook_stub_230, (void *)&zsil_hook_stub_231,
    (void *)&zsil_hook_stub_232, (void *)&zsil_hook_stub_233, (void *)&zsil_hook_stub_234, (void *)&zsil_hook_stub_235,
    (void *)&zsil_hook_stub_236, (void *)&zsil_hook_stub_237, (void *)&zsil_hook_stub_238, (void *)&zsil_hook_stub_239,
    (void *)&zsil_hook_stub_240, (void *)&zsil_hook_stub_241, (void *)&zsil_hook_stub_242, (void *)&zsil_hook_stub_243,
    (void *)&zsil_hook_stub_244, (void *)&zsil_hook_stub_245, (void *)&zsil_hook_stub_246, (void *)&zsil_hook_stub_247,
    (void *)&zsil_hook_stub_248, (void *)&zsil_hook_stub_249, (void *)&zsil_hook_stub_250, (void *)&zsil_hook_stub_251,
    (void *)&zsil_hook_stub_252, (void *)&zsil_hook_stub_253, (void *)&zsil_hook_stub_254, (void *)&zsil_hook_stub_255,
};

#define ZSIL_HOOK_STUB_ASM(N) \
__asm__( \
    ".text\n" \
    ".p2align 2\n" \
    ".globl _zsil_hook_stub_" #N "\n" \
    "_zsil_hook_stub_" #N ":\n" \
    "adrp x17, _zsil_hook_records@PAGE\n" \
    "add x17, x17, _zsil_hook_records@PAGEOFF\n" \
    "ldr x17, [x17, #(" #N "*8)]\n" \
    "b _zsil_hook_trampoline\n" \
);

ZSIL_HOOK_STUB_ASM(0)
ZSIL_HOOK_STUB_ASM(1)
ZSIL_HOOK_STUB_ASM(2)
ZSIL_HOOK_STUB_ASM(3)
ZSIL_HOOK_STUB_ASM(4)
ZSIL_HOOK_STUB_ASM(5)
ZSIL_HOOK_STUB_ASM(6)
ZSIL_HOOK_STUB_ASM(7)
ZSIL_HOOK_STUB_ASM(8)
ZSIL_HOOK_STUB_ASM(9)
ZSIL_HOOK_STUB_ASM(10)
ZSIL_HOOK_STUB_ASM(11)
ZSIL_HOOK_STUB_ASM(12)
ZSIL_HOOK_STUB_ASM(13)
ZSIL_HOOK_STUB_ASM(14)
ZSIL_HOOK_STUB_ASM(15)
ZSIL_HOOK_STUB_ASM(16)
ZSIL_HOOK_STUB_ASM(17)
ZSIL_HOOK_STUB_ASM(18)
ZSIL_HOOK_STUB_ASM(19)
ZSIL_HOOK_STUB_ASM(20)
ZSIL_HOOK_STUB_ASM(21)
ZSIL_HOOK_STUB_ASM(22)
ZSIL_HOOK_STUB_ASM(23)
ZSIL_HOOK_STUB_ASM(24)
ZSIL_HOOK_STUB_ASM(25)
ZSIL_HOOK_STUB_ASM(26)
ZSIL_HOOK_STUB_ASM(27)
ZSIL_HOOK_STUB_ASM(28)
ZSIL_HOOK_STUB_ASM(29)
ZSIL_HOOK_STUB_ASM(30)
ZSIL_HOOK_STUB_ASM(31)
ZSIL_HOOK_STUB_ASM(32)
ZSIL_HOOK_STUB_ASM(33)
ZSIL_HOOK_STUB_ASM(34)
ZSIL_HOOK_STUB_ASM(35)
ZSIL_HOOK_STUB_ASM(36)
ZSIL_HOOK_STUB_ASM(37)
ZSIL_HOOK_STUB_ASM(38)
ZSIL_HOOK_STUB_ASM(39)
ZSIL_HOOK_STUB_ASM(40)
ZSIL_HOOK_STUB_ASM(41)
ZSIL_HOOK_STUB_ASM(42)
ZSIL_HOOK_STUB_ASM(43)
ZSIL_HOOK_STUB_ASM(44)
ZSIL_HOOK_STUB_ASM(45)
ZSIL_HOOK_STUB_ASM(46)
ZSIL_HOOK_STUB_ASM(47)
ZSIL_HOOK_STUB_ASM(48)
ZSIL_HOOK_STUB_ASM(49)
ZSIL_HOOK_STUB_ASM(50)
ZSIL_HOOK_STUB_ASM(51)
ZSIL_HOOK_STUB_ASM(52)
ZSIL_HOOK_STUB_ASM(53)
ZSIL_HOOK_STUB_ASM(54)
ZSIL_HOOK_STUB_ASM(55)
ZSIL_HOOK_STUB_ASM(56)
ZSIL_HOOK_STUB_ASM(57)
ZSIL_HOOK_STUB_ASM(58)
ZSIL_HOOK_STUB_ASM(59)
ZSIL_HOOK_STUB_ASM(60)
ZSIL_HOOK_STUB_ASM(61)
ZSIL_HOOK_STUB_ASM(62)
ZSIL_HOOK_STUB_ASM(63)
ZSIL_HOOK_STUB_ASM(64)
ZSIL_HOOK_STUB_ASM(65)
ZSIL_HOOK_STUB_ASM(66)
ZSIL_HOOK_STUB_ASM(67)
ZSIL_HOOK_STUB_ASM(68)
ZSIL_HOOK_STUB_ASM(69)
ZSIL_HOOK_STUB_ASM(70)
ZSIL_HOOK_STUB_ASM(71)
ZSIL_HOOK_STUB_ASM(72)
ZSIL_HOOK_STUB_ASM(73)
ZSIL_HOOK_STUB_ASM(74)
ZSIL_HOOK_STUB_ASM(75)
ZSIL_HOOK_STUB_ASM(76)
ZSIL_HOOK_STUB_ASM(77)
ZSIL_HOOK_STUB_ASM(78)
ZSIL_HOOK_STUB_ASM(79)
ZSIL_HOOK_STUB_ASM(80)
ZSIL_HOOK_STUB_ASM(81)
ZSIL_HOOK_STUB_ASM(82)
ZSIL_HOOK_STUB_ASM(83)
ZSIL_HOOK_STUB_ASM(84)
ZSIL_HOOK_STUB_ASM(85)
ZSIL_HOOK_STUB_ASM(86)
ZSIL_HOOK_STUB_ASM(87)
ZSIL_HOOK_STUB_ASM(88)
ZSIL_HOOK_STUB_ASM(89)
ZSIL_HOOK_STUB_ASM(90)
ZSIL_HOOK_STUB_ASM(91)
ZSIL_HOOK_STUB_ASM(92)
ZSIL_HOOK_STUB_ASM(93)
ZSIL_HOOK_STUB_ASM(94)
ZSIL_HOOK_STUB_ASM(95)
ZSIL_HOOK_STUB_ASM(96)
ZSIL_HOOK_STUB_ASM(97)
ZSIL_HOOK_STUB_ASM(98)
ZSIL_HOOK_STUB_ASM(99)
ZSIL_HOOK_STUB_ASM(100)
ZSIL_HOOK_STUB_ASM(101)
ZSIL_HOOK_STUB_ASM(102)
ZSIL_HOOK_STUB_ASM(103)
ZSIL_HOOK_STUB_ASM(104)
ZSIL_HOOK_STUB_ASM(105)
ZSIL_HOOK_STUB_ASM(106)
ZSIL_HOOK_STUB_ASM(107)
ZSIL_HOOK_STUB_ASM(108)
ZSIL_HOOK_STUB_ASM(109)
ZSIL_HOOK_STUB_ASM(110)
ZSIL_HOOK_STUB_ASM(111)
ZSIL_HOOK_STUB_ASM(112)
ZSIL_HOOK_STUB_ASM(113)
ZSIL_HOOK_STUB_ASM(114)
ZSIL_HOOK_STUB_ASM(115)
ZSIL_HOOK_STUB_ASM(116)
ZSIL_HOOK_STUB_ASM(117)
ZSIL_HOOK_STUB_ASM(118)
ZSIL_HOOK_STUB_ASM(119)
ZSIL_HOOK_STUB_ASM(120)
ZSIL_HOOK_STUB_ASM(121)
ZSIL_HOOK_STUB_ASM(122)
ZSIL_HOOK_STUB_ASM(123)
ZSIL_HOOK_STUB_ASM(124)
ZSIL_HOOK_STUB_ASM(125)
ZSIL_HOOK_STUB_ASM(126)
ZSIL_HOOK_STUB_ASM(127)
ZSIL_HOOK_STUB_ASM(128)
ZSIL_HOOK_STUB_ASM(129)
ZSIL_HOOK_STUB_ASM(130)
ZSIL_HOOK_STUB_ASM(131)
ZSIL_HOOK_STUB_ASM(132)
ZSIL_HOOK_STUB_ASM(133)
ZSIL_HOOK_STUB_ASM(134)
ZSIL_HOOK_STUB_ASM(135)
ZSIL_HOOK_STUB_ASM(136)
ZSIL_HOOK_STUB_ASM(137)
ZSIL_HOOK_STUB_ASM(138)
ZSIL_HOOK_STUB_ASM(139)
ZSIL_HOOK_STUB_ASM(140)
ZSIL_HOOK_STUB_ASM(141)
ZSIL_HOOK_STUB_ASM(142)
ZSIL_HOOK_STUB_ASM(143)
ZSIL_HOOK_STUB_ASM(144)
ZSIL_HOOK_STUB_ASM(145)
ZSIL_HOOK_STUB_ASM(146)
ZSIL_HOOK_STUB_ASM(147)
ZSIL_HOOK_STUB_ASM(148)
ZSIL_HOOK_STUB_ASM(149)
ZSIL_HOOK_STUB_ASM(150)
ZSIL_HOOK_STUB_ASM(151)
ZSIL_HOOK_STUB_ASM(152)
ZSIL_HOOK_STUB_ASM(153)
ZSIL_HOOK_STUB_ASM(154)
ZSIL_HOOK_STUB_ASM(155)
ZSIL_HOOK_STUB_ASM(156)
ZSIL_HOOK_STUB_ASM(157)
ZSIL_HOOK_STUB_ASM(158)
ZSIL_HOOK_STUB_ASM(159)
ZSIL_HOOK_STUB_ASM(160)
ZSIL_HOOK_STUB_ASM(161)
ZSIL_HOOK_STUB_ASM(162)
ZSIL_HOOK_STUB_ASM(163)
ZSIL_HOOK_STUB_ASM(164)
ZSIL_HOOK_STUB_ASM(165)
ZSIL_HOOK_STUB_ASM(166)
ZSIL_HOOK_STUB_ASM(167)
ZSIL_HOOK_STUB_ASM(168)
ZSIL_HOOK_STUB_ASM(169)
ZSIL_HOOK_STUB_ASM(170)
ZSIL_HOOK_STUB_ASM(171)
ZSIL_HOOK_STUB_ASM(172)
ZSIL_HOOK_STUB_ASM(173)
ZSIL_HOOK_STUB_ASM(174)
ZSIL_HOOK_STUB_ASM(175)
ZSIL_HOOK_STUB_ASM(176)
ZSIL_HOOK_STUB_ASM(177)
ZSIL_HOOK_STUB_ASM(178)
ZSIL_HOOK_STUB_ASM(179)
ZSIL_HOOK_STUB_ASM(180)
ZSIL_HOOK_STUB_ASM(181)
ZSIL_HOOK_STUB_ASM(182)
ZSIL_HOOK_STUB_ASM(183)
ZSIL_HOOK_STUB_ASM(184)
ZSIL_HOOK_STUB_ASM(185)
ZSIL_HOOK_STUB_ASM(186)
ZSIL_HOOK_STUB_ASM(187)
ZSIL_HOOK_STUB_ASM(188)
ZSIL_HOOK_STUB_ASM(189)
ZSIL_HOOK_STUB_ASM(190)
ZSIL_HOOK_STUB_ASM(191)
ZSIL_HOOK_STUB_ASM(192)
ZSIL_HOOK_STUB_ASM(193)
ZSIL_HOOK_STUB_ASM(194)
ZSIL_HOOK_STUB_ASM(195)
ZSIL_HOOK_STUB_ASM(196)
ZSIL_HOOK_STUB_ASM(197)
ZSIL_HOOK_STUB_ASM(198)
ZSIL_HOOK_STUB_ASM(199)
ZSIL_HOOK_STUB_ASM(200)
ZSIL_HOOK_STUB_ASM(201)
ZSIL_HOOK_STUB_ASM(202)
ZSIL_HOOK_STUB_ASM(203)
ZSIL_HOOK_STUB_ASM(204)
ZSIL_HOOK_STUB_ASM(205)
ZSIL_HOOK_STUB_ASM(206)
ZSIL_HOOK_STUB_ASM(207)
ZSIL_HOOK_STUB_ASM(208)
ZSIL_HOOK_STUB_ASM(209)
ZSIL_HOOK_STUB_ASM(210)
ZSIL_HOOK_STUB_ASM(211)
ZSIL_HOOK_STUB_ASM(212)
ZSIL_HOOK_STUB_ASM(213)
ZSIL_HOOK_STUB_ASM(214)
ZSIL_HOOK_STUB_ASM(215)
ZSIL_HOOK_STUB_ASM(216)
ZSIL_HOOK_STUB_ASM(217)
ZSIL_HOOK_STUB_ASM(218)
ZSIL_HOOK_STUB_ASM(219)
ZSIL_HOOK_STUB_ASM(220)
ZSIL_HOOK_STUB_ASM(221)
ZSIL_HOOK_STUB_ASM(222)
ZSIL_HOOK_STUB_ASM(223)
ZSIL_HOOK_STUB_ASM(224)
ZSIL_HOOK_STUB_ASM(225)
ZSIL_HOOK_STUB_ASM(226)
ZSIL_HOOK_STUB_ASM(227)
ZSIL_HOOK_STUB_ASM(228)
ZSIL_HOOK_STUB_ASM(229)
ZSIL_HOOK_STUB_ASM(230)
ZSIL_HOOK_STUB_ASM(231)
ZSIL_HOOK_STUB_ASM(232)
ZSIL_HOOK_STUB_ASM(233)
ZSIL_HOOK_STUB_ASM(234)
ZSIL_HOOK_STUB_ASM(235)
ZSIL_HOOK_STUB_ASM(236)
ZSIL_HOOK_STUB_ASM(237)
ZSIL_HOOK_STUB_ASM(238)
ZSIL_HOOK_STUB_ASM(239)
ZSIL_HOOK_STUB_ASM(240)
ZSIL_HOOK_STUB_ASM(241)
ZSIL_HOOK_STUB_ASM(242)
ZSIL_HOOK_STUB_ASM(243)
ZSIL_HOOK_STUB_ASM(244)
ZSIL_HOOK_STUB_ASM(245)
ZSIL_HOOK_STUB_ASM(246)
ZSIL_HOOK_STUB_ASM(247)
ZSIL_HOOK_STUB_ASM(248)
ZSIL_HOOK_STUB_ASM(249)
ZSIL_HOOK_STUB_ASM(250)
ZSIL_HOOK_STUB_ASM(251)
ZSIL_HOOK_STUB_ASM(252)
ZSIL_HOOK_STUB_ASM(253)
ZSIL_HOOK_STUB_ASM(254)
ZSIL_HOOK_STUB_ASM(255)

typedef struct HookCallSlot {
    ZsilHookFrame frame;
    ZsilHookRecord *rec;
    uint64_t savedX19;
    uint64_t savedX20;
    uint64_t savedX29;
    uint64_t savedX30;
    struct HookCallSlot *prevLanding;
} HookCallSlot;

static _Thread_local HookCallSlot gHookCallSlots[32];
static _Thread_local int gHookCallDepth;
static _Thread_local HookCallSlot *gHookLandingSlot;

HookCallSlot *hook_slot_enter(ZsilHookRecord *rec) {
    if (gHookCallDepth >= 32) return NULL;
    HookCallSlot *slot = &gHookCallSlots[gHookCallDepth++];
    memset(slot, 0, sizeof(*slot));
    slot->rec = rec;
    return slot;
}

void hook_slot_prepare_landing(HookCallSlot *slot) {
    if (!slot) return;
    slot->prevLanding = gHookLandingSlot;
    gHookLandingSlot = slot;
}

HookCallSlot *hook_slot_landing_slot(void) {
    return gHookLandingSlot;
}

void hook_slot_leave(HookCallSlot *slot) {
    if (!slot) return;
    if (gHookLandingSlot == slot) gHookLandingSlot = slot->prevLanding;
    if (gHookCallDepth > 0) gHookCallDepth--;
}

__asm__(
    ".text\n"
    ".p2align 2\n"
    ".globl _zsil_hook_trampoline\n"
    "_zsil_hook_trampoline:\n"
    "stp x19, x20, [sp, #-32]!\n"
    "stp x29, x30, [sp, #16]\n"
    "mov x19, x17\n"
    "sub sp, sp, #240\n"
    "stp x0, x1, [sp, #0]\n"
    "stp x2, x3, [sp, #16]\n"
    "stp x4, x5, [sp, #32]\n"
    "stp x6, x7, [sp, #48]\n"
    "str x8, [sp, #64]\n"
    "stp q0, q1, [sp, #80]\n"
    "stp q2, q3, [sp, #112]\n"
    "stp q4, q5, [sp, #144]\n"
    "stp q6, q7, [sp, #176]\n"
    "mov x0, x19\n"
    "bl _hook_slot_enter\n"
    "mov x20, x0\n"
    "cbz x20, 9f\n"
    "str x19, [x20, #240]\n"
    "ldr x0, [sp, #240]\n"
    "str x0, [x20, #248]\n"
    "ldr x0, [sp, #248]\n"
    "str x0, [x20, #256]\n"
    "ldr x0, [sp, #256]\n"
    "str x0, [x20, #264]\n"
    "ldr x0, [sp, #264]\n"
    "str x0, [x20, #272]\n"
    "ldp q0, q1, [sp, #0]\n"
    "stp q0, q1, [x20, #0]\n"
    "ldp q0, q1, [sp, #32]\n"
    "stp q0, q1, [x20, #32]\n"
    "ldp q0, q1, [sp, #64]\n"
    "stp q0, q1, [x20, #64]\n"
    "ldp q0, q1, [sp, #96]\n"
    "stp q0, q1, [x20, #96]\n"
    "ldp q0, q1, [sp, #128]\n"
    "stp q0, q1, [x20, #128]\n"
    "ldp q0, q1, [sp, #160]\n"
    "stp q0, q1, [x20, #160]\n"
    "ldr q0, [sp, #192]\n"
    "str q0, [x20, #192]\n"
    "ldr q0, [sp, #208]\n"
    "str q0, [x20, #208]\n"
    "ldr q0, [sp, #224]\n"
    "str q0, [x20, #224]\n"
    "ldr x0, [x20, #240]\n"
    "mov x1, x20\n"
    "add x2, sp, #272\n"
    "bl _zsil_hook_before\n"
    "cbz w0, 5f\n"
    "mov x0, x20\n"
    "bl _hook_slot_prepare_landing\n"
    "mov x9, x20\n"
    "ldr x10, [x9, #240]\n"
    "ldr x16, [x10, #0]\n"
    "ldp x0, x1, [x9, #0]\n"
    "ldp x2, x3, [x9, #16]\n"
    "ldp x4, x5, [x9, #32]\n"
    "ldp x6, x7, [x9, #48]\n"
    "ldr x8, [x9, #64]\n"
    "ldp q0, q1, [x9, #80]\n"
    "ldp q2, q3, [x9, #112]\n"
    "ldp q4, q5, [x9, #144]\n"
    "ldp q6, q7, [x9, #176]\n"
    "ldr x19, [x9, #248]\n"
    "ldr x20, [x9, #256]\n"
    "ldr x29, [x9, #264]\n"
    "adrp x17, _zsil_hook_landing@PAGE\n"
    "add x17, x17, _zsil_hook_landing@PAGEOFF\n"
    "mov x30, x17\n"
    "add sp, sp, #272\n"
    "br x16\n"
    "5:\n"
    "ldr x0, [x20, #240]\n"
    "mov x1, x20\n"
    "add x2, sp, #272\n"
    "bl _zsil_hook_after\n"
    "sub sp, sp, #32\n"
    "ldr x10, [x20, #208]\n"
    "str x10, [sp, #0]\n"
    "ldr q0, [x20, #224]\n"
    "str q0, [sp, #16]\n"
    "mov x0, x20\n"
    "bl _hook_slot_leave\n"
    "ldr x10, [x20, #248]\n"
    "ldr x11, [x20, #256]\n"
    "ldr x12, [x20, #264]\n"
    "ldr x13, [x20, #272]\n"
    "mov x19, x10\n"
    "mov x20, x11\n"
    "mov x29, x12\n"
    "mov x30, x13\n"
    "ldr q0, [sp, #16]\n"
    "ldr x0, [sp, #0]\n"
    "add sp, sp, #304\n"
    "ret\n"
    "9:\n"
    "ldr x16, [x19, #0]\n"
    "ldp x0, x1, [sp, #0]\n"
    "ldp x2, x3, [sp, #16]\n"
    "ldp x4, x5, [sp, #32]\n"
    "ldp x6, x7, [sp, #48]\n"
    "ldr x8, [sp, #64]\n"
    "ldp q0, q1, [sp, #80]\n"
    "ldp q2, q3, [sp, #112]\n"
    "ldp q4, q5, [sp, #144]\n"
    "ldp q6, q7, [sp, #176]\n"
    "ldr x9, [sp, #240]\n"
    "ldr x10, [sp, #248]\n"
    "ldr x11, [sp, #256]\n"
    "ldr x12, [sp, #264]\n"
    "mov x19, x9\n"
    "mov x20, x10\n"
    "mov x29, x11\n"
    "mov x30, x12\n"
    "add sp, sp, #272\n"
    "br x16\n"
    ".p2align 2\n"
    "_zsil_hook_landing:\n"
    "sub sp, sp, #32\n"
    "str x0, [sp, #0]\n"
    "str q0, [sp, #16]\n"
    "bl _hook_slot_landing_slot\n"
    "cbz x0, 7f\n"
    "mov x19, x0\n"
    "ldr x10, [sp, #0]\n"
    "str x10, [x19, #208]\n"
    "ldr q0, [sp, #16]\n"
    "str q0, [x19, #224]\n"
    "ldr x0, [x19, #240]\n"
    "mov x1, x19\n"
    "add x2, sp, #32\n"
    "bl _zsil_hook_after\n"
    "ldr x10, [x19, #208]\n"
    "str x10, [sp, #0]\n"
    "ldr q0, [x19, #224]\n"
    "str q0, [sp, #16]\n"
    "mov x0, x19\n"
    "bl _hook_slot_leave\n"
    "ldr x10, [x19, #248]\n"
    "ldr x11, [x19, #256]\n"
    "ldr x12, [x19, #264]\n"
    "ldr x13, [x19, #272]\n"
    "mov x19, x10\n"
    "mov x20, x11\n"
    "mov x29, x12\n"
    "mov x30, x13\n"
    "7:\n"
    "ldr q0, [sp, #16]\n"
    "ldr x0, [sp, #0]\n"
    "add sp, sp, #32\n"
    "ret\n"
);

#else

static void *const gHookStubs[ZSIL_HOOK_STUB_COUNT] = { NULL };

#endif

static int hook_is_float(uint8_t et) {
    return et == 0x0C || et == 0x0D;
}

static int64_t hook_sign_extend(uint64_t value, int bits) {
    uint64_t m = 1ULL << (bits - 1);
    return (int64_t)((value ^ m) - m);
}

typedef struct {
    uint8_t *pool;
    int poolCount;
    int poolCap;
} HookLiteralPool;

static int hook_relocate_insn(uint32_t in, uint64_t from, uint64_t to, uint32_t *out, HookLiteralPool *pool) {
    if (!out) return 0;
    if ((in & 0x7C000000u) == 0x14000000u) {
        int64_t off = hook_sign_extend(in & 0x03FFFFFFu, 26) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 27) || newOff >= (1LL << 27) || (newOff & 3)) return 0;
        *out = (in & 0xFC000000u) | ((uint32_t)(newOff >> 2) & 0x03FFFFFFu);
        return 1;
    }
    if ((in & 0xFF000010u) == 0x54000000u) {
        int64_t off = hook_sign_extend((in >> 5) & 0x7FFFFu, 19) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 20) || newOff >= (1LL << 20) || (newOff & 3)) return 0;
        *out = (in & 0xFF00001Fu) | (((uint32_t)(newOff >> 2) & 0x7FFFFu) << 5);
        return 1;
    }
    if ((in & 0x7E000000u) == 0x34000000u) {
        int64_t off = hook_sign_extend((in >> 5) & 0x7FFFFu, 19) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 20) || newOff >= (1LL << 20) || (newOff & 3)) return 0;
        *out = (in & 0xFF00001Fu) | (((uint32_t)(newOff >> 2) & 0x7FFFFu) << 5);
        return 1;
    }
    if ((in & 0x7E000000u) == 0x36000000u) {
        int64_t off = hook_sign_extend((in >> 5) & 0x3FFFu, 14) * 4;
        int64_t dest = (int64_t)from + off;
        int64_t newOff = dest - (int64_t)to;
        if (newOff < -(1LL << 15) || newOff >= (1LL << 15) || (newOff & 3)) return 0;
        *out = (in & 0xFFF8001Fu) | (((uint32_t)(newOff >> 2) & 0x3FFFu) << 5);
        return 1;
    }
    if ((in & 0x1F000000u) == 0x10000000u) {
        int64_t imm = (int64_t)(((in >> 5) & 0x7FFFFu) << 2 | ((in >> 29) & 3u));
        int isPage = (in & 0x80000000u) != 0;
        int64_t base = isPage ? (int64_t)(from & ~0xFFFULL) : (int64_t)from;
        int64_t dest = base + hook_sign_extend((uint64_t)imm, 21) * (isPage ? 4096 : 1);
        int64_t newBase = isPage ? (int64_t)(to & ~0xFFFULL) : (int64_t)to;
        int64_t newImm = dest - newBase;
        if (isPage) {
            if (newImm & 0xFFF) return 0;
            newImm >>= 12;
        }
        if (newImm < -(1LL << 20) || newImm >= (1LL << 20)) return 0;
        uint32_t u = (uint32_t)newImm;
        *out = (in & 0x9F00001Fu) | ((u & 3u) << 29) | (((u >> 2) & 0x7FFFFu) << 5);
        return 1;
    }
    if ((in & 0x3B000000u) == 0x18000000u) {
        int v = (int)((in >> 26) & 1);
        int opc = (int)((in >> 30) & 3);
        size_t size = 0;
        if (!v) {
            if (opc == 0) size = 4;
            else if (opc == 1) size = 8;
            else if (opc == 2) size = 4;
            else { *out = in; return 1; }
        } else {
            if (opc == 0) size = 4;
            else if (opc == 1) size = 8;
            else if (opc == 2) size = 16;
            else return 0;
        }
        if (!pool || !pool->pool || pool->poolCount >= pool->poolCap) return 0;
        int64_t off = hook_sign_extend((in >> 5) & 0x7FFFFu, 19) * 4;
        uint8_t *slot = pool->pool + (size_t)pool->poolCount * 16;
        memcpy(slot, (const void *)(uintptr_t)((int64_t)from + off), size);
        int64_t newOff = (int64_t)(uintptr_t)slot - (int64_t)to;
        if (newOff < -(1LL << 20) || newOff >= (1LL << 20) || (newOff & 3)) return 0;
        uint32_t imm19 = (uint32_t)(newOff >> 2) & 0x7FFFFu;
        *out = (in & ~(0x7FFFFu << 5)) | (imm19 << 5);
        pool->poolCount++;
        return 1;
    }
    *out = in;
    return 1;
}

int zsil_a64_relocate_insn(uint32_t in, uint64_t from, uint64_t to, uint32_t *out) {
    return hook_relocate_insn(in, from, to, out, NULL);
}

#define ZSIL_HOOK_TRAMPOLINE_SIZE 128

int zsil_a64_build_trampoline(uint8_t *base, void *target, int count)
{
    if (!base || !target || count < 1 || count > 4) return 0;
    memset(base, 0, ZSIL_HOOK_TRAMPOLINE_SIZE);
    HookLiteralPool pool = { base + 32, 0, 6 };
    uint32_t relocated[4];
    for (int i = 0; i < count; i++) {
        uint32_t in = 0;
        memcpy(&in, (const uint8_t *)target + i * 4, 4);
        if (!hook_relocate_insn(in, (uint64_t)(uintptr_t)target + (uint64_t)(i * 4), (uint64_t)(uintptr_t)(base + i * 4), &relocated[i], &pool)) return 0;
    }
    for (int i = 0; i < count; i++) memcpy(base + i * 4, &relocated[i], 4);
    size_t jmpOff = (size_t)count * 4;
    size_t litOff = (jmpOff + 8 + 7) & ~(size_t)7;
    uint32_t ldrInsn = 0x58000000u | (uint32_t)(((litOff - jmpOff) >> 2) << 5) | 17u;
    uint32_t brInsn = 0xD61F0220u;
    memcpy(base + jmpOff, &ldrInsn, 4);
    memcpy(base + jmpOff + 4, &brInsn, 4);
    uint64_t resume = (uint64_t)(uintptr_t)target + (uint64_t)count * 4;
    memcpy(base + litOff, &resume, 8);
    return 1;
}


static int hook_try_inline(void *methodInfo, void *stub, void **outOriginal)
{
    if (!methodInfo || !gInlineInstaller || !gInlineEnabled) return 0;
    void *target = *(void **)methodInfo;
    void *original = NULL;
    if (target && gInlineInstaller(target, stub, &original) && original) {
        *outOriginal = original;
        return 1;
    }
    return 0;
}

int zsil_hook_install(ZsilVm *vm, void *methodInfo, void *klassHandle, const char *targetLabel, ZsilMethod **prefixes, int prefixCount, ZsilMethod **postfixes, int postfixCount) {
    if (!vm || !methodInfo) return 0;
    if (!gHookStubs[0] && !(gSiteInstaller || gPointerInstaller || gInlineInstaller)) {
        zsil_shims_log(2, "%s: native method hooks are not available on this platform", targetLabel ? targetLabel : "?");
        return 0;
    }
    ZsilHostMethodInfo info;
    memset(&info, 0, sizeof(info));
    if (!vm->host.describe_method || vm->host.describe_method(vm->host.user, methodInfo, &info) != ZSIL_OK) {
        zsil_shims_log(2, "%s: method description unavailable", targetLabel ? targetLabel : "?");
        return 0;
    }
    if (info.paramCount > ZSIL_HOOK_MAX_PARAMS) {
        zsil_shims_log(2, "%s: too many parameters (%d)", targetLabel ? targetLabel : "?", info.paramCount);
        return 0;
    }
    if (info.returnEt == 0x11 || info.returnEt == 0x15) {
        zsil_shims_log(2, "%s: value-type return is not supported", targetLabel ? targetLabel : "?");
        return 0;
    }
    for (int i = 0; i < info.paramCount; i++) {
        if (info.params[i].et == 0x11 || info.params[i].et == 0x15) {
            zsil_shims_log(2, "%s: value-type parameter %d is not supported", targetLabel ? targetLabel : "?", i);
            return 0;
        }
    }
    if (prefixCount > ZSIL_HOOK_MAX_PATCHES || postfixCount > ZSIL_HOOK_MAX_PATCHES) return 0;
    int slot = -1;
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        if (!zsil_hook_records[i]) { slot = i; break; }
    }
    if (slot < 0) {
        zsil_shims_log(2, "%s: hook stub table is full", targetLabel ? targetLabel : "?");
        return 0;
    }
    ZsilHookRecord *rec = (ZsilHookRecord *)zsil_arena_alloc(vm, sizeof(ZsilHookRecord));
    if (!rec) return 0;
    rec->vm = vm;
    rec->methodInfo = methodInfo;
    rec->targetLabel = targetLabel && targetLabel[0] ? zsil_arena_strdup(vm, targetLabel) : NULL;
    rec->slot = slot;
    rec->isStatic = info.hasThis ? 0 : 1;
    rec->paramCount = info.paramCount;
    rec->returnEt = info.returnEt;
    rec->returnIsFloat = hook_is_float(info.returnEt);
    for (int i = 0; i < info.paramCount; i++) {
        rec->params[i].et = info.params[i].et;
        rec->params[i].byref = info.params[i].byref;
        if (info.params[i].name && info.params[i].name[0]) {
            rec->params[i].name = zsil_arena_strdup(vm, info.params[i].name);
        }
    }
    for (int i = 0; i < prefixCount; i++) rec->prefixes[rec->prefixCount++] = prefixes[i];
    for (int i = 0; i < postfixCount; i++) rec->postfixes[rec->postfixCount++] = postfixes[i];

    void *stub = gHookStubs[slot];
    zsil_hook_records[slot] = rec;
    void *original = NULL;
    int installed = 0;
    const char *mode = NULL;
    int modeCode = 0;
    if (hook_try_inline(methodInfo, stub, &original) && original) {
        installed = 1;
        mode = "inline patch";
        modeCode = 1;
    }
    if (!installed) {
        original = NULL;
        if (gSiteInstaller) {
            if (gSiteInstaller(methodInfo, stub, &original) && original) { installed = 1; mode = "call site"; modeCode = 2; }
        } else {
#if defined(__APPLE__) && defined(__aarch64__)
            extern int zs_hook_patched_method(const void *method, void *replacement, void **original);
            if (zs_hook_patched_method(methodInfo, stub, &original) && original) { installed = 1; mode = "call site"; modeCode = 2; }
#endif
        }
    }
    if (!installed && klassHandle && vm->host.patch_vtable) {
        original = NULL;
        int patched = vm->host.patch_vtable(vm->host.user, klassHandle, methodInfo, stub, &original);
        if (patched > 0 && original) {
            installed = 1;
            static char vtableMode[64];
            snprintf(vtableMode, sizeof(vtableMode), "vtable (%d classes)", patched);
            mode = vtableMode;
            modeCode = 3;
            if (gPointerInstaller) gPointerInstaller(methodInfo, stub, NULL);
            else {
#if defined(__APPLE__) && defined(__aarch64__)
                extern int zs_hook_il2cpp_method(const void *method, void *replacement, void **original);
                zs_hook_il2cpp_method(methodInfo, stub, NULL);
#endif
            }
        }
    }
    if (!installed) {
        original = NULL;
        if (gPointerInstaller) {
            if (gPointerInstaller(methodInfo, stub, &original) && original) { installed = 1; mode = "method pointer"; modeCode = 4; }
        } else {
#if defined(__APPLE__) && defined(__aarch64__)
            extern int zs_hook_il2cpp_method(const void *method, void *replacement, void **original);
            if (zs_hook_il2cpp_method(methodInfo, stub, &original) && original) { installed = 1; mode = "method pointer"; modeCode = 4; }
#endif
        }
    }
    if (!installed) {
        zsil_hook_records[slot] = NULL;
        zsil_shims_log(2, "%s: could not install native hook", targetLabel ? targetLabel : "?");
        return 0;
    }
    rec->original = original;
    rec->mode = modeCode;
    zsil_shims_log(1, "%s: installed native hook via %s", targetLabel ? targetLabel : "?", mode ? mode : "?");
    gHookSlotCount++;
    return 1;
}

static void hook_read_target_param(ZsilHookRecord *rec, ZsilHookFrame *frame, uint64_t *stackArgs,
                                    int *gp, int *fp, int *sp, int index, ZsilValue *out) {
    memset(out, 0, sizeof(*out));
    uint8_t et = rec->params[index].et;
    int byref = rec->params[index].byref;
    if (!byref && hook_is_float(et)) {
        uint64_t raw = 0;
        if (*fp < 8) {
            memcpy(&raw, frame->q[*fp], 8);
            (*fp)++;
        } else {
            raw = stackArgs ? stackArgs[(*sp)++] : 0;
        }
        if (et == 0x0C) {
            uint32_t lo = (uint32_t)raw;
            out->kind = ZSIL_V_R4;
            memcpy(&out->v.f, &lo, 4);
            out->size = 4;
        } else {
            out->kind = ZSIL_V_R8;
            memcpy(&out->v.d, &raw, 8);
            out->size = 8;
        }
        return;
    }
    uint64_t raw = 0;
    if (*gp < 8) {
        raw = frame->x[(*gp)++];
    } else {
        raw = stackArgs ? stackArgs[(*sp)++] : 0;
    }
    if (byref) {
        out->kind = ZSIL_V_BYREF;
        out->v.p = (void *)(uintptr_t)raw;
        out->size = 8;
        return;
    }
    switch (et) {
        case 0x02: out->kind = ZSIL_V_I4; out->v.i = (raw & 0xFF) ? 1 : 0; break;
        case 0x04: out->kind = ZSIL_V_I4; out->v.i = (int8_t)(raw & 0xFF); break;
        case 0x05: out->kind = ZSIL_V_I4; out->v.i = (uint8_t)(raw & 0xFF); break;
        case 0x06: out->kind = ZSIL_V_I4; out->v.i = (int16_t)(raw & 0xFFFF); break;
        case 0x07: out->kind = ZSIL_V_I4; out->v.i = (uint16_t)(raw & 0xFFFF); break;
        case 0x08: out->kind = ZSIL_V_I4; out->v.i = (int32_t)(raw & 0xFFFFFFFFu); break;
        case 0x09: out->kind = ZSIL_V_I4; out->v.i = (int32_t)(uint32_t)(raw & 0xFFFFFFFFu); break;
        case 0x0A:
        case 0x0B:
        case 0x18:
        case 0x19: out->kind = ZSIL_V_I8; out->v.i = (int64_t)raw; break;
        default:
            out->kind = ZSIL_V_HOST;
            out->v.p = (void *)(uintptr_t)raw;
            break;
    }
    out->size = 8;
}

static ZsilStatus hook_invoke_patch(ZsilVm *vm, ZsilHookRecord *rec, ZsilHookFrame *frame, ZsilValue *targs, ZsilMethod *method, ZsilValue *outRet) {
    ZsilMethodDef *def = method ? method->def : NULL;
    if (!def) return ZSIL_ERR_FORMAT;
    if (def->parsed != 2 && zsil_method_def_parse(vm, def) != ZSIL_OK) return ZSIL_ERR_FORMAT;
    int pc = def->paramCount;
    if (pc > 16) return ZSIL_ERR_UNSUPPORTED;
    ZsilValue args[16];
    memset(args, 0, sizeof(args));
    int64_t scratch[16];
    memset(scratch, 0, sizeof(scratch));
    int positional = 0;
    for (int i = 0; i < pc; i++) {
        const char *name = (def->paramNames && def->paramNames[i]) ? def->paramNames[i] : "";
        if (strcmp(name, "__instance") == 0) {
            args[i].kind = ZSIL_V_HOST;
            args[i].v.p = (void *)(uintptr_t)frame->x[0];
            args[i].size = 8;
        } else if (strcmp(name, "__result") == 0) {
            args[i].kind = ZSIL_V_BYREF;
            args[i].v.p = &rec->result;
            args[i].size = 8;
        } else if (strcmp(name, "__state") == 0 || strcmp(name, "__originalMethod") == 0 || strncmp(name, "___", 3) == 0) {
            args[i].kind = ZSIL_V_OBJ;
        } else {
            int found = -1;
            for (int j = 0; j < rec->paramCount; j++) {
                if (rec->params[j].name && name[0] && strcmp(rec->params[j].name, name) == 0) { found = j; break; }
            }
            if (found < 0 && positional < rec->paramCount) found = positional;
            positional++;
            if (found >= 0 && found < rec->paramCount) {
                args[i] = targs[found];
                if (def->paramTypes && def->paramTypes[i] && def->paramTypes[i]->et == 0x10 && args[i].kind != ZSIL_V_BYREF) {
                    args[i].kind = ZSIL_V_BYREF;
                    args[i].v.p = &scratch[i];
                    args[i].aux = NULL;
                    args[i].size = 8;
                }
            } else if (def->paramTypes && def->paramTypes[i]) {
                args[i].kind = ZSIL_V_OBJ;
            }
        }
    }
    ZsilMethodInst *inst = zsil_method_inst_get(vm, method, NULL, 0);
    if (!inst) return ZSIL_ERR_FORMAT;
    memset(outRet, 0, sizeof(*outRet));
    return zsil_exec_method(vm, inst, NULL, args, pc, outRet);
}

static int gHookNesting;

static int hook_record_is_valid(ZsilHookRecord *rec) {
    if (!rec) return 0;
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        if (zsil_hook_records[i] == rec) return 1;
    }
    return 0;
}

#if defined(__APPLE__)
static uintptr_t hook_stack_headroom(void) {
    void *stackAddr = pthread_get_stackaddr_np(pthread_self());
    size_t stackSize = pthread_get_stacksize_np(pthread_self());
    if (!stackAddr || stackSize == 0) return (uintptr_t)-1;
    uintptr_t bottom = (uintptr_t)stackAddr - (uintptr_t)stackSize;
    char probe = 0;
    uintptr_t here = (uintptr_t)&probe;
    return here > bottom ? here - bottom : 0;
}

static int hook_stack_headroom_ok(void) {
    uintptr_t headroom = hook_stack_headroom();
    if (headroom == (uintptr_t)-1) return 1;
    return headroom >= (uintptr_t)0x18000;
}
#endif

int zsil_hook_before(ZsilHookRecord *rec, ZsilHookFrame *frame, uint64_t *stackArgs) {
    if (!hook_record_is_valid(rec) || !rec->vm) return 1;
    rec->callCount++;
    ZsilVm *vm = rec->vm;
    if (rec->callCount == 1) {
#if defined(__APPLE__)
        zsil_shims_log(1, "%s: hook invoked (stack headroom %lu bytes)", rec->targetLabel ? rec->targetLabel : "?", (unsigned long)hook_stack_headroom());
#else
        zsil_shims_log(1, "%s: hook invoked", rec->targetLabel ? rec->targetLabel : "?");
#endif
    }
#if defined(__APPLE__)
    if (!pthread_main_np()) {
        if (rec->callCount == 1) {
            zsil_shims_log(2, "%s: hook called off the main thread, patches skipped", rec->targetLabel ? rec->targetLabel : "?");
        }
        return 1;
    }
    if (!hook_stack_headroom_ok()) {
        rec->lowStack = 1;
        if (rec->callCount == 1) {
            zsil_shims_log(2, "%s: low stack headroom, patches skipped", rec->targetLabel ? rec->targetLabel : "?");
        }
        return 1;
    }
    rec->lowStack = 0;
#endif
    if (gHookNesting > 16) return 1;
    gHookNesting++;
    ZsilValue targs[ZSIL_HOOK_MAX_PARAMS];
    memset(targs, 0, sizeof(targs));
    int gp = rec->isStatic ? 0 : 1;
    int fp = 0;
    int sp = 0;
    if (!stackArgs) stackArgs = (uint64_t *)((uint8_t *)frame + 272);
    for (int i = 0; i < rec->paramCount; i++) {
        hook_read_target_param(rec, frame, stackArgs, &gp, &fp, &sp, i, &targs[i]);
    }
    rec->skipped = 0;
    memset(rec->result, 0, sizeof(rec->result));
    for (int i = 0; i < rec->prefixCount; i++) {
        ZsilValue ret;
        memset(&ret, 0, sizeof(ret));
        ZsilMethod *pm = rec->prefixes[i];
        ZsilStatus st = hook_invoke_patch(vm, rec, frame, targs, pm, &ret);
        if (st != ZSIL_OK) {
            const char *reason = st == ZSIL_ERR_THROWN ? zsil_exception_message(&vm->thrown) : vm->error;
            zsil_shims_log(2, "%s: prefix %s failed: status %d %s", rec->targetLabel ? rec->targetLabel : "?", pm->name ? pm->name : "?", (int)st, reason ? reason : "");
            vm->hasThrown = 0;
            return 1;
        }
        int isBoolReturn = pm->def && pm->def->parsed == 2 && pm->def->returnType && pm->def->returnType->et == 0x02;
        if (isBoolReturn && zsil_value_as_i64(&ret) == 0) {
            rec->skipped = 1;
            return 0;
        }
    }
    return 1;
}

void zsil_hook_after(ZsilHookRecord *rec, ZsilHookFrame *frame, uint64_t *stackArgs) {
    if (!hook_record_is_valid(rec) || !rec->vm) return;
    ZsilVm *vm = rec->vm;
#if defined(__APPLE__)
    if (!pthread_main_np()) return;
    if (rec->lowStack) {
        rec->lowStack = 0;
        return;
    }
#endif
    if (gHookNesting > 0) gHookNesting--;
#if defined(__APPLE__)
    if (!hook_stack_headroom_ok()) return;
#endif
    if (rec->returnEt == 0x01) {
        rec->skipped = 1;
    } else if (!rec->skipped) {
        memset(rec->result, 0, sizeof(rec->result));
        if (rec->returnIsFloat) {
            memcpy(rec->result, frame->retQ, rec->returnEt == 0x0C ? 4 : 8);
        } else {
            memcpy(rec->result, &frame->retX, 8);
        }
    }
    if (rec->postfixCount > 0) {
        ZsilValue targs[ZSIL_HOOK_MAX_PARAMS];
        memset(targs, 0, sizeof(targs));
        int gp = rec->isStatic ? 0 : 1;
        int fp = 0;
        int sp = 0;
        if (!stackArgs) stackArgs = (uint64_t *)((uint8_t *)frame + 272);
        for (int i = 0; i < rec->paramCount; i++) {
            hook_read_target_param(rec, frame, stackArgs, &gp, &fp, &sp, i, &targs[i]);
        }
        for (int i = 0; i < rec->postfixCount; i++) {
            ZsilValue ret;
            memset(&ret, 0, sizeof(ret));
            ZsilStatus st = hook_invoke_patch(vm, rec, frame, targs, rec->postfixes[i], &ret);
            if (st != ZSIL_OK) {
                const char *reason = st == ZSIL_ERR_THROWN ? zsil_exception_message(&vm->thrown) : vm->error;
                zsil_shims_log(2, "%s: postfix %s failed: status %d %s", rec->targetLabel ? rec->targetLabel : "?", rec->postfixes[i]->name ? rec->postfixes[i]->name : "?", (int)st, reason ? reason : "");
                vm->hasThrown = 0;
            }
        }
    }
    if (rec->returnEt == 0x01) return;
    if (rec->returnIsFloat) {
        if (rec->returnEt == 0x0C) memcpy(frame->retQ, rec->result, 4);
        else memcpy(frame->retQ, rec->result, 8);
    } else {
        memcpy(&frame->retX, rec->result, 8);
    }
}

void zsil_hook_report(int *outRecordCount, int *outCallCount) {
    int calls = 0;
    for (int i = 0; i < ZSIL_HOOK_STUB_COUNT; i++) {
        ZsilHookRecord *rec = (ZsilHookRecord *)zsil_hook_records[i];
        if (rec) calls += rec->callCount;
    }
    if (outRecordCount) *outRecordCount = gHookSlotCount;
    if (outCallCount) *outCallCount = calls;
}
