/* B.L. 编译器入口（blc）
 * 用法：
 *   blc 程序.bl            生成 程序.c，再调 gcc 编成 程序.exe
 *   blc 程序.bl -c         只生成 C，不编译
 *   blc 程序.bl -o 名字    指定输出文件名
 *   blc 程序.bl --cc 路径  指定 gcc（默认用 PATH 里的）
 */

#ifndef _WIN32
#define _DEFAULT_SOURCE      /* 不加这个，-std=c99 下 readlink 不给声明 */
#endif

#include "bl.h"

#ifndef _WIN32
#include <unistd.h>
#endif

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <direct.h>

/* 命令行参数按 UTF-16 取回来再转 UTF-8，省得中文文件名、中文代码在 936 代码页下变乱码 */
static char **utf8_argv(int *argc) {
    int n = 0;
    LPWSTR *w = CommandLineToArgvW(GetCommandLineW(), &n);
    char **v;
    int i;
    if (!w || n <= 0) return NULL;
    v = (char **)xmalloc(sizeof(char *) * (size_t)(n + 1));
    for (i = 0; i < n; i++) {
        int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, NULL, 0, NULL, NULL);
        char *s = xmalloc((size_t)(len > 0 ? len : 1));
        if (len > 0) WideCharToMultiByte(CP_UTF8, 0, w[i], -1, s, len, NULL, NULL);
        else s[0] = 0;
        v[i] = s;
    }
    v[n] = NULL;
    LocalFree(w);
    *argc = n;
    return v;
}
#endif

/* 跑命令：Windows 直接 CreateProcessW 传 UTF-16 命令行。
   不能交给 cmd.exe —— 它会把命令行按 936 代码页转一遍，中文输出名（-o 名字）会被写成乱码；
   本机 MinGW 的 gcc 认 UTF-8 路径，所以整条命令行保持原样最稳。 */
int bl_system(const char *cmd8) {
#ifdef _WIN32
    int n, rc = 1;
    wchar_t *w;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    n = MultiByteToWideChar(CP_UTF8, 0, cmd8, -1, NULL, 0);
    if (n <= 0) return system(cmd8);
    w = (wchar_t *)xmalloc(sizeof(wchar_t) * (size_t)(n + 1));
    MultiByteToWideChar(CP_UTF8, 0, cmd8, -1, w, n);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, w, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        rc = _wsystem(w);          /* 带管道/重定向之类 cmd 专有的命令，退回 cmd */
        free(w);
        return rc;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    free(w);
    return (int)code;
#else
    return system(cmd8);
#endif
}

/* 代码生成，实现在 codegen.c */
char *blc_gen(Node *prog);
/* 多语言入口，实现在 lang.c */
int lang_build(const char *cc, const char *src, const char *exe, const char *ext,
               const char *self, const char *rtroot, int bundle, const char *javac);
int lang_ext(const char *src, char *out, int cap);
/* 自嵌入打包 / 应用自检，实现在 pack.c */
int pack_run_if_app(const char *self, int argc, char **argv);

/* 自己这份 exe 的完整路径 */
static int self_path(char *out, int cap) {
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)cap);
    if (n == 0 || n >= (DWORD)cap) return 0;
    return 1;
#else
    {
        long n = (long)readlink("/proc/self/exe", out, (size_t)cap - 1);
        if (n <= 0 || n >= (long)cap) {
            snprintf(out, (size_t)cap, "%s", "blc");
            return 1;
        }
        out[n] = 0;
        return 1;
    }
#endif
}

#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#else
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#endif
#ifdef _WIN32
FILE *bl_fopen(const char *path, const char *mode) {
    wchar_t w[1024], wm[8];
    FILE *f;
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1023) > 0) {
        MultiByteToWideChar(CP_UTF8, 0, mode, -1, wm, 7);
        f = _wfopen(w, wm);
        if (f) return f;
    }
    if (MultiByteToWideChar(CP_ACP, 0, path, -1, w, 1023) > 0) {
        MultiByteToWideChar(CP_UTF8, 0, mode, -1, wm, 7);
        f = _wfopen(w, wm);
        if (f) return f;
    }
    return fopen(path, mode);
}
#define bl_open(p, m) bl_fopen((p), (m))
#else
FILE *bl_fopen(const char *path, const char *mode) { return fopen(path, mode); }
#define bl_open(p, m) bl_fopen((p), (m))
#endif

