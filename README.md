# B.L. 编程语言

一门用 C99 手搓的小语言，语法照 C 的样子来，规则比 Python 还简单。当前版本 1.9.4（语言 0.4）。

词法分析、语法分析、解释器、编译器全部从零手写，不用任何第三方库，也不靠 yacc、antlr 这类生成器。

一个程序有两种跑法：

- 用 `bl.exe` 直接解释执行，改完马上能跑，适合调试
- 用 `blc.exe` 编译成真正的 `.exe`，脱离 B.L. 也能运行，速度快几十倍

`blc` 还是多语言入口，五种源文件共用一个命令：`.bl` `.c` `.py` `.js` `.java`。

## 版本三档

源码是同一份，用 `-DBL_STAGE=1/2/3` 编出三档：

| 档 | 版本 | 管到哪 |
| --- | --- | --- |
| 1 | 0.6.0 | .bl / .c / .py |
| 2 | 0.7.0 | 加上 .js |
| 3 | 0.8.0 | 加上 .java |

发行包里的 `bl.exe`、`blc.exe` 都是对应那一档编出来的，`-v` 一看版本就知道。

## 五种语言，各是什么待遇

| 命令 | 做法 | 产物 | 目标机要不要装东西 |
| --- | --- | --- | --- |
| `blc a.bl` | 翻成 C，gcc 编 | 独立 exe，约 80 KB | 不用 |
| `blc a.c` | 直接交给 gcc | 独立 exe | 不用 |
| `blc a.py` | CPython 3.13 整套打进 exe | exe，约 10 MB | **不用装 Python** |
| `blc a.js` | QuickJS 引擎链在 exe 里 | exe，约 1.4 MB | **不用装 Node.js** |
| `blc a.java` | javac 编 class，再装进 exe | exe，约 1.4 MB | 要 JDK 11+ |
| `blc a.java -b` | 同上，再把最小 JRE 打进 exe | exe，约 33 MB | **不用装 JDK** |

前四行都是单文件，拷到干净的 Windows 上直接跑。最后一行 `-b` 也不是装环境，只是把 JRE 一起塞进 exe，第一次启动解包到 `%LOCALAPPDATA%\BL\cache`，之后秒开。

说清一件事，免得误会：`.py`、`.js`、`.java` 不是"把源码翻译成 C 再编"，是把**现成的运行时**装进 exe 里。这是唯一能覆盖整门语言的现实做法——Python、JS、JVM 的语义和标准库加起来是几十万到上百万行，自己重写一遍不现实。

## 为什么产物能干成单文件

`blc.exe` 本身就是个能跑应用的壳。编译 `.py/.js/.java` 的时候它做三件事：

1. 把自己这份 exe 原样复制成目标文件
2. 在尾部追加运行时文件（CPython 的 dll、JRE、class、源码……）
3. 最后写一张文件表和一个 48 字节尾标

目标 exe 启动时先看自己的尾巴：有尾标就是应用，按类型跑；没有就正常当编译器用。所以 `blc.exe` 自己既是编译器又是运行容器，输出不需要任何外部目录配合。

`.js` 更省一步：QuickJS 直接链在 `blc.exe` 里，源码追加在尾部，跑的时候在本进程里 eval，不解包、不落盘。

## 编译 B.L. 程序

```
bl  examples\hello.bl            解释执行
blc examples\hello.bl            生成 hello.exe（要本机有 gcc）
blc examples\hello.bl -c         只生成 C 源码
blc examples\hello.bl -o 你好    指定输出名
blc examples\hello.bl --cc 路径  指定 gcc
```

`blc.exe` 自己会找 gcc：PATH 里没有就去 `%USERPROFILE%\mingw64\mingw64\bin`、`C:\mingw64`、`C:\msys64` 翻。

## 编译别的语言

```
blc examples\hello.py                  生成 hello.exe（自带 CPython）
blc examples\hello.js                  生成 hello.exe（自带 QuickJS）
blc examples\Hello.java                生成 Hello.exe（要本机 JDK）
blc examples\Hello.java -b             连 JRE 一起打（约 33 MB）
blc examples\Hello.java --javac 路径   指定 javac
```

`runtime\py3139` 是 CPython 的运行库，`runtime\jre21` 是 jlink 裁出来的最小 JRE。打 `.py` 必须有前者，打 `.java -b` 必须有后者，`runtime` 目录不能删。

## 语言能力（B.L. 本体）

五种值：数字、字符串、列表、函数、空。

十个内置函数：`印`（`print`）、`读`（`input`）、`长`（`len`）、`范围`（`range`）、`追加`（`push`）、`弹出`（`pop`）、`数`（`num`）、`字`（`str`）、`类型`（`type`）、`绝对值`（`abs`）。中英文名字都认。

没有闭包。解释器里函数能当值传，但编译版遇到捕获外部变量的函数会直接报错，这是语言限制。编译版没有递归深度上限，解释器 400 层。

