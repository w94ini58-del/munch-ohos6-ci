# Route 3 独立 OpenHarmony（K40S/munch）进展 r144–r238

形态：自编 boot.img 裸 PID1 启动真实 OH 用户态，只复用 Android 下游 4.19.325 内核与 KGSL/ION/msm_drm 驱动；只 `fastboot boot` 免写盘，原厂 Android 17 的 `/boot` 未动。

## 已真机 PASS 的链路
- r144–r147：downstream msm_drm `/dev/dri/card0`、KGSL `/dev/kgsl-3d0`（Adreno 650）、ION `/dev/ion`；Mesa Turnip-KGSL 25.1.0 枚举 Adreno 650。
- r148–r152：OH_Drawing 1080x2400 位图（r149 起零拷贝直写 ION dma-buf 纹理）→ Turnip 全屏采样 → ION 双缓冲 → KMS page-flip，57–60fps；r152 全屏 1:1 正向直出，四角验证 UPRIGHT PASS。
- r153–r155：4x4 桌面壳 + 状态栏 + 大号北京时间 + Dock + 页码点；UTC+8 日期进位；cust(sda28) 持久化 epoch + HTTP `/settime?epoch=` 主机对时，桌面显示正确北京时间。
- r156–r157：磁贴打开独立应用页、BACK 返回；NOTES 点选行高亮；CALC 4x4 键盘表达式/结果；uinput 虚拟触摸自动巡演。

## r158–r196：应用页与真实数据通道（逐轮真机 PASS，均自动 /reboot 回 Android）
- r158–r159：CALC 改 4x4 键盘（12.5+3=15.5），界面清洁版。
- r160–r161：SETTINGS 真实背光滑条 `/sys/class/panel0-backlight/brightness`（64..2047，RAW 1804 / 87%）。
- r162–r163：MUSIC 播放进度页（NIGHT WALK）。
- r164：PHOTOS 9 缩略图 + 大预览。
- r165：FILES 真实读取 `/data/munchlib` 目录列表（8 行真实文件、白框选中）。
- r166：CALENDAR 真实月历（2027 JANUARY、31 天、TODAY 25、PREV/NEXT 翻月）。
- r167–r170：PHONE 真实 `/proc`（RAM 819/7595MB、UPTIME、LOAD、8 核、KERNEL 4.19.325-cip131-st15-perf+、ARCH aarch64）。
- r171–r172：CAMERA 扫描 `/dev/video*`（0 节点，NO CAMERA NODE / 0 VIDEO NODES + 绿色快门）。
- r173–r181：验证 OH 内 loopback TCP 不可用（connect+write 成功、init 回 65B，UI FIONREAD 恒 0 / EAGAIN），改走本进程真实数据。
- r182–r184：跨进程共享文件（init 写 `/ohos/data/munchlib/r3_live.txt` 成功，chroot 内 UI stat/open ENOENT）→ 弃用。
- r185：BROWSER 改本进程实时读 `/proc` 组装 `LOCAL INFO 112 BYTES`（UPTIME/LOAD/MEM/TASKS/TIME UTC8）。
- r186：BROWSER TIME 行显式 UTC+8；新增 WEATHER 页（`/sys/class/thermal` ENOENT）。
- r187：WEATHER 回退 KGSL sysfs，chroot 内全 -1，init 外层能枚举 `/sys/class/kgsl/kgsl-3d0`。
- r188：STORE 页 `SYSTEM INVENTORY LIVE`：真实计数 `/system/lib64`=2677、`/data/munchlib`=35、`/system/bin`=374；KGSL 在 chroot 仍 ENOENT。
- r189：init 在 chroot 外代读 KGSL sysfs 成功（40.3℃ / 150MHz / 6%），写四路径成功，但 UI 全部 ENOENT。
- r190：init 改写 `/ohos/dev/r3_sys.txt`，UI 侧仍 ENOENT。
- r191：新增 init→UI 继承 fd 9 共享内存通道（`/ohos/tmp/.r3shm`，ftruncate 4096 + mmap MAP_SHARED，fork 前 `shm_ensure()`，子进程 dup2 到 9）。
- r192：fstat 确认 fd 9 为 4096B 普通共享文件，但内容全 0。
- r193：init 改 `pwrite(g_shm_fd, sb, sn, 0)` + 读回自检，确认文件内容写入；定位 r192 读到 0 是 UI 首读早于 init tick 1 首次写入。
- r194：UI 进入 WEATHER/STORE/PHONE 页后每 1.5s 静默重读 fd 9。**WEATHER 显示真实 KGSL 传感器：ADRENO 650 GPU TEMP 39.9℃ / CLK 150MHz / BUSY 6%**。
- r195：payload 扩展 `gpu_temp gpu_clk gpu_busy batt battst`，init 代读 `/sys/class/power_supply/battery/{capacity,status}`；**PHONE 显示 BATTERY 100% CHARGING（NODE INIT-SHM）+ 绿色电量条**。
- r196：三个空壳页改为真实扫描页：GALLERY 扫描 `/system/lib64` + `/data/munchlib`（0 图片文件 / 共 2714 文件 / 9 格 EMPTY 占位）、VIDEO 扫描 `/dev/video*` 与 `/dev/dri` 节点数、MAPS 扫描 `/dev` gnss/gps/location 节点（无则离线网格 `NO GNSS NODE`）。**16 个磁贴全部为真实页面，通用空壳清零**。