#ifdef _WIN32
int bl_mkdir(const char *path) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1023) > 0) return _wmkdir(w);
    return _mkdir(path);
}
int bl_remove(const char *path) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1023) > 0) return _wremove(w);
    return remove(path);
}
#else
int bl_mkdir(const char *path) { return mkdir(path, 0777); }
int bl_remove(const char *path) { return remove(path); }
#endif

/* 把 filepath 的父目录多级建出来；盘根不动 */
void bl_mkdirs_for(const char *filepath) {
    char buf[1400];
    size_t i, n = strlen(filepath);
    if (n == 0 || n >= sizeof(buf)) return;
    memcpy(buf, filepath, n + 1);
    for (i = n; i > 0; i--) {
        if (buf[i - 1] == '/' || buf[i - 1] == '\\') { buf[i - 1] = 0; break; }
    }
    if (i <= 1) return;
    n = strlen(buf);
    if (n <= 2 && buf[1] == ':') return;
    for (i = 1; i < n; i++) {
        if (buf[i] == '/' || buf[i] == '\\') {
            char c = buf[i];
            buf[i] = 0;
            bl_mkdir(buf);
            buf[i] = c;
        }
    }
    bl_mkdir(buf);
}
static char *read_file(const char *path) {
    FILE *f = bl_open(path, "rb");
    long n;
    char *p;
    size_t got;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = xmalloc((size_t)n + 1);
    got = fread(p, 1, (size_t)n, f);
    p[got] = 0;
    fclose(f);
    return p;
}

/* 取目录部分，"a\b\c.exe" 得到 "a\b" */
static void dir_of(const char *path, char *out, int cap) {
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    int n;
    if (!s) {
        snprintf(out, (size_t)cap, ".");
        return;
    }
    n = (int)(s - path);
    if (n >= cap) n = cap - 1;
    memcpy(out, path, (size_t)n);
    out[n] = 0;
    if (n == 0) snprintf(out, (size_t)cap, ".");
}

/* 去掉扩展名，"a\b.bl" 得到 "a\b" */
static void base_of(const char *path, char *out, int cap) {
    const char *dot = strrchr(path, '.');
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    int n;
    if (!dot || (s && dot < s)) {
        snprintf(out, (size_t)cap, "%s", path);
        return;
    }
    n = (int)(dot - path);
    if (n >= cap) n = cap - 1;
    memcpy(out, path, (size_t)n);
    out[n] = 0;
}

