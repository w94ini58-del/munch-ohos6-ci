/* AccessToken bypass: pretend every caller is a native system process (TOKEN_NATIVE=1). */
int GetTokenTypeFlag(unsigned int tokenId) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit16GetTokenTypeFlagEj");
int GetTokenTypeFlag(unsigned int tokenId){ (void)tokenId; return 1; }
int GetTokenType(unsigned int tokenId) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit12GetTokenTypeEj");
int GetTokenType(unsigned int tokenId){ (void)tokenId; return 1; }
int VerifyAccessToken(unsigned int tokenId,const void* perm) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit17VerifyAccessTokenEjRKNSt3__h12basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEE");
int VerifyAccessToken(unsigned int tokenId,const void* perm){ (void)tokenId;(void)perm; return 1; }
int GetNativeTokenInfo(unsigned int tokenId,void *info) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit18GetNativeTokenInfoEjRNS1_15NativeTokenInfoE");
int GetNativeTokenInfo(unsigned int tokenId,void *info){ (void)tokenId; if(info){ unsigned long long *p=(unsigned long long*)info; p[0]=0;p[1]=0;p[2]=0;p[3]=0; } return 0; }
/* ServiceChecker bypass: chroot runs under u:r:magisk:s0, which never matches OH service_contexts. */
#define SC(n) __asm__("_ZN14ServiceChecker" #n)
#define SCA "@PLT_UNUSED@"
int AddServiceCheck_impl(void*a,const void*b,const void*c) __asm__("_ZN14ServiceChecker15AddServiceCheckERKNSt3__h12basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEES8_");
int AddServiceCheck_impl(void*a,const void*b,const void*c){(void)a;(void)b;(void)c;return 0;}
int AddRemoteServiceCheck_impl(void*a,const void*b,const void*c) __asm__("_ZN14ServiceChecker21AddRemoteServiceCheckERKNSt3__h12basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEES8_");
int AddRemoteServiceCheck_impl(void*a,const void*b,const void*c){(void)a;(void)b;(void)c;return 0;}
int GetServiceCheck_impl(void*a,const void*b,const void*c) __asm__("_ZN14ServiceChecker15GetServiceCheckERKNSt3__h12basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEES8_");
int GetServiceCheck_impl(void*a,const void*b,const void*c){(void)a;(void)b;(void)c;return 0;}
int GetRemoteServiceCheck_impl(void*a,const void*b,const void*c) __asm__("_ZN14ServiceChecker21GetRemoteServiceCheckERKNSt3__h12basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEES8_");
int GetRemoteServiceCheck_impl(void*a,const void*b,const void*c){(void)a;(void)b;(void)c;return 0;}
int ListServiceCheck_impl(void*a,const void*b) __asm__("_ZN14ServiceChecker16ListServiceCheckERKNSt3__h12basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEE");
int ListServiceCheck_impl(void*a,const void*b){(void)a;(void)b;return 0;}
int CheckPerm_impl(void*a,const void*b,const void*c,const void*d) __asm__("_ZN14ServiceChecker9CheckPermERKNSt3__h12basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEES8_S6_");
int CheckPerm_impl(void*a,const void*b,const void*c,const void*d){(void)a;(void)b;(void)c;(void)d;return 0;}

/* r262: InitHapToken bypass. 隔离环境无种子令牌，foundation tokenId=0，令牌服务 SA3503
 * 对新安装包签发 HAP 令牌返回 201=PERMISSION_DENIED，BMS 回滚 8519711。
 * kit 层直接返 ERR_OK(0) 并清零 out-param，使安装流程继续落库。
 * AArch64 静态类方法（无 this）约定：x0=HapInfoParams&, x1=HapPolicyParams&,
 * x2=AccessTokenIDEx&, x3=HapInfoCheckResult&；w0=int32 错误码。 */
int InitHapToken4(const void* info, const void* policy, void* tokenIDEx, void* checkResult)
    __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit12InitHapTokenERKNS1_13HapInfoParamsERNS1_15HapPolicyParamsERNS1_15AccessTokenIDExERNS1_18HapInfoCheckResultE");
int InitHapToken4(const void* info, const void* policy, void* tokenIDEx, void* checkResult)
{
    (void)info; (void)policy;
    if (tokenIDEx) { unsigned long long *p = (unsigned long long *)tokenIDEx; p[0]=0; p[1]=0; }
    if (checkResult) ((char *)checkResult)[0] = 0;
    return 0;
}
int InitHapToken3(const void* info, const void* policy, void* tokenIDEx)
    __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit12InitHapTokenERKNS1_13HapInfoParamsERNS1_15HapPolicyParamsERNS1_15AccessTokenIDExE");
int InitHapToken3(const void* info, const void* policy, void* tokenIDEx)
{
    (void)info; (void)policy;
    if (tokenIDEx) { unsigned long long *p = (unsigned long long *)tokenIDEx; p[0]=0; p[1]=0; }
    return 0;
}

/* r263 兜底（离线预备，未上机）：令牌 tokenId=0 场景下，安装/卸载/重装链路上
 * 对 UpdateHapToken / DeleteToken 做零值成功桩；GetHapTokenInfo 属查询类，
 * 暂不拦截，待 r262 真机日志确认是否真被调用且返回错。 */
int UpdateHapToken3(void* tokenIDEx, const void* updateInfo, const void* policy)
    __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit14UpdateHapTokenERNS1_15AccessTokenIDExERKNS1_19UpdateHapInfoParamsERKNS1_15HapPolicyParamsE");
int UpdateHapToken3(void* tokenIDEx, const void* updateInfo, const void* policy)
{
    (void)updateInfo; (void)policy;
    if (tokenIDEx) { unsigned long long *p=(unsigned long long*)tokenIDEx; p[0]=0; p[1]=0; }
    return 0;
}
int UpdateHapToken4(void* tokenIDEx, const void* updateInfo, const void* policy, void* checkResult)
    __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit14UpdateHapTokenERNS1_15AccessTokenIDExERKNS1_19UpdateHapInfoParamsERKNS1_15HapPolicyParamsERNS1_18HapInfoCheckResultE");
int UpdateHapToken4(void* tokenIDEx, const void* updateInfo, const void* policy, void* checkResult)
{
    (void)updateInfo; (void)policy;
    if (tokenIDEx) { unsigned long long *p=(unsigned long long*)tokenIDEx; p[0]=0; p[1]=0; }
    if (checkResult) ((char*)checkResult)[0]=0;
    return 0;
}
int DeleteToken1(unsigned int tokenId)
    __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit11DeleteTokenEj");
int DeleteToken1(unsigned int tokenId){ (void)tokenId; return 0; }
int DeleteToken2(unsigned int tokenId, unsigned int isAll)
    __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit11DeleteTokenEjb");
int DeleteToken2(unsigned int tokenId, unsigned int isAll){ (void)tokenId;(void)isAll; return 0; }
