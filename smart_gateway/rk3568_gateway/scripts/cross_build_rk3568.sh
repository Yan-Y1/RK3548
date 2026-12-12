#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
GW_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$GW_DIR"

BR_HOST="${BR_HOST:-/home/pjb/source/rk356x_linux/buildroot/output/rockchip_rk3568/host}"
SYSROOT="${SYSROOT:-$BR_HOST/aarch64-buildroot-linux-gnu/sysroot}"

if [ -x "$BR_HOST/bin/aarch64-buildroot-linux-gnu-gcc" ]; then
    CC="$BR_HOST/bin/aarch64-buildroot-linux-gnu-gcc"
elif [ -x "/opt/gcc-linaro-6.3.1-2017.05-x86_64_aarch64-linux-gnu/bin/aarch64-linux-gnu-gcc" ]; then
    CC="/opt/gcc-linaro-6.3.1-2017.05-x86_64_aarch64-linux-gnu/bin/aarch64-linux-gnu-gcc"
else
    echo "错误: 未找到 aarch64 交叉编译器"
    exit 1
fi

if [ ! -d "$SYSROOT" ]; then
    echo "错误: 未找到 Buildroot sysroot: $SYSROOT"
    exit 1
fi

if [ -x "$BR_HOST/bin/pkg-config" ]; then
    PKG_CONFIG="$BR_HOST/bin/pkg-config"
else
    PKG_CONFIG="pkg-config"
fi

echo "=== 1. 下载 Mongoose 与 cJSON 到 third_party/ ==="
mkdir -p third_party build stream logs data snapshots records ../web_client/js
if [ ! -f third_party/mongoose.c ]; then
    curl -fsSL https://raw.githubusercontent.com/cesanta/mongoose/7.14/mongoose.c -o third_party/mongoose.c
    curl -fsSL https://raw.githubusercontent.com/cesanta/mongoose/7.14/mongoose.h -o third_party/mongoose.h
fi
if [ ! -f third_party/cJSON.c ]; then
    curl -fsSL https://raw.githubusercontent.com/DaveGamble/cJSON/v1.7.17/cJSON.c -o third_party/cJSON.c
    curl -fsSL https://raw.githubusercontent.com/DaveGamble/cJSON/v1.7.17/cJSON.h -o third_party/cJSON.h
fi
if [ ! -f ../web_client/js/hls.min.js ]; then
    curl -fsSL https://cdn.jsdelivr.net/npm/hls.js@1.5.17/dist/hls.min.js -o ../web_client/js/hls.min.js
fi

echo "=== 2. 交叉编译 rk3568_gateway (Target: aarch64 Buildroot) ==="
export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig"
export PKG_CONFIG_PATH=""

CFLAGS_DEPS="$($PKG_CONFIG --cflags gstreamer-1.0 gstreamer-app-1.0 sqlite3)"
LIBS_DEPS="$($PKG_CONFIG --libs gstreamer-1.0 gstreamer-app-1.0 sqlite3)"

$CC --sysroot="$SYSROOT" -std=gnu11 -Wall -Wextra -O2 -D_GNU_SOURCE \
    -Iinclude -Ithird_party $CFLAGS_DEPS \
    src/main.c \
    src/logger.c \
    src/config_yaml.c \
    src/db_sqlite.c \
    src/zigbee_uart.c \
    src/mqtt_client.c \
    src/video_gst.c \
    src/qt_server.c \
    src/http_server.c \
    third_party/mongoose.c \
    third_party/cJSON.c \
    -o build/rk3568_gateway \
    $LIBS_DEPS -lpthread -lm

echo "=== 编译成功! ==="
file build/rk3568_gateway || true
echo "请确保项目已同步到开发板 /mnt/RK3568_STM32_SmartGateway，在开发板运行:"
echo "  cd /mnt/RK3568_STM32_SmartGateway/rk3568_gateway"
echo "  ./build/rk3568_gateway"
