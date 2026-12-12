#!/bin/sh
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
APP_BIN="$SCRIPT_DIR/../build_rk3568/SmartGatewayClient"

if [ ! -x "$APP_BIN" ]; then
    APP_BIN="/userdata/RK3568_STM32_SmartGateway/qt_client/SmartGatewayClient"
fi

. /etc/profile 2>/dev/null || true
export LC_ALL='zh_CN.utf8'
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/var/run}"
export WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-0}"
export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-wayland}"

exec "$APP_BIN" "$@"
