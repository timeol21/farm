#!/usr/bin/env bash
# =============================================================================
# washcar 盒子环境体检（RK3568 / aarch64 / Ubuntu 20.04）
#
# 用途：在盒子上、编译之前，把"能不能编译、能不能跑"的每一条前置条件都查一遍。
#       只读，不改系统、不装包、不动仓库文件。
#
# 用法：
#   bash deploy/check-env.sh                 # 常规体检
#   bash deploy/check-env.sh --root /path    # 显式指定项目根（含 include/ 与 src/ 的目录）
#   bash deploy/check-env.sh --quiet         # 只打印 FAIL/WARN，不打印通过项
#   bash deploy/check-env.sh --json          # 机器可读输出（供 deploy.sh 判断）
#
# 退出码：
#   0  全部通过（允许有 WARN）
#   1  存在 FAIL —— 此时不要继续编译，先按提示修
#
# 判据说明：
#   FAIL = 缺了它编译或启动一定失败（编译器/头文件/运行库/项目骨架）
#   WARN = 缺了能编但现场功能会残（摄像头、NPU、串口、时区、磁盘）
# =============================================================================
set -uo pipefail

# ---------- 参数 ----------
PROJECT_ROOT=""
QUIET=0
JSON=0
while [ $# -gt 0 ]; do
    case "$1" in
        --root)  PROJECT_ROOT="${2:-}"; shift 2 ;;
        --quiet) QUIET=1; shift ;;
        --json)  JSON=1; shift ;;
        -h|--help) sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "未知参数: $1（--help 看用法）" >&2; exit 2 ;;
    esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ -z "$PROJECT_ROOT" ]; then
    # 脚本固定放在 <root>/deploy/ 下：根 = deploy 的上一级
    PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
fi
PROJECT_ROOT="$(cd "$PROJECT_ROOT" 2>/dev/null && pwd || echo "$PROJECT_ROOT")"

# ---------- 输出原语 ----------
PASS_N=0
WARN_N=0
FAIL_N=0
MISSING_PKGS=()
declare -a FAIL_LINES=()
declare -a WARN_LINES=()

if [ "$JSON" -eq 1 ]; then QUIET=1; fi

_c() { # _c <color> <text>
    if [ "$JSON" -eq 1 ] || [ ! -t 1 ]; then printf '%s' "$2"; return; fi
    printf '\033[%sm%s\033[0m' "$1" "$2"
}
section() {
    [ "$QUIET" -eq 1 ] && return
    printf '\n%s\n' "$(_c '1;36' "── $1 ──────────────────────────────────────────")"
}
ok()   { PASS_N=$((PASS_N+1)); [ "$QUIET" -eq 1 ] && return; printf '  %s %s\n' "$(_c '0;32' '[ OK ]')" "$1"; }
warn() {
    WARN_N=$((WARN_N+1)); WARN_LINES+=("$1")
    [ "$QUIET" -eq 1 ] && return
    printf '  %s %s\n' "$(_c '1;33' '[WARN]')" "$1"
    [ -n "${2:-}" ] && printf '         %s\n' "$2"
}
fail() {
    FAIL_N=$((FAIL_N+1)); FAIL_LINES+=("$1")
    [ "$QUIET" -eq 1 ] && return
    printf '  %s %s\n' "$(_c '1;31' '[FAIL]')" "$1"
    [ -n "${2:-}" ] && printf '         %s\n' "$2"
}
need_pkg() { MISSING_PKGS+=("$1"); }

# ---------- 0. 项目骨架 ----------
section "0. 项目根目录"
if [ -d "${PROJECT_ROOT}/include" ] && [ -d "${PROJECT_ROOT}/src" ] && [ -f "${PROJECT_ROOT}/CMakeLists.txt" ]; then
    ok "项目根识别成功: ${PROJECT_ROOT}（include/ + src/ + CMakeLists.txt 齐备）"
