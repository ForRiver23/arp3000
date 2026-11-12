#!/bin/bash
# 从 libmodbus 3.1.11 构建分钟级测点模拟器，再用本仓库的 Modbus TCP 编解码做性能测试。
# 用法：run_minute_perf.sh [测点数] [分钟数]
# 默认 100000 个测点、1440 分钟（一天，存储周期 60 秒）。
set -euo pipefail

POINTS="${1:-100000}"
MINUTES="${2:-1440}"
SRC="$(cd "$(dirname "$0")" && pwd)"
CACHE="${ARP_MINUTE_SIM_CACHE:-/tmp/arp-minute-sim}"
TARBALL="$CACHE/libmodbus-3.1.11.tar.gz"
PREFIX="$CACHE/prefix"
BUILD="$CACHE/check-build"
MODBUS_PORT="${ARP_MINUTE_MODBUS_PORT:-15020}"
CONTROL_PORT="${ARP_MINUTE_CONTROL_PORT:-15021}"
DB_PATH="${ARP_MINUTE_DB:-/tmp/arp-minute-perf.sqlite}"
EXPECTED_SHA="a7a2c4f6e7e3c9bd49a574e9f30f6f87b8f162a58c7a67cb1c75470991b7680a"
URL="https://github.com/stephane/libmodbus/releases/download/v3.1.11/libmodbus-3.1.11.tar.gz"

mkdir -p "$CACHE"
if [[ ! -f "$PREFIX/lib/libmodbus.a" ]]; then
    if [[ ! -f "$TARBALL" ]]; then
        curl -fsSL -o "$TARBALL" "$URL"
    fi
    echo "$EXPECTED_SHA  $TARBALL" | sha256sum -c -
    rm -rf "$CACHE/src"
    tar -xzf "$TARBALL" -C "$CACHE"
    mv "$CACHE/libmodbus-3.1.11" "$CACHE/src"
    (
        cd "$CACHE/src"
        ./configure --prefix="$PREFIX" --enable-static --disable-shared
        make -j"$(nproc)"
        make install
    )
fi

gcc -std=c11 -Wall -Wextra -Werror -O2 \
    -I"$PREFIX/include" \
    -o "$CACHE/minute_sim_server" \
    "$SRC/sim_server.c" \
    "$PREFIX/lib/libmodbus.a" \
    -lpthread

cmake -S "$SRC" -B "$BUILD" -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD" -j"$(nproc)" --target arp_minute_perf_check

SIM_PID=""
cleanup() {
    if [[ -n "$SIM_PID" ]] && kill -0 "$SIM_PID" 2>/dev/null; then
        kill "$SIM_PID" 2>/dev/null || true
        wait "$SIM_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT

LOG="$CACHE/sim.log"
: >"$LOG"
"$CACHE/minute_sim_server" "$MODBUS_PORT" "$CONTROL_PORT" "$POINTS" >"$LOG" 2>&1 &
SIM_PID=$!

ready=0
for _ in $(seq 1 100); do
    if grep -q '^ready ' "$LOG"; then
        ready=1
        break
    fi
    if ! kill -0 "$SIM_PID" 2>/dev/null; then
        break
    fi
    sleep 0.05
done
if [[ "$ready" != 1 ]]; then
    echo "模拟器没有就绪" >&2
    cat "$LOG" >&2
    exit 1
fi
cat "$LOG"

"$BUILD/arp_minute_perf_check" \
    --points "$POINTS" \
    --minutes "$MINUTES" \
    --modbus-port "$MODBUS_PORT" \
    --control-port "$CONTROL_PORT" \
    --db "$DB_PATH"
