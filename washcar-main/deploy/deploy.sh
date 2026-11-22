#!/usr/bin/env bash
# =============================================================================
# washcar 盒子一键部署（在 RK3568 盒子上直接编译 + 落地运行目录）
#
# 约定（与现场目录保持一致，不要在别处改）：
#   项目根 = 同时存在 include/ 与 src/ 的那一级目录
#            现场为 /home/ztl/program/washcar-main/
#   编译产物 = <项目根>/build/            （CMake 构建目录，可整个删除重建）
#   运行产物 = <项目根>/bin/              （可执行文件 + 配置 + 静态页 + 运行库 + 数据）
#             bin/main                     可执行文件
#             bin/config.json              首次运行自动生成模板，之后由配置台维护
#             bin/web/admin/               本地配置台静态页（HTTP 根目录）
#             bin/lib/                     librknnrt.so / librga.so（rpath 从 $ORIGIN/lib 找）
#             bin/data/                    command.db / ai.db / images/ / log/ / maintenance.flag
#
# 用法：
#   bash deploy/deploy.sh                  # 配置 → 编译 → 落地 → 自检（默认 3 核，不跑环境体检）
#   bash deploy/deploy.sh JOBS=4           # 指定并行度 4 核（等价 -j4 / -j 4 / --jobs=4）
#   bash deploy/deploy.sh rebuild          # 清空 build/ 重新编译
#   bash deploy/deploy.sh clean            # 只删 build/ 与 bin/（不动源码与数据）
#   bash deploy/deploy.sh --with-tests     # 连测试 target 一起编
#   bash deploy/deploy.sh --check          # 顺带跑一次环境体检（新盒子建议先单独跑 check-env.sh）
#   bash deploy/deploy.sh --install-service# 额外安装 systemd 开机自启
#   bash deploy/deploy.sh --skip-stage     # 只编译不落地（调试编译错误时用）
#
# 并行度：不写 = 3 核；写了就用写的。核数由 Linux 指令（nproc / /proc/cpuinfo / getconf）
# 在本机（盒子）实查，超过实查核数时自动按实查核数跑，不会报错。
#
# 环境体检：默认不跑（部署新盒子时先单独执行 deploy/check-env.sh 一次即可）。
#
# 退出码：0 成功；1 体检失败（仅 --check）；2 配置失败；3 编译失败；4 落地自检失败
# =============================================================================
set -euo pipefail

# ---------- 参数 ----------
ACTION="all"
JOBS=""
BUILD_TYPE="Release"
WITH_TESTS=0
RUN_CHECK=0
DO_STAGE=1
INSTALL_SERVICE=0

set_jobs() {
    case "$1" in
        ''|*[!0-9]*) echo "并行度必须是正整数，收到: '$1'" >&2; exit 64 ;;
    esac
    if [ "$1" -lt 1 ]; then
        echo "并行度必须 >= 1，收到: $1" >&2; exit 64
    fi
    JOBS="$1"
}

while [ $# -gt 0 ]; do
    arg="$1"
    case "$arg" in
        all|rebuild|clean|configure) ACTION="$arg" ;;
        -h|--help)                   awk 'NR>1 && /^#/ {sub(/^# ?/,""); print; next} NR>1 {exit}' "$0"; exit 0 ;;
        -j|-j[0-9]*)
            if [ "$arg" = "-j" ]; then
                [ $# -ge 2 ] || { echo "-j 后面缺少并行度" >&2; exit 64; }
                set_jobs "$2"; shift
            else
                set_jobs "${arg#-j}"
            fi
            ;;
        --jobs)
            [ $# -ge 2 ] || { echo "--jobs 后面缺少并行度" >&2; exit 64; }
            set_jobs "$2"; shift
            ;;
        -j=*)                        set_jobs "${arg#-j=}" ;;
        --jobs=*)                    set_jobs "${arg#--jobs=}" ;;
        --type=*)                    BUILD_TYPE="${arg#--type=}" ;;
        --with-tests)                WITH_TESTS=1 ;;
        --check)                     RUN_CHECK=1 ;;
        --no-check)                  RUN_CHECK=0 ;;   # 兼容旧写法，现在默认就不跑
        --skip-stage)                DO_STAGE=0 ;;
        --install-service|--with-service) INSTALL_SERVICE=1 ;;
        *=*)
            # 现场习惯：名字=值 形式，目前只认并行度与构建类型
            _key="${arg%%=*}"; _val="${arg#*=}"
            case "$(printf '%s' "$_key" | tr 'A-Z' 'a-z')" in
                j|jobs)                      set_jobs "$_val" ;;
                type|build_type|buildtype)   BUILD_TYPE="$_val" ;;
                *) echo "未知参数: $arg（--help 看用法）" >&2; exit 64 ;;
            esac
            ;;
        *) echo "未知参数: $arg（--help 看用法）" >&2; exit 64 ;;
    esac
    shift
