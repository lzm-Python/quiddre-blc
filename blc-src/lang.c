/* 多语言入口（0.6.0 起）
 * .c            直接交给 gcc，真编译
 * .py           把 CPython 整套运行时打进 exe（0.6.0）
 * .js           把 QuickJS 链进 exe 本体，源码追加在尾部（0.7.0）
 * .java         javac 编 class，再打成 exe（0.8.0）
 */

#include "bl.h"
#include "pack.h"

#ifdef _WIN32
#include <windows.h>
#define BL_PID ((unsigned long)GetCurrentProcessId())
#define BL_RM_DIR(p) RemoveDirectoryA(p)
#else
#include <unistd.h>
#include <sys/stat.h>
#define BL_PID ((unsigned long)getpid())
#define BL_RM_DIR(p) rmdir(p)
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ITEM 4096

static char *read_all(const char *path) {
    FILE *f = bl_fopen(path, "rb");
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

static int has_file(const char *p) {
    FILE *f = bl_fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void write_tmp(const char *path, const char *data, long n) {
    FILE *f = bl_fopen(path, "wb");
    if (!f) return;
    fwrite(data, 1, (size_t)n, f);
    fclose(f);
}

static void join(char *out, size_t cap, const char *a, const char *b) {
#ifdef _WIN32
    if (b && b[0]) snprintf(out, cap, "%s\\%s", a, b);
    else snprintf(out, cap, "%s", a);
#else
    if (b && b[0]) snprintf(out, cap, "%s/%s", a, b);
    else snprintf(out, cap, "%s", a);
#endif
}

static void mkdir1(const char *p) {
#ifdef _WIN32
    { wchar_t w[1024]; if (MultiByteToWideChar(CP_UTF8, 0, p, -1, w, 1023) > 0) CreateDirectoryW(w, NULL); }
#else
    (void)p;
#endif
}

static int copy_tree_collect(const char *dir, const char *prefix,
                             char **names, char **paths, int *n, int max) {
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h;
    char pat[1200];
    snprintf(pat, sizeof(pat), "%s\\*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        char full[1200], nm[400];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (fd.cFileName[0] == '.') continue;
            snprintf(full, sizeof(full), "%s\\%s", dir, fd.cFileName);
            snprintf(nm, sizeof(nm), "%s%s/", prefix, fd.cFileName);
            copy_tree_collect(full, nm, names, paths, n, max);
        } else {
            snprintf(full, sizeof(full), "%s\\%s", dir, fd.cFileName);
            snprintf(nm, sizeof(nm), "%s%s", prefix, fd.cFileName);
            if (*n < max) {
                names[*n] = xstrdup2(nm);
                paths[*n] = xstrdup2(full);
                (*n)++;
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 1;
#else
    (void)dir; (void)prefix; (void)names; (void)paths; (void)n; (void)max;
    return 0;
#endif
}

static void list_free(char **a, int n) {
    int i;
    for (i = 0; i < n; i++) free(a[i]);
}

static void quote_cc(const char *cc, char *out, int cap) {
    if (strchr(cc, ' ') || strchr(cc, '\t')) snprintf(out, (size_t)cap, "\"%s\"", cc);
    else snprintf(out, (size_t)cap, "%s", cc);
}

/* ---------------- .c ---------------- */

static int lang_c(const char *cc, const char *src, const char *exe) {
    char cmd[3000], ccq[600];
    quote_cc(cc, ccq, sizeof(ccq));
    snprintf(cmd, sizeof(cmd), "%s -std=c99 -O2 -static \"%s\" -o \"%s\"", ccq, src, exe);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "gcc 编译失败了，上面是它的报错\n");
        return 1;
    }
    printf("编好了：%s\n", exe);
    return 0;
}

/* ---------------- .cpp / .cc / .cxx：交给 g++ ---------------- */

/* 从 gcc 的路径推出 g++，推不出来就让系统 PATH 找 */
static void cxx_from_cc(const char *cc, char *out, int cap) {
    const char *p;
    char tail[600];
    if (!cc || !cc[0]) {
        snprintf(out, (size_t)cap, "%s", "g++");
        return;
    }
    snprintf(out, (size_t)cap, "%s", cc);
    p = strstr(out, "gcc");
    if (!p) {
        snprintf(out, (size_t)cap, "%s", "g++");
        return;
    }
    snprintf(tail, sizeof(tail), "%s", p + 3);
    out[p - out] = 0;
    snprintf(out + strlen(out), (size_t)cap - strlen(out), "g++%s", tail);
    if (!has_file(out)) snprintf(out, (size_t)cap, "%s", "g++");
}

static int lang_cpp(const char *cc, const char *src, const char *exe, const char *std_) {
    char cmd[3000], cq[700];
    char outq[700];
    cxx_from_cc(cc, cq, sizeof(cq));
    {
        char quoted[700];
        quote_cc(cq, quoted, sizeof(quoted));
        snprintf(cq, sizeof(cq), "%s", quoted);
    }
    quote_cc(exe, outq, sizeof(outq));
    snprintf(cmd, sizeof(cmd), "%s -std=%s -O2 -static \"%s\" -o %s", cq, std_, src, outq);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "g++ 编译失败了，上面是它的报错（要么代码有错，要么本机没装 g++）\n");
        return 1;
    }
    printf("编好了：%s\n", exe);
    printf("  → C++ 走 g++ 静态链接，libstdc++ 全塞进 exe，别人机器不装 MinGW 也能跑\n");
    return 0;
}