else
    fail "项目根不成立: ${PROJECT_ROOT}" "需要同时存在 include/、src/、CMakeLists.txt。用 --root 指定正确目录。"
    # 根不对，后续检查没有意义，直接汇总退出
    [ "$JSON" -eq 1 ] && printf '{"pass":%d,"warn":%d,"fail":%d,"root":"%s"}\n' "$PASS_N" "$WARN_N" "$FAIL_N" "$PROJECT_ROOT"
    exit 1
fi

for f in src/CMakeLists.txt src/tests/main_test.cpp include/common/config/config_manager.h; do
    [ -f "${PROJECT_ROOT}/${f}" ] || fail "缺少关键文件: ${f}"
done

# ---------- 1. 系统与架构 ----------
section "1. 系统与架构"
ARCH="$(uname -m)"
case "$ARCH" in
    aarch64|arm64) ok "CPU 架构: ${ARCH}" ;;
    x86_64)        fail "CPU 架构是 ${ARCH}，这不是盒子" "本仓库 lib/rknn 下只有 aarch64 预编译件；x86 上请用 wsl-cross/build-native.sh 走桩构建。" ;;
    *)             fail "CPU 架构: ${ARCH}（期望 aarch64）" ;;
esac

if [ -r /etc/os-release ]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    ok "发行版: ${PRETTY_NAME:-unknown}"
    case "${VERSION_ID:-}" in
        20.04) ok "系统版本与交叉编译 sysroot 对齐（Ubuntu 20.04 / glibc 2.31）" ;;
        *)     warn "系统版本 ${VERSION_ID:-unknown} 与交叉编译假设的 20.04 不一致" "同机编译同机运行则无影响；若产物要拷到别的盒子，注意 glibc 版本。"
    esac
else
    warn "读不到 /etc/os-release，无法确认发行版"
fi

GLIBC="$(ldd --version 2>/dev/null | head -1 | awk '{print $NF}')"
if [ -n "$GLIBC" ]; then
    ok "glibc: ${GLIBC}"
    if [ "$(printf '%s\n2.31\n' "$GLIBC" | sort -V | head -1)" = "2.31" ]; then
        ok "glibc 满足 >= 2.31"
    else
        warn "glibc ${GLIBC} 低于 2.31" "std::filesystem 需要 2.31+（gcc-9 起可绕过，但建议升级）"
    fi
else
    warn "无法读取 glibc 版本"
fi

MEM_MB="$(awk '/MemTotal/{printf "%d", $2/1024}' /proc/meminfo 2>/dev/null || echo 0)"
if [ "$MEM_MB" -ge 1800 ]; then
    ok "内存: ${MEM_MB} MB"
else
    warn "内存仅 ${MEM_MB} MB" "并行编译请降到 -j2，否则容易 OOM 打断链接"
fi

# ---------- 2. 构建工具链 ----------
section "2. 构建工具链"
command -v gcc >/dev/null 2>&1 && GCC_V="$(gcc -dumpversion)" || GCC_V=""
if [ -n "$GCC_V" ]; then
    if [ "${GCC_V%%.*}" -ge 8 ]; then ok "gcc: ${GCC_V}（C++17 可用）"; else fail "gcc ${GCC_V} 过低" "需要 gcc-8+，Ubuntu 20.04 默认 gcc-9。"; fi
else
    fail "未找到 gcc"; need_pkg build-essential
fi

command -v g++ >/dev/null 2>&1 && GXX_V="$(g++ -dumpversion)" || GXX_V=""
if [ -n "$GXX_V" ]; then ok "g++: ${GXX_V}"; else fail "未找到 g++"; need_pkg "g++"; fi

if command -v cmake >/dev/null 2>&1; then
    CMAKE_V="$(cmake --version | head -1 | awk '{print $3}')"
    if [ "$(printf '%s\n3.10\n' "$CMAKE_V" | sort -V | head -1)" = "3.10" ]; then
        ok "cmake: ${CMAKE_V}（>= 3.10）"
    else
        fail "cmake ${CMAKE_V} 低于 3.10" "CMakeLists 声明 cmake_minimum_required(3.10)"
        need_pkg cmake
    fi
else
    fail "未找到 cmake"; need_pkg cmake
