# Manifest / 权限占位

- VINTF manifest fragment：容器侧 HW 服务（audio/camera/keymint/keymint/gatekeeper/hwcomposer）
- privapp 权限 XML：IME/通知/分享中继 APK（参照 ime_apk/privapp-permissions-dijun-anco-ime.xml）
- 设备白名单：BPF cgroup device 放行/封锁节点表（参照 sidecar 默认封锁 /dev/dri/card0 226:0）
