# -*- coding: utf-8 -*-
# 清掉被「始终用此应用打开」锁住的 UserChoice，让新图标生效。
# 删之前把每个扩展名原来的 ProgId 记到 out/icons/UserChoice备份.json，可回滚。
import json
import os
import winreg

ROOT = r"C:\Users\Administrator\Doubao\chats\2026-12-07\new-chat-2"
BACKUP = os.path.join(ROOT, "out", "icons", "UserChoice备份.json")
EXTS = ["py", "c", "cpp", "cs", "js", "go", "java", "html", "rs", "vb", "fs", "f90", "bl", "asm"]
BASE = "Software/Microsoft/Windows/CurrentVersion/Explorer/FileExts/.%s/UserChoice".replace("/", chr(92))


def main():
    backup = {}
    if os.path.exists(BACKUP):
        backup = json.load(open(BACKUP, encoding="utf-8"))

    for e in EXTS:
        path = BASE % e
        try:
            k = winreg.OpenKey(winreg.HKEY_CURRENT_USER, path, 0, winreg.KEY_READ)
            v, _ = winreg.QueryValueEx(k, "ProgId")
            winreg.CloseKey(k)
        except OSError:
            print(e, "没有 UserChoice")
            continue
        backup.setdefault(e, v)
        try:
            winreg.DeleteKey(winreg.HKEY_CURRENT_USER, path)
            print(e, "清掉 UserChoice:", v)
        except OSError as ex:
            print(e, "删除失败", ex)

    json.dump(backup, open(BACKUP, "w", encoding="utf-8"), ensure_ascii=False, indent=2)
    print("备份：", BACKUP)


if __name__ == "__main__":
    main()