## r197–r200：状态栏真实系统遥测 + 真实位图资产（逐轮真机 PASS，均自动 /reboot）
- r197：fd9 payload 加入 cpukhz/batmv（init 代读 cpu4 scaling_cur_freq、battery voltage_now），桌面状态栏改为真实电量条 + `2.4G 36C 100%`；截图发现左侧文字重叠。
- r198：修复状态栏重叠（时间右对齐、电池条左移、信息合并为单条右对齐），r198_shot3.png 目视 PASS，56–61fps。
- r199：新增 R3I1 自研位图资产格式（magic+w+h+RGB888）与 3 张 240x240 资产（sea/sunset/forest）；load_r3pic 解码为 RGBA8888→OH_Drawing_BitmapCreateFromPixels→CanvasDrawBitmapRect 线性缩放。PHOTOS 页改为真实位图大预览 + 3x3 缩略图，目视 PASS。
- r200：GALLERY 把 .r3i 计入图片资产并绘制 3x3 真实缩略图（3 IMAGE FILES / SCANNED 2717 FILES），目视 PASS。

## r201–r209：SOC 热区 + 网络遥测 + FILES 子目录 + PNG/JPEG 解码 + GALLERY 真实相册（逐轮真机 PASS，均自动 /reboot）
- r201：fd9 payload 加入 `cputemp/netup/nettot/wlan/wlanmac`（init 在 chroot 外扫 `/sys/class/thermal/thermal_zone*/temp` 取最高温，扫 `/sys/class/net/*/operstate` 统计 up/total 并取 wlan0/wlan1 状态与 MAC）；BROWSER 页底部新增 `NETWORK KERNEL VIEW` 面板。实测 `cputemp 66–67℃`、`IFACES UP 1 OF 9`、`WLAN0 NA`、`MAC NA`。目视 PASS。
- r202：WEATHER 页 GPU 卡片下新增 `SOC THERMAL MAX` 卡片（≥55℃ 变红 + `CPU 2.4G`）。实测 ADRENO 650 GPU TEMP 38.7℃ / CLK 150MHZ / BUSY 4%，SOC THERMAL MAX 67.4℃。目视 PASS。
- r203：FILES 升级为真实目录浏览器：目录优先、DIR 蓝点、`../` UP 返回、路径标题与 `N DIR N FILES`；init 递归拷贝 `/munchlib`（新增 `PICS/` 子目录含 3 张 r3i）。uinput 自动 tap FILES→tap 第一行进入 PICS，实拍 `DATA/MUNCHLIB/PICS / 0 DIR 3 FILES / ../ UP / PIC-FOREST-SEA-SUNSET 168K`，目视 PASS。
- r204：自研标准 PNG 解码器（signature/IHDR/IDAT/IEND + zlib inflate + 5 种行滤波，支持 8bit RGB/RGBA 非隔行）接入 `-lz`；新增 3 张真 PNG 资产 `PICS/png_{sky,city,peak}.png`（240x240），PHOTOS 页改用 `draw_png()` 显示大预览 + 3x3 缩略图。日志 `png loaded /data/munchlib/PICS/png_sky.png 240x240 ct=2 idat=2352 raw=173040`、`pngs ready 3/3`，图案正确显示；发现底部文字与末行缩略图重叠。
- r205：修正底部说明文字位置（y=2005/2060），r205_shot3.png 目视 PASS：SKY 大预览 + SKY/CITY/PEAK 真 PNG 缩略图 + 底注无重叠。
- r206：接入 donor `libturbojpeg.z.so`（手写 ABI：tjInitDecompress / tjDecompressHeader3 / tjDecompress2 / tjDestroy），新增 3 张真 JPEG 资产 `PICS/jpg_{beach,neon,dawn}.jpg`（240x240 baseline），PHOTOS 改为 PNG+JPEG 混合 6 图循环；日志 `jpg loaded ... sub=2 cs=1 bytes=5348`、`jpgs ready 3/3`，uinput 点选第 4 格 `photo select 3`，实拍大预览 BEACH（JPEG）+ 混合缩略图正确；底部小字过糊。
- r207：底部说明改为 4 号字 `PNG + JPEG DECODE 240X240` / `SRC /DATA/MUNCHLIB/PICS`，r207_shot3.png 目视 PASS：PHOTO 4 OF 9 BEACH 大图（JPEG）+ 3x3 PNG/JPEG 缩略图 + 清晰底注。
- r208：GALLERY 从“只扫顶层两目录 + 固定 R3I 九宫格”升级为多目录真实相册：扫描 `/data/munchlib/PICS`、`/data/munchlib`、`/system/lib64`，按扩展名识别 PNG/JPEG/R3I 并真实加载缩略图（`gallery_load()` 分派 `load_r3i/load_png/load_jpg`），底部 `SEL i/9 文件名` + `TAP THUMB TO SELECT`，补上 `g_app==14` 点击分支（点选白框高亮）。首轮日志 `gallery scan dirs=3 files=2726 images=12 shown=9`——发现 munchlib 根目录有旧 r3i 副本导致重复且 PNG 被挤出 9 格。
- r209：按显示名去重（PICS 优先，日志 `gallery skip dup /data/munchlib/pic_{forest,sea,sunset}.r3i`），`gallery scan dirs=3 files=2726 images=9 shown=9`，9 格正好 3 JPEG + 3 R3I + 3 PNG；去掉与文件名重叠的 kind 副标，文件名按类型着色居中。oh_touchtest 改 tap GALLERY(630,1548)→tap 右下格(855,1695)，日志 `gallery select 8 PNG-SKY.PNG`，r209_shot3.png 目视 PASS：`9 IMAGE FILES / SCANNED 2726 FILES IN 3 DIRS` + 9 张真实混合缩略图 + 右下角白框 `SEL 9/9 PNG-SKY.PNG` + `PNG + JPEG + R3I DECODED LIVE`。