done

# ---------- 项目根：以 include/ + src/ 所在目录为准 ----------
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

find_root() {
    local d="$1"
    while [ "$d" != "/" ]; do
        if [ -d "$d/include" ] && [ -d "$d/src" ] && [ -f "$d/CMakeLists.txt" ]; then
            printf '%s' "$d"; return 0
        fi
        d="$(dirname "$d")"
    done
    return 1
}
if ! ROOT="$(find_root "$ROOT")"; then
    echo "错误：从 ${SCRIPT_DIR} 向上找不到项目根（需要同时含 include/、src/、CMakeLists.txt）" >&2
    echo "     请把本脚本放在 <项目根>/deploy/ 下，或在正确目录执行。" >&2
    exit 64
fi

BUILD_DIR="${ROOT}/build"
BIN_DIR="${ROOT}/bin"
MAIN_BIN="${BIN_DIR}/main"
RKNN_DIR="${ROOT}/lib/rknn/3rdparty/rknpu2/Linux/aarch64"
RGA_DIR="${ROOT}/lib/rknn/3rdparty/librga/Linux/aarch64"

c_blue() { printf '\033[1;36m%s\033[0m\n' "$*"; }
c_green() { printf '\033[0;32m%s\033[0m\n' "$*"; }
c_yellow() { printf '\033[1;33m%s\033[0m\n' "$*"; }
c_red() { printf '\033[1;31m%s\033[0m\n' "$*"; }
step() { printf '\n%s\n' "$(c_blue "==> $*")"; }

# ---------- 本机 CPU 核数：全部用 Linux 指令在运行本脚本的机器上现查 ----------
# 绝不写死任何核数，也不用开发机的核数。探测顺序：
#   1) nproc                      —— coreutils，遵循 CPU 亲和性（taskset/容器限核时为准）
#   2) /proc/cpuinfo 的 processor 行 —— 没有 coreutils 时最可靠（盒子精简系统常见）
#   3) getconf _NPROCESSORS_ONLN  —— POSIX 兜底
#   4) 都失败 → 1（宁可慢，不会因为取不到就把并发开大）
detect_cores() {
    local n=""

    if command -v nproc >/dev/null 2>&1; then
        n="$(nproc 2>/dev/null || true)"
    fi

    if ! printf '%s' "$n" | grep -qE '^[0-9]+$'; then
        n="$(grep -c '^processor[[:space:]]*:' /proc/cpuinfo 2>/dev/null || true)"
    fi

    if ! printf '%s' "$n" | grep -qE '^[0-9]+$'; then
        n="$(getconf _NPROCESSORS_ONLN 2>/dev/null || true)"
    fi

    printf '%s' "$n" | grep -qE '^[0-9]+$' || n=1
    [ "$n" -ge 1 ] 2>/dev/null || n=1
    printf '%s' "$n"
}

NPROC="$(detect_cores)"
NPROC_MODEL="$(awk -F': ' '/^model name|^Hardware|^Model/{print $2; exit}' /proc/cpuinfo 2>/dev/null | tr -d '\r' || true)"

# 并行度策略：
#   1) 不传 → 默认 3
#   2) 传了 → 用传的值
#   3) 统一钳到"这台机器实际核数"（超过没意义，只会排队等 CPU），banner 里说明被降过
JOBS_GIVEN=0
if [ -z "$JOBS" ]; then
    JOBS=3
else
    JOBS_GIVEN=1
fi

if [ "$JOBS" -gt "$NPROC" ]; then
    if [ "$JOBS_GIVEN" -eq 1 ]; then
        JOBS_SRC="（指定 ${JOBS} 核 > 本机实查 ${NPROC} 核，已降为 ${NPROC}）"
    else
        JOBS_SRC="（默认 3 核，本机实查只有 ${NPROC} 核，已降为 ${NPROC}）"
    fi
    JOBS="$NPROC"
