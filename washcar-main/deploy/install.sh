#!/bin/bash
# =============================================================================
# 洗车程序开机自启安装脚本（RK3568 / Ubuntu 20.04 / systemd）
#
# 现场目录约定（与 deploy/deploy.sh 一致）：
#   项目根  /home/ztl/program/washcar-main
#   运行目录 /home/ztl/program/washcar-main/bin
#
# 用法（在项目根执行）：
#   bash deploy/install.sh
# 或用：
#   bash deploy/deploy.sh --install-service      # 编译 + 落地 + 装服务，一步到位
#
# 幂等：重复执行只会覆盖 unit 文件并重新加载，不会重复创建进程。
# =============================================================================
set -euo pipefail

PROJECT_ROOT="${PROJECT_ROOT:-/home/ztl/program/washcar-main}"
APP_DIR="${PROJECT_ROOT}/bin"
APP_BIN="${APP_DIR}/main"
LOCK_FILE="${APP_DIR}/.washcar.lock"
UNIT_PATH=/etc/systemd/system/washcar.service
UNIT_SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/washcar.service"

echo "==> 检查前置条件"
if [ "$(ps -p 1 -o comm=)" != "systemd" ]; then
    echo "错误：init 不是 systemd，本脚本不适用" >&2
    exit 1
fi
[ -x "$APP_BIN" ] || { echo "错误：找不到 $APP_BIN，先跑 bash deploy/deploy.sh" >&2; exit 1; }
[ -f "${APP_DIR}/config.json" ] || {
    echo "错误：${APP_DIR}/config.json 不存在。先手工试跑一次 ./main 让程序生成模板，改好配置再装服务" >&2
    exit 1
}
command -v flock >/dev/null || { echo "错误：缺少 flock（util-linux）" >&2; exit 1; }
id -u ztl >/dev/null 2>&1 || { echo "错误：不存在 ztl 用户" >&2; exit 1; }

echo "==> 安装 unit：$UNIT_PATH"
sudo -n cp "$UNIT_SRC" "$UNIT_PATH"
sudo -n systemctl daemon-reload
sudo -n systemctl enable washcar.service

echo "==> 停掉手工启动的旧进程，交给 systemd 接管"
# flock 是排他锁：服务已在跑时锁被持有，再装服务会变成"两个进程排队等锁"。
# 用 -n 试一下就能判断，比 pgrep 更准（pgrep 会误伤名字相近的进程）。
if ! flock -n "$LOCK_FILE" true 2>/dev/null; then
    echo "检测到已有实例持有锁：$LOCK_FILE" >&2
    pgrep -af "$APP_BIN" 2>/dev/null || true
    echo "请先停掉它（pkill -f ${APP_BIN}）再执行本脚本" >&2
    exit 2
fi

sudo -n systemctl restart washcar.service
sleep 2

echo "==> 当前状态"
systemctl is-enabled washcar.service
systemctl is-active washcar.service

cat <<EOF

安装完成。验证步骤：

  1) 开机自启：   sudo reboot，登录后 systemctl status washcar.service 应为 active (running)
  2) 崩溃自愈：   pkill -9 -f ${APP_BIN}
                  等 5 秒后 systemctl status 应重新变成 active (running)
  3) 日志：       journalctl -u washcar.service -f              实时
                  journalctl -u washcar.service --since today  当天
  4) 文件日志：   tail -f ${APP_DIR}/data/log/log_\$(date +%F).txt
  5) 单实例：     另开一个终端跑 ${APP_BIN}
                  服务已在跑时，这条会阻塞等锁而不是抢端口（预期行为）
  6) 配置台：     http://<盒子IP>:8080   （HTTP 端口见 ${APP_DIR}/config.json 的 http.port）
  7) outbox：     sqlite3 ${APP_DIR}/data/command.db \\
                    "SELECT id,msg_type,msg_topic,sent FROM mqtt_messages ORDER BY id DESC LIMIT 10;"
EOF