没有的东西：文件读写、图形界面、网络、多线程、调外部函数。

## 速度

10 万次累加求和：解释器约 90 秒，编译版约 0.08 秒，差一千倍左右。写的时候用 `bl` 图快，交付的时候用 `blc`。

## 目录

```
bl.exe / blc.exe     两个可执行文件
bl.ico / blc.ico     七尺寸图标
README.md            本文
B.L.语法草案.md       语法规格
bl-src\              解释器源码（lexer / parser / interp / value / main）
blc-src\             编译器源码（codegen / lang / pack / js / blrt）
blc-src\third_party\quickjs\  QuickJS 的头文件和静态库（MIT）
runtime\py3139\      CPython 3.13.9 可嵌入运行时
runtime\jre21\       jlink 裁的最小 JRE（只有 0.8.0 的包里有）
examples\            示例
tools\               图标脚本、三档构建脚本
```

## 已知问题

- 打 `.java` 需要本机 javac；不带 `-b` 的产物跑的时候也需要 JDK。
- `.py` 的 exe 有 10 MB，因为 CPython 本体就 7 MB 多。嫌大就用 `-b` 之外的方案，或者就接受。
- `-b` 的产物第一次启动要解包 30 MB，慢一两秒，之后走缓存。
- 解包缓存放在 `%LOCALAPPDATA%\BL\cache`，删掉不影响使用，下次重新解。
- 杀软偶尔会对"自己复制自己 + 尾部追加数据"这种结构报一下，属误报。
- 只有 Windows 64 位。

## 0.10.0 支持的语言

| 扩展名 | 怎么处理 | 产物 |
| --- | --- | --- |
| .bl | B.L. 自己编成 C 再交给 gcc | 独立 exe |
| .c | 直通 gcc -static | 独立 exe |
| .cpp .cc .cxx | 直通 g++ -std=c++17 -static | 独立 exe |
| .rs | 直通 rustc -O | 独立 exe |
| .f90 .f95 .f03 .f08 .f .for .ftn | 直通 gfortran -O2 -static | 独立 exe |
| .asm | nasm -f win64 出 .o，再 gcc 链接 | 独立 exe |
| .cs .vb .fs | 现场造最小工程，dotnet publish 单文件 | 单 exe，目标机要 .NET 8 运行时 |
| .go | 直通 go build -ldflags "-s -w" | 独立 exe |
| .py | CPython 3.13 打进 exe | 单 exe，约 11 MB |
| .js | QuickJS 链在 exe 本体里 | 单 exe |
| .java | javac 编 class 再打包，加 -b 连 JRE 一起 | 单 exe，不加 -b 需 JDK 11+ |
| .html .htm | 套 Web 外壳（blhtml.exe），用系统 Edge 应用模式 | 单 exe，无地址栏窗口 |

工具链找不到时会直接提示该装什么，不会静默失败。

## 1.0.0

版本号统一到 1.0.0，支持的语言固定为 14 种，安装目录固定 B.L\1.0.0。详细清单见 发布说明-1.0.0.md。


## 语言 0.2

字典、切片、方法写法、增强赋值、幂、默认参数、双变量遍历，内置函数 10 → 50。解释器和编译版同步。详见 发布说明-语言0.2.md。


## 1.1.0（语言 0.2）

语言本体升到 0.2：字典、切片、方法写法 x.f()、增强赋值、幂 **、默认参数、双变量遍历，内置函数 10 → 50。编译器三件套统一 1.1.0，安装目录 C:\Users\Administrator\B.L\1.1.0。


## 1.2.0（语言 0.3）

文件读写 12 个函数（读文件/写文件/追加文件/读行/写行/存在/删除文件/大小/目录/建目录/当前目录/抛），异常处理用 试 / 捕 / 终（try / catch / finally）。异常一律是字符串。详见 发布说明-语言0.3.md。


## 1.3.0（语言 0.4）：十种语言的写法

关键字和 62 个内置函数现在都有十种语言的写法：中文、English、日本語、한국어、Русский、Français、Deutsch、Español、Português、العربية。

```
#!ja
変数 データ = [3, 1, 2]
変数 合計値 = 0
各 x に データ { 合計値 += x }
表示("sum =", 合計値)
```

- 中英永远可用，老代码零改动；别的语言在文件第一行写 `#!ja`，或 `bl -l ja 程序.bl`，或 `BL_LANG=ja`。
- 一次只开一门（`-l all` 全开，短词会撞，只建议试）。
- `blc` 编译出来的 exe 认同一套写法，跟解释器逐字一致。
- `bl -langs` 看清单，`bl -kw ja` 看某一门的完整对照表，全量在 `多语言对照表.md`。
- 示例：`examples\lang\` 下 zh / ja / ko / ru / fr / de / es / pt / ar 各一份，输出逐行相同。
- 顺手修了 Windows 下命令行参数按 936 代码页转换的老问题，中文代码、中文路径现在直接能传。

详见 发布说明-语言0.4.md。