## r210–r229：WiFi 6 全链路打通（真机 PASS）
- r210–r211：GALLERY 新增全屏大图预览态（点缩略图 `gallery open preview`，740x740 真实解码大图 + 文件/格式/尺寸/字节数元数据 + `PHOTO i OF 9  TAP TO CLOSE`）；r210 的 `%DX%d` 格式串错误只显示 `PNG`，r211 修正为 `PNG 240X240  2409 BYTES` 并通过。
- r212–r222：WiFi 固件/控制链路：37 个 qca6390 固件嵌入 initramfs（`/lib/firmware/qca6390/`）；QRTR 名字服务 + QMI WLFW 握手；r222 在 PID1 内实现极简第二 WLFW 客户端（AF_QIPCRTR），固件完成 memory request → BDF/M3 → `FW_INIT_DONE` → `FW_READY(4)`。
- r223：预置厂商 `WCNSS_qcom_cfg.ini` → qcacld 走通 WMI service ready、DP/RX rings、GREEN_AP、pdev attach；随后阻塞在缺 `wlan/qca_cld/wlan_mac.bin`（request_firmware sysfs fallback）。
- r224–r225：按 qcacld `hdd_update_mac_config()` 文本格式生成 `wlan_mac.bin`（4 个本地管理单播 MAC + `END`，放三个候选目录）；r225 真机 `using MAC address from wlan_mac.bin`，`wlan0` 在 tick 39 创建（MAC 6c:68:ee:f8:5e:60）。
- r226：新增静态 aarch64 `wifictl` 控制工具（连接 `/var/run/wpa_supplicant/wlan0`，SCAN/SCAN_RESULTS/STATUS）；重写 `wifi-up.sh`：无条件 `ifconfig wlan0 up`、起 wpa_supplicant、扫描输出写 `/tmp/wifi.log` 并由 PID1 `wifi_log_pump()` 泵入 HTTP `/log`。真机扫描 17 个 BSS，目标 `HiWiFi-5G`=`3c:cd:57:f3:04:29` 5220MHz/-45dBm/WPA2-PSK-CCMP。
- r227–r228：写入 WiFi 凭据（仅存 initramfs `/etc/wpa_supplicant.conf`，不入文档/仓库）；r227 静态审查发现 udhcpc 会常驻阻塞日志 → r228 改一次性 `udhcpc -q -n -t 8 -T 3`，`udhcpc.script` 支持多 DNS 逐行 nameserver、清旧 default 路由、记录 bound 环境变量；新增 40s 关联等待、STATUS/wpa tail、最终 ifconfig/route/resolv 与双 HTTP 探测。
- r229：去掉了最小 rootfs 缺失 `sed` 的硬依赖（纯 shell 解析 `ip -4 -o addr show wlan0` 的 `inet` 地址 + `for token in $(ifconfig ...)` 兼容 `addr:x`，并补 `rd/bin/sed -> busybox` 软链）。

