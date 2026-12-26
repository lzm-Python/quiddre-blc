#!/usr/bin/env python3
# 生成 .qe 画字用的 16x16 中文点阵（hz16.h）
#
# 用法（在仓库根）：
#     python3 tools/生成-中文点阵.py --字表 tools/中文点阵-默认字表.txt --out blc-src/qk/hz16.h
# 可选：
#     --字体 /usr/share/fonts/truetype/wqy/wqy-zenhei.ttc   默认文泉驿正黑（apt: fonts-wqy-zenhei）
#     --字号 16                                              只影响取形，最后都归一成 16x16
#     --预览                                                 顺便在终端用 #/. 打出每个字，核对字形
#
# 为什么要有这个脚本：字库是数据，不是手抄的。字表里加字、换个字体，重跑一次就得到新的
# hz16.h，源码和「怎么来的」一起进仓库。
#
# 输出格式（blc-src/qk/hz16.h）：
#     typedef struct { unsigned cp; unsigned char g[32]; } HzGlyph;
#     static const HzGlyph hz16[] = { {0x4F60, {...}}, ... };   // 按 cp 升序，查表可二分
#     每个字 32 字节：16 行，每行 2 字节，高位在左（跟 font8x16 一个口味）
import argparse
import sys

from PIL import Image, ImageDraw, ImageFont

默认字体 = "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc"


def 造字(font, ch):
    """把一个字画到 18x18 画布上，再按墨迹包围盒塞进 16x16。"""
    im = Image.new("L", (18, 18), 0)
    ImageDraw.Draw(im).text((1, 0), ch, fill=255, font=font)
    box = im.getbbox()
    if box is None:
        return None
    x0, y0, x1, y1 = box
    w, h = x1 - x0, y1 - y0
    if w > 16 or h > 16:                       # 太大就等比缩到 16x16 以内
        比 = min(16.0 / w, 16.0 / h)
        缩 = im.crop(box).resize((max(1, int(w * 比 + 0.5)), max(1, int(h * 比 + 0.5))), Image.LANCZOS)
    else:
        缩 = im.crop(box)
    out = Image.new("L", (16, 16), 0)
    out.paste(缩, ((16 - 缩.width) // 2, (16 - 缩.height) // 2))
    return out


def 转点阵(im):
    """16x16 灰度 -> 32 字节，每行 2 字节，高位在左。阈值 110 是照着 16px 文泉驿调的。"""
    px = im.load()
    行 = []
    for y in range(16):
        b0 = b1 = 0
        for x in range(8):
            if px[x, y] > 110:
                b0 |= 0x80 >> x
        for x in range(8, 16):
            if px[x, y] > 110:
                b1 |= 0x80 >> (x - 8)
        行.append(b0)
        行.append(b1)
    return 行


def 预览(im, ch):
    px = im.load()
    for y in range(16):
        print("   " + "".join("#" if px[x, y] > 110 else "." for x in range(16)))


def 主():
    ap = argparse.ArgumentParser()
    ap.add_argument("--字表", required=True, help="里面出现过的每个汉字都会被收进字库")
    ap.add_argument("--out", required=True)
    ap.add_argument("--字体", default=默认字体)
    ap.add_argument("--字号", type=int, default=16)
    ap.add_argument("--预览", action="store_true")
    a = ap.parse_args()

    try:
        font = ImageFont.truetype(a.字体, a.字号)
    except OSError as e:
        print("字体打不开：%s（apt install fonts-wqy-zenhei）" % e, file=sys.stderr)
        return 2

    字 = []
    with open(a.字表, encoding="utf-8") as f:
        for 行 in f:
            for ch in 行:
                # 只要汉字（U+4E00..U+9FFF），标点、英文、空白都不要：ASCII 走 font8x16
                if 0x4E00 <= ord(ch) <= 0x9FFF and ch not in 字:
                    字.append(ch)

    项 = []
    for ch in 字:
        im = 造字(font, ch)
        if im is None:
            print("跳过（画不出墨迹）：%s U+%04X" % (ch, ord(ch)), file=sys.stderr)
            continue
        项.append((ord(ch), 转点阵(im), ch))
        项.sort()
        if a.预览:
            print("%s U+%04X" % (ch, ord(ch)))
            预览(im, ch)

    with open(a.out, "w", encoding="utf-8") as f:
        f.write("/* 自动生成，别手改：tools/生成-中文点阵.py\n")
        f.write(" * 16x16 汉字点阵，每字 32 字节（16 行 × 2 字节，高位在左）。\n")
        f.write(" * 字表：%s；字体：%s @%d；共 %d 字。\n" % (a.字表, a.字体.split('/')[-1], a.字号, len(项)))
        f.write(" * 表按 cp 升序，查表可二分。查不到的字 .qe 这边画空心方块。 */\n")
        f.write("#ifndef QK_HZ16_H\n#define QK_HZ16_H\n\n")
        f.write("#define HZ_W 16\n#define HZ_H 16\n\n")
        f.write("typedef struct {\n    unsigned cp;\n    unsigned char g[32];\n} HzGlyph;\n\n")
        f.write("static const HzGlyph hz16[] = {\n")
        for cp, g, ch in 项:
            f.write("    { 0x%04X, /* %s */ { %s } },\n" % (cp, ch, ", ".join("0x%02X" % b for b in g)))
        f.write("};\n\n")
        f.write("#define HZ_COUNT ((int)(sizeof(hz16) / sizeof(hz16[0])))\n")
        f.write("\n#endif\n")

    print("写了 %s：%d 字，%d 字节点阵" % (a.out, len(项), len(项) * 32))
    return 0


if __name__ == "__main__":
    sys.exit(主())