/* ---------------- .py：CPython 打进去 ---------------- */

#ifndef _WIN32
static int lang_py_linux(const char *src, const char *exe, const char *rtroot);
#endif

#ifdef _WIN32
static int lang_py(const char *self, const char *src, const char *exe, const char *rtroot) {
    char pyexe[1200], pyapp[1200], mainpy[1200];
    char *names[MAX_ITEM], *paths[MAX_ITEM];
    int n = 0, rc, i;
    char *code;
    static const char *need[] = {
        "python.exe", "python.exe",
        "python313.dll", "python313.dll",
        "python313.zip", "python313.zip",
        "vcruntime140.dll", "vcruntime140.dll",
        "vcruntime140_1.dll", "vcruntime140_1.dll",
        "python313._pth", "python313._pth"
    };

    join(pyapp, sizeof(pyapp), rtroot, "runtime\\py3139");
    join(pyexe, sizeof(pyexe), pyapp, "python.exe");
    if (!has_file(pyexe)) {
        fprintf(stderr, "缺 CPython 运行时：%s\n", pyapp);
        fprintf(stderr, "发行包里应该有 runtime\\py3139 这个目录，少了就重下一份\n");
        return 1;
    }

    for (i = 0; i < 6; i++) {
        char full[1200];
        join(full, sizeof(full), pyapp, need[i * 2]);
        if (!has_file(full)) {
            fprintf(stderr, "运行时缺文件：%s\n", full);
            return 1;
        }
        names[n] = xstrdup2(need[i * 2]);
        paths[n] = xstrdup2(full);
        n++;
    }

    code = read_all(src);
    if (!code) {
        fprintf(stderr, "打不开：%s\n", src);
        return 1;
    }
    bl_mkdirs_for(exe);
    snprintf(mainpy, sizeof(mainpy), "%s.main.py", exe);
    write_tmp(mainpy, code, (long)strlen(code));
    names[n] = xstrdup2("main.py");
    paths[n] = xstrdup2(mainpy);
    n++;

    rc = pack_build(self, exe, PK_PY, (const char **)names, (const char **)paths, n);

    list_free(names, n);
    list_free(paths, n);
    free(code);
    bl_remove(mainpy);
    if (rc == 0) printf("  → 这个 exe 里带着 CPython 3.13，别人机器上不装 Python 也能跑\n");
    return rc;
}
#else
static int lang_py(const char *self, const char *src, const char *exe, const char *rtroot) {
    (void)self;
    return lang_py_linux(src, exe, rtroot);
}
#endif

/* ---------------- .js：QuickJS 就在 exe 里 ---------------- */

static int lang_js(const char *self, const char *src, const char *exe) {
    char mainjs[1200];
    char *names[2], *paths[2];
    char *code;
    int rc;

    code = read_all(src);
    if (!code) {
        fprintf(stderr, "打不开：%s\n", src);
        return 1;
    }
    bl_mkdirs_for(exe);
    snprintf(mainjs, sizeof(mainjs), "%s.main.js", exe);
    write_tmp(mainjs, code, (long)strlen(code));

    names[0] = xstrdup2("main.js");
    paths[0] = xstrdup2(mainjs);
    rc = pack_build(self, exe, PK_JS, (const char **)names, (const char **)paths, 1);

    list_free(names, 1);
    list_free(paths, 1);
    free(code);
    bl_remove(mainjs);
    if (rc == 0) printf("  → QuickJS 引擎链在 exe 里，不装 Node.js 也能跑\n");
    return rc;
}


