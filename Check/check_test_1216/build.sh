#!/bin/bash
# check_test 一键编译
#   ./build.sh          编译
#   ./build.sh clean    清理
set -e
cd "$(dirname "$0")"

if [ "$1" = "clean" ]; then
    rm -rf build
    echo "已清理 build/"
    exit 0
fi

# 项目改名或搬到别的目录后，build/CMakeCache.txt 里记的还是旧绝对路径，
# cmake 会直接报 "CMakeCache.txt directory ... is different than ..."。
# 这里自动识别并重建，避免"改个目录名就编不过"。
if [ -f build/CMakeCache.txt ]; then
    cached="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' build/CMakeCache.txt | head -1)"
    if [ -n "$cached" ] && [ "$cached" != "$(pwd)" ]; then
        echo "检测到 build/ 缓存来自旧路径：$cached"
        echo "当前目录：$(pwd)（项目已改名或移动），自动清理并重新生成缓存"
        rm -rf build
    fi
fi

mkdir -p build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j3

echo
echo "==> 编译完成: ./build/check_test"
echo "    预检: ./build/check_test --preflight    (只读，不启动任何线程)"
echo "    自检: ./build/check_test --selftest"
echo "    运行: ./third_party/tools/run_guard.sh  (推荐，带预检与暂停保护)"
echo "    裸跑: ./build/check_test                (不推荐，无外层守护)"
