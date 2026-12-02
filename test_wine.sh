#!/usr/bin/env bash
set -uo pipefail
cd "$(dirname "$0")"

export WINEPREFIX="${WINEPREFIX:-$HOME/.wine-liteview}"
export WINEDEBUG=-all

if [ ! -f build/LiteView.exe ]; then
    ./build.sh
fi

echo "== 解码自检 =="
for f in /tmp/testimg/test_photo.jpg /tmp/testimg/test_alpha.png \
         /tmp/testimg/test_photo.bmp /tmp/testimg/test_photo.gif \
         /tmp/testimg/test_photo.tiff; do
    [ -f "$f" ] && xvfb-run -a wine64 build/LiteViewSelfTest.exe "$f" 2>/dev/null | grep '^decode'
done

echo
echo "== GUI 启动 + 截图 =="
export DISPLAY=:101
Xvfb :101 -screen 0 1280x800x24 >/dev/null 2>&1 &
sleep 2
wine64 build/LiteView.exe /tmp/testimg/test_photo.jpg >/dev/null 2>&1 &
sleep 10
convert -display :101 -window root build/preview.png 2>/dev/null
pkill -f "LiteView.exe" >/dev/null 2>&1
pkill Xvfb >/dev/null 2>&1
echo "截图：build/preview.png"