#ifndef _WIN32
/* ---------------- .py（Linux）：静态 libpython + stdlib 压缩包 ----------------
 * 思路：先把 blpystub.c 用静态 libpython 编成空壳，再把 main.py 和 py<ver>.zip
 * 追加到壳尾巴上（跟 Windows 那条路同一套 BL 尾表）。跑的时候壳自己解包、
 * Py_SetPath 指到解出来的 zip，目标机器不装 Python 也能跑。 */

#include <dirent.h>
#include <sys/stat.h>

static int is_dir(const char *p) {
    DIR *d = opendir(p);
    if (!d) return 0;
    closedir(d);
    return 1;
}

/* 找一个带静态库的 CPython：返回 include 目录、.a 路径、版本标记（如 310） */
static int find_python(char *inc, size_t inccap, char *lib, size_t libcap,
                       char *tag, size_t tagcap, int *minor) {
    int v;
    for (v = 14; v >= 8; v--) {
        char a[300], b[400], c[400];
        snprintf(a, sizeof(a), "/usr/include/python3.%d", v);
        if (!is_dir(a)) continue;
        snprintf(b, sizeof(b), "/usr/lib/python3.%d/config-3.%d-x86_64-linux-gnu/libpython3.%d.a", v, v, v);
        snprintf(c, sizeof(c), "/usr/lib/x86_64-linux-gnu/libpython3.%d.a", v);
        if (has_file(b)) snprintf(lib, libcap, "%s", b);
        else if (has_file(c)) snprintf(lib, libcap, "%s", c);
        else continue;
        snprintf(inc, inccap, "%s", a);
        snprintf(tag, tagcap, "3%d", v);   /* zip 名用这个：py310.zip */
        if (minor) *minor = v;
        return 1;
    }
    return 0;
}

static int lang_py_linux(const char *src, const char *exe, const char *rtroot) {
    char inc[300], lib[400], tag[16], stub[1200], tmpstub[1300], zipf[1300];
    char cmd[3000];
    char *names[2], *paths[2];
    int minor = 0, rc;

    if (!find_python(inc, sizeof(inc), lib, sizeof(lib), tag, sizeof(tag), &minor)) {
        fprintf(stderr, "本机找不到 CPython 的静态库和头文件，编不了 .py\n");
        fprintf(stderr, "装一下：sudo apt install python3-dev\n");
        return 1;
    }

    join(stub, sizeof(stub), rtroot, "blpystub.c");
    if (!has_file(stub)) {
        fprintf(stderr, "缺启动器源码：%s\n", stub);
        fprintf(stderr, "发行包里应该有 blpystub.c，少了就重下一份\n");
        return 1;
    }
    join(zipf, sizeof(zipf), rtroot, "runtime/py");
    {
        size_t l = strlen(zipf);
        snprintf(zipf + l, sizeof(zipf) - l, "%s.zip", tag);
    }
    if (!has_file(zipf)) {
        fprintf(stderr, "缺 Python 标准库包：%s\n", zipf);
        fprintf(stderr, "发行包里有 runtime/py%s.zip，自己编的话按 BUILDING-Linux.md 里的命令打一个\n", tag);
        return 1;
    }

    snprintf(tmpstub, sizeof(tmpstub), "%s.blpystub", exe);
    bl_mkdirs_for(tmpstub);
    snprintf(cmd, sizeof(cmd),
             "gcc -O2 -I\"%s\" \"%s\" \"%s\" -lm -ldl -lpthread -lutil -lz -lexpat -o \"%s\"",
             inc, stub, lib, tmpstub);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "启动器编译失败了，上面是 gcc 的报错\n");
        fprintf(stderr, "多半是本机缺静态库：sudo apt install python3-dev zlib1g-dev libexpat1-dev\n");
        return 1;
    }

    names[0] = xstrdup2("main.py");
    paths[0] = xstrdup2(src);
    names[1] = xstrdup2("py.zip");
    paths[1] = xstrdup2(zipf);
    rc = pack_build(tmpstub, exe, PK_PY, (const char **)names, (const char **)paths, 2);
    list_free(names, 2);
    list_free(paths, 2);
    bl_remove(tmpstub);

    if (rc == 0)
        printf("  → 这个程序里带着 CPython 3.%d 和整套标准库，别人机器上不装 Python 也能跑\n", minor);
    return rc;
}
#endif

