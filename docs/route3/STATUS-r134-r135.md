# Route3 r134 -> r135 (2026-12-25)

## r134 ❌ LD_PRELOAD first attempt (libc + pthread polling)
- Patcher library compiled normally (-nostdlib but calling libc PLT: open/read/mprotect/pthread_create), appended LAST in PRE_RENDER.
- Computed load bias as `map_start - file_offset_of_r_xp` (= start - 0x26f000), but PT_LOAD has offset 0x26f234 / vaddr 0x270234 (delta 0x1000), so base was +0x1000 wrong.
- Result on device: render crash unchanged at `librender_service.z.so+0x2bb68c NotifyRpHgmFrameRate` PC 0x7f980fb68c; **no `[RSPATCH]` marker at all** in r134_render.log / r134_log.txt.

## r135 ✅ raw-syscall constructor + correct load_bias
- Rewrote `munch_rspatch.c`: no libc refs, no DT_NEEDED, only SYS_openat/SYS_read/SYS_write/SYS_close/SYS_mprotect via `svc #0`. `readelf -d`: SONAME, INIT_ARRAY, RELACOUNT=1 only.
- `try_patch` synchronously in constructor: reads whole `/proc/self/maps` (256KB static buf), locates `librender_service.z.so` line with `<addr>-<end> r--p 00000000` -> load_bias = that start; verifies `base + 0x2bb5e4` falls inside r-xp segment and first word == `0xd503237f` (pacibsp); mprotect page RWX, writes `mov w0,wzr; ret` (0x2a1f03e0, 0xd65f03c0), flush dc cvau/dsb ish/ic ivau, restores RX; prints `[RSPATCH] ...` markers to fd 2.
- PRE_RENDER now puts `/data/munchlib/libmunch_rspatch.z.so` FIRST; banner `ROUTE3 R135 PID1` / `R135 结果`.
- Image: `boot-route3-r135.img` 201,326,592B sha256 `a51843835915f6f025b21dbcfd5095ae26c8496fb7676ca593b0b1f687fb7052`, CDN https://aka.doubaocdn.com/s/zUGMXJyS91 .
- Device run (serial 21181a0d, fastboot boot only): `BOOT_OK` 05:17:11; HTTP 200 at 05:18:53.
  - Main log: `ROUTE3 R135 PID1`, `/dev/ashmem maj=10 min=60 mknod r=0`, `munchlib 27 files`, `spawn render pid=661`, `R135 结果：主链全 PASS`.
  - render log: `[RSPATCH] ctor start` / first process `librender_service not in maps`; second: `[RSPATCH] base=0000007f82c00000`, `[RSPATCH] NotifyRpHgmFrameRate -> mov w0,wzr; ret OK`; then `ScreenManager init Success`, `MainProcess Run`, `Vsync| RequestNextVSync: First vsync is requested, name: rs`, `CreateVirtualScreen PCVirtualScreen 1920x1080`, `RSLogicalDisplayRenderNode ctor`; **no SIG 11**, `[D] render pid=661 alive=yes`.
  - Soak: ~18 min later HTTP 200, `/diag`=OK, tick 2200+, hilogd/samgr/hdf_devmgr/hdf_composer/devmgr/at/acct/installs/render/foundation/ohui/touchtest all `alive=yes`.
- Remaining noise (non-fatal): HISYSEVENT_TRANSPORT errno=2, APS SA 65958 missing, virtual screenId 4294967295, EGL/HM_GPU hvgr0 unavailable.

## SA:4606 / libwms.z.so finding
- foundation logs `SA:4606 dlopen libwms.z.so failed: No such file or directory`.
- Verified donor `system.img` (4.0G; dump.erofs `/system/lib64` 2687 entries vs system-full 2677 files) has NO `libwms.z.so`; also absent in vendor/chip_prod/sys_prod/anco_hmos. Only client libs (`libwms_broker_*`, `libwm.z.so`) exist.
- OpenHarmony BUILD.gn: `if (scene_board_enabled) { group("libwms") { deps = [] } } else { ohos_shared_library("libwms") }`. HarmonyOS NEXT uses **SceneBoard** instead of native libwms; 4606 dlopen failure is expected, not a missing-lib bug. Standard OH app windows need SceneBoard (ArkTS) later.
