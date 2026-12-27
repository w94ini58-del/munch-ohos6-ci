/* r264 OS-account stub.
 *
 * 背景：donor BMS (libbms.z.so, SA:401) 编译为 ACCOUNT_ENABLE=true，NEEDED 并导入
 * OHOS::AccountSA::OsAccountManager 一组静态方法；但根盘没有 OS 账户服务 SA（只有分布式
 * 账户 SA:200）。AccountHelper::GetCurrentActiveUserId / GetDefaultActivatedOsAccount 调
 * 用 OsAccountManager 时 IPC 失败，返回 INVALID_USERID(-2)，BMS 按无效 userId 查不到
 * 安装在 user 0 的包，ability 解析失败（RESOLVE_ABILITY_ERR 2097152 / 10104001）。
 *
 * 本桩沿用 libmunch_at_stub 的 LD_PRELOAD 拦截方式，对上述静态方法返回单用户默认值：
 * 前台/激活用户 = 0，账户已完成/已验证/前台为真，类型 NORMAL(0)，错误码 ERR_OK=0；
 * 安装约束 enabled=false（无企业/隐私空间约束，否则 BMS 禁止安装）。
 * AArch64 静态类方法无 this：x0=第1参, x1=第2参 ...；w0=int32 错误码。out-ptr 全部 NULL 守卫。
 * 注意：vector<OsAccountInfo> 与 std::string 为非平凡 ABI，桩不构造/不写这些对象，只返回
 * 成功；QueryAllCreated 先留空向量，下次真机观察 BMS 是否需要回填 user 0。
 */

static void set_i(int *p, int v) { if (p) *p = v; }
static void set_b(char *p, int v) { if (p) *p = (v != 0); }

/* GetForegroundOsAccountLocalId(int& localId) -> int */
int os_fg(int *localId)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager29GetForegroundOsAccountLocalIdERi");
int os_fg(int *localId) { set_i(localId, 0); return 0; }

/* GetDefaultActivatedOsAccount(int& localId) -> int */
int os_def(int *id)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager28GetDefaultActivatedOsAccountERi");
int os_def(int *id) { set_i(id, 0); return 0; }

/* GetDefaultActivatedOsAccount(uint64_t displayId, int& localId) -> int */
int os_def2(unsigned long long displayId, int *id)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager28GetDefaultActivatedOsAccountEmRi");
int os_def2(unsigned long long displayId, int *id) { (void)displayId; set_i(id, 0); return 0; }

/* IsOsAccountCompleted(int id, bool& completed) -> int */
int os_completed(int id, char *out)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager20IsOsAccountCompletedEiRb");
int os_completed(int id, char *out) { (void)id; set_b(out, 1); return 0; }

/* IsOsAccountVerified(int id, bool& verified) -> int */
int os_verified(int id, char *out)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager19IsOsAccountVerifiedEiRb");
int os_verified(int id, char *out) { (void)id; set_b(out, 1); return 0; }

/* IsOsAccountForeground(int id, bool& foreground) -> int */
int os_foreground(int id, char *out)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager21IsOsAccountForegroundEiRb");
int os_foreground(int id, char *out) { (void)id; set_b(out, 1); return 0; }

/* GetOsAccountType(int id, OsAccountType& type) -> int; OsAccountType 枚举按 int 对齐 */
int os_type(int id, int *out)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager16GetOsAccountTypeEiRNS0_13OsAccountTypeE");
int os_type(int id, int *out) { (void)id; set_i(out, 0); return 0; }

/* QueryAllCreatedOsAccounts(vector<OsAccountInfo>& accounts) -> int; 留空向量 */
int os_query_all(void *vec)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager25QueryAllCreatedOsAccountsERNSt3__h6vectorINS0_13OsAccountInfoENS2_9allocatorIS4_EEEE");
int os_query_all(void *vec) { (void)vec; return 0; }

/* CheckOsAccountConstraintEnabled(int id, const string& name, bool& enabled) -> int.
 * AccountHelper::CheckOsAccountConstraintEnabled 返回 isEnabled；约束 enabled=true 时
 * BMS 判定该用户被禁止安装应用（ERR_APPEXECFWK_INSTALL_FAILED_ACCOUNT_CONSTRAINT,
 * 真机码 8519786，日志 "user 0 is not allowed to install app"）。单用户无企业/隐私空间
 * 约束，必须返回 enabled=false(0)，否则主应用 HAP 全部在安装提交前回滚。 */
int os_constraint(int id, const void *name, char *out)
    __asm__("_ZN4OHOS9AccountSA16OsAccountManager31CheckOsAccountConstraintEnabledEiRKNSt3__h12basic_stringIcNS2_11char_traitsIcEENS2_9allocatorIcEEEERb");
int os_constraint(int id, const void *name, char *out) { (void)id; (void)name; set_b(out, 0); return 0; }