/* ---------------- .java ---------------- */

static void base_of(const char *path, char *out, int cap) {
    const char *dot = strrchr(path, '.');
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    int n;
    if (!dot || (s && dot < s)) {
        snprintf(out, (size_t)cap, "%s", s ? s + 1 : path);
        return;
    }
    n = (int)(dot - (s ? s + 1 : path));
    if (n >= cap) n = cap - 1;
    memcpy(out, s ? s + 1 : path, (size_t)n);
    out[n] = 0;
}

static int lang_java(const char *self, const char *src, const char *exe,
                     const char *rtroot, int bundle, const char *javac) {
    char tmp[1200], classes[1300], cmd[3000];
    char cls[400];
    char *names[MAX_ITEM], *paths[MAX_ITEM];
    int n = 0, rc, i;

    base_of(src, cls, sizeof(cls));

    snprintf(tmp, sizeof(tmp), "%s\\bl_java_%lu", getenv("TEMP") ? getenv("TEMP") : ".", BL_PID);
    mkdir1(tmp);
    join(classes, sizeof(classes), tmp, "classes");
    mkdir1(classes);

    {
        char jq[600];
        quote_cc(javac, jq, sizeof(jq));
        snprintf(cmd, sizeof(cmd), "%s -encoding UTF-8 -d \"%s\" \"%s\"", jq, classes, src);
        if (bl_system(cmd) != 0) {
            fprintf(stderr, "javac 编译失败了，上面是它的报错（要么代码有错，要么本机没装 JDK）\n");
            return 1;
        }
    }

    copy_tree_collect(classes, "classes/", names, paths, &n, MAX_ITEM);

    if (bundle) {
        char jre[1200], javaexe[1300];
        join(jre, sizeof(jre), rtroot, "runtime\\jre21");
        join(javaexe, sizeof(javaexe), jre, "bin\\java.exe");
        if (!has_file(javaexe)) {
            fprintf(stderr, "缺 JRE 运行时：%s\n", jre);
            fprintf(stderr, "打 -b 需要在发行包的 runtime\\jre21 目录，缺了就去下完整版\n");
            return 1;
        }
        copy_tree_collect(jre, "", names, paths, &n, MAX_ITEM);
    }

    /* 主类名塞成一项，跑的时候按它启动 */
    {
        char mainf[1200];
        snprintf(mainf, sizeof(mainf), "%s\\_mainclass.txt", tmp);
        write_tmp(mainf, cls, (long)strlen(cls));
        names[n] = xstrdup2("_mainclass");
        paths[n] = xstrdup2(mainf);
        n++;
    }

    rc = pack_build(self, exe, bundle ? PK_JAVA_BUNDLE : PK_JAVA_SYS,
                    (const char **)names, (const char **)paths, n);

    for (i = 0; i < n; i++) {
        free(names[i]);
        free(paths[i]);
    }
    /* 清掉临时目录 */
    {
        char c[1400];
        snprintf(c, sizeof(c), "cmd /c rmdir /s /q \"%s\" >nul 2>nul", tmp);
        bl_system(c);
    }
    if (rc == 0) {
        if (bundle) printf("  → JRE 也打进 exe 了，别人机器上不装 JDK 也能跑（第一次启动要解包，慢几秒）\n");
        else printf("  → 打出来的 exe 跑的时候要本机有 JDK 11+；想连 JRE 一起打，加 -b\n");
    }
    return rc;
}

/* ---------------- 0.10.0：外挂编译器族 ----------------
 * 这一批不做“自带运行时”，纯粹是找工具、拼参数、看产物，
 * 因为 rustc/gfortran/nasm/dotnet/go 都能自己吐一个静态 exe。
 */

