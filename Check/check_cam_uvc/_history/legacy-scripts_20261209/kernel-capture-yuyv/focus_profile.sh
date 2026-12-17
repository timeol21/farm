#!/bin/sh
# focus_profile.sh — 逐台相机标定"对焦值"，并按相机身份自动锁定
#
# 背景（实测结论，勿凭想象改）：
#   1) focus_absolute 是模组内部音圈马达的位置（1~1023），不是焦距、不是厘米数。
#      同型号不同个体、不同装配，同一个数值对应的实际清晰点不一样，所以不能一份配置通用。
#   2) focus_auto=1 时读 focus_absolute 恒为 1（inactive 缓存），**读不到相机自动找到的位置**，
#      所以无法"先让相机自动对焦、再把它的值记下来"，只能靠图像锐度扫描来标定。
#   3) 关流后马达会归位：设值→起流→抓一张→关流 这种间歇方式，实测 4 次只有 1 次拿到清晰帧。
#      **锁焦必须在常开流里做**，流一起来就一直不关，之后每次取帧都是同一个焦点。
#   4) 不要用"写 401 再写 400"的抖动法强制下发，实测第 2 轮起就失效。
#
# 用法：
#   ./focus_profile.sh status              看当前对焦状态与相机身份
#   ./focus_profile.sh learn [步长] [备注]  扫描本机最佳对焦值并写入存档（设备需空闲）
#   ./focus_profile.sh apply [--warm N]   按本机身份读取存档并锁定（应在常开流起来之后执行）
#                                          时机：首帧到达后执行；默认先让 AF 跑 6s 结束搜索再锁
#                                          （流刚起就写值会被固件忽略，实测会"锁完仍糊"）
#   ./focus_profile.sh apply-all [--warm N] 忽略身份，锁定"本文件里第一条"存档（不推荐）
#   ./focus_profile.sh show                打印存档表
#   ./focus_profile.sh set N               临时手动指定
#   ./focus_profile.sh auto                交回自动对焦
#
# 典型用法（"一开始就是设置好的清楚焦距"）：
#   ./stream.sh &                    # 先起常开流（或 grab_16MP.sh --stream）
#   ./focus_profile.sh apply         # 流起来后立刻按本机存档锁定，之后焦点不再变
#
# 说明：
#   - 存档按 "序列号@USB物理端口" 区分。本机序列号为 SN0001（同批模组常是固定占位符），
#     所以端口部分才是真正区分个体的依据：同一台盒子、同一个 USB 口 = 同一支相机。
#   - 换了相机或改了工作距离，必须重新 learn 一次，否则会锁在错误位置（表现为"整张糊"）。
set -u

DEV=${DEV:-/dev/video0}
HERE=$(cd "$(dirname "$0")" && pwd)
PROF=${FOCUS_PROF:-$HERE/focus_profiles.conf}
OUT="$HERE/focus_out"
F=/dev/shm/focus_profile.jpg

mkdir -p "$OUT"

need() { command -v "$1" > /dev/null 2>&1 || { echo "缺少命令：$1" >&2; exit 3; }; }
need v4l2-ctl
need ffmpeg

cam_serial() {
	v4l2-ctl -d "$DEV" --all 2>/dev/null | awk -F': *' '/Serial *:/{print $2; exit}'
}
cam_bus() {
	v4l2-ctl -d "$DEV" --all 2>/dev/null | awk -F': *' '/Bus info *:/{print $2; exit}'
}
cam_key() {
	s=$(cam_serial); b=$(cam_bus)
	[ -n "${s:-}" ] || s=noserial
	[ -n "${b:-}" ] || b=nobus
	printf '%s@%s' "$s" "$b"
}