### r229 真机验证结果（全链路 PASS）
- `wlan0 detected at tick 55 -> fork /etc/wifi-up.sh`，`after-up: wlan0 ... UP BROADCAST RUNNING MULTICAST`，HWaddr 6C:68:EE:F8:5E:60。
- wpa_supplicant 初始化成功（regdomain CN），`ctrl_socket exists=yes`，扫描后 `ASSOC_CONNECTED`：`bssid=3c:cd:57:f3:04:29 freq=5220 ssid=HiWiFi-5G ... pairwise_cipher=CCMP key_mgmt=WPA2-PSK wpa_state=COMPLETED`，`WPA: Key negotiation completed [PTK=CCMP GTK=CCMP]` / `CTRL-EVENT-CONNECTED`。
- 一次性 udhcpc：内核日志 `DHCP-D/DHCP-O/DHCP-R/DHCP-A` 四包握手，`lease of 192.168.31.83 obtained from 192.168.31.254, lease time 43200`，`udhcpc exit=0`；`ifconfig wlan0` 显示 `inet addr:192.168.31.83 Mask:255.255.255.0`，另获全局 IPv6 地址。
- 路由：`0.0.0.0 via 192.168.31.254 dev wlan0`、`192.168.31.0/24 dev wlan0`、`192.168.42.0/24 dev usb0`；resolv.conf：`nameserver 192.168.31.254`。
- 外网 HTTP：`HTTP_OK url=http://example.com/ bytes=577`，`HTTP_OK url=http://connect.rom.miui.com/generate_204 bytes=0`，`wifi-up done`。
- 同期 OH HTTP `192.168.42.1:8080/info` 返回 `ROUTE3 OPENHARMONY PID1 ONLINE / TICK 197 SERVED 27`；`/shot` 抓得 270x600 PPM 正常 UI 帧（GALLERY RUNNING）。

### r229 自动化引导与抓日志
- Windows 会话内 PowerShell 执行工具未加载，改用 PowerShell ISE（WPF/UIA 可绑定）；在 ISE 控制台执行 `auto-boot-r229.ps1`：下载镜像 → SHA256 校验 → 探测 `adb device`（21181a0d）→ `adb reboot bootloader` → `fastboot boot boot-route3-r229.img`（`Sending 'boot.img' (196608 KB) OKAY 6.356s`、`Booting OKAY 0.218s`、exit=0，不写 `/boot`）。
- `watch-r229.ps1` 待 `192.168.42.1:8080` 上线后拉取 `/info`、`/log`，过滤 wifi 行存 `r229_info.txt`、`r229_log.txt`、`r229_wifi_log.txt`；`/shot` 存 `r229_shot.png` 并转 `r229_shot.jpg`。

## r230–r231：真实外网内容进入 OH UI（真机 PASS）
- r230：`route3-init.c` 在 `wifi-up done` 后 fork busybox `wget -q -T 12 -O /tmp/net_example.html http://example.com/`，轮询 `/tmp/net_fetch.rc`；成功后 `net_strip_html`（跳过 style/script/标签、折叠空白、大写、36 列硬换行）把纯文本经 fd9 offset 1024 下发；日志 `[net] fetch rc=0 raw_bytes=577 stripped=174 ...`；fd9 主行追加 `wip= wgw= wdns= fhttp= fbytes= fdone=`。`munch_oh_gpu_ui.c` 的 BROWSER 页展示外网文本，底部 `NETWORK WIFI LIVE` 面板显示 IP/GW/DNS/HTTP OK/WLAN0+MAC。
- r231：UI 抽出 `load_internet_body()`；当 `fdone && fhttp==0`（外网抓取完成）时自动 `g_app=7` 打开 BROWSER 页，并在 `read_thermal()` 每 1.5s 从 fd9 刷新正文，便于无人值守 `/shot` 留证。
- 真机链式自动化（Windows 常驻 autopilot2，仅 `fastboot boot` 免写盘）：
  - r230：09:42:49 写 next.txt → 09:42:53 OH `/reboot?bootloader=1`（resp BYE，实际落 Android）→ adb 分支兜底 `adb reboot bootloader` → 09:43:52 下载 SHA256 匹配 → 09:43:59 `fastboot boot exit=0` → 09:46:08 OH online → 09:47:00 harvest `version=r230`。日志本机 DHCP `192.168.31.83`、`HTTP_OK url=http://example.com/ bytes=577`、`[net] fetch rc=0 raw_bytes=577 stripped=174`。本轮 OH 持续在线 >10 分钟。
  - r231：09:56:26 写 next.txt → 09:56:30 OH 请求 bootloader → 09:56:59 adb → 09:57:20 校验匹配 → 09:57:27 `fastboot boot exit=0` → 09:59:36 OH online → 10:00:28 harvest `version=r231`；日志 `==== R231 结果：主链全 PASS ====`、`[net] fetch rc=0 ...`。
