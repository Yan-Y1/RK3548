#!/bin/sh
if ! pidof rk3568_gateway >/dev/null 2>&1; then
    cd /userdata/RK3568_STM32_SmartGateway/rk3568_gateway || exit 1
    nohup ./build/rk3568_gateway >/userdata/gw_stdout.log 2>&1 </dev/null &
    sleep 2
fi
killall SmartGatewayClient 2>/dev/null || true
exec /userdata/RK3568_STM32_SmartGateway/qt_client/scripts/start_qt_ui.sh "$@"
