#!/bin/sh
# r228 WiFi 起网脚本：wlan0 UP -> wpa_supplicant -> 关联 -> 一次性 DHCP -> 路由/DNS/HTTP 验证。
# 所有过程直接写入 /tmp/wifi.log，由 PID1 增量泵到 HTTP /log。
export PATH=/bin:/sbin
L=/tmp/wifi.log
: > "$L"
log() { echo "[wifi-up] $*" >> "$L"; }

cfg=/etc/wpa_supplicant.conf
sock=/var/run/wpa_supplicant/wlan0

[ -x /sbin/wpa_supplicant ] || { log "FATAL no wpa_supplicant"; exit 0; }
[ -x /bin/wifictl ] || { log "FATAL no wifictl"; exit 0; }

i=0
while [ ! -d /sys/class/net/wlan0 ] && [ "$i" -lt 20 ]; do
    sleep 1
    i=$((i + 1))
done
log "wlan0 sysfs wait=${i}s exists=$([ -d /sys/class/net/wlan0 ] && echo yes || echo no)"
[ -d /sys/class/net/wlan0 ] || { log "FATAL wlan0 absent"; exit 0; }

ifconfig wlan0 up >> "$L" 2>&1
sleep 1
ifconfig wlan0 up >> "$L" 2>&1
log "after-up: $(ifconfig wlan0 2>&1 | tr '\n' ' ')"

mkdir -p /var/run/wpa_supplicant 2>/dev/null
log "starting wpa_supplicant"
wpa_supplicant -B -i wlan0 -D nl80211 -c "$cfg" -f /tmp/wpa.log >> "$L" 2>&1

i=0
while [ ! -S "$sock" ] && [ "$i" -lt 10 ]; do
    sleep 1
    i=$((i + 1))
done
log "ctrl_socket wait=${i}s exists=$([ -S "$sock" ] && echo yes || echo no)"
log "wpa-head: $(tail -n 10 /tmp/wpa.log 2>/dev/null | tr '\n' ' ')"

log "sending SCAN"
wifictl SCAN >> "$L" 2>&1
sleep 5
log "SCAN_RESULTS_BEGIN"
wifictl SCAN_RESULTS >> "$L" 2>&1
log "SCAN_RESULTS_END"

if ! grep -q '^[[:space:]]*ssid=' "$cfg" 2>/dev/null; then
    log "no active ssid in $cfg; scan-only mode done"
    exit 0
fi

log "ssid configured; waiting CTRL-EVENT-CONNECTED up to 40s"
connected=0
i=0
while [ "$i" -lt 40 ]; do
    if grep -q 'CTRL-EVENT-CONNECTED' /tmp/wpa.log 2>/dev/null; then
        connected=1
        break
    fi
    if grep -q 'SSID-TEMP-DISABLED\|WRONG_KEY\|AUTH_FAILED\|DEAUTH' /tmp/wpa.log 2>/dev/null; then
        log "association failure hint at ${i}s: $(tail -n 8 /tmp/wpa.log | tr '\n' ' ')"
    fi
    sleep 1
    i=$((i + 1))
done

if [ "$connected" != 1 ]; then
    log "ASSOC_TIMEOUT after ${i}s"
    log "wpa-tail: $(tail -n 30 /tmp/wpa.log 2>/dev/null | tr '\n' ' ')"
    exit 0
fi

log "ASSOC_CONNECTED after ${i}s"
log "wpa-status: $(wifictl STATUS 2>&1 | tr '\n' ' ')"
log "wpa-tail: $(tail -n 12 /tmp/wpa.log 2>/dev/null | tr '\n' ' ')"

# -q：拿到租约后退出；-n：拿不到租约也退出，避免常驻 udhcpc 阻塞后续验证。
ifconfig wlan0 0.0.0.0 >> "$L" 2>&1
log "starting one-shot udhcpc"
udhcpc -i wlan0 -s /etc/udhcpc.script -q -n -t 8 -T 3 >> "$L" 2>&1
rc=$?
log "udhcpc exit=$rc"
sleep 1

log "final-ifconfig: $(ifconfig wlan0 2>&1 | tr '\n' ' ')"
log "route-table: $(route -n 2>&1 | tr '\n' ';')"
log "resolv-conf: $(cat /etc/resolv.conf 2>/dev/null | tr '\n' ';')"

ipaddr=""
# 不依赖 sed/awk：优先解析 busybox ip -o，再兼容旧版 ifconfig 的 addr:x 字段。
set -- $(ip -4 -o addr show wlan0 2>/dev/null)
while [ "$#" -gt 0 ]; do
    if [ "$1" = "inet" ]; then
        ipaddr="${2%%/*}"
        break
    fi
    shift
done
if [ -z "$ipaddr" ]; then
    for token in $(ifconfig wlan0 2>/dev/null); do
        case "$token" in
            addr:[0-9]*) ipaddr="${token#addr:}" ;;
        esac
    done
fi
if [ -z "$ipaddr" ]; then
    log "DHCP_NO_IP; wpa-tail: $(tail -n 30 /tmp/wpa.log 2>/dev/null | tr '\n' ' ')"
    exit 0
fi
log "DHCP_IP=$ipaddr"

for url in http://example.com/ http://connect.rom.miui.com/generate_204; do
    rm -f /tmp/nettest.txt 2>/dev/null
    if wget -q -T 8 -O /tmp/nettest.txt "$url" 2>>"$L"; then
        log "HTTP_OK url=$url bytes=$(wc -c < /tmp/nettest.txt 2>/dev/null | tr -d ' ')"
    else
        log "HTTP_FAIL url=$url"
    fi
done

log "wifi-up done"
exit 0