/* ============================================================================
 * r279 修复：AppExecFwk::OsAccountManagerWrapper (AMS/agentmgr 侧) 包装类桩。
 *
 * 与上面 AccountSA::OsAccountManager（BMS 侧）是两套符号。
 * 【关键】头文件 os_account_manager_wrapper.h 中这些方法全部是 **static** 静态方法，
 * 没有 this 指针；r278 误按实例方法多加了一个 leading this（x0），导致真实形参整体
 * 右移一个寄存器：vector 引用被从 x1（垃圾值）读取，写 [x1] 直接 SIG11
 * （r278 真机：agentmgr OnAddSystemAbility(401) -> RegisterBundleEventCallback ->
 *   QueryAllCreatedOsAccounts 桩+0x4c24 str x8,[x1] 崩 addr=0x7ef4e68b50）。
 *
 * AArch64 静态方法寄存器映射：x0=第1参, x1=第2参, x2=第3参；w0=int32 返回。
 * 语义对齐上游 OS_ACCOUNT_PART_ENABLED 关闭的默认分支：
 *   - QueryActiveOsAccountIds：回填 [0]（默认活动账号 user0）。
 *   - QueryAllCreatedOsAccounts：留空向量，仅返回 ERR_OK（上游默认分支不清不填）。
 *   - GetOsAccountLocalIdFromProcess：out=0；FromUid：out=0；Exists：id==0 为真。
 * ========================================================================== */

/* r293: 回填空向量（三指针全 NULL）。早期版本用静态 g_active_ids[1] 作为 vector
 * begin/end/cap，调用方 vector 析构时 deallocate(静态指针) 会 free 到非堆地址、
 * 损坏堆元数据，后续在 Parcel 析构期表现为野指针 SIG11（foundation pid710）。
 * libc++ 空 vector 三指针 NULL，析构 deallocate(NULL) 为安全空操作。上游
 * QueryActiveOsAccountIds 空集时 GetCurrentActiveAccountId 记 no accounts 返 0，行为等价。 */

/* 向 vector<int>（libc++ {begin,end,cap} 三指针）写空向量；x0=vec */
static void fill_vec_i(void *vec)
{
    if (!vec) return;
    int **pv = (int **)vec;
    pv[0] = 0;
    pv[1] = 0;
    pv[2] = 0;
}

/* static QueryActiveOsAccountIds(vector<int>& ids) -> int */
int wa_active(void *vec)
    __asm__("_ZN4OHOS10AppExecFwk23OsAccountManagerWrapper23QueryActiveOsAccountIdsERNSt3__h6vectorIiNS2_9allocatorIiEEEE");
int wa_active(void *vec) { fill_vec_i(vec); return 0; }

/* static QueryAllCreatedOsAccounts(vector<int>& ids) -> int；留空向量 */
int wa_all_created(void *vec)
    __asm__("_ZN4OHOS10AppExecFwk23OsAccountManagerWrapper25QueryAllCreatedOsAccountsERNSt3__h6vectorIiNS2_9allocatorIiEEEE");
int wa_all_created(void *vec) { (void)vec; return 0; }

/* static GetCurrentActiveAccountId() -> int (localId) */
int wa_cur_id(void)
    __asm__("_ZN4OHOS10AppExecFwk23OsAccountManagerWrapper25GetCurrentActiveAccountIdEv");
int wa_cur_id(void) { return 0; }

/* donor 实测（libappms SetUserIdInfo 反汇编 1bba44-1bba50）：本版 OsAccountManagerWrapper
 * 按**实例方法**传参，x0=this(忽略)，w1=uid，x2=&localId；不是上游新版的静态约定。
 * GetOsAccountLocalIdFromUid(int uid, int& localId) -> int */
int wa_uid(void *self, int uid, int *out)
    __asm__("_ZN4OHOS10AppExecFwk23OsAccountManagerWrapper26GetOsAccountLocalIdFromUidEiRi");
int wa_uid(void *self, int uid, int *out) { (void)self; (void)uid; set_i(out, 0); return 0; }

/* GetOsAccountLocalIdFromProcess(int& localId) -> int；r278 实测 out=x1 */
int wa_proc(void *self, int *out)
    __asm__("_ZN4OHOS10AppExecFwk23OsAccountManagerWrapper30GetOsAccountLocalIdFromProcessERi");
int wa_proc(void *self, int *out) { (void)self; set_i(out, 0); return 0; }

/* IsOsAccountExists(int id, bool& exists) -> int；实例约定 out=x2 */
int wa_exists(void *self, int id, char *out)
    __asm__("_ZN4OHOS10AppExecFwk23OsAccountManagerWrapper17IsOsAccountExistsEiRb");
int wa_exists(void *self, int id, char *out) { (void)self; (void)id; set_b(out, 1); return 0; }
