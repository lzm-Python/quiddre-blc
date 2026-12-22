#!/bin/sh
# 给 B.L. 的 Linux .py 打包准备 runtime/py3NN.zip
# 用法：./工具-打py标准库包.sh [3.10] [输出目录]
# 默认从 /usr/lib/python3.10 打，输出到 dist/BL-*-linux-x64/runtime/
set -e
V="${1:-3.10}"
OUT="${2:-runtime}"
SRC="/usr/lib/python${V}"
[ -d "$SRC" ] || { echo "找不到 $SRC，先装 python$V 的包"; exit 1; }
TAG=$(echo "$V" | tr -d '.')
TMP=$(mktemp -d)
cp -r "$SRC"/* "$TMP"/ 2>/dev/null || true
# 用不上的大件剔掉：测试、GUI、旧工具
for d in site-packages dist-packages test tkinter turtledemo idlelib lib2to3 ensurepip distutils; do
  rm -rf "$TMP/$d"
done
find "$TMP" -name '__pycache__' -type d -prune -exec rm -rf {} + 2>/dev/null || true
mkdir -p "$OUT"
( cd "$TMP" && zip -qr "$OLDPWD/$OUT/py$TAG.zip" . )
rm -rf "$TMP"
ls -lh "$OUT/py$TAG.zip"
echo "C 扩展（_sqlite3/_ssl 之类）是 .so，压缩包里带不了，这一版不支持"
