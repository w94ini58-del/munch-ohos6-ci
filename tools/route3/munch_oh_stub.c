/* SPDX-License-Identifier: Apache-2.0
 * munch_oh_stub.c — donor OH 进程缺口符号桩库（route3, r132 版）。
 *
 * r132：删除 A 组全部 27 个 Configuration/Convert 空桩；真实现来自
 * munchlib/libconfiguration.z.so（donor platformsdk 原库）。空实现会遮蔽真库
 * 符号：构造/GetName 不写返回值 -> 未初始化 std::string -> 析构 free 垃圾指针
 * -> musl 堆损坏/arena 锁活锁，foundation 全线卡死。
 * 保留：B/D 组 _ZTH TLS guard；C 组 gcov 空桩。
 */
__attribute__((used)) static void munch_stub_void(void) {}
#define STUB(MANGLED)                                                   \
    __asm__(".globl " MANGLED "\n"                                     \
            ".set " MANGLED ", munch_stub_void\n"                      \
            ".type " MANGLED ",@function")
/* ---------- B/D 组：TLS guard 空包装（_ZTH） ---------- */
STUB("_ZTHN4OHOS5Rosen7DmUtils8HoldLock10lockStatusE");
STUB("_ZTH19g_latestEventStatus");
STUB("_ZTH28g_scenarioSupportCheckResult");
STUB("_ZTHN4OHOS3Ace23MultiThreadBuildManager16isParallelizeUI_E");
STUB("_ZTHN4OHOS3Ace9Framework16IFunctionBinding7runtimeE");
STUB("_ZTHN4OHOS3Ace9Framework20JsiDeclarativeEngine4obj_E");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils12skipCrowTestE");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils14ermsResultCodeE");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils14isSandBoxCloneE");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils14skipStartOtherE");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils19startSpecifiedBySCBE");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils23isWantWithAppCloneIndexE");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils27ermsSupportBackToCallerFlagE");
STUB("_ZTHN4OHOS5AAFwk17StartAbilityUtils8skipErmsE");
STUB("_ZTHN3ark2os4unix6memory5futex11current_tidE");
STUB("_ZTHN5panda2os4unix6memory5futex11current_tidE");
/* ---------- C 组：gcov 覆盖率空桩 ---------- */
STUB("__gcov_dump");
STUB("__gcov_flush");
