#!/usr/bin/env bash
# 从 Windows 本地副本启动 LiteView。
# \\wsl.localhost 被 Windows 当作网络位置，未签名 exe 直接双击会弹
# “打开文件 - 安全警告：无法验证此文件的发布者”。复制到 %LOCALAPPDATA%\LiteView
# 再启动即可避开该提示。
# 用法：./run.sh [图片路径]
set -euo pipefail
cd "$(dirname "$0")"

src="build/LiteView.exe"
if [ ! -f "$src" ]; then
    echo "缺少 $src，先运行 ./build.sh" >&2
    exit 1
fi
if ! command -v cmd.exe >/dev/null 2>&1; then
    echo "未找到 cmd.exe，确认 WSL interop 已启用" >&2
    exit 1
fi

win_local=$(cmd.exe /c echo %LOCALAPPDATA% 2>/dev/null | tr -d '\r\n')
if [ -z "$win_local" ]; then
    echo "无法获取 Windows LOCALAPPDATA" >&2
    exit 1
fi

dst_dir="$(wslpath -u "$win_local")/LiteView"
dst="$dst_dir/LiteView.exe"
mkdir -p "$dst_dir"
if [ ! -f "$dst" ] || ! cmp -s "$src" "$dst"; then
    if ! cp -f "$src" "$dst"; then
        echo "复制到 $win_local\\LiteView 失败：目标可能正在运行，先关闭 LiteView" >&2
        exit 1
    fi
fi

args=()
if [ "$#" -ge 1 ]; then
    if [[ "$1" =~ ^[A-Za-z]:[\\/] ]] || [[ "$1" == \\\\* ]]; then
        args+=("$1")
    else
        args+=("$(wslpath -w "$1")")
    fi
fi
"$dst" "${args[@]}" &