- r231 自动 `/shot` 目视验证：BROWSER 页标题 `INTERNET 1799 BYTES`，正文显示 `EXAMPLE DOMAIN THIS DOMAIN IS FOR USE IN DOCUMENTATION EXAMPLES WITHOUT NEEDING PERMISSION. ...`，底部 `NETWORK WIFI LIVE / IP 192.168.3 / GW 192.168.31.254 DNS 192.168.31.254 / HTTP OK 174 BYTES / WLAN0 UP MAC 6C:68:EE:F8:5E:60`；即真实 WiFi 外网 HTTP 内容已在独立 OH 用户态经 Turnip-KGSL GPU 合成上屏。
- r231 待修小问题（已在 r232/r233 关闭）：IP 截断、时钟偏移。

## r232–r233：外网面板修正 + WiFi 内建 HTTP 校时（真机 PASS）
- r232：`wifi_log_pump()` 改完整行缓冲（2048B），修复 1KB 读边界截断 `DHCP_IP=192.168.31.83` 和 `[sys]` 插行；UI `load_internet_body()` 用 `strnlen` 截断 fd9 后续 0 填充，BROWSER 标题改为 `INTERNET 174 BYTES`。busybox `wget -S` 取 Date 头尝试失败（`[net] time sync: no valid Date header in /tmp/net_time.log (n=46)`）。
- r233：新增 `http_time_sync()` —— 外网抓取成功后原生 socket + `getaddrinfo("example.com")` 发 `GET / HTTP/1.0`，解析响应头 `Date:`（RFC1123 + `timegm`）→ `clock_settime(CLOCK_REALTIME)` 并 `write_persisted_time()` 落 cust；根因是 PMIC RTC 读出 1970-01-27，开机只能用上一轮旧持久化 epoch（慢约 2 小时）且主机 8090 校时不在线。
- 真机：r232 10:38:34 `fastboot boot exit=0` → 10:40:42 OH online → 10:41:33 harvest `version=r232`，截图确认 `IP 192.168.31.83` / `INTERNET 174 BYTES`；r233 10:47:00 `fastboot boot exit=0` → 10:49:08 OH online → 10:50:00 harvest `version=r233`，日志 `[net] NTP-over-HTTP time sync epoch=1798253373 UTC8=2026-12-26 10:49:33`，截图时钟 `10:49`、日期 `2026-12-26`，与北京时间一致；两轮均 `主链全 PASS`。

## r234–r238：成都实时天气上 WEATHER 页 + 状态栏修复（r235/r237/r238 真机 PASS）
- r234：`route3-init.c` 新增最小 JSON 解析（`json_num_after` / `parse_openmeteo_weather`），同一次外网抓取中请求 Open-Meteo 成都当前天气（temperature_2m / relative_humidity_2m / apparent_temperature / weather_code / wind_speed_10m），结果以 `wtemp= whum= wapp= wwind= wcode=` 追加进 fd9 共享头；UI WEATHER 页新增 `CHENGDU LIVE WEATHER` 卡片（温度、天气短语、体感/湿度、风速/WMO 码），自动开页改为天气就绪优先打开 WEATHER（否则回退 BROWSER）。r234 真机主链 PASS 但无天气数据：根因 `echo $? > /tmp/net_fetch.rc` 写在 example.com 之后、天气 wget 之前，父进程看到 rc 即读尚未写完的 `net_weather.json` 的竞态。
- r235：shell 抓取顺序改为「先天气 HTTP → 再 example.com → 最后写 rc」，并给解析加打开失败诊断。真机 11:07:56 `fastboot boot exit=0` → 11:10:05 OH online → 11:10:57 harvest `version=r235`，日志 `[net] weather temp=6.0C app=1.7C hum=43% wind=9.9km/h code=1 (raw=537B)`、`[net] NTP-over-HTTP time sync epoch=1798254632 UTC8=2026-12-26 11:10:32`，`主链全 PASS`。自动截图确认 WEATHER 页显示 `CHENGDU LIVE WEATHER / 6.0 C / MAINLY CLEAR / FEELS 1.7 C HUMIDITY 43% / WIND 9.9 KM/H WMO CODE 1`、时钟 `11:10 2026-12-26`。

