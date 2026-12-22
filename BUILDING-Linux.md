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
