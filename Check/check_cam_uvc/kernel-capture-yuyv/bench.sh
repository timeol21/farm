#!/bin/sh
# bench.sh —— 本方法的「参数记录 + 性能基准」（每个方法目录各一份，输出格式统一，便于横向比较）
#
# 回答的问题：这个方法在某个分辨率下，拍一张要多久、图多大、压缩率多少、中心区有多锐、
#              吃多少 CPU 和内存。把三个方法目录各跑一遍，就有可对比的三张表。
#
# 用法：
#   ./bench.sh                     # 跑默认两档 × 3 次
#   ./bench.sh --sizes "1920x1080" --repeat 1
#   ./bench.sh --warm 5            # 锁焦前的预热秒数（默认 5）
#
# 输出：
#   photo/bench.csv       追加写，一运行一行，字段固定（见下），三方法可直接并表
#   photo/bench_<方法>.md 人类可读的表
#   photo/bench/          每次的成品图（保留，供肉眼复核）
#
# CSV 字段：
#   ts,method,size,elapsed_s,bytes,bpp,sobel,cpu_pct,rss_kb,file
#     bpp      = bytes*8/(W*H) 比特每像素（越小压缩越狠）
#     sobel    = 中心 1/2 区域的灰度 sobel 均值（越大越锐；只在同分辨率之间可比）
#     cpu_pct  = 整个采集进程树的平均 CPU 占用
#     rss_kb   = 进程树常驻内存峰值
#
# 注意：
#   - 会独占相机，跑之前先停常开流（./grab_stream.sh stop）。
#   - 每档都会真的调用 ./grab_frame.sh，所以本表就是"你实际出图那条路径"的数据。
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
BASE=$(basename "$HERE")
case "$BASE" in
	kernel-capture-mjpg) METHOD=mjpg;  DEF_SIZES="1920x1080 4656x3496" ;;
	kernel-capture-yuyv) METHOD=yuyv;  DEF_SIZES="1280x720 1920x1080" ;;
	ffmpeg-cli)          METHOD=ffmpeg; DEF_SIZES="1920x1080 4656x3496" ;;
	*)                   METHOD=$BASE;  DEF_SIZES="1920x1080" ;;
esac

PHOTO="$HERE/photo"
CSV="$PHOTO/bench.csv"
MD="$PHOTO/bench_${METHOD}.md"
SIZES=$DEF_SIZES
REPEAT=3
WARM=5

while [ $# -gt 0 ]; do
	case "$1" in
		--sizes)  SIZES="$2"; shift 2 ;;
		--repeat) REPEAT="$2"; shift 2 ;;
		--warm)   WARM="$2"; shift 2 ;;
		*) echo "Unknown option: $1" >&2; exit 1 ;;
	esac
done

mkdir -p "$PHOTO/bench"
[ -f "$CSV" ] || echo 'ts,method,size,elapsed_s,bytes,bpp,sobel,cpu_pct,rss_kb,file' > "$CSV"

HZ=$(getconf CLK_TCK 2>/dev/null || echo 100)

# 采集进程树：本方法的采集器 + 保持器 + ffmpeg
tree_pids() {
	pgrep -f "capture -d|uvc_keep.py|ffmpeg -hide_banner" 2>/dev/null
}

rss_sum() {
	total=0
	for p in $1; do
		v=$(awk '/^VmRSS:/{print $2}' "/proc/$p/status" 2>/dev/null)
		[ -n "${v:-}" ] && total=$((total + v))
	done
	echo "$total"
}

cpu_sum() {
	total=0
	for p in $1; do
		v=$(awk '{print $14+$15}' "/proc/$p/stat" 2>/dev/null)
		[ -n "${v:-}" ] && total=$((total + v))
	done
	echo "$total"
}

sobel_of() {
	ffmpeg -hide_banner -i "$1" \
		-vf "crop=iw/2:ih/2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

printf '### %s benchmark\n\n' "$METHOD" > "$MD"
printf '| size | run | elapsed(s) | bytes(KB) | bit/px | center sobel | CPU(%%) | peak RSS(MB) |\n' >> "$MD"
printf '|---|---|---|---|---|---|---|---|\n' >> "$MD"

for S in $SIZES; do
	W=${S%x*}; H=${S#*x}
	PX=$((W * H))
	i=1
	while [ "$i" -le "$REPEAT" ]; do
		OUT="$PHOTO/bench/${METHOD}_${S}_${i}.jpg"
		T0=$(date +%s%N)

		./grab_frame.sh --size "$S" --warm "$WARM" --out "$OUT" > /dev/null 2>&1 &
		GPID=$!

		peak=0
		peak_cpu=0
		while kill -0 "$GPID" 2>/dev/null; do
			pids=$(tree_pids)
			r=$(rss_sum "$pids")
			c=$(cpu_sum "$pids")
			[ "$r" -gt "$peak" ] && peak=$r
			# utime/stime 是累计值，取"最大"即最终值；不能用最后一次采样（进程退出瞬间会读到 0）
			[ "$c" -gt "$peak_cpu" ] && peak_cpu=$c
			sleep 0.2
		done
		wait "$GPID" 2>/dev/null
		RC=$?

		T1=$(date +%s%N)
		EL=$(awk -v a="$T0" -v b="$T1" 'BEGIN{printf "%.2f", (b-a)/1e9}')
		if [ ! -s "$OUT" ]; then
			echo "[skip] $S run $i produced no image (rc=$RC)" >&2
			i=$((i + 1))
			continue
		fi
		BYTES=$(wc -c < "$OUT")
		KB=$((BYTES / 1024))
		BPP=$(awk -v b="$BYTES" -v p="$PX" 'BEGIN{printf "%.2f", b*8/p}')
		SB=$(sobel_of "$OUT"); SB=${SB:-0}
		# CPU%：末次采样与总时长的关系用峰值 RSS 时间占比近似过于粗糙，这里用"占用核数"口径
		CPU=$(awk -v c="$peak_cpu" -v e="$EL" -v h="$HZ" 'BEGIN{ if (e>0) printf "%.0f", c/h/e*100; else print 0 }')
		MEM=$(awk -v k="$peak" 'BEGIN{printf "%.1f", k/1024}')

		printf '%s,%s,%s,%s,%d,%.2f,%s,%s,%s,%s\n' \
			"$(date '+%Y-%m-%d %H:%M:%S')" "$METHOD" "$S" "$EL" "$BYTES" "$BPP" "$SB" "$CPU" "$peak" "$(basename "$OUT")" >> "$CSV"
		printf '| %s | %d | %s | %d | %s | %s | %s | %s |\n' "$S" "$i" "$EL" "$KB" "$BPP" "$SB" "$CPU" "$MEM" >> "$MD"

		i=$((i + 1))
	done
done

echo "Written: $CSV"
echo "          $MD"
echo
echo "Recent rows (this method):"
tail -n 6 "$CSV"