static int exists(const char *p) {
    FILE *f = bl_open(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

/* PATH 里没 gcc 的时候，去常见的安装位置翻一翻（bat 脚本有更全的查找） */
static int find_cc(char *out, int cap) {
#ifdef _WIN32
    const char *up = getenv("USERPROFILE");
    char buf[600];
    if (up && up[0]) {
        snprintf(buf, sizeof(buf), "%s\\mingw64\\mingw64\\bin\\gcc.exe", up);
        if (exists(buf)) { snprintf(out, (size_t)cap, "%s", buf); return 1; }
    }
    if (exists("C:\\mingw64\\mingw64\\bin\\gcc.exe")) {
        snprintf(out, (size_t)cap, "%s", "C:\\mingw64\\mingw64\\bin\\gcc.exe");
        return 1;
    }
    if (exists("C:\\msys64\\mingw64\\bin\\gcc.exe")) {
        snprintf(out, (size_t)cap, "%s", "C:\\msys64\\mingw64\\bin\\gcc.exe");
        return 1;
    }
#else
    (void)out;
    (void)cap;
#endif
    return 0;
}

static void usage(void) {
    printf("B.L. 编译器 %s\n", BL_VERSION);
#if BL_STAGE == 1
    printf("这一版管：.bl 自己编，.c 直通 gcc，.py 带 CPython 运行时打包\n\n");
#elif BL_STAGE == 2
    printf("这一版管：.bl 自己编，.c 直通 gcc，.py 带 CPython，.js 带 QuickJS 引擎\n\n");
#elif BL_STAGE == 3
    printf("这一版管：.bl 自己编，.c 直通 gcc，.py 带 CPython，.js 带 QuickJS，.java 走 javac\n\n");
#elif BL_STAGE == 4
    printf("这一版管：.bl 自己编，.c 直通 gcc，.cpp 直通 g++，.py 带 CPython，.js 带 QuickJS，.java 走 javac\n\n");
#else
    printf("这一版管（1.0）：\n");
    printf("  自己编   .bl\n");
    printf("  直通编译器 .c(gcc) .cpp(g++) .rs(rustc) .f90(gfortran) .asm(nasm+gcc)\n");
    printf("  直通 SDK   .cs .vb .fs（dotnet）  .go（go build）\n");
    printf("  打包运行时 .py（CPython） .js（QuickJS） .java（javac）\n");
    printf("  网页应用   .html（Edge 内核外壳）\n\n");
    printf("关键字和内置函数支持十种写法：中文 English 日本語 한국어 Русский Français\n");
    printf("Deutsch Español Português العربية。源文件第一行写 #!ja 之类就切过去，\n");
    printf("不写就是中英混着用。bl -langs 看清单，bl -kw ja 看日语对照表。\n\n");
#endif
    printf("用法：\n");
    printf("  blc 程序.bl            直接生成 程序.exe\n");
    printf("  blc 程序.c             交给 gcc 编成 程序.exe\n");
#if BL_STAGE >= 4
    printf("  blc 程序.cpp           交给 g++ 编成 程序.exe（C++17）\n");
#endif
    printf("  blc 程序.py            生成 程序.exe，CPython 打进包里，别人不装 Python 也能跑\n");
#if BL_STAGE >= 2
    printf("  blc 程序.js            生成 程序.exe，QuickJS 引擎在里面，不装 Node 也能跑\n");
#endif
#if BL_STAGE >= 3
    printf("  blc 程序.java          生成 程序.exe，跑的时候要 JDK 11+\n");
    printf("  blc 程序.java -b       把最小 JRE 也打进 exe，别人不装 JDK 也能跑（文件大）\n");
#endif
    printf("  blc 程序.bl -c         只生成 C 源码\n");
    printf("  blc 程序.bl -o 输出名  指定输出文件名\n");
    printf("  blc 程序.bl --cc 路径  指定 gcc\n");
    printf("  blc 程序.bl -o 名字.qe 编成 QK 的 ring3 程序（ELF64 静态、int 0x80；要 Linux 版 blc 才给链）\n");
    printf("  blc 程序.bl --lite        编掉窗口和数据库：服务器上跑的程序、只想被别的程序加载的 .so\n");
    printf("  blc 程序.bl --arch arm64  出 aarch64 的静态 ELF（Termux / 树莓派用；窗口和数据库这一版没带）\n");
    printf("  blc 程序.bl -o 名字.so 编成动态库（-so 等同）；.dll 也行，宿主用 bl_lib_call 拿文本调\n");
#if BL_STAGE >= 5
    printf("  blc 程序.rs            交给 rustc\n");
    printf("  blc 程序.f90           交给 gfortran\n");
    printf("  blc 程序.asm           nasm 汇编，再用 gcc 链接\n");
    printf("  blc 程序.cs/.vb/.fs    交给 dotnet，出单文件 exe（目标机要 .NET 8 运行时）\n");
    printf("  blc 程序.go            交给 go build\n");
    printf("  blc 程序.html          套 Web 外壳，双击是个无地址栏窗口\n");
#endif
#if BL_STAGE >= 3
    printf("  blc 程序.java --javac 路径  指定 javac\n");
#endif
}

/* 出完动态库，把导出的函数名罗列出来，顺手生成一份 .h 给宿主用 */
static void bl_export_dll(const char *exe, const char *cfile) {
    FILE *h;
    char hdr[700];
    int nn = bl_fn_count();
    int i;

    (void)cfile;
    printf("这个库里能调的函数：");
    for (i = 0; i < nn; i++) printf("%s%s（%d 个参数）", i ? "、" : "", bl_fn_name(i), bl_fn_arity(i));
    printf("%s", nn ? "\n" : "（一个都没有，.bl 里没有顶层 func）\n");

    snprintf(hdr, sizeof(hdr), "%s.h", exe);
    h = bl_open(hdr, "wb");
    if (!h) return;
    fprintf(h, "/* B.L. 动态库的出口，blc 自动生成，别手改 */\n");
    fprintf(h, "#ifndef BL_LIB_H\n#define BL_LIB_H\n\n");
    fprintf(h, "const char *bl_lib_version(void);   /* 编译器版本，比如 \"1.9.0\" */\n");
    fprintf(h, "int bl_lib_count(void);             /* 库里函数的个数 */\n");
    fprintf(h, "const char *bl_lib_name(int i);     /* 第 i 个函数叫什么 */\n");
    fprintf(h, "int bl_lib_arity(int i);            /* 它最多几个参数 */\n");
    fprintf(h, "int bl_lib_need(int i);             /* 它最少几个参数（有默认值的可以少给） */\n");
    fprintf(h, "const char *bl_lib_error(void);     /* 上一次出错的原因，出错了才去看 */\n");
    fprintf(h, "int bl_lib_run(void);               /* 跑一遍 .bl 的顶层语句，0 成功，1 出错，2 已经跑过 */\n");
    fprintf(h, "char *bl_lib_call(const char *fn, int argc, const char *const *argv);\n");
    fprintf(h, "                                    /* 调函数：参数和返回值都是文本，出错回 0，用 bl_lib_free 放 */\n");
    fprintf(h, "void bl_lib_free(void *p);\n\n");
    fprintf(h, "#ifdef __cplusplus\nextern \"C\" {\n#endif\n");
    for (i = 0; i < nn; i++) {
        fprintf(h, "/* 能用文本调的函数：%s（%d 个参数，最少 %d 个） */\n",
                bl_fn_name(i), bl_fn_arity(i), bl_fn_need(i));
    }
    fprintf(h, "#ifdef __cplusplus\n}\n#endif\n");
    fprintf(h, "#endif\n");
    fclose(h);
    printf("顺手写了份头文件：%s\n", hdr);
}

int main(int argc, char **argv) {
    const char *src_path = NULL;
    const char *out_name = NULL;
    const char *cc = "gcc";
    const char *rt = NULL;
    char dir[512], base[512], cfile[600], exe[600];
    char *src;
    Tok *ts;
    int nt = 0;
    Node *prog;
    char *c;
    int only_c = 0;
    int bundle = 0;
    int qe = 0;   /* 目标是 QK 的 ring3 程序（.qe） */
    int lib = 0;  /* 目标是动态库（.so/.dll） */
    int arm64 = 0; /* --arch arm64：出 aarch64 的静态 ELF（给 Termux / 树莓派） */
    int lite = 0;  /* --lite：编掉窗口/数据库（无 X11 的服务器、只想给别的程序加载的 .so） */
    const char *javac = "javac";
    char self[1200];
    char rtroot[1200];
    char g_tmpdir[600];
    int i;

#ifdef _WIN32
    SetConsoleOutputCP(65001);
    {
        char **wv = utf8_argv(&argc);
        if (wv) argv = wv;
    }
#endif

    /* 先看自己是不是被打成应用了：尾巴里有尾标就直接跑，不进编译器流程 */
    if (!self_path(self, sizeof(self))) snprintf(self, sizeof(self), "%s", "blc.exe");
    {
        int apprc = pack_run_if_app(self, argc, argv);
        if (apprc >= 0) return apprc;
    }

    dir_of(self, rtroot, sizeof(rtroot));
    {
        char probe[1400];
        snprintf(probe, sizeof(probe), "%s\\runtime", rtroot);
        if (!exists(probe)) {
            /* blc.exe 被挪到别处时，退一步去 blc-src 旁边找 */
            snprintf(probe, sizeof(probe), "%s\\blc-src\\runtime", rtroot);
            if (exists(probe)) snprintf(rtroot, sizeof(rtroot), "%s\\blc-src", rtroot);
        }
    }

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "-v") == 0) {
            printf("blc %s（语言 %s）\n", BL_VERSION, BL_LANG_VERSION);
            return 0;
        } else if (strcmp(argv[i], "-c") == 0) {
            only_c = 1;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_name = argv[++i];
        } else if (strcmp(argv[i], "--cc") == 0 && i + 1 < argc) {
            cc = argv[++i];
        } else if (strcmp(argv[i], "--rt") == 0 && i + 1 < argc) {
            rt = argv[++i];
        } else if (strcmp(argv[i], "-qe") == 0 || strcmp(argv[i], "--qe") == 0) {
            qe = 1;
        } else if (strcmp(argv[i], "--lite") == 0 || strcmp(argv[i], "-lite") == 0) {
            lite = 1;
        } else if (strcmp(argv[i], "--arch") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "arm64") == 0 || strcmp(v, "aarch64") == 0) arm64 = 1;
            else if (strcmp(v, "x64") == 0 || strcmp(v, "x86_64") == 0 || strcmp(v, "auto") == 0) arm64 = 0;
            else {
                fprintf(stderr, "错误：--arch 只认 arm64（或 x64 表示本机）。\n");
                return 1;
            }
        } else if (strcmp(argv[i], "-so") == 0 || strcmp(argv[i], "--so") == 0 ||
                   strcmp(argv[i], "-lib") == 0 || strcmp(argv[i], "--lib") == 0) {
            lib = 1;
        } else if (strcmp(argv[i], "-b") == 0 || strcmp(argv[i], "--bundle") == 0) {
            bundle = 1;
        } else if (strcmp(argv[i], "--javac") == 0 && i + 1 < argc) {
            javac = argv[++i];
        } else if (argv[i][0] != '-') {
            src_path = argv[i];
        }
    }

    if (!src_path) {
        usage();
        return 1;
    }
    if (rt) snprintf(rtroot, sizeof(rtroot), "%s", rt);

    /* 不是 .bl 的，交给多语言入口：.c 直通 gcc，.py/.js/.java 打成启动器 */
    {
        char ext[16];
        if (lang_ext(src_path, ext, sizeof(ext)) && strcmp(ext, "bl") != 0) {
            char wbase[512];
            char wexe[600];
            base_of(src_path, wbase, sizeof(wbase));
            if (out_name) snprintf(wexe, sizeof(wexe), "%s", out_name);
            else
#ifdef _WIN32
                snprintf(wexe, sizeof(wexe), "%s.exe", wbase);
#else
                snprintf(wexe, sizeof(wexe), "%s", wbase);
#endif
            if (strcmp(cc, "gcc") == 0) {
                char found[600];
                if (find_cc(found, sizeof(found))) cc = xstrdup2(found);
            }
            return lang_build(cc, src_path, wexe, ext, self, rtroot, bundle, javac);
        }
    }

    src = read_file(src_path);
    if (!src) {
        fprintf(stderr, "打不开文件：%s\n", src_path);
        return 1;
    }

    ts = tokens(src, &nt);
    if (g_err) {
        fprintf(stderr, "错误：%s\n", g_msg);
        return 1;
    }
    prog = parse_program(ts, nt);
    if (g_err || !prog) {
        fprintf(stderr, "错误：%s\n", g_msg);
        return 1;
    }

    g_qe_mode = qe;   /* QE 目标：生成 C 里不带 windows.h，跑在 QK 上的程序用不上 */
    /* 输出名的后缀得在看生成之前就认出来，不然 codegen 不知道要写哪种出口 */
    if (out_name) {
        int ol = (int)strlen(out_name);
        if (ol > 3 && strcmp(out_name + ol - 3, ".qe") == 0) qe = 1;
        if (ol > 3 && strcmp(out_name + ol - 3, ".so") == 0) lib = 1;
        if (ol > 4 && strcmp(out_name + ol - 4, ".dll") == 0) lib = 1;
    }
