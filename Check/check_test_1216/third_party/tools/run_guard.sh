#!/bin/bash
#
#   check_test 守护启动器
#
#   为什么需要它：
#     程序自身只能"崩溃时留痕 + 资源越限时暂停"，但进程一旦被内核直接杀掉，
#     就没有任何代码机会执行。本脚本在进程外面兜一层：
#       1) 启动前先跑只读预检，不通过一律不启动
#       2) 已存在暂停标记时拒绝启动，必须人工带 --resume 确认
#       3) 进程非正常退出时，写暂停标记，并且 **绝不自动重启**
#       4) 正常退出（SIGTERM/信号量）直接返回 0
#
#   用法：
#     ./third_party/tools/run_guard.sh              正常启动
#     ./third_party/tools/run_guard.sh --resume     人工确认故障已排除后启动
#     ./third_party/tools/run_guard.sh --selftest   自检
#     ./third_party/tools/run_guard.sh --check      只跑预检，不启动
#
#   退出码：
#     0   正常退出
#     2   预检不通过，未启动
#     3   存在暂停标记，未启动
#     其它 = 程序本身的退出码
#
set -u

cd "$(dirname "$0")/../.." || exit 90
ROOT="$(pwd)"
BIN="./build/check_test"
RUNTIME="$ROOT/third_party/runtime"
PAUSED="$RUNTIME/PAUSED"

say() { printf '[guard] %s\n' "$*"; }

if [ ! -x "$BIN" ]; then
    say "找不到可执行文件 $BIN，请先执行 ./build.sh"
    exit 90
fi

# ---- 1) 暂停标记：未获人工确认一律不启动 ----
if [ -f "$PAUSED" ] && [ "${1:-}" != "--resume" ]; then
    say "检测到暂停标记：$PAUSED"
    say "上次运行未正常收尾，原因如下："
    sed 's/^/        /' "$PAUSED"
    say "请确认故障已排除后执行： ./third_party/tools/run_guard.sh --resume"
    exit 3
fi

# ---- 2) 只读预检：不通过不启动 ----
say "执行只读预检 ..."
"$BIN" --preflight
rc=$?
if [ $rc -ne 0 ]; then
    say "预检未通过（rc=$rc），拒绝启动。"
    exit 2
fi

if [ "${1:-}" = "--check" ]; then
    say "仅预检模式，结束。"
    exit 0
fi

# ---- 3) 启动并等待 ----
mkdir -p "$RUNTIME"
say "启动 $BIN $*"
"$BIN" "$@"
rc=$?

# ---- 4) 结果处理：不自动重启 ----
if [ $rc -eq 0 ]; then
    say "进程正常退出。"
    exit 0
fi

say "进程异常退出：rc=$rc"
if [ ! -f "$PAUSED" ]; then
    {
        printf 'reason=abnormal_exit: rc=%s\n' "$rc"
        printf 'time=%s\n' "$(date '+%Y-%m-%d %H:%M:%S')"
    } > "$PAUSED"
fi

say "已写入暂停标记：$PAUSED"
latest_crash="$(ls -1t "$RUNTIME"/crash_*.txt 2>/dev/null | head -1)"
[ -n "$latest_crash" ] && say "最近崩溃报告：$latest_crash"
say "不会自动重启。排查后执行： ./third_party/tools/run_guard.sh --resume"
exit "$rc"
