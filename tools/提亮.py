# -*- coding: utf-8 -*-
"""把成品图标提亮：把深色底板统一刷成更亮的均匀底色（消掉四角发乌），
标志本身轻微提亮，再在外框内侧补一层很淡的柔光。

用法：python tools\提亮.py [底色R] [底色G] [底色B] [提亮系数]
默认：python tools\提亮.py 74 80 94 1.06
源目录 norm-base（提亮前备份），输出目录 norm，可重复执行不叠加。
"""
import os
import sys
from PIL import Image, ImageDraw, ImageFilter

ROOT = r"C:\Users\Administrator\Doubao\chats\2026-12-07\new-chat-2"
BASE = os.path.join(ROOT, "out", "icons", "norm-base")
NORM = os.path.join(ROOT, "out", "icons", "norm")
S = 1024
NAMES = ["py", "c", "cpp", "cs", "js", "go", "java", "html", "rs", "vb", "fs", "f90", "bl", "asm"]

DST = tuple(int(sys.argv[i]) for i in (1, 2, 3)) if len(sys.argv) > 3 else (74, 80, 94)
GAIN = float(sys.argv[4]) if len(sys.argv) > 4 else 1.06
GLOW = 20
TOL = 30.0  # 与旧底色的最大通道差，小于它就当作底板像素

# 旧底板色（统一外框用的 BG），从原图四角内侧采样确认过
SRC_BG = (20, 22, 29)


def flatten_bg(im):
    """把接近旧底色的像素平滑换成更亮的新底色，标志内部不受影响"""
    px = im.load()
    w, h = im.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a == 0:
                continue
            d = max(abs(r - SRC_BG[0]), abs(g - SRC_BG[1]), abs(b - SRC_BG[2]))
            k = 0.0
            if d < TOL:
                k = 1.0 - d / TOL      # 越接近旧底色，替换得越彻底
            # 标志自带的灰影/灰底残留也往新底色上拉，避免出现深浅方块
            sat = max(r, g, b) - min(r, g, b)
            if sat < 30:
                dd = max(abs(r - DST[0]), abs(g - DST[1]), abs(b - DST[2]))
                if dd < 70:
                    k2 = 1.0 - dd / 70
                    k = max(k, k2 * 0.9)
            if k <= 0.0:
                continue
            k = k * k * (3 - 2 * k)    # smoothstep，边界过渡更顺
            px[x, y] = (
                int(r + (DST[0] - r) * k),
                int(g + (DST[1] - g) * k),
                int(b + (DST[2] - b) * k),
                a,
            )
    return im


def lift(im):
    r, g, b, a = im.split()
    f = lambda ch: ch.point(lambda v: max(0, min(255, int(v * GAIN))))
    return Image.merge("RGBA", (f(r), f(g), f(b), a))


def rim_light(im):
    """贴外框内侧一圈柔光，只落在外框附近的暗部上"""
    band = Image.new("L", (S, S), 0)
    ImageDraw.Draw(band).rounded_rectangle([70, 70, S - 71, S - 71], radius=190, fill=255)
    inner = Image.new("L", (S, S), 0)
    ImageDraw.Draw(inner).rounded_rectangle([150, 150, S - 151, S - 151], radius=150, fill=255)
    band = Image.composite(Image.new("L", (S, S), 0), band, inner)
    band = band.filter(ImageFilter.GaussianBlur(34))

    # 只加在偏暗的像素上，避免把彩色标志冲白
    dark = im.convert("L").point(lambda v: 255 if v < 110 else 0)
    mask = Image.composite(band, Image.new("L", (S, S), 0), dark)
    mask = Image.composite(mask, Image.new("L", (S, S), 0), im.getchannel("A"))

    layer = Image.new("RGBA", (S, S), (200, 218, 245, 255))
    layer.putalpha(mask.point(lambda v: int(v * GLOW / 255)))
    im.alpha_composite(layer)
    return im


def main():
    for n in NAMES:
        im = Image.open(os.path.join(BASE, n + ".png")).convert("RGBA")
        im = flatten_bg(im)
        im = lift(im)
        im = rim_light(im)
        im.save(os.path.join(NORM, n + ".png"))
        print("ok", n)
    print("dst", DST, "gain", GAIN)


if __name__ == "__main__":
    main()