#ifdef _WIN32
    if (arm64) {
        fprintf(stderr, "错误：Windows 版 blc 里没有 aarch64 交叉编译器，出不了 arm64 程序。\n"
                        "      用 Linux 版 blc（它带 aarch64-linux-gnu-gcc）。\n");
        return 1;
    }
#else
    if (arm64 && strcmp(cc, "gcc") == 0) cc = "aarch64-linux-gnu-gcc";
#endif
    if (lib && qe) {
        fprintf(stderr, "错误：--so 和 --qe 不能同时用，一个是宿主库，一个是 QK 程序。\n");
        return 1;
    }
    g_qe_mode = qe;
    g_lib_mode = lib;
    c = blc_gen(prog);
    if (g_err || !c) {
        fprintf(stderr, "错误：%s\n", g_msg[0] ? g_msg : "生成失败");
        return 1;
    }

    dir_of(src_path, dir, sizeof(dir));
    base_of(src_path, base, sizeof(base));
    {
        const char *bv = strrchr(base, '\\');
        const char *bv2 = strrchr(base, '/');
        if (bv2 && (!bv || bv2 > bv)) bv = bv2;
        bv = bv ? bv + 1 : base;
        if (only_c) {
            snprintf(cfile, sizeof(cfile), "%s.c", base);
        } else {
            char td[600];
#ifdef _WIN32
            snprintf(td, sizeof(td), "%s\\blc_t%d",
                     getenv("TEMP") ? getenv("TEMP") : ".", (int)GetCurrentProcessId());
            CreateDirectoryA(td, NULL);
            snprintf(cfile, sizeof(cfile), "%s\\bl_prog.c", td);   /* 1.4.0: 临时文件名固定 ASCII，避开 gcc 读中文路径 */
#else
            snprintf(td, sizeof(td), "%s/blc_t%d",
                     getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
            mkdir(td, 0700);
            snprintf(cfile, sizeof(cfile), "%s/bl_prog.c", td);
#endif
            snprintf(g_tmpdir, sizeof(g_tmpdir), "%s", td);
        }
    }

    {
        FILE *f = bl_open(cfile, "wb");
        if (!f) {
            fprintf(stderr, "写不了文件：%s\n", cfile);
            return 1;
        }
        fwrite(c, 1, strlen(c), f);
        fclose(f);
    }
    printf("生成了 C 源码：%s\n", cfile);

    if (only_c) return 0;

    /* 可执行文件名 */
    if (out_name) {
        snprintf(exe, sizeof(exe), "%s", out_name);
    } else {
#ifdef _WIN32
        snprintf(exe, sizeof(exe), "%s.exe", base);
#else
        snprintf(exe, sizeof(exe), "%s", base);
#endif
    }

    /* 输出名以 .qe 结尾，等价于 --qe：编 QK 的 ring3 程序 */
    {
        int len = (int)strlen(exe);
        if (len > 3 && strcmp(exe + len - 3, ".qe") == 0) qe = 1;
    }
    /* 输出名以 .so / .dll 结尾，等价于 --so：出动态库 */
    {
        int len = (int)strlen(exe);
        if (len > 3 && strcmp(exe + len - 3, ".so") == 0) lib = 1;
        if (len > 4 && strcmp(exe + len - 4, ".dll") == 0) lib = 1;
    }

    {
        char rtdir[512];
        char cmd[3000];
        char ccq[600];
        int rl;

        if (strcmp(cc, "gcc") == 0) {
            char found[600];
            if (find_cc(found, sizeof(found))) cc = xstrdup2(found);
        }
        if (!rt) rt = getenv("BL_RT") && getenv("BL_RT")[0] ? getenv("BL_RT") : NULL;
        if (rt) snprintf(rtdir, sizeof(rtdir), "%s", rt);
        else dir_of(argv[0], rtdir, sizeof(rtdir));
        /* 去掉末尾的斜杠，不然会把后面的引号转义掉 */
        rl = (int)strlen(rtdir);
        while (rl > 1 && (rtdir[rl - 1] == '\\' || rtdir[rl - 1] == '/')) {
            rtdir[rl - 1] = 0;
            rl--;
        }
        /* blrt.c 不在 blc.exe 旁边（比如 blc.exe 被复制到项目根目录），
           就退一步去 blc-src 里找 */
        if (!rt) {
            char t[700];
            snprintf(t, sizeof(t), "%s/blrt.c", rtdir);
            if (!exists(t) && rl > 0) {
                char t2[800];
                snprintf(t2, sizeof(t2), "%s/blc-src/blrt.c", rtdir);
                if (exists(t2)) {
                    char t3[520];
                    snprintf(t3, sizeof(t3), "%s/blc-src", rtdir);
                    snprintf(rtdir, sizeof(rtdir), "%.*s", (int)sizeof(rtdir) - 1, t3);
                }
            }
        }
        /* 装到系统里的情况：exe 旁边和 blc-src 里都没有运行时，
           再按「安装目录」找一遍（Flatpak 是 /app，日常装是 /usr 或 /usr/local） */
        {
            char t[700];
            snprintf(t, sizeof(t), "%s/blrt.c", rtdir);
            if (!exists(t)) {
                static const char *dirs[] = {
                    "/usr/share/blc", "/usr/local/share/blc",
                    "/app/share/blc", "/opt/blc", NULL
                };
                int k;
                for (k = 0; dirs[k]; k++) {
                    char tc[700];
                    snprintf(tc, sizeof(tc), "%s/blrt.c", dirs[k]);
                    if (exists(tc)) {
                        snprintf(rtdir, sizeof(rtdir), "%s", dirs[k]);
                        break;
                    }
                }
            }
        }

        /* 路径里有空格才加引号；开头那个 token 千万别加引号，
           不然 cmd 会把整条命令的引号对全打乱 */
        if (strchr(cc, ' ') || strchr(cc, '\t')) {
            snprintf(ccq, sizeof(ccq), "\"%s\"", cc);
        } else {
            snprintf(ccq, sizeof(ccq), "%s", cc);
        }
        if (qe) {
            /* .qe 是 QK 的 ring3 程序：ELF64 静态、入口 0x1000000、只靠 int 0x80。
             * 所以这里既不用宿主 libc，也不链接 blrt.c，换 qk/ 下那套运行时。 */
#ifdef _WIN32
            fprintf(stderr, "错误：.qe 要用 ELF64 链接器，Windows 的 MinGW 只能出 PE。\n"
                            "      两种办法：blc 程序.bl -c 出 C 源码，拿到 QK 源码树里链；\n"
                            "      或者用 Linux 版 blc 直接出 .qe。\n");
            return 1;
#else
            char qdir[700];
            snprintf(qdir, sizeof(qdir), "%s/qk", rtdir);
            if (!exists(qdir)) {
                char t[800];
                snprintf(t, sizeof(t), "%s/blc-src/qk", rtdir);
                if (exists(t)) snprintf(qdir, sizeof(qdir), "%s", t);
            }
            {
                char probe[900];
                snprintf(probe, sizeof(probe), "%s/blrt_qk.c", qdir);
                if (!exists(probe)) {
                    fprintf(stderr, "找不到 QE 运行时：%s/blrt_qk.c\n"
                                    "把 blc 包里的 qk/ 目录放到 blc 旁边（或 blc-src/ 里）\n", qdir);
                    return 1;
                }
            }
            snprintf(cmd, sizeof(cmd),
                     "%s -std=c99 -Os -ffreestanding -fno-pie -fno-pic -mno-red-zone "
                     "-fno-stack-protector -nostdlib -ffunction-sections -fdata-sections "
                     "-I\"%s\" \"%s\" \"%s/crt0.S\" "
                     "\"%s/qklib.c\" \"%s/blrt_qk.c\" -T \"%s/usr.ld\" -static "
                     "-Wl,--gc-sections -z max-page-size=0x1000 -Wl,--build-id=none -o \"%s\"",
                     ccq, qdir, cfile, qdir, qdir, qdir, qdir, exe);
#endif
        } else if (lib && lite) {
        snprintf(cmd, sizeof(cmd),
#ifdef _WIN32
                 "%s -std=c99 -O0 -shared -DBL_NO_GUI -DBL_NO_DB -I\"%s\" \"%s\" \"%s/blrt.c\" -o \"%s\" -lwinhttp -lws2_32 -static-libgcc",
                 ccq, rtdir, cfile, rtdir, exe);
#else
                 "%s -std=c99 -O0 -fPIC -shared -DBL_NO_GUI -DBL_NO_DB -I\"%s\" \"%s\" \"%s/blrt.c\" -o \"%s\" -lm -lpthread -ldl",
                 ccq, rtdir, cfile, rtdir, exe);
#endif
        } else if (lib && arm64) {
#ifdef _WIN32
        fprintf(stderr, "错误：arm64 的 .so 要在 Linux 上编（Windows 版只能出 PE）。\n");
        return 1;
#else
        snprintf(cmd, sizeof(cmd),
                 "%s -std=c99 -O0 -fPIC -shared -DBL_NO_GUI -DBL_NO_DB -I\"%s\" \"%s\" \"%s/blrt.c\" -o \"%s\" -lm -lpthread -ldl",
                 ccq, rtdir, cfile, rtdir, exe);
#endif
        } else if (lib) {
        /* 动态库：PIC + -shared，符号靠生成 C 里的 BL_EXPORT 导出去 */
        snprintf(cmd, sizeof(cmd),
#ifdef _WIN32
                 "%s -std=c99 -O0 -shared -I\"%s\" -I\"%s/third_party/sqlite\" \"%s\" \"%s/blrt.c\" \"%s/third_party/sqlite/libsqlite3.a\" -o \"%s\" -lwinhttp -lws2_32 -luser32 -lgdi32 -lcomctl32 -static-libgcc",
                 ccq, rtdir, rtdir, cfile, rtdir, rtdir, exe);
#else
                 "%s -std=c99 -O0 -fPIC -shared -I\"%s\" -I\"%s/third_party/sqlite\" -I/usr/include/freetype2 \"%s\" \"%s/blrt.c\" -o \"%s\" -lsqlite3 -lm -lpthread -ldl -lX11 -lXft",
                 ccq, rtdir, rtdir, cfile, rtdir, exe);
#endif
        } else if (arm64) {
        /* aarch64：没有 X11 头、没有 aarch64 的 sqlite3，窗口/数据库那一套编掉，静态链接 */
        snprintf(cmd, sizeof(cmd),
                 "%s -std=c99 -O0 -DBL_NO_GUI -DBL_NO_DB -I\"%s\" \"%s\" \"%s/blrt.c\" -o \"%s\" -static -lm -lpthread -ldl",
                 ccq, rtdir, cfile, rtdir, exe);
        } else if (lite) {
        snprintf(cmd, sizeof(cmd),
#ifdef _WIN32
                 "%s -std=c99 -O0 -DBL_NO_GUI -DBL_NO_DB -I\"%s\" \"%s\" \"%s/blrt.c\" -o \"%s\" -lwinhttp -lws2_32 -static-libgcc",
                 ccq, rtdir, cfile, rtdir, exe);
#else
                 "%s -std=c99 -O0 -DBL_NO_GUI -DBL_NO_DB -I\"%s\" \"%s\" \"%s/blrt.c\" -o \"%s\" -lm -lpthread -ldl",
                 ccq, rtdir, cfile, rtdir, exe);
