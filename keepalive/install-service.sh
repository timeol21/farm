#!/bin/sh
# install-service.sh — 把 keepalive 装成开机自启的 systemd 服务（需要 sudo 密码）
#
# 作用: 让保活随开机自动运行，并且以 root 身份运行，从而能执行"路由固定"
#       （FIX_ROUTE=1）。不装服务也能用，只是需要手动 --daemon 启动，
#       且改路由那部分会因为没 root 而跳过。
set -eu

DIR=$(cd "$(dirname "$0")" && pwd)
SVC=/etc/systemd/system/keepalive.service

if [ "$(id -u)" -ne 0 ]; then
    echo "需要 root，请用: sudo $0"
    exit 1
fi

chmod +x "$DIR/keepalive.sh"

# 生成指向实际路径的 unit（避免手改路径）
sed "s#/home/ztl/program/keepalive#$DIR#g" "$DIR/keepalive.service" >"$SVC"
systemctl daemon-reload
systemctl enable keepalive.service
systemctl restart keepalive.service
sleep 2
systemctl --no-pager --lines=5 status keepalive.service || true

echo
echo "已安装并启动。常用命令:"
echo "  systemctl status keepalive"
echo "  journalctl -u keepalive -f"
echo "  tail -f $DIR/keepalive.log"
echo "卸载: sudo systemctl disable --now keepalive && sudo rm -f $SVC"
