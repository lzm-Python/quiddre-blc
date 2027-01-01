#!/bin/bash
# 打 blc 的 Linux deb 包（纯 dpkg-deb，不需要 fpm / debhelper）
# 用法：bash 打包/linux/build-deb.sh [版本号]
# 产物：dist/blc_<版本>_amd64.deb
set -e
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
cd "$root"

ver="$1"
if [ -z "$ver" ]; then
    # 直接从 --version 里取，避免版本号写两处
    if [ ! -x blc-src/blc-t ]; then
        gcc -std=c99 -O2 -D_FORTIFY_SOURCE=2 -Ibl-src -Iblc-src \
            -Ithird_party/quickjs-2025-09-13 -o blc-src/blc-t \
            blc-src/main.c blc-src/codegen.c blc-src/lang.c blc-src/pack.c blc-src/js.c \
            bl-src/lexer.c bl-src/parser.c bl-src/value.c \
            third_party/quickjs-2025-09-13/libquickjs.a -lm -ldl -lpthread
    fi
    ver="$(./blc-src/blc-t --version 2>/dev/null | head -1 | grep -oP '\d+\.\d+\.\d+')"
fi
[ -n "$ver" ] || { echo "拿不到版本号"; exit 1; }
echo "== 打包 blc $ver"

pkg="dist/deb/blc_${ver}_amd64"
rm -rf "$pkg"
mkdir -p "$pkg/DEBIAN" \
         "$pkg/usr/bin" \
         "$pkg/usr/share/blc/qk" \
         "$pkg/usr/share/applications" \
         "$pkg/usr/share/icons/hicolor/scalable/apps" \
         "$pkg/usr/share/metainfo" \
         "$pkg/usr/share/man/man1" \
         "$pkg/usr/share/doc/blc"

# 编译器本体
install -m 0755 blc-src/blc-t "$pkg/usr/bin/blc"

# 运行时源码：blc 每次编译都要用，必须一起装
install -m 0644 blc-src/blrt.c "$pkg/usr/share/blc/"
install -m 0644 blc-src/blrt.h "$pkg/usr/share/blc/"
for f in blc-src/qk/*; do
    case "$f" in
        *.c|*.h|*.S|*.ld|*.md|*.sh) install -m 0644 "$f" "$pkg/usr/share/blc/qk/" ;;
    esac
done

# 桌面入口 / 图标 / AppStream / man
install -m 0644 "$here/blc.desktop" "$pkg/usr/share/applications/"
install -m 0644 "$here/io.github.lzm_python.blc.svg" "$pkg/usr/share/icons/hicolor/scalable/apps/"
install -m 0644 "$here/io.github.lzm_python.blc.metainfo.xml" "$pkg/usr/share/metainfo/"
gzip -9n -c "$here/blc.1" > "$pkg/usr/share/man/man1/blc.1.gz"
chmod 0644 "$pkg/usr/share/man/man1/blc.1.gz"
install -m 0644 LICENSE "$pkg/usr/share/doc/blc/copyright"
install -m 0644 发布说明-1.9.9.md "$pkg/usr/share/doc/blc/" 2>/dev/null || true

size="$(du -sk "$pkg" | cut -f1)"
cat > "$pkg/DEBIAN/control" <<EOF
Package: blc
Version: $ver
Section: devel
Priority: optional
Architecture: amd64
Installed-Size: $size
Depends: gcc | tcc, libc6-dev | libc-dev
Recommends: libsqlite3-dev, libx11-dev, libxft-dev, libcurl4
Maintainer: lzm-Python <lzm-Python@users.noreply.github.com>
Homepage: https://github.com/lzm-Python/quiddre-blc
Description: B.L. 语言编译器
 把 .bl 源码转成 C 再调用本机 C 编译器生成独立可执行文件。
 支持 Linux x64，也能输出面向 Quiddre QK 微内核的 .qe 程序。
 生成物不依赖 blc 自身，也不带常驻服务。
EOF

mkdir -p dist
dpkg-deb -Zxz --root-owner-group -b "$pkg" "dist/blc_${ver}_amd64.deb" >/dev/null
echo "== 好了：dist/blc_${ver}_amd64.deb  $(stat -c%s "dist/blc_${ver}_amd64.deb") 字节"