#endif
        } else {
        snprintf(cmd, sizeof(cmd),
#ifdef _WIN32
                 "%s -std=c99 -O0 -I\"%s\" -I\"%s/third_party/sqlite\" \"%s\" \"%s/blrt.c\" \"%s/third_party/sqlite/libsqlite3.a\" -o \"%s\" -lwinhttp -lws2_32 -luser32 -lgdi32 -lcomctl32",
                 ccq, rtdir, rtdir, cfile, rtdir, rtdir, exe);
#else
                 "%s -std=c99 -O0 -I\"%s\" -I\"%s/third_party/sqlite\" -I/usr/include/freetype2 \"%s\" \"%s/blrt.c\" -o \"%s\" -lsqlite3 -lm -lpthread -ldl -lX11 -lXft",
                 ccq, rtdir, rtdir, cfile, rtdir, exe);
#endif
        }

        bl_mkdirs_for(exe);      /* -o 指到还没建的目录里，先把目录补出来 */

        if (bl_system(cmd) != 0) {
            fprintf(stderr, "gcc 编译失败了，上面是它的报错\n");
            return 1;
        }
    }

    if (lite) printf("这是瘦版：窗口、三维、SQLite 都没带（调到会报 BL_NO_GUI / BL_NO_DB）\n");
    if (lib) bl_export_dll(exe, cfile);
    printf("编好了：%s\n", exe);
    if (lib) {
        printf("这是动态库：宿主用 bl_lib_version / bl_lib_count / bl_lib_name / bl_lib_call 这几个出口调\n");
    }
    if (arm64 && !lib) {
        printf("这是 aarch64 的静态程序：拷到 Termux / 树莓派 / 手机上 ./名字 就能跑（窗口、数据库这一版没带）\n");
    }
    if (qe) {
        printf("这是 QK 的 ring3 程序：放进 QFS 盘（tools/mkfs_qfs.py）或者控制台 run 名字.qe 就能跑\n");
    }
    if (g_tmpdir[0]) {
            remove(cfile);
#ifdef _WIN32
            RemoveDirectoryA(g_tmpdir);
#else
            rmdir(g_tmpdir);
#endif
        }
    return 0;
}






