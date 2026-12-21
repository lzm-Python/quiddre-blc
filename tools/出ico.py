# -*- coding: utf-8 -*-
"""把 out\icons\norm 下的 12 个 1024 成品导出成多尺寸 .ico（256/128/64/48/32/16）。"""
import os
from PIL import Image

ROOT = r"C:\Users\Administrator\Doubao\chats\2026-12-07\new-chat-2"
NORM = os.path.join(ROOT, "out", "icons", "norm")
ICO = os.path.join(ROOT, "out", "icons", "ico")
NAMES = ["py", "c", "cpp", "cs", "js", "go", "java", "html", "rs", "vb", "fs", "f90", "bl", "asm"]
SIZES = [(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)]

os.makedirs(ICO, exist_ok=True)
for n in NAMES:
    src = Image.open(os.path.join(NORM, n + ".png")).convert("RGBA")
    out = os.path.join(ICO, n + ".ico")
    src.save(out, format="ICO", sizes=SIZES)
    print(n, os.path.getsize(out))

# 顺手出两张小尺寸对照，看看 16/32 下还认不认得出
from PIL import ImageDraw
prev = Image.new("RGB", (12 * 40 + 20, 110), (245, 245, 245))
for i, n in enumerate(NAMES):
    im = Image.open(os.path.join(ICO, n + ".ico"))
    im.size = (32, 32)
    im32 = im.convert("RGBA")
    prev.paste(im32, (10 + i * 40, 8), im32)
    im.size = (16, 16)
    im16 = im.convert("RGBA")
    prev.paste(im16, (10 + i * 40, 50), im16)
prev.save(os.path.join(ROOT, "out", "icons", "小尺寸预览-32和16.png"))
print("preview ok")
