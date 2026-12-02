#!/usr/bin/env bash
# WSL2 只需 mingw-w64：编译在 Linux 侧，运行与测试交给 Windows 原生（WSL interop）。
set -euo pipefail

sudo apt-get update -qq
DEBIAN_FRONTEND=noninteractive sudo apt-get install -y -qq mingw-w64

echo "--- 校验 ---"
x86_64-w64-mingw32-g++ --version | head -1
if command -v powershell.exe >/dev/null 2>&1; then
    powershell.exe -NoProfile -Command '$PSVersionTable.PSVersion.ToString()' | head -1
else
    echo "警告：未找到 powershell.exe，WSL interop 未启用，./test.sh 无法运行" >&2
fi
echo "环境就绪：./build.sh 构建，./test.sh 原生测试"
