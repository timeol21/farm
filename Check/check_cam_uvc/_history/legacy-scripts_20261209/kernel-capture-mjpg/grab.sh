#!/bin/sh
# grab.sh — 方法①：内核官方 capture.c 抓 MJPG → 零转码直出 JPEG（快、支持高像素）
#
# 适用：>2MP 相机（USB2 带宽下 YUYV 不可行，MJPG 是唯一高清档）
# 本脚本只做"接线"，不含任何图像算法。每个步骤由官方工具完成：
#   build/capture : Linux 内核官方示例 capture.c(v5.10) 编译产物
#                   补丁：常量(640x480 YUYV -> MJPG，超时 2s -> 8s) + 新增 -s WxH，见 patches/
#   grep/head/cut/wc/dd/tail : GNU coreutils —— 按 SOI/EOI 切出第 K 帧
#       UVC MJPG 熵编码段对 0xFF 做字节 stuffing(FF->FF 00)，除真实 EOI 标记外，
#       码流中不会出现 FF D9，故 SOI(FF D8)~其后第一处 EOI(FF D9) 就是完整一帧。
#       全程不重编码：输出就是相机编码的原始 JPEG 字节，零转码开销。
#   ffmpeg : 仅用于"解码 + signalstats 测亮度"，不参与输出编码
#   ffmpeg -list_formats all : 仅用于 --width auto 时枚举相机最大 MJPG 档（ffmpeg 自带）
#
# 为什么需要"选帧"（2026-11-30 实测）：
#   相机开流后自动曝光(AE)从过长曝光开始收敛，前 20 多帧偏亮甚至全白。
#   只抓 2 帧取最后一帧 → 必然拿到未收敛的那张（实测 YAVG 236~254）。
#   因此默认抓 60 帧，逐帧测 YAVG，挑最接近目标亮度的那一帧，再按 SOI/EOI 零转码切出。
#
# 用法：
#   ./grab.sh [--dev /dev/video0] [--width auto|N] [--height auto|N]
#             [--count auto|N] [--pick luma|sharp|last] [--window 12]
#             [--target-luma 140] [--no-auto-exposure]
#             [--bin build/capture] [--min-size auto|N]
#             [--out /path/to/x.jpg] [--keep-raw]
#
# 分辨率默认 auto：自动取相机 MJPG 支持的最大档（16MP 相机上板后无需任何参数）。
# 自动探测用 ffmpeg 自带的 v4l2 枚举，不依赖任何自写工具；ffmpeg 缺失时请显式给 --width/--height。
#
# 帧数默认 auto（**换任何相机都不用改参数**）：
#   auto 先按像素量取一档初始帧数（≥8MP 取 24、≥4MP 取 32、其余 60），
#   抓完量一下实际耗时；若整段流不足 2.5 秒（说明相机帧率高、AE 还没走完），
#   自动按比例加抓一次，保证流的时间跨度一定跨过自动曝光收敛窗口。
#   AE 收敛是**时间**相关（实测 1.5~2.5 秒），不是帧数相关，所以判据用时间。
# 校验阈值 min-size 默认 auto = max(10000, W*H/400)，16MP 下约 40 KB。
#
# 挑帧策略（--pick，2026-12-03 加）：
#   luma  : 默认。全流逐帧测亮度，挑最接近 --target-luma 的。适合定焦相机（2MP 那台）。
#   sharp : 只测流尾 --window 帧（默认 12），先按亮度筛掉过曝/欠曝，再挑 sobel 边缘最强的一帧。
#           16MP 相机是**自动对焦**，实测前 15~25 帧对焦还在收敛（sobel 20.4 → 28.9，差 40%），
#           只按亮度挑会挑到第 6 帧这种"亮度刚好、但对焦没完成"的软片。16MP 必须用 sharp。
#   last  : 直接取最后一帧，不做任何测量（最快，零转码）。
#
# 输出位置（整个目录搬到任何地方都能用）：
#   1) 给了 --out         → 就用这个路径
#   2) 设了 UVC_PHOTO_ROOT → $UVC_PHOTO_ROOT/<方法>/<YYYYMMDD_HH>/
#   3) 父目录含 docs/     → 视为在 check_cam_uvc 树内，用 <父目录>/photo/<方法>/<YYYYMMDD_HH>/
#   4) 以上都不满足       → 用 <本目录>/photo/<方法>/<YYYYMMDD_HH>/
#   <方法> 取 mjpg / yuyv / ffmpeg —— 不同方法的成片分开存，方便逐方法比画质。
#
# 返回码：0 成功；1 参数错误；2 抓拍失败；4 分辨率探测失败；7 无完整帧

set -u

HERE="$(cd "$(dirname "$0")" && pwd)"

