#!/bin/sh
# 在构建目录里跑 ctest --output-on-failure，并返回 ctest 的退出码。
# 用法：qt/tools/test-linux.sh [构建目录] [ctest 参数 ...]
# 第一个参数以 - 开头时视为 ctest 参数，构建目录用缺省值 qt/build-linux。
# 例：qt/tools/test-linux.sh -R protocol -V
# 环境变量（都可不设）：
#   ARP_QT_DIR  Qt 5 前缀。Qt 不在系统库路径里时，用它补 LD_LIBRARY_PATH。
# 测试前先用 build-linux.sh 构建整树。
set -eu

here=$(cd "$(dirname "$0")" && pwd)
qt_root=$(cd "$here/.." && pwd)

build="$qt_root/build-linux"
if [ $# -gt 0 ]; then
    case "$1" in
        -*) ;;
        *)
            build=$1
            shift
            ;;
    esac
fi

if [ ! -f "$build/CTestTestfile.cmake" ]; then
    echo "$build 下没有 CTestTestfile.cmake。先运行 qt/tools/build-linux.sh，并确认 ARP_BUILD_TESTS=ON。" >&2
    exit 2
fi

QT_QPA_PLATFORM=offscreen
export QT_QPA_PLATFORM
if [ -n "${ARP_QT_DIR:-}" ]; then
    LD_LIBRARY_PATH="$ARP_QT_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export LD_LIBRARY_PATH
fi

cd "$build"
exec ctest --output-on-failure "$@"