## r236–r238：天气扩展字段 + 状态栏紧凑重排（r238 真机 PASS）
- r236（主链 PASS，暴露两问题）：Open-Meteo URL 加入 `precipitation` 与 `daily=temperature_2m_max,temperature_2m_min&forecast_days=1`，解析 `g_w_prec10/g_w_max10/g_w_min10` 并追加 fd9 头 `wprec= wmax= wmin=`；WEATHER 卡片新增 `RAIN 0.0MM HI 9.5 LO 0.8 C`；状态栏尝试加 `NET OK 7.9C` 摘要。真机日志 `prec=0.0mm max=-99.9C min=-99.9C`：`json_num_after()` 未跳过 `[`，无法解析数组首元素；截图确认卡片可读，但天气页顶栏不是桌面状态栏。
- r237（修复 daily + 自动回桌面验证状态栏）：`json_num_after()` 跳过 `[` 后日志 `[net] weather temp=7.9C ... prec=0.0mm max=9.5C min=0.8C (raw=752B)`；自动开 WEATHER 后记录 `wx_open_ms`，12 秒后 `g_app=-1` 自动回桌面供 harvest 截图验证状态栏。真机主链 PASS，截图确回到桌面，但状态栏重叠：`OH ROUTE3` 过长，`NET OK 7.9C` x=300 与其重叠并被右侧 `2.4G 45C 76%` 挤压，绿色圆点 x=950 压住时钟。
- r238（状态栏紧凑布局）：左侧标签缩为 `OH R3`（font 5，x=48），中部摘要改短 `NET 7.9C`（font 4，x=215，单空格，绿色表示 online），删除 x=950 圆点。真机：12:36:56 `fastboot boot exit=0` → 12:39:11 OH online → 12:40:03 harvest `version=r238`，`[net] weather temp=8.2C app=3.9C hum=37% wind=9.4km/h code=1 prec=0.0mm max=9.5C min=0.8C (raw=753B)`；自动截图 `C:\Users\Admin\k40s\r95\r238_shot.jpg` 目视 PASS：状态栏 `OH R3 NET 8.2C | 2.4G 45C 75% 电池 12:40` 无重叠，桌面大时钟 `12:40 / 2026-12-26`、应用网格与 Dock 正常。

## 关键源码（持久卷 /home/user/harmony-munch/build/route3）
- `route3-init.c`：PID1，挂载/SA 拉起/OH 进程拉起/HTTP 控制口（`/log /raw /shot /gpu /settime /reboot /info /diag`）；r191 起 `shm_ensure()` + `pwrite` 共享内存传感器通道，r201 起代读 thermal/net，r203 起递归拷贝 munchlib；r222 起内含 WLFW 第二客户端 / QRTR 转发，r226 起 `wifi_log_pump()`，r232/r233 版本标签 R233，r236/r237 扩展 Open-Meteo 字段并修 daily 解析（跳过 `[`），r238 状态栏紧凑布局。
- `munch_oh_gpu_ui.c`：OH_Drawing 界面 + Turnip-KGSL 合成 + 触摸状态机 + 16 个应用页（CLOCK/PHOTOS/MUSIC/SETTINGS/FILES/CAMERA/PHONE/BROWSER/WEATHER/CALENDAR/NOTES/MAPS/VIDEO/STORE/GALLERY/CALC）；r204 起内置 PNG 解码器（`load_png()`），r206 起接入 `load_jpg()`（libturbojpeg），r208 起 GALLERY 多目录实扫 + 真实缩略图，r210 起大图预览。
- `oh_touchtest.c`：uinput 虚拟触摸，当前巡演 tap(630,1548,"open-gallery") → tap(855,1695,"select-gallery-sky")。
- `rd/bin/wifictl` + `wifictl.c`：静态 aarch64 wpa_supplicant 控制工具；`rd/etc/wifi-up.sh`、`rd/etc/udhcpc.script`、`rd/etc/wpa_supplicant.conf`（含 PSK，不入库）；`rd/lib/firmware/qca6390/`（37 个固件）、`rd/lib/firmware/wlan/qca_cld/{WCNSS_qcom_cfg.ini,wlan_mac.bin}`。
- `munch_drm_present.c`、`mk-route3-img.py`：KMS present 与 boot 镜像打包（kernel + LZMA-alone initramfs，固定 201,326,592B）。
- 着色器 `../gpu/vkcomp/comp.{vert,frag}`。

