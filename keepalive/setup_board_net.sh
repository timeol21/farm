#!/bin/sh
# ============================================================================
# setup_board_net.sh — 新板子一键网络配置（Debian/Ubuntu + NetworkManager）
#
# 做的事：
#   1) eth0 保持 DHCP 自动获取地址，但设为"不使用默认网关"（never-default）
#      —— 这样有线只负责 192.168.3.0/24 直连，回程天然对称，也不会抢上网路由
#   2) wlan0 保持 DHCP + 默认路由（板子上网、DNS 全靠它）
#   3) 关闭 eth0 的 EEE 节能（并写成 NetworkManager dispatcher 钩子，重启仍生效）
#   4) 安装 keepalive 守护（保活 + 对端 /32 路由固定 + 无线掉线自愈）
#
# 用法：
#   sudo ./setup_board_net.sh                    # 用默认对端
#   sudo ./setup_board_net.sh 192.168.3.200      # 指定 PC 的有线 IP（走 eth0）
#   sudo ./setup_board_net.sh 192.168.3.200:eth0 192.168.3.101:wlan0
#                                               # 多个对端，IP:网卡 写法
#
# 说明：本脚本只改"网关/路由/节能"，**不动 eth0 的 IP 获取方式**（仍是 DHCP）。
# ============================================================================
set -u

DIR=$(cd "$(dirname "$0")" && pwd)

if [ "$(id -u)" -ne 0 ]; then
    echo "需要 root，请用: sudo $0 [对端IP...]"
    exit 1
fi

PEERS="$*"
[ -n "$PEERS" ] || PEERS="192.168.3.200:eth0"

say() { printf '\n\033[1m== %s ==\033[0m\n' "$*"; }

# ---- 0. 环境检查 ---------------------------------------------------------
say "0/6 环境检查"
command -v nmcli >/dev/null || { echo "缺少 NetworkManager(nmcli)，本脚本不适用"; exit 1; }
command -v ip >/dev/null || { echo "缺少 iproute2"; exit 1; }

ETH=""
for d in eth0 end0 enp0s3 ens33; do
    [ -d "/sys/class/net/$d" ] && { ETH=$d; break; }
done
WLAN=""
for d in wlan0 wlp1s0 wlp2s0; do
    [ -d "/sys/class/net/$d" ] && { WLAN=$d; break; }
done
[ -n "$ETH" ] || { echo "找不到有线网卡"; exit 1; }
echo "有线: $ETH   无线: ${WLAN:-（无）}"

# 找到 NM 里对应的连接名
ETH_CON=$(nmcli -t -f NAME,DEVICE con show --active 2>/dev/null | awk -F: -v d="$ETH" '$2==d{print $1; exit}')
[ -n "$ETH_CON" ] || ETH_CON="$ETH"
if [ -n "$WLAN" ]; then
    WLAN_CON=$(nmcli -t -f NAME,DEVICE con show --active 2>/dev/null | awk -F: -v d="$WLAN" '$2==d{print $1; exit}')
    [ -n "$WLAN_CON" ] || WLAN_CON="$WLAN"
fi
echo "有线连接名: $ETH_CON   无线连接名: ${WLAN_CON:-无}"

# ---- 1. 有线：保留 DHCP，但不用默认网关 ----------------------------------
say "1/6 有线 $ETH：保留 DHCP，禁用默认网关"
nmcli con mod "$ETH_CON" ipv4.never-default yes 2>/dev/null \
    || nmcli con mod "$ETH_CON" ipv4.gateway "" 2>/dev/null || true
# 恢复默认跃点数（有线比无线低，同网段直连优先走有线）
nmcli con mod "$ETH_CON" ipv4.route-metric -1 2>/dev/null || true
# 无限重连，防止几次失败后放弃
nmcli con mod "$ETH_CON" connection.autoconnect yes 2>/dev/null || true
nmcli con mod "$ETH_CON" connection.autoconnect-retries -1 2>/dev/null || true
echo "  ipv4.method 保持: $(nmcli -t -f ipv4.method con show "$ETH_CON")"

