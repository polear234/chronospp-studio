#!/usr/bin/env bash
# 把 ChronosppStudio-linux 打成 .deb
#
# 用法: ./packaging/deb/build-deb.sh <二进制路径> <版本> <架构> [输出目录]
#   例: ./packaging/deb/build-deb.sh dist/ChronosppStudio-linux 1.1.0 amd64 dist
set -euo pipefail

BIN="${1:?需要二进制路径}"
VER="${2:?需要版本号}"
ARCH="${3:?需要架构（amd64/arm64）}"
OUT="${4:-dist}"

if [ ! -f "$BIN" ]; then
    echo "错误：找不到 $BIN" >&2
    exit 1
fi

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(dirname "$(dirname "$HERE")")"

PKG="$(mktemp -d)"
trap 'rm -rf "$PKG"' EXIT

mkdir -p "$PKG/DEBIAN" \
         "$PKG/usr/bin" \
         "$PKG/usr/share/applications" \
         "$PKG/usr/share/icons/hicolor/256x256/apps" \
         "$PKG/usr/share/doc/chronospp-studio"

# 可执行文件
cp "$BIN" "$PKG/usr/bin/chronospp-studio"
chmod 755 "$PKG/usr/bin/chronospp-studio"

# 桌面入口
cat > "$PKG/usr/share/applications/chronospp-studio.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Chronospp Studio
Comment=Chronospp 语言的编辑器
Exec=chronospp-studio %f
Icon=chronospp-studio
Terminal=false
Categories=Development;IDE;TextEditor;
MimeType=text/x-chronospp;
Keywords=chronospp;chronos;chpp;editor;
EOF

# 图标（如有）
if [ -f "$ROOT/packaging/msi/studio.ico" ] && command -v convert >/dev/null 2>&1; then
    convert "$ROOT/packaging/msi/studio.ico[0]" \
        -resize 256x256 \
        "$PKG/usr/share/icons/hicolor/256x256/apps/chronospp-studio.png" 2>/dev/null || true
fi

# 文档
cp "$ROOT/README.md" "$PKG/usr/share/doc/chronospp-studio/" 2>/dev/null || true
cp "$ROOT/LICENSE" "$PKG/usr/share/doc/chronospp-studio/copyright" 2>/dev/null || true
gzip -9 -n "$PKG/usr/share/doc/chronospp-studio/README.md" 2>/dev/null || true

# control 文件
INSTALLED_SIZE=$(du -sk "$PKG" | cut -f1)
cat > "$PKG/DEBIAN/control" <<EOF
Package: chronospp-studio
Version: $VER
Section: devel
Priority: optional
Architecture: $ARCH
Installed-Size: $INSTALLED_SIZE
Maintainer: Chronospp Contributors <chronos@example.com>
Depends: libc6, libgtk-3-0, libglib2.0-0
Recommends: chpp
Homepage: https://github.com/polear234/chronospp-studio
Description: Chronospp Studio - 轻量编辑器
 Chronospp 语言的桌面编辑器，纯 GTK3 实现，无外部依赖。
 .
 特性：
  - VS Code Dark+ 配色，语法高亮
  - F5 运行，Ctrl+B 编译
  - 设置对话框（字号、行号、状态栏、语言）
  - 自更新
 .
 需要 chpp（Chronospp 解释器）配合使用。
EOF

# postinst：更新桌面数据库
cat > "$PKG/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ -x /usr/bin/update-desktop-database ]; then
    update-desktop-database -q /usr/share/applications || true
fi
if [ -x /usr/bin/gtk-update-icon-cache ]; then
    gtk-update-icon-cache -q -t /usr/share/icons/hicolor || true
fi
exit 0
EOF
chmod 755 "$PKG/DEBIAN/postinst"

# postrm
cat > "$PKG/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "purge" ]; then
    if [ -x /usr/bin/update-desktop-database ]; then
        update-desktop-database -q /usr/share/applications || true
    fi
fi
exit 0
EOF
chmod 755 "$PKG/DEBIAN/postrm"

# dpkg-deb 要求 DEBIAN 目录权限 755
chmod 755 "$PKG" "$PKG/DEBIAN"

# 打包
mkdir -p "$OUT"
DEB="$OUT/chronospp-studio_${VER}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "$PKG" "$DEB" >/dev/null
echo "✓ $DEB ($(du -h "$DEB" | cut -f1))"