DEV=/dev/video0
W=auto
H=auto
COUNT=auto
TARGET=140
AUTOEXP=1
BIN="$HERE/build/capture"
MIN=auto
PICKMODE=luma
WINDOW=12
OUT=""
KEEP_RAW=0

SOI="$(printf '\377\330')"   # FF D8
EOI="$(printf '\377\331')"   # FF D9

# 档位探测：用 ffmpeg 自带的 v4l2 枚举（-list_formats all），不依赖任何自写工具。
# 输出示例：] Compressed:  mjpeg : Motion-JPEG : 1920x1080 1280x960 ...
probe_size()
{
	fmt="$1"                                  # mjpeg / yuyv422
	res="$(ffmpeg -hide_banner -f v4l2 -list_formats all -i "$DEV" 2>&1 | awk -v tag="$fmt" '
		index($0, tag) {
			for (i = 1; i <= NF; i++) {
				if ($i ~ /^[0-9]+x[0-9]+$/) {
					split($i, a, "x")
					area = a[1] * a[2]
					if (area > best) { best = area; bw = a[1]; bh = a[2] }
				}
			}
		}
		END { if (best > 0) print bw "x" bh }')"
	if [ -z "$res" ]; then
		echo "无法自动探测分辨率：ffmpeg 没能枚举出 $fmt 档位" >&2
		echo "      该相机可能不支持 $fmt，或设备节点选错" >&2
		echo "      手工看档位： ffmpeg -f v4l2 -list_formats all -i $DEV" >&2
		return 4
	fi
	W="${res%x*}"
	H="${res#*x}"
	echo "[信息] $fmt 最大档：${W}x${H}（ffmpeg 枚举，可用 --width/--height 覆盖）" >&2
	return 0
}

photo_root()
{
	# 2026-12-09 起：photo 归各方法目录自己所有；UVC_PHOTO_ROOT 直接作为根，不再拼 /<方法>
	if [ -n "${UVC_PHOTO_ROOT:-}" ]; then
		printf '%s\n' "$UVC_PHOTO_ROOT"
		return 0
	fi
	printf '%s\n' "$2/photo"
}

# 毫秒时钟（date +%s%N 在 BusyBox/coreutils 上都可用；万一不支持则退到秒级）
now_ms()
{
	n="$(date +%s%N 2>/dev/null)"
	case "$n" in
		'' | *[!0-9]*) echo $(( $(date +%s) * 1000 )) ;;
		*)             echo $(( n / 1000000 )) ;;
	esac
}

# 抓 n 帧到 $ALL，并把耗时记到 CAP_MS（毫秒）
CAP_MS=0
capture_stream()
{
	_t0="$(now_ms)"
	"$BIN" -d "$DEV" -f -s "${W}x${H}" -c "$1" -o > "$ALL"
	_rc=$?
	CAP_MS=$(( $(now_ms) - _t0 ))
	return $_rc
}

while [ $# -gt 0 ]; do
	case "$1" in
		--dev)      DEV="$2";      shift 2 ;;
		--width)    W="$2";        shift 2 ;;
		--height)   H="$2";        shift 2 ;;
		--count)    COUNT="$2";    shift 2 ;;
		--pick)     PICKMODE="$2"; shift 2 ;;
		--window)   WINDOW="$2";   shift 2 ;;
		--target-luma) TARGET="$2"; shift 2 ;;
		--no-auto-exposure) AUTOEXP=0; shift ;;
		--bin)      BIN="$2";      shift 2 ;;
		--min-size) MIN="$2";      shift 2 ;;
		--out)      OUT="$2";      shift 2 ;;
		--keep-raw) KEEP_RAW=1;    shift ;;
		-h|--help)  sed -n '2,$p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; exit 0 ;;
		*) echo "未知参数：$1" >&2; exit 1 ;;
	esac
done

if [ ! -x "$BIN" ]; then
	echo "找不到抓拍程序：$BIN" >&2
	echo "      先在本目录执行 ./build.sh" >&2
	exit 2
fi

# ---- 分辨率：auto 时用 ffmpeg 枚举出的最大 MJPG 档 ----
if [ "$W" = "auto" ] || [ "$H" = "auto" ]; then
	probe_size mjpeg || exit 4
fi

# 帧完整性阈值随分辨率放大：16MP 下一帧至少几百 KB，固定 10 KB 等于没校验
if [ "$MIN" = "auto" ]; then
	MIN=$(( W * H / 400 ))
	[ "$MIN" -lt 10000 ] && MIN=10000
fi

TS="$(date +%Y%m%d_%H%M%S)"

if [ -z "$OUT" ]; then
	DIR="$(photo_root mjpg "$HERE")/$(date +%Y%m%d_%H)"
	mkdir -p "$DIR" || exit 2
	OUT="$DIR/${TS}_mjpg.jpg"