## 镜像 sha256（r186–r209，均真机 PASS + 自动 reboot）
- r186 c1df42153fe91e4d2f6429e87080cf141d8f78850714f663655a663281c14593
- r187 c56f2bc561504c7c3fe16bc3652068af3e1d26b7a38eebe304bb129eb7d8713c
- r188 c376694261e292c888f0eaef731debe6abf0dff44370f25a874746f3babb60d2
- r189 98c0d80ae8d831981f7d6f34e27fa6a2bf06a1234d20bc446e52d4c771f05428
- r190 fdf5fcd408341a9355e93583b7f6544b4b8a5deeaee895af2e1d047711624f54
- r191 db6b683672930fc3856cffe29432ddb375c710d531561cc9740294c14bdad222
- r192 48de95a8166b59d5513652355270b52b54cc417d0ac1e4ebe181b4603e3193e6
- r193 15116ccc74f912a4f013d33bced265099c0bd3d0824c18863e37aa9b36baf47d
- r194 6a396868fad62fa5f7ad53b15b441d1b111a18291ebf7074a6eca1ce16b89fbd
- r195 9d78e672f67ca3a8a7843ad4ddde1f54435afa30f493f11a8a08dab4a95d2bf0
- r196 d015eb836bbdc28edad62b9be80b2e1388434bb2d8d14b1508eedd5ba98394f8
- r197 7cf9b3ca639a4b635eda9c9cbebab80be21f841c90bab339fb492ec4721575a8
- r198 1211d9807cc89e5e561d2ea5dd1c61196508f8cdf5b1d2f962b5f5f1ed77de23
- r199 bb5727d71aef47ca4438f68897ffadc1c15ae8390bb2f1d878eff7878e5c60cb
- r200 bf57fd9de5e1c0a75b3828a0d5b85524a88ee88d4059bb9f9e0c7673656b5483
- r201 8dc0ff8ef4386049d3dbe64c2bcaba751722e7651927c9a1af72b59051de41fc
- r202 efa85d5c51d0cfff814b048f4a6624488d2972fe993cb39b8a99855676fe5c7e
- r203 a0715ab13cea2a18dca750097d6ee915abc1e797654135fb353cd609d64d7c25
- r204 ea706f93a2e59b4dd62e6c01510d8651e4cdc69f53d51352139ee296657a27ca
- r205 e28f0488463d23bbf3830adf672ab7364ceae84d9a9fb29635977d0fe68d7c0f
- r206 05da8b415b882f86d4de63154a0ccdca99d8bded52e7829720a92dab4cb4917f
- r207 b1ec47c783fb6a02e352233fa2591c4dd5acf52a8780a6e78cfc7276bfe80db1
- r208 ad2ebd4944e5518fafefd66232705a13840cad187cf41ef2ff7dd932606dcf5d
- r209 7e533af4a4def615c905b3d6fc4ab6a30952f73083923dca7aa65604b460d976

