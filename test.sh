#!/usr/bin/env bash
# WSL 侧入口：把 PowerShell 测试脚本拉起在 Windows 侧原生执行。
# 用法：./test.sh [图片路径] [--no-gui]
set -euo pipefail
cd "$(dirname "$0")"

usage() {
    echo "用法: ./test.sh [图片路径] [--no-gui]"
    echo "  不带图片时使用 Windows 壁纸 + 临时生成的 PNG"
    echo "  --no-gui  只跑命令行解码自检，不启动窗口"
}

image=""
no_gui=0
for arg in "$@"; do
    case "$arg" in
        --no-gui) no_gui=1 ;;
        -h|--help) usage; exit 0 ;;
        *) image="$arg" ;;
    esac
done

if [ ! -f build/LiteView.exe ] || [ ! -f build/LiteViewSelfTest.exe ]; then
    echo "缺少 build/ 产物，先运行 ./build.sh" >&2
    exit 1
fi

if ! command -v powershell.exe >/dev/null 2>&1; then
    echo "未找到 powershell.exe，确认 WSL interop 已启用" >&2
    exit 1
fi

ps_args=(-NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w tools/test.ps1)")

if [ -n "$image" ]; then
    if [ ! -f "$image" ]; then
        echo "图片不存在: $image" >&2
        exit 1
    fi
    ps_args+=(-Image "$(wslpath -w "$(realpath "$image")")")
fi

if [ "$no_gui" -eq 1 ]; then
    ps_args+=(-NoGui)
fi

exec powershell.exe "${ps_args[@]}"