fi

TMP="${UVC_TMPDIR:-/dev/shm}"
[ -d "$TMP" ] || TMP=/tmp
ALL="$TMP/uvcM_${TS}.all"
CUR="$TMP/uvcM_${TS}.jpg"
OFF="$TMP/uvcM_${TS}.off"

# 第 0 步：定帧数。auto 时按像素量给初值，抓完再看时间跨度够不够
if [ "$COUNT" = "auto" ]; then
	PX=$(( W * H ))
	if [ "$PX" -ge 8000000 ]; then
		COUNT=24                     # 8MP 以上：帧大、帧率低，24 帧≈3~5 秒
	elif [ "$PX" -ge 4000000 ]; then
		COUNT=32
	else
		COUNT=60                     # 2MP 及以下：帧小、帧率高，靠帧数堆出时间跨度
	fi
	AUTO_COUNT=1
else
	AUTO_COUNT=0
fi

# 第 1 步：官方示例抓 COUNT 帧 MJPG（-o 原样写 stdout）
capture_stream "$COUNT"
if [ $? -ne 0 ]; then
	echo "capture 抓拍失败（设备不存在/被占用/权限不足/不支持该分辨率），见上方错误" >&2
	rm -f "$ALL"
	exit 2
fi

# 第 1b 步：AE 收敛是"时间"相关，流太短就按比例加抓一次（换相机不用改参数的关键）
if [ "$AUTO_COUNT" -eq 1 ] && [ "$AUTOEXP" -eq 1 ] && [ "$CAP_MS" -gt 0 ] && [ "$CAP_MS" -lt 2500 ]; then
	need=$(( COUNT * 2500 / CAP_MS ))
	[ "$need" -gt 150 ] && need=150
	if [ "$need" -gt "$COUNT" ]; then
		echo "[信息] ${COUNT} 帧只用了 ${CAP_MS} ms，AE 可能未收敛 → 加抓到 ${need} 帧" >&2
		COUNT=$need
		capture_stream "$COUNT"
		if [ $? -ne 0 ]; then
			echo "capture 第二次抓拍失败" >&2
			rm -f "$ALL"
			exit 2
		fi
	fi
fi

echo "[信息] 实际 ${W}x${H}，${COUNT} 帧，抓取 ${CAP_MS} ms，单帧校验阈值 ${MIN} 字节" >&2

# 第 2 步：列出所有 SOI 偏移（每个偏移 = 一帧的起点）
grep -abo "$SOI" "$ALL" | cut -d: -f1 > "$OFF"
NFRAME="$(wc -l < "$OFF")"
if [ "$NFRAME" -lt 1 ]; then
	echo "流内无 SOI(FF D8)，无有效帧" >&2
	rm -f "$ALL" "$OFF"
	exit 7
fi

# 第 3 步：选帧
PICK=$NFRAME
PICKY=""
PICKS=""

if [ "$PICKMODE" = "sharp" ] && [ "$AUTOEXP" -eq 1 ] && [ "$NFRAME" -ge 2 ]; then
	# ---- 锐度优先：只测流尾 WINDOW 帧（AF 收敛后的尾段），避免白测整条流 ----
	WSTART=$(( NFRAME - WINDOW + 1 ))
	[ "$WSTART" -lt 1 ] && WSTART=1
	WOFF="$(sed -n "${WSTART}p" "$OFF")"
	TAIL="$TMP/uvcM_${TS}.tail"
	tail -c +"$(( WOFF + 1 ))" "$ALL" > "$TAIL"

	LUMAF="$TMP/uvcM_${TS}.luma"
	SHARPF="$TMP/uvcM_${TS}.sharp"
	# 一次解码同时出两个指标：先量灰度亮度，再过 sobel 量边缘强度
	ffmpeg -hide_banner -loglevel error -f mjpeg -i "$TAIL" 		-vf "scale=1164:874,format=gray,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=$LUMAF,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=$SHARPF" 		-f null - 2>/dev/null

	if [ -s "$LUMAF" ] && [ -s "$SHARPF" ]; then
		grep -o 'YAVG=[0-9.]*' "$LUMAF"  | cut -d= -f2 > "$LUMAF.n"
		grep -o 'YAVG=[0-9.]*' "$SHARPF" | cut -d= -f2 > "$SHARPF.n"
		# 先按亮度筛（105~175 之外视为曝光没收敛），再挑 sobel 最大
		BEST="$(awk '
			NR == FNR { L[FNR] = $1; next }
			{ S[FNR] = $1 }
			END {
				bk = 0; bs = -1
				for (i = 1; i <= length(S); i++) {
					if (L[i] < 105 || L[i] > 175) continue
					if (S[i] > bs) { bs = S[i]; bk = i }
				}
				if (bk == 0) {
					for (i = 1; i <= length(S); i++)
						if (S[i] > bs) { bs = S[i]; bk = i }
				}
				printf "%d %.3f %.1f", bk, bs, L[bk]
			}' "$LUMAF.n" "$SHARPF.n")"

		set -- $BEST
		if [ -n "${1:-}" ] && [ "${1:-0}" -gt 0 ]; then
			PICK=$(( WSTART + $1 - 1 ))
			PICKS="$2"
			PICKY="$3"
			echo "[信息] 共 $NFRAME 帧，在尾段第 ${WSTART}~${NFRAME} 帧里挑锐度最高的一帧" >&2
			echo "[信息] 选中第 $PICK 帧（sobel=$PICKS，YAVG=$PICKY，目标亮度=$TARGET）" >&2
		else
			echo "[警告] 尾段测量解析失败，退回取最后一帧" >&2
		fi
	else
		echo "[警告] 尾段测量失败，退回取最后一帧" >&2
	fi
	rm -f "$TAIL" "$LUMAF" "$SHARPF" "$LUMAF.n" "$SHARPF.n"

