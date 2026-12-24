# 出 arm64 的程序（1.9.1）

```
blc 程序.bl --arch arm64 -o 名字
```

出来的是 `ELF 64-bit LSB executable, ARM aarch64, statically linked`，静态链接，拷到
Termux、树莓派、ARM 服务器上直接 `./名字` 就跑。`--arch x64`（或 `auto`）表示回到本机默认。

要 Linux 版 blc，它调 `aarch64-linux-gnu-gcc`。装一次就行：

```
sudo apt-get install -y gcc-aarch64-linux-gnu
```

Windows 版 blc 里没有 aarch64 交叉编译器，`--arch arm64` 会直接告诉你去用 Linux 版。

## 为什么窗口和数据库没带

aarch64 上既没有 X11/Xft 的头文件，也没有 aarch64 版的 `libsqlite3.a`。所以这一版出 arm64 时
自动带上两个开关，把这两块从运行时里编掉：

| 开关 | 编掉什么 | 编掉以后调到会怎样 |
| --- | --- | --- |
| `BL_NO_GUI` | 窗口、放字、画线/矩形/圆、清屏、三维线/立方体 | 立刻报「这个程序编的时候没带窗口（BL_NO_GUI）」 |
| `BL_NO_DB` | 打开库/执行/查询/关库（SQLite） | 立刻报「这个程序编的时候没带数据库（BL_NO_DB）」 |

不是链接失败、也不是什么都不做的空函数——报错能被 `试/捕` 接住，程序还能接着往下跑。
字符串、列表、字典、循环、函数、异常、数学、时间、文件读写、多线程、Web 服务、取网页都照常。

想在 arm64 上要窗口，得等 QK 的 arm 端口或者给 aarch64 交叉编一套 X11；想要 SQLite，
把 `sqlite3.c` 用 `aarch64-linux-gnu-gcc` 编成 `.a` 再自己加回链接命令里也行。

## 动态库也能出 arm64

```
blc 程序.bl --arch arm64 -o 名字.so
```

出来是 `ELF 64-bit LSB shared object, ARM aarch64`，宿主在设备上用 dlopen / ctypes 加载，
出口跟 x86_64 那套完全一样（`bl_lib_run` / `bl_lib_call` / `bl_lib_error` / `bl_lib_free`）。
这一条在 qemu 里验过：aarch64 的 C 宿主调 `统计(90,85,77)` 得到「总分 252，平均 84」。

## 已验证

- `hello.bl --arch arm64` → qemu 跑出「你好，B.L. / 总分：252 / 平均：84」；
- `arm示例.bl`（在 样例/ 里）→ `sqrt(2)=1.4142135623731`、`四舍五入 3`、字典遍历、
  `现在()` 正常、写文件后读回来一致、`试/捕` 接住窗口与数据库两条缺失提示、退出码 0；
- `库示例.bl --arch arm64 -o .so` → aarch64 C 宿主调通。

## 已知限制

- 静态链接，体积偏大（几百 KB 起）；
- 窗口、三维、SQLite 这一版没有；
- `取网页` 里的 https 那条路靠运行时 `dlopen("libcurl.so.4")`，设备上没装 libcurl 时只能走 http；
- Python/JS/Java 打包那条线不跟 `--arch` 走，仍是本机架构。