fi

command -v make >/dev/null 2>&1 && ok "make: $(make --version | head -1 | awk '{print $1,$3}')" || { fail "未找到 make"; need_pkg make; }
command -v pkg-config >/dev/null 2>&1 && ok "pkg-config 存在" || { warn "未找到 pkg-config" "FFmpeg/OpenSSL 探测会退化到硬编码路径"; need_pkg pkg-config; }
command -v ar >/dev/null 2>&1 && ok "binutils(ar/ld) 存在" || { fail "未找到 binutils"; need_pkg binutils; }
command -v file >/dev/null 2>&1 && ok "file 命令存在（部署脚本用它校验产物架构）" || warn "未找到 file 命令" "deploy.sh 的架构校验会跳过"

JOBS_DEFAULT=$(( (MEM_MB/700) > 0 ? (MEM_MB/700) : 1 ))
[ "$JOBS_DEFAULT" -gt 4 ] && JOBS_DEFAULT=4
ok "建议并行度: -j${JOBS_DEFAULT}（按 ${MEM_MB}MB 内存估算）"

# ---------- 3. 第三方开发库 ----------
section "3. 第三方开发库（编译期）"
PROBE="$(mktemp -d 2>/dev/null || echo /tmp/washcar-probe.$$)"
mkdir -p "$PROBE"