elif [ "$JOBS_GIVEN" -eq 1 ]; then
    JOBS_SRC="（手工指定）"
else
    JOBS_SRC="（默认）"
fi

CORE_NOTE=""
if [ -n "${NPROC_MODEL}" ]; then
    CORE_NOTE="   （${NPROC_MODEL}）"
fi

cat <<EOF
$(c_blue "washcar 部署")
  项目根   : ${ROOT}
  构建目录 : ${BUILD_DIR}
  运行目录 : ${BIN_DIR}
  本机核数 : ${NPROC}${CORE_NOTE}   ← 由 nproc / /proc/cpuinfo 在本机实查
  并行度   : -j${JOBS}${JOBS_SRC}   构建类型: ${BUILD_TYPE}
EOF

# 本脚本走盒子本机编译（WASHCAR_NATIVE=OFF + 主机自带编译器），
# 在 x86 上跑会编完所有静态库、在最后链接 aarch64 的 librknnrt/librga 时才失败，提前提醒一句。
HOST_ARCH="$(uname -m 2>/dev/null || echo unknown)"
if [ "$HOST_ARCH" != "aarch64" ] && [ "$HOST_ARCH" != "arm64" ]; then
    c_yellow "提示：本机架构是 ${HOST_ARCH}，不是 aarch64 —— 本脚本给盒子本机编译用，在 ${HOST_ARCH} 上会在链接 aarch64 运行库时失败。"
    c_yellow "     只想验证能不能编过，用 --skip-stage 配合只看静态库；真正产物请在盒子上跑。"
fi

# ---------- clean ----------
if [ "$ACTION" = "clean" ]; then
    step "清理构建与运行目录"
    rm -rf "$BUILD_DIR"
    # bin/ 里有现场配置与数据库，不能连 data 一起删
    if [ -d "$BIN_DIR" ]; then
        # ${BIN_DIR:?} 兜底：变量意外为空时宁可报错，也不要变成 rm -rf /lib /web /main
        rm -rf "${BIN_DIR:?}/lib" "${BIN_DIR:?}/web" "${BIN_DIR:?}/main"
        c_yellow "已保留 ${BIN_DIR}/config.json 与 ${BIN_DIR}/data（现场数据）"
    fi
    c_green "清理完成"
    exit 0
fi

# ---------- 1. 环境体检（可选，默认不跑） ----------
if [ "$RUN_CHECK" -eq 1 ]; then
    step "环境体检（--check）"
    if ! bash "${SCRIPT_DIR}/check-env.sh" --root "$ROOT"; then
        c_red "体检未通过，中止编译。修完再跑；确认环境没问题可去掉 --check。"
        exit 1
    fi
fi

# ---------- 2. configure ----------
# rpath 三条一起给：
#   $ORIGIN/lib                      → 部署时拷进 bin/lib 的 librknnrt/librga
#   $ORIGIN                          → 万一有人把 .so 直接放在 exe 旁边
#   仓库内绝对路径                    → bin 之外的原地调试（build/src/main 直接跑）也能起
RPATH="\$ORIGIN/lib;\$ORIGIN;${RKNN_DIR};${RGA_DIR}"

if [ "$ACTION" = "rebuild" ]; then
    step "rebuild：清空 ${BUILD_DIR}"
    rm -rf "$BUILD_DIR"
fi

NEED_CONFIGURE=0
[ -f "${BUILD_DIR}/CMakeCache.txt" ] || NEED_CONFIGURE=1
[ "$ACTION" = "configure" ] && NEED_CONFIGURE=1
# CMakeLists 改过就重配（缓存里记的 HOME_DIRECTORY 与当前一致时才算没改）
if [ "$NEED_CONFIGURE" -eq 0 ]; then
    CACHED_SRC="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "${BUILD_DIR}/CMakeCache.txt" | head -1)"
    [ "$CACHED_SRC" = "$ROOT" ] || NEED_CONFIGURE=1
fi

if [ "$NEED_CONFIGURE" -eq 1 ] || [ "$ACTION" = "configure" ]; then
    step "CMake 配置"
    cmake -S "$ROOT" -B "$BUILD_DIR" \
        -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
        -DWASHCAR_NATIVE=OFF \
        -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON \
        -DCMAKE_INSTALL_RPATH="$RPATH" \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
        || { c_red "配置失败"; exit 2; }
