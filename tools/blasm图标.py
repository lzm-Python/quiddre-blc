# -*- coding: utf-8 -*-
# 补 .bl 和 .asm 两个图标：沿用同一套外框，中间用程序画的标记（BL / ASM），
# 不用 AI 画字，笔画和字号完全可控。
# 成品先写到 out/icons/norm-base，再跑 tools/提亮.py 做统一提亮。
import importlib.util
import os

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = r"C:\Users\Administrator\Doubao\chats\2026-12-07\new-chat-2"
spec = importlib.util.spec_from_file_location(
    "frame_mod", os.path.join(ROOT, "tools", "统一图标框.py"))
F = importlib.util.module_from_spec(spec)
spec.loader.exec_module(F)

OUT = os.path.join(ROOT, "out", "icons", "norm-base")
S = 1024
FONT = r"C:\Windows\Fonts\segoeuib.ttf"
FONT_I = r"C:\Windows\Fonts\segoeuiz.ttf"

# (代号, 牌面文字, 牌面渐变色 上 -> 下, 文字色)  bl 走品牌专属画法，见 build_bl
SPECS = [
    ("asm", "ASM", ((120, 132, 156), (46, 52, 66)), (240, 246, 255)),
]


def gradient_tile(w, h, top, bottom, radius):
    """竖渐变的圆角牌面，顶部再叠一道高光，做出一点厚度"""
    tile = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    body = Image.new("RGBA", (w, h))
    px = body.load()
    for y in range(h):
        t = y / (h - 1)
        # 上亮下暗，中间再稍微提一点，避免死板
        c = tuple(int(top[i] + (bottom[i] - top[i]) * (t ** 0.85)) for i in range(3))
        for x in range(w):
            px[x, y] = (c[0], c[1], c[2], 255)
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, w - 1, h - 1], radius=radius, fill=255)
    tile.paste(body, (0, 0), m)

    # 顶部高光
    hi = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(hi).rounded_rectangle([0, 0, w - 1, int(h * 0.42)], radius=radius,
                                         fill=(255, 255, 255, 34))
    hi = hi.filter(ImageFilter.GaussianBlur(18))
    hi.putalpha(Image.composite(hi.getchannel("A"), Image.new("L", (w, h), 0), m))
    tile.alpha_composite(hi)

    # 外侧一圈淡描边，跟其它图标的内发光呼应
    edge = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(edge).rounded_rectangle([1, 1, w - 2, h - 2], radius=radius,
                                           outline=(255, 255, 255, 46), width=3)
    tile.alpha_composite(edge)
    return tile


def shadow(w, h, radius):
    sh = Image.new("RGBA", (w + 80, h + 80), (0, 0, 0, 0))
    ImageDraw.Draw(sh).rounded_rectangle([40, 54, 40 + w, 54 + h], radius=radius,
                                        fill=(0, 0, 0, 110))
    return sh.filter(ImageFilter.GaussianBlur(26))


def text_layer(text, w, h, color):
    size = int(h * (0.44 if len(text) == 2 else 0.40))
    f = ImageFont.truetype(FONT, size)
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    box = d.textbbox((0, 0), text, font=f)
    tw, th = box[2] - box[0], box[3] - box[1]
    x = (w - tw) / 2 - box[0]
    y = (h - th) / 2 - box[1]
    # 一点点下沉的投影，字才有厚度
    d.text((x + 2, y + 5), text, font=f, fill=(0, 0, 0, 90))
    d.text((x, y), text, font=f, fill=color + (255,))
    return layer


def build_bl():
    """B.L. 品牌牌：深藏青渐变方牌 + 白色斜体 BL + L 后一个金色圆点。
    造型照 bl.ico / blc.ico 里的老标还原，只是套进统一外框。"""
    W = H = 560
    R = 130
    c = F.base()
    sh = shadow(W, H, R)
    c.alpha_composite(sh, ((S - sh.width) // 2, (S - sh.height) // 2 - 6))

    tile = gradient_tile(W, H, (39, 63, 125), (13, 23, 57), R)

    layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    f = ImageFont.truetype(FONT_I, 300)
    text = "BL"
    box = d.textbbox((0, 0), text, font=f)
    tw, th = box[2] - box[0], box[3] - box[1]
    # BL 整体略微偏左，给右下角的金点留位置，和原标一致
    x = (W - tw) / 2 - box[0] - 22
    y = (H - th) / 2 - box[1] - 4
    d.text((x, y), text, font=f, fill=(255, 255, 255, 255))

    # L 尾巴后面的金色圆点
    dr = 29
    dx, dy = W - 138, H - 176
    d.ellipse([dx - dr, dy - dr, dx + dr, dy + dr], fill=(223, 158, 38, 255))

    tile.alpha_composite(layer)
    c.alpha_composite(tile, ((S - W) // 2, (S - H) // 2))
    F.frame(c)
    p = os.path.join(OUT, "bl.png")
    c.save(p)
    print("ok bl", p)


def build(name, text, top, bottom, tcolor):
    W = H = 520
    R = 124
    c = F.base()  # 统一底板
    sh = shadow(W, H, R)
    c.alpha_composite(sh, ((S - sh.width) // 2, (S - sh.height) // 2 - 6))
    tile = gradient_tile(W, H, top, bottom, R)
    tile.alpha_composite(text_layer(text, W, H, tcolor))
    c.alpha_composite(tile, ((S - W) // 2, (S - H) // 2))
    F.frame(c)  # 统一外框
    p = os.path.join(OUT, name + ".png")
    c.save(p)
    print("ok", name, p)


def main():
    os.makedirs(OUT, exist_ok=True)
    build_bl()
    for name, text, grad, tc in SPECS:
        top, bottom = grad
        build(name, text, top, bottom, tc)


if __name__ == "__main__":
    main()
