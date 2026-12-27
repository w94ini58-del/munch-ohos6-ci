/* AccessToken bypass.
 * 枚举对照（access_token_basic_type.h）：ATokenTypeEnum TOKEN_HAP=0/TOKEN_NATIVE=1/TOKEN_SHELL=2；
 * PermissionState PERMISSION_DENIED=-1 / PERMISSION_GRANTED=0。
 * r266: VerifyAccessToken 必须返 PERMISSION_GRANTED(0)，此前误返 1（既非 0 也非 -1）= 拒权，
 *       BMS VerifyCallingPermissionForAll 判 deny，GetBundleInfoV9 被拦。
 * r267: 令牌类型按进程分链。foundation/BMS 桩需要非 HAP(NATIVE=1) 通过 IsSystemApp/IsNativeTokenType；
 *       appspawn 的 SetAppAccessToken 要求 GetTokenTypeFlag==TOKEN_HAP(0)，否则 spawn 返 0xd00000e。
 *       init 仅在 appspawn 链 setenv MUNCH_AT_HAP=1；其余进程默认 NATIVE=1。 */
extern char *getenv(const char *);
static int munch_token_type(void) { return getenv("MUNCH_AT_HAP") ? 0 : 1; }
int GetTokenTypeFlag(unsigned int tokenId) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit16GetTokenTypeFlagEj");
int GetTokenTypeFlag(unsigned int tokenId){ (void)tokenId; return munch_token_type(); }
int GetTokenType(unsigned int tokenId) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit12GetTokenTypeEj");
int GetTokenType(unsigned int tokenId){ (void)tokenId; return munch_token_type(); }
int VerifyAccessToken(unsigned int tokenId,const void* perm) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit17VerifyAccessTokenEjRKNSt3__h12basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEE");
int VerifyAccessToken(unsigned int tokenId,const void* perm){ (void)tokenId;(void)perm; return 0; }
/* r287: permission_verification.cpp:68 调三参重载 VerifyAccessToken(tokenId, perm, bool)，
 *       此前只桩两参，foundation/AAFwk 三参调用落到真实 sdk，tokenId=0 → DENIED。
 *       只补这一个实际被 abilityms_unlock 引用的三参重载；两个四参 Ejj 重载零调用方，
 *       r285 全量加上后 BMS 宿主 HapVerify 段 Parcel 析构崩溃（布局/体积暴露），故剔除。 */
int VerifyAccessToken3(unsigned int tokenId,const void* perm,int boolFlag) __asm__("_ZN4OHOS8Security11AccessToken14AccessTokenKit17VerifyAccessTokenEjRKNSt3__h12basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEEb");
int VerifyAccessToken3(unsigned int tokenId,const void* perm,int boolFlag){ (void)tokenId;(void)perm;(void)boolFlag; return 0; }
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

/* r268: token_setproc bypass. SetSelfTokenID 打开内核令牌设备节点 ioctl 写当前进程令牌，
 *       隔离环境无该设备 → open 失败返 ACCESS_TOKEN_OPEN_ERROR(-2)，appspawn
 *       SetAppAccessToken 据此返 APPSPAWN_ACCESS_TOKEN_INVALID(0xd00000e)。
 *       该调用只是把令牌登记到内核，用户态隔离环境不建模；直接返 ACCESS_TOKEN_OK(0)。
 *       符号为 libtokensetproc_shared.z.so 导出的纯 C（extern "C"），未被 C++ 改名。 */
int SetSelfTokenID(unsigned long long tokenID) { (void)tokenID; return 0; }

/* r270: seccomp 过滤旁路。r269 子进程回包 result=0 后瞬间被 SIGKILL(9)，日志窗口无任何
 *       Ark/IPC/加载器痕迹，也无 wait child timeout / child crash；秒级超时不成立，
 *       判为子进程内 app_normal 过滤策略在首个被禁 syscall 上 KILL_PROCESS 自毙。
 *       SetSeccompPolicyWithName 由 libseccomp.z.so 导出、在 libappspawn_common 为未定义(U)，
 *       与 SetSelfTokenID 同走 LD_PRELOAD U-GOT 拦截；直接返 1(成功)，不在子进程装任何过滤。
 *       签名 bool SetSeccompPolicyWithName(int type, const char *name)。 */
int SetSeccompPolicyWithName(int type, const char *name) { (void)type; (void)name; return 1; }

/* r269: appspawn 沙箱钩子旁路。STAGE_CHILD_EXECUTE 注册的 SetAppSandboxProperty 内部做
 *       unshare(CLONE_NEWNS)+bind mount+/mnt 建目录+DEC 下发；隔离环境根盘只读、无
 *       /mnt 可写目录、无 /dev/dec，stage31 沙箱挂载失败(0xD000008)，子进程退出。
 *       该钩子经 GLOB_DAT 取地址注册到 module_engine，LD_PRELOAD 桩在全局作用域优先
 *       解析此符号，直接返 0 跳过整套沙箱（不做 mount namespace/绑定挂载/DEC），
 *       子进程沿用 appspawn 守护进程的命名空间视图继续拉起。
 *       mangled: SetAppSandboxProperty(TagAppSpawnMgr*, TagAppSpawningCtx*) */
int SetAppSandboxPropertyStub(void *content, void *property)
    __asm__("_Z21SetAppSandboxPropertyP14TagAppSpawnMgrP17TagAppSpawningCtx");
int SetAppSandboxPropertyStub(void *content, void *property) { (void)content; (void)property; return 0; }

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
