#!/bin/sh
# 在 Linux 上用 g++ 配置并构建整个 qt 树（C++11，Qt 5）。
# 用法：qt/tools/build-linux.sh [构建目录] [目标 ...]
# 缺省构建目录是 qt/build-linux（被 .gitignore 的 qt/build-*/ 忽略）。
# 环境变量（都可不设）：
#   ARP_QT_DIR  Qt 5 前缀，其下应有 lib/cmake/Qt5。系统包能找到时不设。
#   ARP_CXX         C++ 编译器，缺省 g++。
#   ARP_CMAKE_ARGS  追加给 cmake 配置的参数，例如 -DARP_BUILD_DEMOS=ON（按空格拆开）。
#   ARP_JOBS        并行编译数，缺省为 CPU 数。不带数字的 --parallel 在 Makefile 生成器下等于 make -j
#                   不限并发，CI 机器上内存撑不住，整个构建会被终止（2026-11-17 两次）。
# 总是从 qt/ 顶层配置，不要单独 cmake -S src/xxx。
set -eu

here=$(cd "$(dirname "$0")" && pwd)
qt_root=$(cd "$here/.." && pwd)

build="$qt_root/build-linux"
if [ $# -gt 0 ]; then
    build=$1
    shift
fi
cxx=${ARP_CXX:-g++}
extra=${ARP_CMAKE_ARGS:-}
jobs=${ARP_JOBS:-$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}

if [ -n "${ARP_QT_DIR:-}" ]; then
    # shellcheck disable=SC2086
    cmake -S "$qt_root" -B "$build" -DCMAKE_CXX_COMPILER="$cxx" -DCMAKE_PREFIX_PATH="$ARP_QT_DIR" $extra
else
    # shellcheck disable=SC2086
    cmake -S "$qt_root" -B "$build" -DCMAKE_CXX_COMPILER="$cxx" $extra
fi

if [ $# -eq 0 ]; then
    cmake --build "$build" --parallel "$jobs"
else
    cmake --build "$build" --parallel "$jobs" --target "$@"
fi