curve() {   # 量中心区锐度：对焦准不准看目标区，不看全幅
	ffmpeg -hide_banner -i "$1" \
		-vf "crop=iw/2:ih/2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

probe() {   # 设一档 → 起一个 3 帧的短流 → 量首帧锐度
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$1" > /dev/null 2>&1
	sleep 0.3
	v4l2-ctl -d "$DEV" --set-fmt-video=width=1280,height=720,pixelformat=MJPG \
		--stream-mmap=2 --stream-count=3 --stream-to="$F" > /dev/null 2>&1
	curve "$F"
}

lookup() {
	[ -f "$PROF" ] || return 1
	awk -v k="$1" '$1==k && $0 !~ /^#/ {print $2; exit}' "$PROF"
}

busy() {   # fuser 对 v4l2 字符设备检测不到，改为扫 /proc/*/fd 找谁打开了它
	for fd in /proc/[0-9]*/fd/*; do
		[ -e "$fd" ] 2>/dev/null || continue
		[ "$(readlink "$fd" 2>/dev/null)" = "$DEV" ] && return 0
	done
	return 1
}

cmd=${1:-status}
case "$cmd" in
status)
	echo "设备    : $DEV"
	echo "相机身份: $(cam_key)   （序列号@USB端口）"
	echo "存档表  : $PROF"
	cur=$(v4l2-ctl -d "$DEV" --get-ctrl=focus_auto,focus_absolute 2>&1)
	echo "当前    : $cur"
	v=$(lookup "$(cam_key)" || true)
	if [ -n "${v:-}" ]; then
		echo "本机存档: focus_absolute=$v"
	else
		echo "本机存档: 无（建议先跑：./focus_profile.sh learn）"
	fi
	if busy; then echo "设备状态: 有进程在用它（适合 apply，流内生效）"; else echo "设备状态: 空闲（apply 后若再起新流会归位）"; fi
	;;

learn)
	step=${2:-64}
	note=${3:-}
	[ "$step" -ge 4 ] 2>/dev/null || step=64
	[ "$step" -le 128 ] 2>/dev/null || step=64
	if busy; then
		echo "错误：$DEV 正在被占用（常开流？）。先停流再 learn，否则扫描结果不可信。" >&2
		echo "      三个方法统一用：./grab_stream.sh stop（旧 grab.sh / grab_16MP.sh 已于 2026-12-09 下线）" >&2
		exit 3
	fi
	echo "相机身份: $(cam_key)"
	echo "粗扫 1..1023，步长 $step，每档起 3 帧短流取首帧量中心锐度……" >&2
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
	: > "$OUT/curve.txt"
	best_v=0
	best_s=0
	v=1
	while [ "$v" -le 1023 ]; do
		s=$(probe "$v")
		printf '%4d  %s\n' "$v" "${s:-0}" >> "$OUT/curve.txt"
		if [ -n "${s:-}" ] && awk "BEGIN{exit !($s > $best_s)}"; then
			best_s=$s
			best_v=$v
		fi
		v=$((v + step))
	done
	# 最优附近细扫 step/8（至少 1），避免粗步长错过峰顶
	fine=$((step / 8))
	[ "$fine" -lt 1 ] && fine=1
	lo=$((best_v - step))
	[ "$lo" -lt 1 ] && lo=1
	hi=$((best_v + step))
	[ "$hi" -gt 1023 ] && hi=1023
	echo "细扫 $lo..$hi，步长 $fine ……" >&2
	v=$lo
	while [ "$v" -le "$hi" ]; do
		s=$(probe "$v")
		printf '%4d  %s  (fine)\n' "$v" "${s:-0}" >> "$OUT/curve.txt"
		if [ -n "${s:-}" ] && awk "BEGIN{exit !($s > $best_s)}"; then
			best_s=$s
			best_v=$v
		fi
		v=$((v + fine))
	done
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$best_v" > /dev/null 2>&1
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1

	key=$(cam_key)
	[ -n "${note:-}" ] || note="learn $(date '+%Y-%m-%d %H:%M')"
	if [ -f "$PROF" ]; then
		awk -v k="$key" '$1!=k' "$PROF" > "$PROF.tmp" && mv "$PROF.tmp" "$PROF"
	else
		printf '# 相机身份                            对焦值    参考锐度  备注\n' > "$PROF"
	fi
	printf '%-36s %6s %9s  %s\n' "$key" "$best_v" "$best_s" "$note" >> "$PROF"

	echo
	echo "最优：focus_absolute=$best_v   中心区 sobel=$best_s"
	echo "已写入存档：$PROF"
	echo "曲线：$OUT/curve.txt"
	echo "下一步：起常开流后执行 ./focus_profile.sh apply"
	;;

apply|apply-all)
	cmd2=$cmd
	warm=6
	shift
	while [ $# -gt 0 ]; do
		case "$1" in
			--warm) warm=${2:-6}; shift 2 ;;
			*) shift ;;
		esac
	done
	key=$(cam_key)
	if [ "$cmd2" = apply-all ]; then
		val=$(awk '$0 !~ /^#/ && NF>=2 {print $2; exit}' "$PROF" 2>/dev/null || true)
	else
		val=$(lookup "$key" || true)
	fi
	if [ -z "${val:-}" ]; then
		echo "本机没有存档（$key）。先跑 ./focus_profile.sh learn" >&2
		exit 4
	fi
	if ! busy; then
		echo "提醒：$DEV 当前没有流。现在写值只对"当场"有效，一旦另起新流相机会归位；" >&2
		echo "      正确顺序是「先起常开流，再 apply」。本次仍会写入。" >&2
	elif [ "$warm" -gt 0 ] 2>/dev/null; then
		# 关键：流刚起时 AF 正在搜索，这时写 focus_absolute 会被固件忽略，
		# 实测会得到"锁完仍然整张糊"。先开 AF 等搜索结束，再停 AF 写绝对位置。
		echo "流已在跑：先让自动对焦跑 ${warm}s 结束搜索，再停 AF 写位置……"
		v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=1 > /dev/null 2>&1
		sleep "$warm"
	fi
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
	sleep 0.4
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$val" > /dev/null 2>&1
	sleep 0.3
	now=$(v4l2-ctl -d "$DEV" --get-ctrl=focus_absolute 2>/dev/null | awk -F': *' '{print $2}')
	echo "已锁定：focus_auto=0  focus_absolute=$val（读回 $now）  身份=$key"
	if [ "${now:-x}" != "$val" ]; then
		echo "警告：读回值与写入值不一致，请重试或重跑 learn。" >&2
	fi
	ref=$(awk -v k="$key" '$1==k && NF>=3 {print $3; exit}' "$PROF" 2>/dev/null)
	[ -n "${ref:-}" ] && echo "标定时该值的中心区锐度：$ref（口径为扫描时的短流首帧，仅供追溯，不与当前帧直接比）"
	echo "提示：接下来用 grab 拍一张目检。若明显糊，说明存档值对应的机位/工作距离已变，重跑 learn。"
	;;

set)
	v=${2:-}
	[ -n "${v:-}" ] || { echo "用法：$0 set <1..1023>" >&2; exit 2; }
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$v" > /dev/null 2>&1
	echo "已设为 focus_absolute=$v（手动）"
	;;

auto)
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=1 > /dev/null 2>&1
	echo "已交回自动对焦（相机自己找，收敛约 4 秒）"
	v4l2-ctl -d "$DEV" --get-ctrl=focus_auto
	;;

show)
	echo "存档表：$PROF"
	[ -f "$PROF" ] && cat "$PROF" || echo "（还没有任何存档）"
	echo
	echo "本机身份：$(cam_key)"
	;;

*)
	sed -n '2,30p' "$0"
	exit 2
	;;
esac
