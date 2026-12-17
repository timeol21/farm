#!/bin/sh
# sample.sh — 跑一条命令，采样其整棵进程树的 CPU 占用与峰值常驻内存。
#
# 用法： ./sample.sh <命令输出重定向到的文件> <命令...>
# 输出： 一行 "wall_ms=<n> cpu_pct=<n> peak_rss_kb=<n> rc=<n>"
#
# 说明：板端没有 GNU time（/usr/bin/time 不存在），所以自己读 /proc：
#   - CPU%  = 进程树累计 utime+stime / 墙上时间 × 100（单核为 100%）
#   - RSS   = 采样期间进程树各进程 RSS 之和的最大值
#   采样间隔 200 ms；命令本身在子 shell 中跑，子树里的 ffmpeg/capture 都会被计入。
set -u

outfile=$1; shift

"$@" > "$outfile" 2>&1 &
pid=$!

start=$(date +%s%N)
peak=0
total_delta=0
prev_total=0
first=1

tree_ticks() {   # 输出 "ticks rss"（整棵树）
	ticks=0; rss=0
	pids="$pid"
	for c in $(ps -o pid= --ppid "$pid" 2>/dev/null); do pids="$pids $c"; done
	for c in $(ps -o pid= --ppid "$pid" 2>/dev/null); do
		for g in $(ps -o pid= --ppid "$c" 2>/dev/null); do pids="$pids $g"; done
	done
	for p in $pids; do
		[ -r "/proc/$p/stat" ] || continue
		rest=$(sed 's/^.*) //' "/proc/$p/stat" 2>/dev/null) || continue
		# rest: 1=state 2=ppid ... 12=utime 13=stime
		set -- $rest
		u=${12:-0}; s=${13:-0}
		ticks=$((ticks + u + s))
		# RSS 直接从 status 读 KB，避免 stat 里"页数"当 KB 用
		kr=$(awk '/^VmRSS:/{print $2}' "/proc/$p/status" 2>/dev/null)
		rss=$((rss + ${kr:-0}))
	done
	echo "$ticks $rss"
}

while kill -0 "$pid" 2>/dev/null; do
	set -- $(tree_ticks)
	cur=${1:-0}; cur_rss=${2:-0}
	if [ "$first" -eq 1 ]; then
		prev_total=$cur; first=0
	else
		d=$((cur - prev_total))
		[ "$d" -gt 0 ] && total_delta=$((total_delta + d))
		prev_total=$cur
	fi
	[ "$cur_rss" -gt "$peak" ] && peak=$cur_rss
	sleep 0.2
done

wait "$pid"; rc=$?
end=$(date +%s%N)
wall_ms=$(( (end - start) / 1000000 ))

# 最后一次补采
set -- $(tree_ticks)
d=$(( ${1:-0} - prev_total )); [ "$d" -gt 0 ] && total_delta=$((total_delta + d))

hz=$(getconf CLK_TCK 2>/dev/null || echo 100)
if [ "$wall_ms" -gt 0 ]; then
	cpu=$(awk -v t="$total_delta" -v hz="$hz" -v ms="$wall_ms" 'BEGIN{printf "%.1f", (t/hz)*100000/ms}')
else
	cpu=0
fi
echo "wall_ms=$wall_ms cpu_pct=$cpu peak_rss_kb=$peak rc=$rc"
