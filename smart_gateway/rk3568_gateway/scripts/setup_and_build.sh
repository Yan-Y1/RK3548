#!/bin/bash
set -e

echo "=== 1. 安装 RK3568 系统依赖 ==="
sudo apt-get update
sudo apt-get install -y \
  build-essential cmake pkg-config curl \
  libsqlite3-dev \
  libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
  gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
  gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly gstreamer1.0-libav

echo "=== 2. 下载 Mongoose、cJSON 与 HLS 前端依赖 ==="
mkdir -p third_party stream ../web_client/js
if [ ! -f ../web_client/js/hls.min.js ]; then
  curl -L https://cdn.jsdelivr.net/npm/hls.js@1.5.17/dist/hls.min.js -o ../web_client/js/hls.min.js
fi
if [ ! -f third_party/mongoose.c ]; then
  curl -L https://raw.githubusercontent.com/cesanta/mongoose/7.14/mongoose.c -o third_party/mongoose.c
  curl -L https://raw.githubusercontent.com/cesanta/mongoose/7.14/mongoose.h -o third_party/mongoose.h
fi
if [ ! -f third_party/cJSON.c ]; then
  curl -L https://raw.githubusercontent.com/DaveGamble/cJSON/v1.7.17/cJSON.c -o third_party/cJSON.c
  curl -L https://raw.githubusercontent.com/DaveGamble/cJSON/v1.7.17/cJSON.h -o third_party/cJSON.h
fi

echo "=== 3. 编译 rk3568_gateway ==="
mkdir -p build
cd build
cmake ..
make -j$(nproc)
cd ..

echo "=== 4. 启动 Mosquitto 并运行网关 ==="
echo "启动命令:"
echo "  sudo mosquitto -c config/mosquitto_gateway.conf -d"
echo "  ./build/rk3568_gateway"