else
    step "CMake 配置（复用缓存）"
    c_yellow "跳过 configure；改了 CMakeLists 请执行 bash deploy/deploy.sh configure"
fi

[ "$ACTION" = "configure" ] && exit 0

# ---------- 3. 编译 ----------
step "编译"
BUILD_ARGS=(--build "$BUILD_DIR" -j "$JOBS")
if [ "$WITH_TESTS" -eq 0 ]; then
    BUILD_ARGS+=(--target main)
    TARGET_DESC="main"
else
    TARGET_DESC="全部（含测试）"
fi
c_yellow "target: ${TARGET_DESC}"

if ! cmake "${BUILD_ARGS[@]}"; then
    c_red "编译失败。常见原因："
    echo "  · 头文件缺失      → 先跑 deploy/check-env.sh 看 FAIL 项"
    echo "  · OOM 被 kill     → 降并行度：bash deploy/deploy.sh -j1"
    echo "  · 缓存脏          → bash deploy/deploy.sh rebuild"
    exit 3
fi

BUILT_BIN="${BUILD_DIR}/src/main"
[ -f "$BUILT_BIN" ] || { c_red "编译声称成功但找不到 ${BUILT_BIN}"; exit 3; }
c_green "编译完成: $(du -h "$BUILT_BIN" | cut -f1)"

# ---------- 4. 落地 ----------
if [ "$DO_STAGE" -eq 0 ]; then
    c_yellow "--skip-stage：产物留在 ${BUILD_DIR}/src/main"
    exit 0
fi

step "落地到 ${BIN_DIR}"
mkdir -p "$BIN_DIR/lib" "$BIN_DIR/web" "$BIN_DIR/data"

# 4.1 可执行文件（先替换再原子 rename，避免运行中的进程拿到半边文件）
install -m 0755 "$BUILT_BIN" "${BIN_DIR}/.main.new"
mv -f "${BIN_DIR}/.main.new" "$MAIN_BIN"
c_green "  bin/main"

# 4.2 静态页（HTTP 根目录固定为 exe 同级 web/admin）
if [ -d "${ROOT}/web/admin" ]; then
    rm -rf "${BIN_DIR:?}/web/admin"
    cp -a "${ROOT}/web/admin" "${BIN_DIR}/web/admin"
    c_green "  bin/web/admin  ($(find "${BIN_DIR}/web/admin" -type f | wc -l | tr -d ' ') 个文件)"
else
    c_red "  缺少 web/admin，配置台会 404"
fi

# 4.3 运行库：拷到 bin/lib，由 rpath 的 $ORIGIN/lib 兜住
for so in "${RKNN_DIR}/librknnrt.so" "${RGA_DIR}/librga.so"; do
    if [ -f "$so" ]; then
        cp -f "$so" "${BIN_DIR}/lib/"
        c_green "  bin/lib/$(basename "$so")"
    else
        c_red "  缺少运行库: $so"
    fi
done

# 4.4 配置：不存在就让程序自己生成模板（它会在首次启动时写 config.json）
if [ -f "${BIN_DIR}/config.json" ]; then
    c_green "  bin/config.json（已存在，保留现场配置）"
else
    c_yellow "  bin/config.json 不存在：首次启动会用内置默认值生成模板（随后必须手工改 boxNo / broker / PLC / RTSP）"
fi

# ---------- 5. 自检 ----------
step "产物自检"
SELF_CHECK_OK=1

if command -v file >/dev/null 2>&1; then
    if file "$MAIN_BIN" | grep -q 'aarch64'; then
        c_green "  架构: aarch64 ELF"
    else
        c_red   "  架构不是 aarch64：$(file -b "$MAIN_BIN")"; SELF_CHECK_OK=0
    fi
fi

if command -v ldd >/dev/null 2>&1; then
    MISSING="$(ldd "$MAIN_BIN" 2>/dev/null | grep 'not found' || true)"
    if [ -z "$MISSING" ]; then
        c_green "  动态依赖全部可解析"
    else
        c_red "  动态依赖缺失："
        printf '%s\n' "$MISSING" | sed 's/^/    /'
        echo "    排查：缺的是 rknn/rga 就确认 bin/lib 里有没有；缺 avcodec/ssl 就装对应的 dev/runtime 包。"
        SELF_CHECK_OK=0
    fi
fi

