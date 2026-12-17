#!/bin/sh
# ============================================================
# build.sh —— RK3568 板上一键编译
# 用法:
#   chmod +x build.sh
#   ./build.sh                        # 默认: 纯 Qt, 零第三方依赖
#   ./build.sh with_opencv            # 启用真实相机采集(需 libopencv-dev)
#   ./build.sh with_modbus            # 启用 PLC 剔除输出(需 libmodbus-dev)
#   ./build.sh with_mes               # 启用 MES/上位机上报(需 libqt5network)
#   ./build.sh with_opencv with_modbus with_mes
# 完成后运行:
#   ./WorkpieceInspection -fullscreen
# ============================================================
set -e
cd "$(dirname "$0")"

# 工具链预检: 缺任一工具时给出明确的安装指引
for t in qmake make g++; do
    if ! command -v "$t" >/dev/null 2>&1; then
        echo "==> 缺少 $t。请先执行: sudo apt install -y build-essential"
        echo "    (g++/make 由 build-essential 提供; qmake 随板载 Qt 5.12.8 安装)"
        exit 1
    fi
done

FLAGS=""
for a in "$@"; do
    case "$a" in
        with_opencv|with_modbus|with_mes) FLAGS="$FLAGS CONFIG+=$a" ;;
        *) echo "未知参数: $a (支持: with_opencv / with_modbus / with_mes)"; exit 1 ;;
    esac
done

# 构建参数变更时清理旧目标(防止开关切换后新旧宏定义的 .o 混链)
FLAGFILE=".build_flags"
OLD_FLAGS="$(cat "$FLAGFILE" 2>/dev/null || true)"
if [ "$OLD_FLAGS" != "$FLAGS" ]; then
    echo "==> 构建参数变更, 先清理旧目标"
    qmake WorkpieceInspection.pro >/dev/null 2>&1 || true
    make distclean >/dev/null 2>&1 || true
fi
printf '%s' "$FLAGS" > "$FLAGFILE"

echo "==> qmake $FLAGS"
qmake WorkpieceInspection.pro $FLAGS

echo "==> make -j$(nproc 2>/dev/null || echo 4)"
make -j"$(nproc 2>/dev/null || echo 4)"

echo
echo "==> 完成: ./WorkpieceInspection"
echo "    全屏:   ./WorkpieceInspection -fullscreen"
echo "    无桌面: QT_QPA_PLATFORM=linuxfb:fb=/dev/fb0 ./WorkpieceInspection -fullscreen"