elif [ "$PICKMODE" = "luma" ] && [ "$AUTOEXP" -eq 1 ] && [ "$NFRAME" -ge 2 ]; then
	# ---- 亮度优先（默认）：全流逐帧测亮度，挑最接近目标值的 ----
	LUMA="$(ffmpeg -hide_banner -f mjpeg -i "$ALL" \
		-vf "scale=320:180,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | cut -d= -f2)"
	if [ -n "$LUMA" ]; then
		PICK="$(printf '%s\n' "$LUMA" | awk -v t="$TARGET" '
			BEGIN { best = -1; k = 1; i = 0 }
			{
				i++
				d = $1 - t
				if (d < 0) d = -d
				if (best < 0 || d < best) { best = d; k = i }
			}
			END { print k }')"
		PICKY="$(printf '%s\n' "$LUMA" | sed -n "${PICK}p")"
		[ "$PICK" -gt "$NFRAME" ] && PICK=$NFRAME
		echo "[信息] 共 $NFRAME 帧，选中第 $PICK 帧（YAVG=${PICKY:-?}，目标=$TARGET）" >&2
	else
		echo "[警告] 亮度测量失败，退回取最后一帧" >&2
	fi
fi

# 第 4 步：切出第 PICK 帧 = 第 PICK 个 SOI 到下一个 SOI 之前（末帧则到文件尾）
START="$(sed -n "${PICK}p" "$OFF")"
if [ "$PICK" -lt "$NFRAME" ]; then
	NEXT="$(sed -n "$(( PICK + 1 ))p" "$OFF")"
	LEN=$(( NEXT - START ))
	# 不用 dd bs=1：16MP 一帧约 1.5 MB，逐字节 dd 要百万次系统调用；tail|head 是流式拷贝
	tail -c +"$(( START + 1 ))" "$ALL" | head -c "$LEN" > "$CUR"
else
	tail -c +"$(( START + 1 ))" "$ALL" > "$CUR"
fi
[ "$KEEP_RAW" -eq 1 ] && cp "$ALL" "$ALL.bak"

# 第 5 步：帧尾按第一处 FF D9 截齐（去掉帧间 stuffing/拖尾）
eoi="$(grep -abo "$EOI" "$CUR" | head -1 | cut -d: -f1)"
if [ -z "$eoi" ]; then
	echo "所选帧无 FF D9，不完整" >&2
	rm -f "$CUR" "$ALL" "$OFF"
	exit 7
fi
head -c "$(( eoi + 2 ))" "$CUR" > "$CUR.trunc" && mv "$CUR.trunc" "$CUR"

# 第 6 步：校验（SOI 开头 + 大小合理）
if [ "$(head -c 2 "$CUR" | od -An -tx1 | tr -d ' \n')" != "ffd8" ]; then
	echo "帧首不是 SOI(FF D8)" >&2
	rm -f "$CUR" "$ALL" "$OFF"
	exit 7
fi
size="$(wc -c < "$CUR")"
if [ "$size" -lt "$MIN" ]; then
	echo "帧过小（$size 字节 < $MIN），疑似不完整" >&2
	rm -f "$CUR" "$ALL" "$OFF"
	exit 7
fi

[ "$KEEP_RAW" -eq 1 ] && echo "原始 MJPG 流已保留：$ALL.bak" || true
mv "$CUR" "$OUT"
rm -f "$ALL.bak" "$OFF"

# 最后一行单独输出路径，供 OUT=$(./grab.sh | tail -1) 取用
echo "$OUT"
exit 0
