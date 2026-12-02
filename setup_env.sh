#!/usr/bin/env bash
# 云主机可能是无状态容器：/home 持久，/usr 会随实例重建。
# 实例切换或新建后，先跑一遍本脚本恢复构建环境。
set -euo pipefail

sudo apt-get update -qq
DEBIAN_FRONTEND=noninteractive sudo apt-get install -y -qq \
    mingw-w64 nasm wine64 xvfb imagemagick

echo "--- 校验 ---"
x86_64-w64-mingw32-g++ --version | head -1
cmake --version | head -1
wine64 --version
echo "环境就绪：运行 ./build.sh 构建"
