# hybris-bridge on Redmi K40S (munch / SM8250-AC / Adreno 650)

把 PaeoniaOS 的 `hybris-bridge` 移植到 munch：用隔离命名空间在宿主进程内直接加载高通
Adreno 厂商图形栈（`libEGL_adreno` / `libGLESv2_adreno` / `libgsl` / `libllvm-glnext`），
目标是在没有 Android 运行时的进程里出图。

## 2026-12-22 真机状态（21181a0d 实测）

```
ns_load_live_batch(8 个 DSO)   PASS  rc=0
EGL 入口 / GLES 入口           PASS （26 个函数指针全部取到）
eglGetDisplay                 FAIL  err=0x3000 EGL_NOT_INITIALIZED
```

即整套厂商图形栈已经在宿主进程里加载、重定位、构造完成；剩下的是 EGL 内部平台表的自举。

## 三个关键点

1) **闭包缺口一次算全**：用 `dijun_loader_audit_elf_closure(..., audit_only)` 收集全部未解析名，
   8 DSO 整栈做到 `未解析强符号=0 / 未知重定位=0 / rc=0`。不要"跑一次死一个符号"。

2) **宿主垫片** `munch_bionic_host_shim.c`：语义等价的转发 glibc（~88 项），数据符号自备
   （`in6addr_any`），ABI 不兼容的（`stat`/`dirent`/`socket` 族）明确返回 `ENOSYS` 而不是假装成功。

3) **两个加载器级致命坑**（见本目录 patch）：
   - `DIJUN_NO_TCB=1`：不要切 `TPIDR_EL0` 到 bionic TCB。厂商库回调宿主 `malloc` 时 glibc 会按
     自己的 TCB 布局解析 TLS，直接把栈踩穿（现象：`str xzr,[sp]` 时 sp=0）。
   - `DIJUN_SKIP_INIT=libc++.so`：libc++ 的 iostream/locale 全局构造依赖 bionic 运行时，在宿主上必崩；
     符号照常解析，只跳过 `DT_INIT/INIT_ARRAY`。

## EGL 平台表为什么是空的（当前卡点）

`libEGL_adreno.so` 的 `eglGetDisplay` 只是薄壳：

```asm
eglGetDisplay:
    bl   <platform_ctx>      ; 内部上下文
    ldr  x1, [x0, #16]       ; 真·eglGetDisplay
    cbz  x1, ret_null        ; 空表 → 静默 NULL（eglGetError 还留着 0x3000）
    br   x1
```

内部上下文首次使用时自举：`dlopen("libGLESv2_adreno.so")` → `dlsym(h,"InitEsx")` →
把表首字段写成 `1000`（`InitEsx` 校验 `== 0x3e8`）→ `InitEsx(table)` 回填。
裸 `dlopen` 落到宿主 libc 上必然失败，表就永远空着。

修法：让 `dlopen/dlsym` 走桥接层命名空间（桥接层 `bionic_dlopen` 已实现，但要求
`dijun_bionic_ns_set_active()` 已被调用；垫片里另有一份等价兜底）。

## 源码

`gfx-selftest.c`（真机自检 + `--audit`/`--probe` + 崩溃定位器）、`munch_bionic_host_shim.c`、
`build-hybris-munch.sh`、`gen_gles_syms_munch.py`、`check_closure.py` 因体积较大，
当前版本（2026-12-22）随任务存档包分发，下一轮整理后逐文件入库。

复现步骤见存档包内 `README.md`：工具链在持久卷 `/home/user/harmony-munch/toolchain`，
产物在 `build/hybris/`，上机只 `adb push` + `adb shell` 运行，不写分区。