# OpenSSL：SafetyService 的 AES-CBC/Base64 直接调 EVP
# 用循环找而不是 [ -f /usr/include/*/... ]：后者在通配符不匹配时是字面量，
# 匹配多个时又是 "too many arguments"，两种都会误判（shellcheck SC2144）。
OPENSSL_HDR=""
for h in /usr/include/openssl/evp.h /usr/include/*/openssl/evp.h; do
    [ -f "$h" ] && { OPENSSL_HDR="$h"; break; }
done
if [ -n "$OPENSSL_HDR" ]; then
    ok "OpenSSL 头文件存在（${OPENSSL_HDR}）"
else
    fail "缺少 OpenSSL 开发头文件（openssl/evp.h）"; need_pkg libssl-dev
fi
if printf '#include <openssl/evp.h>\nint main(){return EVP_aes_128_cbc()?0:1;}\n' > "$PROBE/t.cpp" 2>/dev/null \
   && g++ "$PROBE/t.cpp" -o "$PROBE/t" -lssl -lcrypto >/dev/null 2>&1; then
    ok "OpenSSL 库可链接（-lssl -lcrypto）"
else
    fail "OpenSSL 库链接失败" "deploy: apt install libssl-dev"; need_pkg libssl-dev
fi

# FFmpeg：摄像头拉流与历史录像（4 个库）
# 头文件在 Debian/Ubuntu 多架构布局下有两处可能位置：
#   /usr/include/libavcodec/avcodec.h                 （部分包）
#   /usr/include/<triplet>/libavcodec/avcodec.h        （x86_64-linux-gnu / aarch64-linux-gnu）
# 只查前者会在盒子上误报“缺 FFmpeg 头”，实际上 gcc 默认搜索路径能找到。
FF_OK=1
for h in libavcodec/avcodec.h libavformat/avformat.h libavutil/avutil.h libswscale/swscale.h; do
    found=0
    for base in /usr/include /usr/include/*-linux-gnu /usr/local/include; do
        [ -f "${base}/${h}" ] && { found=1; break; }
    done
    [ "$found" -eq 1 ] || FF_OK=0
done
if [ "$FF_OK" -eq 1 ]; then
    ok "FFmpeg 头文件齐备（avcodec/avformat/avutil/swscale）"
else
    fail "FFmpeg 开发头文件不全"; need_pkg "libavcodec-dev libavformat-dev libavutil-dev libswscale-dev"
fi

cat > "$PROBE/ff.cpp" <<'EOF'
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libswscale/swscale.h>
}
int main(){ avformat_network_init(); return 0; }
EOF
if g++ "$PROBE/ff.cpp" -o "$PROBE/ff" -lavformat -lavcodec -lavutil -lswscale >/dev/null 2>&1; then
    ok "FFmpeg 库可链接"
else
    fail "FFmpeg 库链接失败（RTSP 拉流与录像不可用）" "deploy: apt install libavcodec-dev libavformat-dev libavutil-dev libswscale-dev"
    need_pkg "libavcodec-dev libavformat-dev libavutil-dev libswscale-dev"
fi

# nlohmann/json：13 个文件直接 include <nlohmann/json.hpp>
if [ -f /usr/include/nlohmann/json.hpp ]; then
    ok "nlohmann/json.hpp 存在（$(grep -m1 -o 'version [0-9.]*' /usr/include/nlohmann/json.hpp 2>/dev/null || echo version unknown)）"
else
    fail "缺少 nlohmann/json.hpp（配置、命令、上报全靠它）" "deploy: apt install nlohmann-json3-dev"; need_pkg nlohmann-json3-dev
fi

# pthread / dl：链接行里显式写出
printf '#include <pthread.h>\n#include <dlfcn.h>\nint main(){pthread_t t; dlopen(0,0); (void)t; return 0;}\n' > "$PROBE/p.cpp"
if g++ "$PROBE/p.cpp" -o "$PROBE/p" -lpthread -ldl >/dev/null 2>&1; then
    ok "pthread / dl 可链接"
else
    fail "pthread / dl 链接失败"; need_pkg build-essential
fi

# sqlite3 源码随仓库走（src/common/sqlite/sqlite3.c），不需要系统 -lsqlite3
[ -f "${PROJECT_ROOT}/src/common/sqlite/sqlite3.c" ] && ok "sqlite3 源码内置（不依赖系统 libsqlite3）" || fail "缺少 src/common/sqlite/sqlite3.c"

rm -rf "$PROBE"

# ---------- 4. 仓库内预编译件（RKNN / RGA / turbojpeg） ----------
section "4. 仓库内预编译件（aarch64）"
RKNN_SO="${PROJECT_ROOT}/lib/rknn/3rdparty/rknpu2/Linux/aarch64/librknnrt.so"
RGA_SO="${PROJECT_ROOT}/lib/rknn/3rdparty/librga/Linux/aarch64/librga.so"
TURBOJPG="${PROJECT_ROOT}/lib/rknn/3rdparty/jpeg_turbo/Linux/aarch64/libturbojpeg.a"

if [ -f "$RKNN_SO" ]; then
    ok "librknnrt.so 存在（$(du -h "$RKNN_SO" | cut -f1)）"
    if command -v file >/dev/null 2>&1; then
        if file "$RKNN_SO" | grep -q 'aarch64'; then ok "librknnrt.so 是 aarch64 ELF"; else fail "librknnrt.so 架构不符"; fi
    fi
    # 运行期能否找到：rpath 指向 bin/lib，这里只提示系统里有没有一份
    if ldconfig -p 2>/dev/null | grep -q librknnrt; then ok "系统 ld 缓存里也有 librknnrt（双保险）"; else warn "系统 ld 缓存里没有 librknnrt" "deploy.sh 会把它拷到 bin/lib 并由 rpath \$ORIGIN/lib 兜住，通常无需装到系统。"; fi
else
    fail "缺少 ${RKNN_SO}" "lib/ 目录没随仓库拷到盒子，或仓库不完整（NPU 推理必需）"
fi

[ -f "$RGA_SO" ] && ok "librga.so 存在" || fail "缺少 ${RGA_SO}" "仓库 lib/librga 不完整"
[ -f "$TURBOJPG" ] && ok "libturbojpeg.a 存在" || fail "缺少 ${TURBOJPG}" "JPEG 编解码必需"

[ -f "${PROJECT_ROOT}/lib/rknn/3rdparty/rknpu2/include/rknn_api.h" ] && ok "rknn_api.h 存在" || fail "缺少 RKNN 头文件（lib/rknn/3rdparty/rknpu2/include）"
[ -f "${PROJECT_ROOT}/lib/rknn/utils/image_utils.c" ] && ok "lib/rknn/utils 存在（业务层编译进 image_utils/file_utils）" || fail "缺少 lib/rknn/utils"

for m in yolov8.rknn lprnet.rknn ppocrv4_det.rknn; do
    [ -f "${PROJECT_ROOT}/lib/rknn/models/${m}" ] && ok "模型 ${m}" || warn "缺少模型 ${m}" "对应检测能力启动时会加载失败（检测服务会跳过该模型）"
done

# ---------- 5. 运行期资源 ----------
section "5. 运行期资源"
WEB="${PROJECT_ROOT}/web/admin"
for f in index.html app.js style.css; do
    [ -f "${WEB}/${f}" ] && ok "web/admin/${f}" || fail "缺少 web/admin/${f}" "本地配置台会 404（HTTP 根目录是 exe 同级的 web/admin）"
done
[ -f "${PROJECT_ROOT}/CMakeLists.txt" ] && ok "顶层 CMakeLists.txt" || fail "缺少顶层 CMakeLists.txt"

# ---------- 6. 设备与硬件节点 ----------
section "6. 设备与硬件节点"
if ls /dev/rknpu* >/dev/null 2>&1 || ls /dev/dri/renderD* >/dev/null 2>&1; then
    ok "NPU/DRM 设备节点存在（$(ls /dev/rknpu* /dev/dri/renderD* 2>/dev/null | tr '\n' ' ')）"
else
    warn "未发现 /dev/rknpu 或 /dev/dri/renderD*" "NPU 推理会退化为 CPU 或在初始化时失败；容器内运行需 --device 透传。"
fi

SERIALS="$(ls /dev/ttyUSB* /dev/ttyS3 /dev/ttyS4 2>/dev/null | tr '\n' ' ')"
if [ -n "$SERIALS" ]; then ok "串口设备: ${SERIALS}"; else warn "未发现 /dev/ttyUSB* 串口" "海天机型需要 RS485/RS232 转 USB；驿公里走 Modbus TCP 可不接串口。"; fi

if [ -e /tmp/vplc.sock ] || [ -e /tmp/vplc-pty ]; then
    ok "检测到虚拟 PLC 端点（/tmp/vplc*），当前配置可能指向 plc-mock"
else
    ok "未检测到虚拟 PLC（现场直连真 PLC 时的正常状态）"
fi

if groups 2>/dev/null | grep -qw dialout; then
    ok "当前用户在 dialout 组（可直连串口）"
else
    warn "当前用户不在 dialout 组" "访问 /dev/ttyUSB* 会 Permission denied：sudo usermod -aG dialout \$USER 后重新登录。"
fi

# ---------- 7. 网络与端口 ----------
section "7. 网络与端口"
HTTP_PORT="$(grep -m1 -o '"port"[^,}]*' "${PROJECT_ROOT}/bin/config.json" 2>/dev/null | tr -dc '0-9' || true)"
HTTP_PORT="${HTTP_PORT:-8080}"
if command -v ss >/dev/null 2>&1; then
    if ss -ltn 2>/dev/null | awk '{print $4}' | grep -qE "[:.]${HTTP_PORT}\$"; then
        warn "端口 ${HTTP_PORT} 已被占用" "已有实例在跑？ss -ltnp | grep ${HTTP_PORT} 确认后再启动，否则 HTTP 起不来。"
    else
        ok "端口 ${HTTP_PORT} 空闲"
    fi
else
    warn "没有 ss 命令，跳过端口检查" "apt install iproute2"
fi

if [ -n "${MQTT_HOST:-}" ]; then
    ok "MQTT_HOST 已指定: ${MQTT_HOST}（跳过探测）"
else
    ok "MQTT broker 地址由 bin/config.json 的 mqtt.brokerIp 决定（本脚本不探测外网）"
fi

# ---------- 8. 磁盘与权限 ----------
section "8. 磁盘与权限"
AVAIL_MB="$(df -Pm "$PROJECT_ROOT" 2>/dev/null | awk 'NR==2{print $4}')"
if [ -n "$AVAIL_MB" ]; then
    if [ "$AVAIL_MB" -ge 2048 ]; then
        ok "项目分区可用空间: ${AVAIL_MB} MB（编译 + 数据库 + 留证图片足够）"
    else
        warn "项目分区只剩 ${AVAIL_MB} MB" "全量编译约需 1.5–2 GB；建议先清理 build/ 与 bin/data/images。"
    fi
else
    warn "无法读取磁盘剩余空间"
fi

if [ -w "$PROJECT_ROOT" ]; then
    ok "项目根可写（build/ 与 bin/ 会建在这里）"
else
    fail "项目根不可写: ${PROJECT_ROOT}" "编译与产物都要落在项目根内，请修正属主：sudo chown -R \$(id -un):\$(id -gn) ${PROJECT_ROOT}"
fi

# ---------- 9. 运行环境 ----------
section "9. 运行环境（服务化）"
command -v flock >/dev/null 2>&1 && ok "flock 存在（单实例锁）" || { warn "缺少 flock" "apt install util-linux；systemd 单元的 ExecStart 用 flock 保证单实例。"; }
if [ "$(ps -p 1 -o comm= 2>/dev/null)" = "systemd" ]; then
    ok "PID 1 是 systemd（可装开机自启服务）"
else
    warn "PID 1 不是 systemd" "只能前台/后台手工启动，deploy.sh --install-service 会跳过。"
fi

if command -v timedatectl >/dev/null 2>&1; then
    if timedatectl show -p NTPSynchronized --value 2>/dev/null | grep -qx yes; then
        ok "系统时间已同步（NTP）"
    else
        warn "系统时间未同步（NTP 关闭）" "物料日检按 8:00 触发、上报带时间戳，时间漂移会直接算错。"
    fi
fi

RUNNING="$(pgrep -f "${PROJECT_ROOT}/bin/main" 2>/dev/null | tr '\n' ' ')"
if [ -n "$RUNNING" ]; then
    warn "已有实例在运行: PID ${RUNNING}" "重新编译前先停掉（systemctl stop washcar 或 kill），否则替换二进制不会生效。"
else
    ok "当前没有本项目实例在跑"
fi

# ---------- 汇总 ----------
echo
if [ "$JSON" -eq 1 ]; then
    printf '{"root":"%s","arch":"%s","pass":%d,"warn":%d,"fail":%d,"missing":"%s"}\n' \
        "$PROJECT_ROOT" "$ARCH" "$PASS_N" "$WARN_N" "$FAIL_N" "$(printf '%s;' "${MISSING_PKGS[@]:-}" | sed 's/;$//')"
else
    printf '%s\n' "$(_c '1;36' '══════════════════ 体检汇总 ══════════════════')"
    printf '  通过 %s   警告 %s   失败 %s\n' "$(_c '0;32' "$PASS_N")" "$(_c '1;33' "$WARN_N")" "$(_c '1;31' "$FAIL_N")"

    if [ ${#MISSING_PKGS[@]} -gt 0 ]; then
        # 去重后给出可直接执行的安装命令
        UNIQ_PKGS="$(printf '%s\n' "${MISSING_PKGS[@]}" | tr ' ' '\n' | awk 'NF && !seen[$0]++' | tr '\n' ' ')"
        printf '\n  建议安装:\n    sudo apt update && sudo apt install -y %s\n' "$UNIQ_PKGS"
    fi

    if [ "$FAIL_N" -gt 0 ]; then
        printf '\n  %s\n' "$(_c '1;31' '存在阻塞项，先修复再编译：')"
        for l in "${FAIL_LINES[@]}"; do printf '    · %s\n' "$l"; done
        exit 1
    fi

    printf '\n  %s\n' "$(_c '0;32' '环境可用。下一步：bash deploy/deploy.sh')"
    if [ "$WARN_N" -gt 0 ]; then
        printf '  （%s 条警告不阻塞编译，但会让现场功能残缺，建议逐条确认）\n' "$WARN_N"
    fi
fi

[ "$FAIL_N" -gt 0 ] && exit 1
exit 0
