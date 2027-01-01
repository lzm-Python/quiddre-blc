# 在 Linux 上构建 B.L. 编译器

依赖：
    sudo apt install build-essential libsqlite3-dev
    # QuickJS 需从 https://bellard.org/quickjs/ 下源码自行编译 libquickjs.a

构建：
    cd blc-src
    gcc -std=c99 -O2 \
        -I../bl-src -Ithird_party/quickjs \
        -o blc main.c codegen.c lang.c pack.c js.c \
        ../bl-src/lexer.c ../bl-src/parser.c ../bl-src/value.c \
        third_party/quickjs/libquickjs.a -lm -ldl -lpthread

使用：
    ./blc 程序.bl           # 生成同名可执行文件
    ./blc 程序.bl -o 名字

构建说明：1.6.0 早期版本在 Ubuntu 默认 fortify 下会误报 buffer overflow，
根因是 codegen.c 的 tmpname() 用 snprintf(out, 512, ...) 写进调用方最小只有 24 字节的临时缓冲；
已在 2026-12-22 修复（tmpname 增加 cap 参数），现在可以正常带 fortify 编译。

注意：仓库里的 blc-src/third_party/quickjs/libquickjs.a 是 Windows(MinGW) 版，Linux 上不能直接链接
（会报 dangerous relocation ... .pdata）。Linux 请自行从 https://bellard.org/quickjs/ 下载源码编译，
然后把上面的 -I 与库路径指向你编出来的 libquickjs.a。

## 1.7.0 起：Linux 侧已具备的能力

- 线程：`开线程/等线程`（pthread）
- Web 服务端：`开服务/设页面/停服务`（POSIX socket，端口复用、HTTP/1.1 应答、404 兜底）
- 取网页：`http://` 走内置 socket 客户端（无外部依赖）；`https://` 运行时 `dlopen("libcurl.so.4")`，系统装了 libcurl 就能用，没装会明确报错
- 生成的程序链接参数已加 `-ldl`（https 动态加载 libcurl 用）

仍缺（排在 1.7 后续）：图形 `开窗/放字/画布/三维`（X11）。

## 1.9.10 起：装到系统里也能用

blc 找运行时（`blrt.c`）的顺序变成：`--rt` → 环境变量 `BL_RT` → 自己所在目录 →
同目录下的 `blc-src/` → `/usr/share/blc` / `/usr/local/share/blc` / `/app/share/blc` / `/opt/blc`。
所以装到 `/usr/bin` 之后不用设任何环境变量。

打 deb：

    bash 打包/linux/build-deb.sh      # 产物 dist/blc_<版本>_amd64.deb

装：

    sudo dpkg -i dist/blc_1.9.10_amd64.deb

上架各渠道（深度/UOS、星火、apt 源、Flathub）见 `打包/linux/README-上架.md`。