if command -v readelf >/dev/null 2>&1; then
    RP="$(readelf -d "$MAIN_BIN" 2>/dev/null | grep -E 'RUNPATH|RPATH' | sed 's/.*\[\(.*\)\]/\1/' || true)"
    [ -n "$RP" ] && c_green "  rpath: ${RP}" || c_yellow "  未写入 rpath（运行期需 LD_LIBRARY_PATH）"
fi

# 端口占用：新旧实例冲突是现场最常见的"改了没生效"
if command -v ss >/dev/null 2>&1; then
    PORT="$(grep -m1 -o '"port"[[:space:]]*:[[:space:]]*[0-9]*' "${BIN_DIR}/config.json" 2>/dev/null | tr -dc '0-9' || true)"
    PORT="${PORT:-8080}"
    if ss -ltn 2>/dev/null | awk '{print $4}' | grep -qE "[:.]${PORT}\$"; then
        c_yellow "  端口 ${PORT} 当前被占用：启动前先停旧实例"
    else
        c_green "  端口 ${PORT} 空闲"
    fi
fi

# ---------- 6. 可选：systemd ----------
if [ "$INSTALL_SERVICE" -eq 1 ]; then
    step "安装 systemd 服务"
    if [ "$(ps -p 1 -o comm= 2>/dev/null)" != "systemd" ]; then
        c_yellow "PID 1 不是 systemd，跳过"
    else
        UNIT=/etc/systemd/system/washcar.service
        SUDO=""
        [ "$(id -u)" -ne 0 ] && SUDO="sudo"
        $SUDO tee "$UNIT" >/dev/null <<EOF
[Unit]
Description=washcar box agent (RK3568)
Documentation=file://${BIN_DIR}/config.json
Wants=network-online.target
After=network-online.target

[Service]
Type=simple
User=$(id -un)
Group=$(id -gn)
WorkingDirectory=${BIN_DIR}
Environment=WASHCAR_CONFIG=${BIN_DIR}/config.json
# flock 保证全局单实例：手工再跑一次 ./main 会排队等锁，不会抢端口和数据库
ExecStart=/usr/bin/flock ${BIN_DIR}/.washcar.lock ${BIN_DIR}/main
Restart=always
RestartSec=5
StandardOutput=journal
StandardError=journal
SyslogIdentifier=washcar
LimitNOFILE=65536

[Install]
WantedBy=multi-user.target
EOF
        $SUDO systemctl daemon-reload
        $SUDO systemctl enable washcar.service >/dev/null
        $SUDO systemctl restart washcar.service
        sleep 2
        c_green "  服务状态: $(systemctl is-enabled washcar.service 2>/dev/null) / $(systemctl is-active washcar.service 2>/dev/null)"
        echo "  看日志: journalctl -u washcar -f"
    fi
fi

# ---------- 汇总 ----------
echo
if [ "$SELF_CHECK_OK" -eq 1 ]; then
    c_green "════════ 部署完成 ════════"
else
    c_red   "════════ 部署完成，但自检有异常（见上） ════════"
fi
cat <<EOF

产物布局：
  ${BIN_DIR}/main              $(du -h "$MAIN_BIN" 2>/dev/null | cut -f1)
  ${BIN_DIR}/config.json       $( [ -f "${BIN_DIR}/config.json" ] && echo 已存在 || echo 待首次启动生成 )
  ${BIN_DIR}/web/admin/        配置台静态页
  ${BIN_DIR}/lib/              运行库
  ${BIN_DIR}/data/             数据库/日志/留证图片（自动创建）

下一步：
  1) 首次部署必须改 ${BIN_DIR}/config.json：
       box.boxNo          盒号（与云端一致，MQTT clientId 也用它）
       box.boxType        haiTian / yiGongLi
       mqtt.brokerIp      云端 broker
       plcSerial.port     真 PLC 填 /dev/ttyUSB0（默认是 /tmp/vplc-pty 虚拟 PLC）
       plcTcp.host        驿公里 Modbus TCP 的 PLC 地址
       cameras[].url      现场 RTSP 地址
  2) 前台试跑：cd ${BIN_DIR} && ./main
  3) 装开机自启：bash deploy/deploy.sh --install-service
  4) 打开配置台：http://<盒子IP>:8080   （默认账号 admin / 密码 washcar，登录后立刻改）

EOF

[ "$SELF_CHECK_OK" -eq 1 ] || exit 4
exit 0
