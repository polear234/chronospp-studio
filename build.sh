#!/usr/bin/env bash
# 构建 Chronospp Studio（Windows exe）
#
# 需要 MinGW-w64：
#   Ubuntu:  sudo apt install mingw-w64
#   macOS:   brew install mingw-w64
#   Windows: 用 MSYS2 的 g++ 直接跑（不用本脚本）
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="${1:-$HERE/dist/ChronosppStudio.exe}"

CXX=""
for cand in x86_64-w64-mingw32-g++ x86_64-w64-mingw32-g++-posix i686-w64-mingw32-g++; do
    if command -v "$cand" >/dev/null 2>&1; then
        CXX="$cand"
        break
    fi
done

if [ -z "$CXX" ]; then
    echo "错误：找不到 MinGW-w64 交叉编译器" >&2
    echo "  Ubuntu: sudo apt install mingw-w64" >&2
    echo "  macOS:  brew install mingw-w64" >&2
    exit 1
fi

mkdir -p "$(dirname "$OUT")"
echo "编译器: $CXX"

"$CXX" -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ \
    "$HERE/src/studio_win32.cpp" -o "$OUT" \
    -lcomctl32 -lshlwapi -lcomdlg32 -lgdi32 -luser32 -lshell32 \
    -lwinhttp -lurlmon

SIZE=$(stat -c%s "$OUT" 2>/dev/null || stat -f%z "$OUT" 2>/dev/null || echo 0)
echo "✓ 构建成功: $OUT ($((SIZE / 1024)) KB)"
echo ""
echo "提示：把 ChronosppStudio.exe 和 chpp.exe 放同一目录，编辑器才能调用它运行代码。"