/* 找工具：先看给定候选路径，再让系统在 PATH 里搜 */
static int find_tool(const char *name, const char *const *cands, char *out, int cap) {
#ifdef _WIN32
    int i;
    char buf[1200];
    if (cands) {
        for (i = 0; cands[i]; i++) {
            if (has_file(cands[i])) {
                snprintf(out, (size_t)cap, "%s", cands[i]);
                return 1;
            }
        }
    }
    if (SearchPathA(NULL, name, NULL, (DWORD)sizeof(buf), buf, NULL)) {
        snprintf(out, (size_t)cap, "%s", buf);
        return 1;
    }
    return 0;
#else
    (void)cands;
    snprintf(out, (size_t)cap, "%s", name);
    return 1;
#endif
}

/* 从 gcc 的路径推出同目录下的另一个工具，gfortran、nasm 都这么找 */
static int sibling_of(const char *cc, const char *tool, char *out, int cap) {
    char buf[900];
    char *p;
    size_t keep;
    if (!cc || !cc[0]) return 0;
    snprintf(buf, sizeof(buf), "%s", cc);
    p = strrchr(buf, '\\');
    if (!p) p = strrchr(buf, '/');
    if (!p) return 0;
    keep = (size_t)(p - buf) + 1;
    if (keep + strlen(tool) + 6 >= sizeof(buf)) return 0;
    snprintf(buf + keep, sizeof(buf) - keep, "%s.exe", tool);
    if (!has_file(buf)) return 0;
    snprintf(out, (size_t)cap, "%s", buf);
    return 1;
}

/* ---------------- .rs：交给 rustc ---------------- */

static int lang_rust(const char *src, const char *exe) {
    char rustc[900], cmd[3000], q[900];
    char c1[900];
    const char *up = getenv("USERPROFILE");
    const char *cands[4];
    int k = 0;

    if (up && up[0]) {
        snprintf(c1, sizeof(c1), "%s\\.cargo\\bin\\rustc.exe", up);
        cands[k++] = c1;
    }
    cands[k++] = "D:\\QuiddreOS-build\\cargo\\bin\\rustc.exe";
    cands[k] = NULL;

    if (!find_tool("rustc", cands, rustc, sizeof(rustc))) {
        fprintf(stderr, "找不到 rustc。装一个：winget install Rustlang.Rustup，或者去 https://rustup.rs\n");
        return 1;
    }
    quote_cc(rustc, q, sizeof(q));
    snprintf(cmd, sizeof(cmd), "%s -O --edition 2021 -o \"%s\" \"%s\"", q, exe, src);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "rustc 编译失败了，上面是它的报错\n");
        return 1;
    }
    printf("编好了：%s\n", exe);
    printf("  → Rust 产物把运行库全并进 exe，拷到别的 Windows 上直接跑\n");
    return 0;
}

/* ---------------- .f90 等：交给 gfortran ---------------- */

static int lang_fortran(const char *cc, const char *src, const char *exe) {
    char gfort[900], cmd[3000], q[900];
    const char *cands[3];

    cands[0] = "C:\\mingw64\\mingw64\\bin\\gfortran.exe";
    cands[1] = "C:\\msys64\\mingw64\\bin\\gfortran.exe";
    cands[2] = NULL;
    if (!sibling_of(cc, "gfortran", gfort, sizeof(gfort)) &&
        !find_tool("gfortran", cands, gfort, sizeof(gfort))) {
        fprintf(stderr, "找不到 gfortran。MinGW 装全套就带它，或者 winget install BrechtSanders.WinLibs.POSIX.UCRT\n");
        return 1;
    }
    quote_cc(gfort, q, sizeof(q));
    snprintf(cmd, sizeof(cmd), "%s -O2 -static -o \"%s\" \"%s\"", q, exe, src);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "gfortran 编译失败了，上面是它的报错\n");
        return 1;
    }
    printf("编好了：%s\n", exe);
    printf("  → gfortran -static，Fortran 运行库塞进 exe，别人不装 MinGW 也能跑\n");
    return 0;
}

/* ---------------- .asm：nasm 出 .o，再用 gcc 链成 exe ---------------- */

