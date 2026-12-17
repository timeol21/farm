#!/bin/sh
# ---------------------------------------------------------------------------
# keepalive.sh — 板端网络/SSH 连接保活守护
#
# 背景（本机实测环境）:
#   板端 eth0(192.168.3.105, DHCP, 无网关) 与 wlan0(192.168.3.126, DHCP, 有网关)
#   在同一个 192.168.3.0/24 网段。默认路由只走 wlan0（上网），但两块网卡的
#   /24 直连路由同时存在，内核按 metric 选路，于是:
#     - 从有线 .105 连进来（PC .200） → 回包也走 eth0        ✅ 对称
#     - 从无线 .126 连进来（PC .101） → 回包却走 eth0(.105)  ❌ 源地址不对，连接被重置
#   空闲后 ARP / 路由器 NAT 表老化，表现就是"不用就断开"。
#
# 本程序做三件事:
#   1) 保活: 每 INTERVAL 秒 ping 网关与各对端，维持 ARP 与路由器 NAT 映射
#   2) 对称: 给每个对端加 /32 主机路由，钉在它该走的那块网卡上
#      —— 对端支持 "IP:网卡" 写法，有线对端走 eth0、无线对端走 wlan0，互不影响
#   3) 自愈: 主网卡(wlan0)掉线或连续 ping 网关失败时，自动执行重连命令
#
# 用法:
#   ./keepalive.sh            前台运行（Ctrl-C 退出）
#   ./keepalive.sh --once     只自检一次并打印状态（不常驻，用于验证）
#   ./keepalive.sh --status   查看是否在运行 + 最近日志
#   ./keepalive.sh --stop     停止正在运行的实例
#   ./keepalive.sh --daemon   后台运行（写 pid 文件）
#
# 依赖: iproute2(ip)、iputils(ping)、nmcli 或 wpa_cli（仅在需要重连时用）
# 需要 root 才能改路由；无 root 时自动降级为"只保活不改路由"，并只告警一次。
# ---------------------------------------------------------------------------

set -u

DIR=$(cd "$(dirname "$0")" && pwd)
CONF=${KEEPALIVE_CONF:-$DIR/keepalive.conf}
[ -f "$CONF" ] && . "$CONF"

IFACE=${IFACE:-wlan0}
GATEWAY=${GATEWAY:-192.168.3.1}
PEERS=${PEERS:-192.168.3.200:eth0}
INTERVAL=${INTERVAL:-15}
FAIL_THRESHOLD=${FAIL_THRESHOLD:-3}
FIX_ROUTE=${FIX_ROUTE:-1}
RECONNECT_CMD=${RECONNECT_CMD:-"nmcli device connect $IFACE"}
LOG=${LOG:-$DIR/keepalive.log}
LOG_MAX_KB=${LOG_MAX_KB:-1024}
HEARTBEAT_MIN=${HEARTBEAT_MIN:-30}
PIDFILE=${PIDFILE:-$DIR/keepalive.pid}

TS()  { date '+%F %T'; }
log() { printf '%s %s\n' "$(TS)" "$*" >>"$LOG" 2>/dev/null; printf '%s %s\n' "$(date '+%H:%M:%S')" "$*"; }

rotate() {
    [ -f "$LOG" ] || return 0
    kb=$(du -k "$LOG" 2>/dev/null | cut -f1)
    [ "${kb:-0}" -gt "$LOG_MAX_KB" ] && mv -f "$LOG" "$LOG.1"
}

iface_ip_of() {
    ip -4 -o addr show dev "$1" 2>/dev/null | awk '{print $4}' | cut -d/ -f1 | head -1
}

iface_ip() { iface_ip_of "$IFACE"; }

iface_up() {
    [ "$(cat "/sys/class/net/$IFACE/operstate" 2>/dev/null)" = "up" ]
}

ping1() { ping -c 1 -W 1 "$1" >/dev/null 2>&1; }

# 对端写法: "192.168.3.200" 或 "192.168.3.200:eth0"（IP 不含冒号，可安全按 : 切）
peer_ip()    { echo "${1%%:*}"; }
peer_iface() { case "$1" in *:*) echo "${1#*:}" ;; *) echo "$IFACE" ;; esac; }

# 变量名不能带点，把 IP 转成合法后缀：192.168.3.200 -> 192_168_3_200
peer_key()   { echo "$1" | tr '.:' '__'; }
peer_down()  { eval "_v=\${down_$(peer_key "$1"):-0}"; echo "$_v"; }
peer_setdown() {
    if [ "$2" = "1" ]; then eval "down_$(peer_key "$1")=1"; else eval "down_$(peer_key "$1")=0"; fi
}

# 把到某个 IP 的流量固定从指定网卡出去（往返对称）
pin_route() {
    _ip=$1
    _if=$2
    [ "$FIX_ROUTE" = "1" ] || return 0
    _src=$(iface_ip_of "$_if")
    [ -n "$_src" ] || return 0
    cur=$(ip route get "$_ip" 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i=="dev") print $(i+1); exit}')
    [ "$cur" = "$_if" ] && return 0
    if sudo -n ip route replace "$_ip/32" dev "$_if" src "$_src" 2>/dev/null; then
        log "[路由] 已固定 $_ip -> dev $_if src $_src（原出口: ${cur:-未知}）"
    else
        if [ "${WARNED_SUDO:-0}" = "0" ]; then
            log "[警告] 无免密 sudo，跳过路由固定（保活仍生效）。如需修复可执行 install-service.sh"
            WARNED_SUDO=1
        fi
    fi
}

