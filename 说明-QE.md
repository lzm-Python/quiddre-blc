# 说明：把 B.L. 编成 QK 的 .qe 程序（1.8.0 新功能）

## 一句话

`blc 程序.bl -o 名字.qe`，出来的就是 QK 0.2 的 ring3 程序：ELF64 静态、入口 `0x1000000`、
只靠 `int 0x80` 直接调内核，不链接 glibc、不链接 libX11、也不碰 sqlite。

## 用法

```
blc 样例/hello.bl -o 你好.qe     # 写输出名后缀 .qe 就自动走 QE
blc 样例/hello.bl --qe           # 效果一样（输出名默认 样例/hello.qe）
blc 样例/hello.bl -c             # 只要 C 源码，拿到 QK 源码树里自己链
```

装进 QFS 盘跑：

```
python3 tools/mkfs_qfs.py --out build/qfs.img --size-mb 16 --add 你好.qe:你好.qe
```

或者在 QK 控制台里 `run 你好.qe`。

## 为什么 Windows 上不出 .qe

`.qe` 是 ELF64。Windows 自带的 MinGW 链接器只会出 PE，出不了 ELF64，
所以 Windows 版 `blc` 会直接告诉你「拿 Linux 版出，或者 `-c` 出 C 源码拿到 QK 源码树里链」。
要出 .qe，用 Linux 版 blc（或者在云主机上跑）。

## 包里多了什么

`qk/` 目录是 QE 目标专用的运行时，编 .qe 时只认这几份：

| 文件 | 干什么 |
|---|---|
| `crt0.S` | 入口 `_start`：QK iret 过来只给 rsp，没有 argc/argv |
| `usr.ld` | 链接脚本：代码 0x1000000、代码段和数据段切成两个 PT_LOAD（内核要按 W^X 关写权限） |
| `qklib.h` / `qklib.c` | QK 自己的最小 C 库：`int 0x80` 包装、堆、字符串、格式化、数学、RTC 时间 |
| `blrt.h` | 跟 PC 版同一个头，只把 stdio 换成 qklib |
| `blrt_qk.c` | 运行时本体，由 `生成-blrt-qk.sh` 从 `blc-src/blrt.c` 抽出，语义跟 PC 版完全一致 |
| `生成-blrt-qk.sh` | 重抽脚本。PC 版 `blrt.c` 改了就重新跑一遍，别手改 `blrt_qk.c` |

抽的是 `blrt.c` 的异常、报错、内存、UTF-8、值构造、判断与打印、比较、运算、下标切片遍历、内置函数这些段；
文件、窗口、线程、Web、三维、网络、SQLite 那几段整段不要——QK 上这些得走它自己的系统调用，还没做。

## QE 上能用的东西

语言本体全都在：变量、`func`、默认参数、闭包调用、`for` 遍历列表/字符串/字典、`试/捕`、切片、方法调用、
字符串拼接、字典、列表、多语言关键字（跟 PC 版同一套）。

内置函数能用这些（都是纯计算，不碰宿主系统）：

```
印 print  读 input  长 len  范围 range  追加 push  弹出 pop
数 num  字 str  类型 type  绝对值 abs  最小 min  最大 max  求和 sum
排序 sorted  倒序 reversed  合并 join  切分 split  替换 replace  查找 find
去空 strip  大写 upper  小写 lower  开头 startswith  结尾 endswith
整数 int  小数 float  四舍五入 round  根号 sqrt  幂 pow
随机 random  随机整数 randint  时间 time  现在 now
枚举 enumerate  拉链 zip  任一 any  全部 all  字符 chr  序号 ord
十六进制 hex  二进制 bin  键 keys  值 values  项 items  取 get
删 remove  插入 insert  清 clear  复制 copy  格式 format  抛 throw
```

用不了的（会报「变量 xxx 还没定义」）：读文件/写文件/读行/写行/存在/删除文件/大小/目录/建目录/当前目录、
打开库/执行/查询/关库、开窗/放字/跑窗口/清屏/画线/画矩形/画圆/设三维/画三维线/画立方体、开线程/等线程、
开服务/设页面/停服务、取网页。这些在 1.8.x 后面按 QK 的系统调用逐个补。

## 跟 PC 版已知的差别

- 数字显示：QE 版自带一个十进制格式化（有效数字 12 位、末尾 0 抹掉，超过 1e15 或小于 1e-5 走 e 记法），
  末位可能跟 PC 版的 `%.15g` 差一点点，不影响看结果。
- 浮点：QK 内核没配 FPU/SSE 上下文切换，所以 .qe 里跑浮点是靠 CPU 现场状态。单线程程序没问题，
  多任务抢占时精度不保证；要稳就把 QK 的 `fxsave/fxrstor` 补上（内核那边的事）。
- `读()` 拿不到键盘：QK 的 fd 0 归 kbdsvc.qe 管，程序要读键盘得 `svc_connect("kbd")`，这个还没做。
- 输出走 wm 注册的 console 服务，没连上就退回串口 fd 1。
- 内存是 0x3000000 起往上顶的堆，`free` 不回收（跟 QK 自带 libc 一样的口径）。

## 已验证

`样例/qe你好.bl` 编成 `你好.qe`（57 KB），塞进 QFS 盘、打进 ISO，在 QEMU 里 `run 你好.qe` 输出正常。