# ---- 2. 无线：确保有默认路由 --------------------------------------------
if [ -n "$WLAN" ]; then
    say "2/6 无线 $WLAN：确保保留默认网关（板子上网用）"
    nmcli con mod "$WLAN_CON" ipv4.never-default no 2>/dev/null || true
    echo "  ipv4.never-default = $(nmcli -t -f ipv4.never-default con show "$WLAN_CON")"
else
    say "2/6 未检测到无线网卡，跳过"
fi

# ---- 3. 关闭 EEE 节能 ----------------------------------------------------
say "3/6 关闭 $ETH 的 EEE 节能（防止空闲断链）"
if command -v ethtool >/dev/null; then
    ethtool --set-eee "$ETH" eee off 2>/dev/null && echo "  已关闭（本次生效）" \
        || echo "  该网卡不支持 EEE 或设置失败（可忽略）"
    mkdir -p /etc/NetworkManager/dispatcher.d
    cat > /etc/NetworkManager/dispatcher.d/99-eee-off <<EOF
#!/bin/sh
# eth0 每次 up 后关掉 EEE，防止空闲 1 秒进低功耗导致链路抖动
if [ "\$1" = "$ETH" ] && [ "\$2" = "up" ]; then
    /sbin/ethtool --set-eee $ETH eee off >/dev/null 2>&1 || true
fi
EOF
    chmod 755 /etc/NetworkManager/dispatcher.d/99-eee-off
    chown root:root /etc/NetworkManager/dispatcher.d/99-eee-off
    echo "  已写入 /etc/NetworkManager/dispatcher.d/99-eee-off（持久化）"
else
    echo "  未安装 ethtool，跳过持久化（apt install ethtool 后可重跑）"
fi

# ---- 4. 应用配置 ---------------------------------------------------------
say "4/6 应用连接配置"
nmcli con up "$ETH_CON" >/dev/null 2>&1 || true
[ -n "$WLAN" ] && nmcli con up "$WLAN_CON" >/dev/null 2>&1 || true
sleep 2

# ---- 5. 安装 keepalive ---------------------------------------------------
say "5/6 安装 keepalive 保活服务"
for f in keepalive.sh keepalive.conf keepalive.service install-service.sh; do
    [ -f "$DIR/$f" ] || { echo "  缺少 $DIR/$f，跳过安装"; break; }
    cp -f "$DIR/$f" "/home/ztl/program/keepalive/$f" 2>/dev/null || {
        mkdir -p /home/ztl/program/keepalive
        cp -f "$DIR/$f" "/home/ztl/program/keepalive/$f"
    }
done
if [ -f /home/ztl/program/keepalive/keepalive.sh ]; then
    sed -i "s#^PEERS=.*#PEERS=\"$PEERS\"#" /home/ztl/program/keepalive/keepalive.conf 2>/dev/null || true
    sed -i "s#^IFACE=.*#IFACE=$WLAN#" /home/ztl/program/keepalive/keepalive.conf 2>/dev/null || true
    chmod +x /home/ztl/program/keepalive/keepalive.sh /home/ztl/program/keepalive/install-service.sh
    sh /home/ztl/program/keepalive/install-service.sh >/dev/null 2>&1 \
        && echo "  keepalive 已安装并启动" || echo "  keepalive 安装失败，请手动执行 install-service.sh"
else
    echo "  未找到 keepalive.sh，跳过"
fi

# ---- 6. 结果 -------------------------------------------------------------
say "6/6 结果核对"
echo "--- 地址 ---"
ip -4 -o addr show | awk '{print "  "$2"  "$4}'
echo "--- 默认路由（应只有无线一条）---"
ip route | grep '^default' | sed 's/^/  /' || echo "  （没有默认路由！无线未连上？）"
echo "--- 各网卡 metric ---"
ip route | grep -v '^default' | grep -E "dev ($ETH|${WLAN:-none})" | sed 's/^/  /'
echo "--- 对端回程（应为 eth0 / wlan0 各归各位）---"
for p in $PEERS; do
    ipaddr=${p%%:*}
    printf '  %-16s -> %s\n' "$ipaddr" "$(ip route get "$p" 2>/dev/null | head -1)"
done
echo
echo "完成。若链路有异常，看日志： tail -f /home/ztl/program/keepalive/keepalive.log"