reconnect() {
    log "[重连] $IFACE 异常，执行: $RECONNECT_CMD"
    sh -c "$RECONNECT_CMD" >>"$LOG" 2>&1
    sleep 5
}

check_once() {
    _ip=$(iface_ip)
    if ! iface_up; then
        echo "状态: DOWN   $IFACE 没有 up"
        return 1
    fi
    if [ -z "$_ip" ]; then
        echo "状态: NOADDR $IFACE 没有 IPv4 地址"
        return 1
    fi
    ok_gw=0; ok_peer=0
    ping1 "$GATEWAY" && ok_gw=1 || ok_gw=0
    for s in $PEERS; do ping1 "$(peer_ip "$s")" && ok_peer=1; done
    echo "主网卡: $IFACE ($_ip)"
    echo "网关:   $GATEWAY -> $([ $ok_gw -eq 1 ] && echo 通 || echo 不通)"
    for s in $PEERS; do
        p=$(peer_ip "$s"); wi=$(peer_iface "$s")
        echo "对端:   $p (期望走 $wi, 本机 $(iface_ip_of "$wi")) -> $(ping1 "$p" && echo 通 || echo 不通)"
        echo "  回程: $(ip route get "$p" 2>/dev/null | head -1)"
    done
    [ $ok_gw -eq 1 ] && [ $ok_peer -eq 1 ]
}

status() {
    if [ -f "$PIDFILE" ] && kill -0 "$(cat "$PIDFILE" 2>/dev/null)" 2>/dev/null; then
        echo "运行中  pid=$(cat "$PIDFILE")"
    else
        echo "未运行"
    fi
    echo "--- 最近 10 行日志 ---"
    tail -n 10 "$LOG" 2>/dev/null || echo "(无日志)"
}

stop() {
    if [ -f "$PIDFILE" ]; then
        _p=$(cat "$PIDFILE")
        kill "$_p" 2>/dev/null && echo "已停止 pid=$_p" || echo "进程不存在"
        rm -f "$PIDFILE"
    else
        echo "未运行（无 pid 文件）"
    fi
}

run() {
    if [ -f "$PIDFILE" ] && kill -0 "$(cat "$PIDFILE" 2>/dev/null)" 2>/dev/null; then
        echo "已有实例在运行 pid=$(cat "$PIDFILE")，退出"
        return 1
    fi
    echo $$ >"$PIDFILE"
    trap 'log "[退出] 收到信号，停止保活"; rm -f "$PIDFILE"; exit 0' INT TERM HUP

    rotate
    log "[启动] 主网卡=$IFACE gw=$GATEWAY 对端=[$PEERS] 间隔=${INTERVAL}s fix_route=$FIX_ROUTE"

    # 启动时先固定所有能通的对端路由
    for s in $PEERS; do
        p=$(peer_ip "$s"); wi=$(peer_iface "$s")
        ping1 "$p" && pin_route "$p" "$wi"
    done

    fails=0
    beat=$(( HEARTBEAT_MIN * 60 / INTERVAL ))
    n=0
    while :; do
        n=$((n + 1))
        _ip=$(iface_ip)

        if ! iface_up || [ -z "$_ip" ]; then
            log "[异常] $IFACE 掉线或无地址，尝试重连"
            reconnect
            fails=0
            continue
        fi

        # 保活: 网关 + 所有对端，各 1 个包
        ping1 "$GATEWAY" && gw_ok=1 || gw_ok=0
        peer_ok=0
        for s in $PEERS; do
            p=$(peer_ip "$s"); wi=$(peer_iface "$s")
            if ping1 "$p"; then
                peer_ok=1
                if [ "$(peer_down "$p")" = "1" ]; then
                    log "[恢复] 对端 $p 已能通"
                    peer_setdown "$p" 0
                fi
                pin_route "$p" "$wi"
            else
                # 对端只是没插/没开机，不算断网；只在首次无响应时记一行，避免刷日志
                if [ "$(peer_down "$p")" = "0" ]; then
                    log "[提示] 对端 $p 无响应（该链路可能当前未使用，不影响其它链路）"
                    peer_setdown "$p" 1
                fi
            fi
        done

        if [ "$gw_ok" -eq 1 ]; then
            if [ "$fails" -ge "$FAIL_THRESHOLD" ]; then
                log "[恢复] 网关恢复连通"
            fi
            fails=0
        else
            fails=$((fails + 1))
            log "[异常] 网关 $GATEWAY 不通（连续 $fails 次）"
            if [ "$fails" -ge "$FAIL_THRESHOLD" ]; then
                reconnect
                fails=0
            fi
        fi

        # 心跳: 每 HEARTBEAT_MIN 分钟记一行，便于回看是否稳定
        if [ $((n % beat)) -eq 0 ]; then
            log "[心跳] ip=$_ip gw=$([ $gw_ok -eq 1 ] && echo up || echo down) peer=$([ $peer_ok -eq 1 ] && echo up || echo down)"
            rotate
        fi

        sleep "$INTERVAL"
    done
}

case "${1:-}" in
    --once)   check_once ;;
    --status) status ;;
    --stop)   stop ;;
    --daemon)
        ( run >>"$DIR/keepalive.out" 2>&1 & )
        sleep 1
        status
        ;;
    ""|--run) run ;;
    *|-h|--help)
        sed -n '2,40p' "$0" | sed 's/^# \{0,1\}//'
        ;;
esac
