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

mkdir -p build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j3

echo
echo "==> 编译完成: ./build/check_test"
echo "    预检: ./build/check_test --preflight    (只读，不启动任何线程)"
echo "    自检: ./build/check_test --selftest"
echo "    实拍: ./build/check_test --inspect      (真送料/拍照/AI/落盘/退料，跑完退出)"
echo "    运行: ./third_party/tools/run_guard.sh  (推荐，带预检与暂停保护)"
echo "    裸跑: ./build/check_test                (不推荐，无外层守护)"