static int lang_asm(const char *cc, const char *src, const char *exe) {
    char nasm[900], nq[900], gq[900], obj[800], td[700], cmd[3000];

    if (!sibling_of(cc, "nasm", nasm, sizeof(nasm)) &&
        !find_tool("nasm", NULL, nasm, sizeof(nasm))) {
        fprintf(stderr, "找不到 nasm。装一个：winget install NASM.NASM\n");
        return 1;
    }
    snprintf(td, sizeof(td), "%s\\bl_asm_%lu",
             getenv("TEMP") ? getenv("TEMP") : ".", BL_PID);
    mkdir1(td);
    snprintf(obj, sizeof(obj), "%s\\prog.o", td);

    quote_cc(nasm, nq, sizeof(nq));
    snprintf(cmd, sizeof(cmd), "%s -f win64 \"%s\" -o \"%s\"", nq, src, obj);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "nasm 汇编失败了，上面是它的报错\n");
        bl_remove(obj);
        BL_RM_DIR(td);
        return 1;
    }
    quote_cc(cc, gq, sizeof(gq));
    snprintf(cmd, sizeof(cmd), "%s \"%s\" -o \"%s\" -static", gq, obj, exe);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "链接失败了，检查汇编里是不是写了 global main、调用约定对不对\n");
        bl_remove(obj);
        BL_RM_DIR(td);
        return 1;
    }
    bl_remove(obj);
    BL_RM_DIR(td);
    printf("编好了：%s\n", exe);
    printf("  → nasm 出 win64 目标文件，gcc 链接；入口按 main 找，printf 直接 extern 就行\n");
    return 0;
}

/* ---------------- .cs / .vb / .fs：交给 dotnet ----------------
 * 现场造一个最小工程，dotnet publish 成单文件（框架依赖版），
 * 产物 exe 一个文件，目标机要装 .NET 8 运行时。
 */

static int lang_dotnet(const char *src, const char *exe, const char *ext) {
    char dotnet[900], td[700], proj[800], sfile[800], outdir[800], outexe[800], cmd[3400];
    const char *lang;
    const char *cands[3];
    FILE *f;

    cands[0] = "C:\\Program Files\\dotnet\\dotnet.exe";
    cands[1] = "C:\\Program Files (x86)\\dotnet\\dotnet.exe";
    cands[2] = NULL;
    if (!find_tool("dotnet", cands, dotnet, sizeof(dotnet))) {
        fprintf(stderr, "找不到 dotnet。装 .NET 8 SDK：winget install Microsoft.DotNet.SDK.8\n");
        return 1;
    }

    if (strcmp(ext, "vb") == 0) lang = "vb";
    else if (strcmp(ext, "fs") == 0 || strcmp(ext, "fsx") == 0) lang = "fs";
    else lang = "cs";

    snprintf(td, sizeof(td), "%s\\bl_dotnet_%lu",
             getenv("TEMP") ? getenv("TEMP") : ".", BL_PID);
    mkdir1(td);
    snprintf(proj, sizeof(proj), "%s\\app.%sproj", td, lang);
    snprintf(sfile, sizeof(sfile), "%s\\Program.%s", td, lang);
    snprintf(outdir, sizeof(outdir), "%s\\out", td);

    /* 源文件改个名放进工程目录，编码照原样搬 */
    {
        char *code = read_all(src);
        if (!code) {
            fprintf(stderr, "打不开：%s\n", src);
            return 1;
        }
        write_tmp(sfile, code, (long)strlen(code));
        free(code);
    }

    f = bl_fopen(proj, "wb");
    if (!f) {
        fprintf(stderr, "写不了：%s\n", proj);
        return 1;
    }
    fprintf(f, "<Project Sdk=\"Microsoft.NET.Sdk\">\n  <PropertyGroup>\n");
    fprintf(f, "    <OutputType>Exe</OutputType>\n    <TargetFramework>net8.0</TargetFramework>\n");
    fprintf(f, "    <AssemblyName>blapp</AssemblyName>\n    <RootNamespace>blapp</RootNamespace>\n");
    fprintf(f, "    <ImplicitUsings>enable</ImplicitUsings>\n    <Nullable>disable</Nullable>\n");
    fprintf(f, "    <InvariantGlobalization>true</InvariantGlobalization>\n");
    fprintf(f, "    <SatelliteResourceLanguages>en</SatelliteResourceLanguages>\n");
    fprintf(f, "  </PropertyGroup>\n");
    if (strcmp(lang, "fs") == 0)
        fprintf(f, "  <ItemGroup>\n    <Compile Include=\"Program.fs\" />\n  </ItemGroup>\n");
    fprintf(f, "</Project>\n");
    fclose(f);

    {
        char pq[900], oq[900], dq[900];
        quote_cc(dotnet, dq, sizeof(dq));
        quote_cc(proj, pq, sizeof(pq));
        quote_cc(outdir, oq, sizeof(oq));
        snprintf(cmd, sizeof(cmd),
                 "set DOTNET_CLI_TELEMETRY_OPTOUT=1&& set DOTNET_NOLOGO=1&& %s publish %s "
                 "-c Release -r win-x64 --self-contained false -p:PublishSingleFile=true "
                 "-p:DebugType=none -v q --nologo -o %s",
                 dq, pq, oq);
    }
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "dotnet publish 失败了，上面是它的报错\n");
        {
            char c[900];
            snprintf(c, sizeof(c), "cmd /c rmdir /s /q \"%s\" >nul 2>nul", td);
            bl_system(c);
        }
        return 1;
    }

    snprintf(outexe, sizeof(outexe), "%s\\blapp.exe", outdir);
    if (!has_file(outexe)) {
        fprintf(stderr, "dotnet 没吐出 blapp.exe，去 %s 看看\n", outdir);
        return 1;
    }
