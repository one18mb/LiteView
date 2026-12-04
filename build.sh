#!/usr/bin/env bash
# 直接用 mingw-w64 编译，不依赖 CMake / Ninja / Wine。
# 用法：./build.sh          构建 GUI 与自检程序
#       ./build.sh clean    清理 build/
set -euo pipefail
cd "$(dirname "$0")"

CXX="${CXX:-x86_64-w64-mingw32-g++}"
RC="${RC:-x86_64-w64-mingw32-windres}"
STRIP="${STRIP:-x86_64-w64-mingw32-strip}"
OUT=build

if [ "${1:-}" = "clean" ]; then
    rm -rf "$OUT"
    echo "已清理 $OUT"
    exit 0
fi

CXXFLAGS=(-std=c++17 -O2 -Wall -Wextra -ffunction-sections -fdata-sections \
          -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00)
# 不剥符号表：部分杀软（如 360 QVM）会把“较大且完全 stripped 的 MinGW PE”判为可疑。
# 链接后用 --gc-sections 裁掉未用代码，再只删 DWARF 与局部符号，保留全局符号表。
# 符号不进内存，运行性能不变。
LDFLAGS=(-static -static-libgcc -static-libstdc++ \
         -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va \
         -Wl,--major-os-version,6 -Wl,--minor-os-version,0 \
         -Wl,--major-subsystem-version,6 -Wl,--minor-subsystem-version,0 \
         -Wl,--gc-sections)

mkdir -p "$OUT"

"$RC" -I res -I/usr/x86_64-w64-mingw32/include --codepage=65001 \
      res/LiteView.rc -O coff -o "$OUT/LiteView.res.o"

"$CXX" "${CXXFLAGS[@]}" \
    src/main.cpp src/viewer.cpp src/bench.cpp \
    src/image_loader.cpp src/assoc.cpp src/resample.cpp src/render_d3d.cpp \
    "$OUT/LiteView.res.o" \
    -o "$OUT/LiteView.exe" -mwindows "${LDFLAGS[@]}" \
    -ld3d11 -ldxgi -ldxguid -ldwmapi -lversion \
    -luser32 -lgdi32 -lole32 -lshell32 -lshlwapi -ladvapi32

# 只去掉 DWARF，再丢弃局部符号，保留全局符号表（约 483 KB）
"$STRIP" --strip-debug "$OUT/LiteView.exe"
"$STRIP" -x "$OUT/LiteView.exe"

# untrusted 版：完全剥离符号（约 320 KB）。部分杀软会对 stripped 版本误报，单独命名。
"$CXX" "${CXXFLAGS[@]}" \
    src/main.cpp src/viewer.cpp src/bench.cpp \
    src/image_loader.cpp src/assoc.cpp src/resample.cpp src/render_d3d.cpp \
    "$OUT/LiteView.res.o" \
    -o "$OUT/LiteView-untrusted.exe" -mwindows "${LDFLAGS[@]}" -s \
    -ld3d11 -ldxgi -ldxguid -ldwmapi -lversion \
    -luser32 -lgdi32 -lole32 -lshell32 -lshlwapi -ladvapi32

"$CXX" "${CXXFLAGS[@]}" src/selftest.cpp src/image_loader.cpp src/resample.cpp \
    -o "$OUT/LiteViewSelfTest.exe" "${LDFLAGS[@]}" -s \
    -luser32 -lgdi32 -lole32 -lpsapi

ls -lh "$OUT"/*.exe
