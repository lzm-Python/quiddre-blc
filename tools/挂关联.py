# -*- coding: utf-8 -*-
"""给 12 个源码扩展名挂上独立的文件图标。

做法：每个扩展名建一个自己的 ProgID（BLang.<ext>），图标指向 out\icons\ico\<ext>.ico，
打开方式原样沿用该扩展名当前的命令（B.L. Studio / Quiddre Officer），
再把 HKCU\Software\Classes\.<ext> 的默认值切到这个 ProgID。

原有默认值会先备份到 out\icons\关联备份.json，并提供 tools\还原关联.py 回滚。
"""
import json
import os
import shutil
import winreg

ROOT = r"C:\Users\Administrator\Doubao\chats\2026-12-07\new-chat-2"
ICO = os.path.join(ROOT, "out", "icons", "ico")
# 注册表里引用的位置跟 B.L. 安装目录走，成品目录以后挪走图标也不会丢
ICO_REG = r"C:\Users\Administrator\B.L\1.3.0\icons"
BACKUP = os.path.join(ROOT, "out", "icons", "关联备份.json")

MAP = [
    ("py", "Python 源文件（B.L.）"),
    ("c", "C 源文件（B.L.）"),
    ("cpp", "C++ 源文件（B.L.）"),
    ("cs", "C# 源文件（B.L.）"),
    ("js", "JavaScript 源文件（B.L.）"),
    ("go", "Go 源文件（B.L.）"),
    ("java", "Java 源文件（B.L.）"),
    ("html", "HTML 网页（B.L.）"),
    ("rs", "Rust 源文件（B.L.）"),
    ("vb", "VB 源文件（B.L.）"),
    ("fs", "F# 源文件（B.L.）"),
    ("f90", "Fortran 源文件（B.L.）"),
    ("bl", "B.L. 源文件"),
    ("asm", "汇编源文件（B.L.）"),
]

HKCU = winreg.HKEY_CURRENT_USER
HKCR = winreg.HKEY_CLASSES_ROOT


def read_default(root, path, view=None):
    try:
        k = winreg.OpenKey(root, path, 0, winreg.KEY_READ | (view or 0))
        try:
            v, _ = winreg.QueryValueEx(k, "")
            return v
        finally:
            winreg.CloseKey(k)
    except OSError:
        return None


def write_default(root, path, value):
    k = winreg.CreateKeyEx(root, path, 0, winreg.KEY_WRITE)
    try:
        winreg.SetValueEx(k, "", 0, winreg.REG_SZ, value)
    finally:
        winreg.CloseKey(k)


def command_of_progid(prog):
    """直接按 ProgID 取它的打开命令，绕开被我们改过的 .ext"""
    for root in (winreg.HKEY_LOCAL_MACHINE, HKCR):
        cmd = read_default(root, prog + r"\shell\open\command")
        if cmd:
            return cmd
    return None


def resolve_command(ext, backup):
    """这个扩展名原来会用什么程序打开：优先用备份里的 ProgID"""
    prog = backup.get(ext)
    if prog:
        cmd = command_of_progid(prog)
        if cmd:
            return cmd
    return command_of_progid("BLCStudio.Source") or ""


def main():
    os.makedirs(os.path.dirname(BACKUP), exist_ok=True)
    os.makedirs(ICO_REG, exist_ok=True)
    for f in os.listdir(ICO):
        if f.lower().endswith(".ico"):
            shutil.copyfile(os.path.join(ICO, f), os.path.join(ICO_REG, f))
    backup = {}
    if os.path.exists(BACKUP):
        backup = json.load(open(BACKUP, encoding="utf-8"))

    for ext, friendly in MAP:
        ico = os.path.join(ICO_REG, ext + ".ico")
        if not os.path.exists(ico):
            print("缺图标，跳过", ext)
            continue
        old = read_default(HKCU, r"Software\Classes\." + ext)
        if ext not in backup:
            backup[ext] = old  # 只记第一次的原值，别覆盖成自己的
        cmd = resolve_command(ext, backup)

        prog = "BLang." + ext
        write_default(HKCU, r"Software\Classes\." + ext, prog)

        k = winreg.CreateKeyEx(HKCU, r"Software\Classes\%s\DefaultIcon" % prog, 0, winreg.KEY_WRITE)
        winreg.SetValueEx(k, "", 0, winreg.REG_SZ, '"%s",0' % ico)
        winreg.CloseKey(k)

        write_default(HKCU, r"Software\Classes\%s\shell\open\command" % prog, cmd)
        print("挂上", "." + ext, "->", prog, "|", cmd)

    json.dump(backup, open(BACKUP, "w", encoding="utf-8"), ensure_ascii=False, indent=2)
    print("备份写入", BACKUP)


if __name__ == "__main__":
    main()