#ifdef _WIN32
    if (!CopyFileA(outexe, exe, FALSE)) {
        fprintf(stderr, "拷不到 %s\n", exe);
        return 1;
    }
#else
    {
        char *code = read_all(outexe);
        if (code) { write_tmp(exe, code, (long)strlen(code)); free(code); }
    }
#endif
    {
        char c[900];
        snprintf(c, sizeof(c), "cmd /c rmdir /s /q \"%s\" >nul 2>nul", td);
        bl_system(c);
    }
    printf("编好了：%s\n", exe);
    printf("  → .NET 单文件产物，目标机要装 .NET 8 运行时（不是 SDK 也行）\n");
    return 0;
}

/* ---------------- .go：交给 go build ---------------- */

static int lang_go(const char *src, const char *exe) {
    char go[900], cmd[3200], q[900];
    const char *cands[4];

    cands[0] = "C:\\Go\\bin\\go.exe";
    cands[1] = "C:\\Program Files\\Go\\bin\\go.exe";
    cands[2] = "D:\\Go\\bin\\go.exe";
    cands[3] = NULL;
    if (!find_tool("go", cands, go, sizeof(go))) {
        fprintf(stderr, "找不到 go。装一个：winget install GoLang.Go\n");
        return 1;
    }
    quote_cc(go, q, sizeof(q));
    snprintf(cmd, sizeof(cmd), "%s build -ldflags \"-s -w\" -o \"%s\" \"%s\"", q, exe, src);
    if (bl_system(cmd) != 0) {
        fprintf(stderr, "go build 失败了，上面是它的报错\n");
        return 1;
    }
    printf("编好了：%s\n", exe);
    printf("  → Go 产物是单独一个静态 exe，Go 运行时都编进去了\n");
    return 0;
}

/* ---------------- .html：套一个 Web 外壳 ---------------- */

static int lang_html(const char *self, const char *src, const char *exe, const char *rtroot) {
    char stub[1200], stub2[1200];
    char *names[1], *paths[1];
    int rc;

    join(stub, sizeof(stub), rtroot, "blhtml.exe");
    if (!has_file(stub)) {
        join(stub2, sizeof(stub2), rtroot, "htmlstub.exe");
        if (has_file(stub2)) snprintf(stub, sizeof(stub), "%s", stub2);
        else {
            fprintf(stderr, "缺网页外壳：%s\n", stub);
            fprintf(stderr, "安装目录里应该有 blhtml.exe（GUI 版外壳），少了就重装一份\n");
            return 1;
        }
    }
    names[0] = xstrdup2("index.html");
    paths[0] = xstrdup2(src);
    rc = pack_build(stub, exe, PK_HTML, (const char **)names, (const char **)paths, 1);
    list_free(names, 1);
    list_free(paths, 1);
    if (rc == 0) {
        printf("  → 双击是一个没有地址栏的应用窗口，用系统自带的 Edge 内核渲染\n");
        printf("  → 网页内容全在 exe 里，不依赖外部文件；图片之类要用 data: 内嵌或外链\n");
    }
    return rc;
}

