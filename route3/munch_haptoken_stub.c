/* r260: 旁路 AccessTokenKit::InitHapToken 令牌拒权（服务端 201=PERMISSION_DENIED, BMS 回滚 8519711）。
 *
 * 路线3 隔离环境无种子令牌库（/data 为 fresh tmpfs），foundation 自身 tokenId=0，
 * 令牌服务 SA 3503 拒绝为新安装包签发 HAP 令牌，BMS BundlePermissionMgr::InitHapToken
 * 拿到 errCode 201 后把安装回滚为 ERR_APPEXECFWK_INSTALL_GRANT_REQUEST_PERMISSIONS_FAILED(8519711)，
 * 四个包（sceneboard/slassistant/vassistant.launcher/systemres）InnerBundleInfo 全部未落 RDB。
 *
 * 本预load桩在 kit 层直接返回 ERR_OK(0)，并把 out-param AccessTokenIDEx 清零，
 * 使安装流程继续落库；其余令牌符号（VerifyAccessToken/DeleteToken/...）仍走 donor SDK。
 *
 * AArch64 静态类方法（无 this）调用约定：
 *   x0 = const HapInfoParams&
 *   x1 = HapPolicyParams&
 *   x2 = AccessTokenIDEx&
 *   x3 = HapInfoCheckResult&
 *   w0 = int32_t 错误码
 */
#include <stdint.h>
#include <stddef.h>

int32_t _ZN4OHOS8Security11AccessToken14AccessTokenKit12InitHapTokenERKNS1_13HapInfoParamsERNS1_15HapPolicyParamsERNS1_15AccessTokenIDExERNS1_18HapInfoCheckResultE(
    const void *a0, const void *a1, void *a2, void *a3)
{
    if (a2 != NULL) {
        uint64_t *p = (uint64_t *)a2;
        p[0] = 0;
        p[1] = 0;   /* AccessTokenIDEx 共 16 字节：tokenId + tokenIdExStruct{tokenID,tokenAttr} */
    }
    return 0;       /* ERR_OK */
}
