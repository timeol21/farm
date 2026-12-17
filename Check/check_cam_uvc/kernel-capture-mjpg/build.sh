#!/bin/sh
# build.sh — 编译方法①（单文件 gcc，不用 CMake，无第三方库）
#
# 用法：
#   ./build.sh          编译到 build/capture
#   ./build.sh clean    删掉 build/
#
# 可移植性：只用相对脚本自身目录的路径，整个目录搬到任何位置都能编。
set -e

cd "$(dirname "$0")"

if [ "${1:-}" = "clean" ]; then
	rm -rf build
	echo "Cleaned build/"
	exit 0
fi

mkdir -p build
gcc -O2 -Wall -o build/capture src/capture.c

echo "Build done: $(pwd)/build/capture"
echo "One shot: ./grab_frame.sh      (start stream -> lock focus -> grab -> stop)"
echo "Burst:    ./grab_stream.sh start then ./grab_stream.sh photo"