/* ---------------- 入口 ---------------- */

int lang_build(const char *cc, const char *src, const char *exe, const char *ext,
               const char *self, const char *rtroot, int bundle, const char *javac) {
    if (strcmp(ext, "c") == 0) return lang_c(cc, src, exe);
    if (strcmp(ext, "py") == 0) return lang_py(self, src, exe, rtroot);
#if BL_STAGE >= 2
    if (strcmp(ext, "js") == 0) return lang_js(self, src, exe);
#endif
#if BL_STAGE >= 3
    if (strcmp(ext, "java") == 0) return lang_java(self, src, exe, rtroot, bundle, javac);
#endif
#if BL_STAGE >= 4
    if (strcmp(ext, "cpp") == 0 || strcmp(ext, "cc") == 0 ||
        strcmp(ext, "cxx") == 0 || strcmp(ext, "c++") == 0)
        return lang_cpp(cc, src, exe, "c++17");
    if (strcmp(ext, "h") == 0 || strcmp(ext, "hpp") == 0 || strcmp(ext, "hxx") == 0) {
        fprintf(stderr, ".%s 是头文件，单独编不出 exe。\n", ext);
        fprintf(stderr, "把它的实现写在 .c / .cpp 里一起编，比如 blc 主程序.cpp\n");
        return 1;
    }
#endif
#if BL_STAGE >= 5
    if (strcmp(ext, "rs") == 0) return lang_rust(src, exe);
    if (strcmp(ext, "f90") == 0 || strcmp(ext, "f95") == 0 || strcmp(ext, "f03") == 0 ||
        strcmp(ext, "f08") == 0 || strcmp(ext, "f") == 0 || strcmp(ext, "for") == 0 ||
        strcmp(ext, "ftn") == 0)
        return lang_fortran(cc, src, exe);
    if (strcmp(ext, "asm") == 0) return lang_asm(cc, src, exe);
    if (strcmp(ext, "cs") == 0 || strcmp(ext, "vb") == 0 ||
        strcmp(ext, "fs") == 0 || strcmp(ext, "fsx") == 0)
        return lang_dotnet(src, exe, ext);
    if (strcmp(ext, "go") == 0) return lang_go(src, exe);
    if (strcmp(ext, "html") == 0 || strcmp(ext, "htm") == 0 || strcmp(ext, "xhtml") == 0)
        return lang_html(self, src, exe, rtroot);
#endif
    if (strcmp(ext, "js") == 0) {
        fprintf(stderr, "这个 blc 是 0.6.0 的，.js 要到 0.7.0 才支持\n");
        return 1;
    }
    if (strcmp(ext, "java") == 0) {
        fprintf(stderr, "这个 blc 还没到 0.8.0，.java 要到 0.8.0 才支持\n");
        return 1;
    }
    if (strcmp(ext, "cpp") == 0 || strcmp(ext, "cc") == 0 ||
        strcmp(ext, "cxx") == 0 || strcmp(ext, "c++") == 0) {
        fprintf(stderr, "这个 blc 还没到 0.9.0，C++ 要到 0.9.0 才支持\n");
        return 1;
    }
    if (strcmp(ext, "rs") == 0 || strcmp(ext, "go") == 0 || strcmp(ext, "cs") == 0 ||
        strcmp(ext, "vb") == 0 || strcmp(ext, "fs") == 0 || strcmp(ext, "asm") == 0 ||
        strcmp(ext, "f90") == 0 || strcmp(ext, "html") == 0) {
        fprintf(stderr, "这个 blc 还没到 0.10.0，.%s 要到 0.10.0 才支持\n", ext);
        return 1;
    }
    fprintf(stderr, "不认识的语言：.%s\n", ext);
    fprintf(stderr, "B.L. 编译器吃这些：.bl .c .cpp .py .js .java .rs .f90 .asm .cs .vb .fs .go .html\n");
    return 1;
}

int lang_ext(const char *src, char *out, int cap) {
    const char *dot = strrchr(src, '.');
    int i = 0;
    out[0] = 0;
    if (!dot) return 0;
    dot++;
    while (*dot && i < cap - 1) {
        char c = *dot++;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        out[i++] = c;
    }
    out[i] = 0;
    return out[0] != 0;
}

