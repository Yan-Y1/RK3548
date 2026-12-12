#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
QT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$QT_DIR"

BR_HOST="${BR_HOST:-/home/pjb/source/rk356x_linux/buildroot/output/rockchip_rk3568/host}"
QMAKE="$BR_HOST/bin/qmake"

if [ ! -x "$QMAKE" ]; then
    echo "错误: 未找到 Buildroot qmake: $QMAKE"
    exit 1
fi

export PATH="$BR_HOST/bin:$PATH"

rm -rf build_rk3568
mkdir -p build_rk3568
cd build_rk3568

echo "=== 1. qmake 生成交叉编译 Makefile ==="
"$QMAKE" ../SmartGatewayClient.pro

echo "=== 2. make 编译 RK3568 Qt 客户端 ==="
make -j"$(nproc)"

echo "=== 编译成功! ==="
file SmartGatewayClient || true
