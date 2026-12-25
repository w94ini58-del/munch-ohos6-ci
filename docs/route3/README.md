# Route 3 独立 OpenHarmony（K40S/munch）r144–r157 进展

形态：自编 boot.img 裸 PID1 启动真实 OH 用户态，只复用 Android 下游 4.19.325 内核与驱动；只 `fastboot boot` 免写盘，原厂 Android 17 boot 未动。

## 已真机 PASS 的链路
- r144–r147：显示/KGSL 基础打通，downstream msm_drm `/dev/dri/card0`，KGSL `/dev/kgsl-3d0`，ION `/dev/ion`；Mesa Turnip-KGSL 25.1.0 枚举 Adreno 650。
- r148–r152：OH_Drawing 1080x2400 位图（r149 起零拷贝直写 ION dma-buf 纹理）→ Turnip 全屏采样 → ION 双缓冲 → KMS page-flip，57–60fps；r152 全屏 1:1 正向直出并四角 GPU/CPU 像素一致校验。
- r153：桌面壳 4x4 应用网格 + 顶部状态栏 + 大号北京时间 + Dock，触摸选卡高亮。
- r154–r155：UTC+8 日期进位；RTC 无效时用 cust(sda28) 尾部持久化 epoch，HTTP /settime 主机对时并持久化。
- r156：磁贴打开独立应用页（CLOCK/NOTES/CALC 专属内容，其余 GPU 状态面板），BACK 返回桌面。
- r157：NOTES 点选行高亮；CALC 表达式/结果与 12 键加减计算；自动巡演 NOTES→选行→BACK→CALC→1,2,-,5,= 显示 12-5=7。

## 关键源码（持久卷 /home/user/harmony-munch/build/route3）
route3-init.c、munch_oh_gpu_ui.c、oh_touchtest.c、munch_drm_present.c、mk-route3-img.py；着色器 ../gpu/vkcomp/comp.{vert,frag}。
镜像 r157 sha256 a6d4d43604ff2e5ebe3ec5bbc49498e5990ee9bca35fe80675ba554609a36841；r156 8ea17a7c7756102373dbdfce454aea804ecb3acbf1c5173ec19939961450594a。

## 已知边界
- donor 根盘无 SceneBoard 可执行与 Launcher HAP，当前为自绘 OH_Drawing 桌面壳；foundation 28 SA 常驻。
- RTC 硬件写入 EACCES，时间靠主机 HTTP 对时 + cust 持久化。
