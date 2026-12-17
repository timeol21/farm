#!/bin/sh
# ============================================================================
# net_mode.sh — 板端链路模式切换（无线 / 有线 / 同时）
#
# 背景：板端 eth0(192.168.3.105) 与 wlan0(192.168.3.126) 同处 192.168.3.0/24。
#   两块网卡同时启用时，内核按 metric 选路（有线 100 < 无线 600），于是
#   **从无线进来的连接，回包会从有线出去，源地址变成 .105，TCP 被重置**。
#   表现：ping 能通，ssh 连不上或连上就断。
#
# 本脚本让你显式选择"当前只用哪条链路"，从根本上消除选路歧义：
#   wifi  : 只保留 wlan0（关掉 eth0）→ 从 .126 进来的一切都走无线，绝对对称
#   wire  : 打开 eth0（wlan0 保持，板子要上网）→ 从 .105 进来的走有线，绝对对称
#   both  : 两条都开（默认状态），无线客户端依赖 keepalive 的 /32 钉路由，
#           对端 IP 变化时可能有一次闪断
#   status: 查看当前状态与风险
#
# 用法：
#   sudo ./net_mode.sh wifi            # 切无线（会断开 .105，请确保你能用 .126 连上）
#   sudo ./net_mode.sh wifi --safe 60  # 切无线，60 秒后自动恢复 eth0（测试用）
#   sudo ./net_mode.sh wire            # 切回有线
#   sudo ./net_mode.sh status          # 查看状态
# ============================================================================
set -u

ETH=""
for d in eth0 end0 enp0s3 ens33; do
    [ -d "/sys/class/net/$d" ] && { ETH=$d; break; }
done
WLAN=""
for d in wlan0 wlp1s0 wlp2s0; do
    [ -d "/sys/class/net/$d" ] && { WLAN=$d; break; }
done

MODE=${1:-status}
SAFE=0
if [ "${2:-}" = "--safe" ]; then
    SAFE=${3:-60}
fi

need_root() { [ "$(id -u)" -eq 0 ] || { echo "需要 root：sudo $0 $*"; exit 1; }; }

eth_con() {
    # 优先：已激活的连接（DEVICE 列有值）
    _c=$(nmcli -t -f NAME,DEVICE con show 2>/dev/null | awk -F: -v d="$ETH" '$2==d{print $1; exit}')
    # 兜底：未激活时 DEVICE 列为空，按连接名匹配（本机连接名就叫 eth0）
    [ -n "$_c" ] || _c=$(nmcli -t -f NAME con show 2>/dev/null | awk -F: -v d="$ETH" '$1==d{print $1; exit}')
    [ -n "$_c" ] || _c="$ETH"
    echo "$_c"
}
wlan_con() {
    _c=$(nmcli -t -f NAME,DEVICE con show 2>/dev/null | awk -F: -v d="$WLAN" '$2==d{print $1; exit}')
    [ -n "$_c" ] || _c="$WLAN"
    echo "$_c"
}
iface_ip() {
    ip -4 -o addr show dev "$1" 2>/dev/null | awk '{print $4}' | cut -d/ -f1 | head -1
}
carrier() { cat "/sys/class/net/$1/carrier" 2>/dev/null || echo 0; }

show_status() {
    echo "--- 地址 ---"
    ip -4 -o addr show | awk '{print "  "$2"  "$4}'
    echo "--- 默认路由 ---"
    ip route | grep '^default' | sed 's/^/  /' || echo "  （无）"
    echo "--- 各网卡状态 ---"
    for i in "$ETH" "$WLAN"; do
        [ -n "$i" ] || continue
        printf '  %-7s state=%-4s carrier=%s ip=%s\n' "$i" \
            "$(cat /sys/class/net/$i/operstate 2>/dev/null)" \
            "$(carrier "$i")" \
            "$(iface_ip "$i")"
    done
    E_IP=$(iface_ip "$ETH"); W_IP=$(iface_ip "$WLAN")
    if [ -n "$E_IP" ] && [ -n "$W_IP" ]; then
        echo "--- 风险提示 ---"
        echo "  两块网卡同时在线且同处 192.168.3.0/24，从无线进来的连接回包可能走有线。"
        echo "  若要用无线稳定连接，请执行: sudo $0 wifi"
    elif [ -n "$W_IP" ]; then
        echo "--- 当前模式：仅无线（最稳）---"
        echo "  请用 ${W_IP} 连接"
    elif [ -n "$E_IP" ]; then
        echo "--- 当前模式：仅有线 ---"
        echo "  请用 ${E_IP} 连接"
    fi
}

case "$MODE" in
status)
    show_status
    ;;

wifi)
    need_root "$MODE"
    W_IP=$(iface_ip "$WLAN")
    [ -n "$W_IP" ] || { echo "wlan0 没有 IP，先连上 Wi-Fi 再切。已中止。"; exit 1; }
    echo "即将关闭 $ETH，之后请用 [${W_IP}] 连接板子。"
    echo "如果你现在是经 [$(iface_ip "$ETH")] 连着，这条命令执行后当前会话会断开。"
    [ "$SAFE" -gt 0 ] && echo "已启用安全模式：${SAFE} 秒后自动恢复 $ETH"
    echo "3 秒后执行..."; sleep 3
    nmcli con down "$(eth_con)" >/dev/null 2>&1 || ip link set "$ETH" down
    echo "已切换到【仅无线】模式"
    if [ "$SAFE" -gt 0 ]; then
        ( sleep "$SAFE"; nmcli con up "$(eth_con)" >/dev/null 2>&1; \
          echo "[安全模式] 已恢复 $ETH" >>/home/ztl/program/keepalive/net_mode.log ) &
        echo "后台已挂 { $SAFE 秒后恢复 eth0 }"
    fi
    show_status
    ;;

wire)
    need_root "$MODE"
    _c=$(eth_con)
    nmcli con up "$_c" >/dev/null 2>&1 || ip link set "$ETH" up
    # 等 DHCP 拿地址（最多 10 秒）
    i=0
    while [ $i -lt 10 ]; do
        [ -n "$(iface_ip "$ETH")" ] && break
        sleep 1; i=$((i + 1))
    done
    echo "已切回【有线可用】模式（wlan0 保持，板子上网不受影响）"
    show_status
    ;;

both)
    need_root "$MODE"
    nmcli con up "$(eth_con)" >/dev/null 2>&1
    i=0
    while [ $i -lt 10 ]; do
        [ -n "$(iface_ip "$ETH")" ] && break
        sleep 1; i=$((i + 1))
    done
    echo "已恢复双链路模式。无线客户端依赖 keepalive 的 /32 钉路由："
    echo "  请确认 /home/ztl/program/keepalive/keepalive.conf 的 PEERS 含你的无线 IP"
    show_status
    ;;

*)
    sed -n '2,30p' "$0" | sed 's/^# \{0,1\}//'
    ;;
esac