## 镜像 sha256（r210–r238）
- r210 d22c3cea49e18c4f60debb5f3d47e82103e930faff8140c945543407ab72e4d6
- r211 cf1987d047ead36e0428abe93f3513ad5ff34c602af2dc4661e5cfd3d523ef59
- r222 c111fb775b665740cd615da01c0774c706d3afa6add4faf0ee847162892807f6
- r223 cb1e7bfdcc574c6b1737c31f0edb31d61b8a5a5d49cca9243dcfdcd984c9612a
- r224 4d4f55875e12f01b470e2e6055f575f22078941b7682dfee27df2f408cb695bc
- r225 ab5812b03ded2bd58e5793e0a973bb6ae508c90198a531e7e29ec81cd87a0b63
- r226 c736749e3b4b396e163b785a74af818cdd442f390f1e0b766fcbe69337613cbc
- r227 5d7fb4119fcd45f3dafab891ec981f4ed5a7fc0adb83e8f6d49e7ea6d26a998f
- r228 d4806538bd6dabd42f124263a62c757cccbee9fa6b30603eeb80856d662f8598
- r229 87790a02c9bbaf26442643e1678921a5eb33bcdf9e76d17d70fc9b3fa347584b（CDN https://aka.doubaocdn.com/s/YhG12doQdg）
- r230 f31774196bff0c77393cc587f2bbd4088d06d3ea2758499cc474d1087ee00382（CDN https://aka.doubaocdn.com/s/nN1UOtDuR0）
- r231 a49bd1d2ec416d0aadd16e5c0d098c6defa40f20adcc4102936f67d35ecb6b23（CDN https://aka.doubaocdn.com/s/0VWplP6Xl8）
- r232 e387180f7259ec43549928b0824d411c0ac60c7566e1e4891682d046f6bfba8a（CDN https://aka.doubaocdn.com/s/ZoVM32msxz）
- r233 40270df2a5c63879c76859f01293cd09826f37be4978aacb63ebe919d9cfc803（CDN https://aka.doubaocdn.com/s/VT96qY1nBu）
- r234 (主链 PASS，天气竞态失败，未列入 PASS 版本，sha256=89b0e39f6f3367970f9f421b50f9f44771c3425f3f22446231f9f6b086411cc5)
- r235 4c332faa700d09e6d86edec9e7a83e5e1f044d238eba37a667f537491fd4d478（CDN https://aka.doubaocdn.com/s/V0pp2RLK8a）
- r236 eaef762cdca40c50a98d8a70f68b2f442c544844d8955f19599f401b5fc07dec（CDN https://aka.doubaocdn.com/s/u59gzskbzd；daily 解析 bug，未列入 PASS）
- r237 438956bba130a1c6b89c14a8355648c4b19f1b03655dcd687a4311a6958b226e（CDN https://aka.doubaocdn.com/s/SckO5mEw8L）
- r238 4734a4a28320ad6d799af2d9a9efaf904cb08640b59f9a3f578b8fcbe61e0b89（CDN https://aka.doubaocdn.com/s/jg7AEZVUyE）

## 已知边界
- donor 根盘无 SceneBoard 可执行与 Launcher HAP，当前为自绘 OH_Drawing 桌面壳；foundation 28 SA 常驻。
- RTC 硬件写入 EACCES，时间靠 HTTP `/settime` 主机对时 + cust 持久化；r233 起 WiFi 通后自动用 example.com 的 HTTP Date 头校时并落盘。
- OH chroot 内 `/sys/class/kgsl`、`/sys/class/thermal`、`/sys/class/power_supply` 与 init 写的共享文件均不可见；传感器/电池/热区/网络状态改由 init 在 chroot 外代读，经继承 fd 9 共享内存下发。
- OH 内 loopback TCP 不可用（connect/write 成功但收不到回包）；`/dev/video*` 0 节点；无 GNSS 节点。
- r199 起自带 3 张 R3I1 自研位图资产（240x240 RGB888），由 OH_Drawing 位图接口解码缩放上屏；r204 起已接入标准 PNG 解码器（zlib inflate + 行滤波，8bit RGB/RGBA 非隔行），PNG 资产位于 `/data/munchlib/PICS/`；r206 起接入 donor `libturbojpeg.z.so` 解码 8bit baseline JPEG（输出 RGB→RGBA），PNG/JPEG 均已在 PHOTOS 页真机显示；r208/r209 起 GALLERY 实扫三目录并按名去重，9 格同时显示 3 JPEG + 3 R3I + 3 PNG 实际文件缩略图并支持点选；r210 起支持全屏大图预览。
- r212–r233：`wlan0` 真机已通（qcacld/qca6390 固件 + WLFW + wpa_supplicant + udhcpc），`wlan_mac.bin` 用本地管理 MAC；r229 真机已关联 `HiWiFi-5G`（5GHz WPA2-PSK）并通过 DHCP/DNS/外网 HTTP；r230/r231 外网 HTTP 文本进入 BROWSER 页并自动打开留证；r232 修正面板 IP/字节数，r233 经 HTTP Date 校时成功。WiFi PSK 仅存 initramfs `/etc/wpa_supplicant.conf`，不入库；引导仍为 `fastboot boot` 免写盘。

## 下一步
- 继续扩展真实外网数据的应用页：多日/逐小时天气预报、HTTPS 评估、更多真实数据页；写盘常驻 `/boot` 与回滚方案待推进。
- 写盘常驻 `/boot` 与回滚方案；视条件推进 SceneBoard/Launcher 方向或转 6.6 内核线并行。
