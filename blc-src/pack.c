/* B.L. 自嵌入打包（0.6.0 起）
 * blc.exe 本身就是个能跑应用的壳：编译 .py/.js/.java 时，
 * 把 blc.exe 自己复制成目标文件，追加运行时文件，末尾写表 + 40 字节尾标。
 * 目标 exe 启动先看尾巴：有尾标就是应用，按类型跑；没有就是正常编译器。
 */

#include "pack.h"
#include "bl.h"

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef BL_STAGE
#define BL_STAGE 3
#endif

#define MAGIC     "BLAPP001"
#define FOOT_SIZE 48
#define NAME_LEN  96
#define ENT_SIZE  (NAME_LEN + 8 + 8)

static unsigned long fnv(const void *data, size_t n, unsigned long h) {
    const unsigned char *p = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619UL;
    }
    return h;
}

static unsigned long fsize(const char *path) {
    FILE *f = bl_fopen(path, "rb");
    long n;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fclose(f);
    return n > 0 ? (unsigned long)n : 0;
}

/* 建目录（多级），Windows 与 Linux 都走 bl_mkdir（UTF-8 路径）
   注意：参数当目录用，末尾就是目录名 */
static void mkdirs(const char *path) {
    char buf[1400];
    size_t i, n = strlen(path);
    if (n == 0 || n >= sizeof(buf)) return;
    memcpy(buf, path, n + 1);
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

static int pump(FILE *in, FILE *out, unsigned long *done) {
    unsigned char buf[65536];
    size_t got;
    unsigned long total = 0;
    while ((got = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, got, out) != got) return 1;
        total += (unsigned long)got;
    }
    if (done) *done = total;
    return 0;
}

static int dup_file(const char *from, const char *to, unsigned long *done) {
    FILE *a = bl_fopen(from, "rb"), *b;
    int rc;
    if (!a) return 2;
    b = bl_fopen(to, "wb");
    if (!b) { fclose(a); return 3; }
    rc = pump(a, b, done);
    fclose(a);
    fclose(b);
#ifndef _WIN32
    chmod(to, 0755);      /* 打包出来的程序要能直接跑 */
#endif
    return rc;
}

int pack_build(const char *self, const char *out, int kind,
               const char **names, const char **paths, int n) {
    FILE *f;
    unsigned long h = 2166136261UL;
    unsigned long payload_off, table_off, rel = 0, self_sz = 0, i;
    int rc;

    if (n <= 0 || n > 4096) {
        fprintf(stderr, "打包内容不对（%d 个文件）\n", n);
        return 1;
    }

    bl_mkdirs_for(out);          /* -o 指到还没建的目录里，先补上目录 */
    rc = dup_file(self, out, &self_sz);
    if (rc != 0 || self_sz == 0) {
        fprintf(stderr, "在 %s 上写不了（%d），换 -o 指定别的名字\n", out, rc);
        return 1;
    }
    payload_off = self_sz;

    f = bl_fopen(out, "ab");
    if (!f) {
        fprintf(stderr, "写不了：%s\n", out);
        return 1;
    }
    for (i = 0; i < (unsigned long)n; i++) {
        FILE *a = bl_fopen(paths[i], "rb");
        unsigned long wrote = 0;
        if (!a) {
            fclose(f);
            fprintf(stderr, "缺文件：%s\n", paths[i]);
            return 1;
        }
        if (pump(a, f, &wrote) != 0) {
            fclose(a);
            fclose(f);
            fprintf(stderr, "写 %s 出错\n", paths[i]);
            return 1;
        }
        fclose(a);
        h = fnv(names[i], strlen(names[i]), h);
        h = fnv(&wrote, sizeof(wrote), h);
        rel += wrote;
    }

    table_off = payload_off + rel;
    rel = 0;
    for (i = 0; i < (unsigned long)n; i++) {
        unsigned char ent[ENT_SIZE];
        unsigned long sz = fsize(paths[i]);
        uint64_t r64 = (uint64_t)rel, s64 = (uint64_t)sz;
        memset(ent, 0, sizeof(ent));
        strncpy((char *)ent, names[i], NAME_LEN - 1);
        memcpy(ent + NAME_LEN, &r64, 8);
        memcpy(ent + NAME_LEN + 8, &s64, 8);
        fwrite(ent, 1, sizeof(ent), f);
        rel += sz;
    }

    {
        unsigned char ft[FOOT_SIZE];
        unsigned int k32 = (unsigned int)kind, c32 = (unsigned int)n;
        unsigned long long to = table_off, po = payload_off;
        memset(ft, 0, sizeof(ft));
        memcpy(ft, MAGIC, 8);
        memcpy(ft + 12, &k32, 4);
        memcpy(ft + 16, &c32, 4);
        memcpy(ft + 20, &to, 8);
        memcpy(ft + 28, &po, 8);
        memcpy(ft + 36, &h, 4);
        fwrite(ft, 1, sizeof(ft), f);
    }
    fclose(f);

    printf("打好了：%s（%lu 字节，运行时都在里面）\n",
           out, payload_off + rel + (unsigned long)n * ENT_SIZE + FOOT_SIZE);
    return 0;
}

typedef struct {
    int kind;
    int count;
    unsigned long payload_off;
    unsigned long table_off;
    unsigned long hash;
} App;

static int read_footer(const char *exe, App *a) {
    FILE *f = bl_fopen(exe, "rb");
    long sz;
    unsigned char ft[FOOT_SIZE];
    unsigned int k32 = 0, c32 = 0;
    unsigned long long to = 0, po = 0;
    unsigned long hv = 0;

    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    if (sz < FOOT_SIZE + 4096) { fclose(f); return 0; }
    fseek(f, sz - FOOT_SIZE, SEEK_SET);
    if (fread(ft, 1, FOOT_SIZE, f) != FOOT_SIZE) { fclose(f); return 0; }
    fclose(f);
    if (memcmp(ft, MAGIC, 8) != 0) return 0;
    memcpy(&k32, ft + 12, 4);
    memcpy(&c32, ft + 16, 4);
    memcpy(&to, ft + 20, 8);
    memcpy(&po, ft + 28, 8);
    memcpy(&hv, ft + 36, 4);
    if (c32 == 0 || c32 > 4096 || po >= (unsigned long long)sz) return 0;
    a->kind = (int)k32;
    a->count = (int)c32;
    a->table_off = (unsigned long)to;
    a->payload_off = (unsigned long)po;
    a->hash = hv;
    return 1;
}

static unsigned char *get_entry(const char *exe, App *a, const char *want, long *len) {
    FILE *f = bl_fopen(exe, "rb");
    int i;
    if (!f) return NULL;
    fseek(f, (long)a->table_off, SEEK_SET);
    for (i = 0; i < a->count; i++) {
        unsigned char ent[ENT_SIZE];
        char name[NAME_LEN];
        uint64_t r64 = 0, s64 = 0;
        unsigned long rel, sz;
        if (fread(ent, 1, ENT_SIZE, f) != ENT_SIZE) break;
        memset(name, 0, sizeof(name));
        memcpy(name, ent, NAME_LEN - 1);
        memcpy(&r64, ent + NAME_LEN, 8);
        memcpy(&s64, ent + NAME_LEN + 8, 8);
        rel = (unsigned long)r64;
        sz = (unsigned long)s64;
        if (strcmp(name, want) == 0) {
            unsigned char *buf;
            if (sz == 0 || sz > (1UL << 30)) break;
            buf = malloc(sz + 1);
            if (!buf) break;
            fseek(f, (long)a->payload_off + (long)rel, SEEK_SET);
            if (fread(buf, 1, sz, f) != sz) { free(buf); break; }
            buf[sz] = 0;
            *len = (long)sz;
            fclose(f);
            return buf;
        }
    }
    fclose(f);
    return NULL;
}

static int extract_all(const char *exe, App *a, char *outdir, size_t cap) {
    FILE *f = bl_fopen(exe, "rb");
    const char *la = getenv("LOCALAPPDATA");
    const char *tp = getenv("TEMP");
    char dir[1200], marker[1300], target[1500];
    int i, ok = 1;

    if (!f) return 0;
    if (la && la[0]) snprintf(dir, sizeof(dir), "%s\\BL\\cache\\%08lX", la, a->hash);
    else snprintf(dir, sizeof(dir), "%s\\BL\\cache\\%08lX", (tp && tp[0]) ? tp : ".", a->hash);
    snprintf(outdir, cap, "%s", dir);
    snprintf(marker, sizeof(marker), "%s\\_ready", dir);

    if (fsize(marker) > 0) { fclose(f); return 1; }
#ifdef _WIN32
    mkdirs(dir);
#endif

    fseek(f, (long)a->table_off, SEEK_SET);
    for (i = 0; i < a->count && ok; i++) {
        unsigned char ent[ENT_SIZE];
        char name[NAME_LEN], rel[NAME_LEN];
        uint64_t o64 = 0, s64 = 0;
        unsigned long off, sz, done = 0;
        unsigned char buf[65536];
        FILE *o;
        int j;

        if (fseek(f, (long)a->table_off + (long)i * ENT_SIZE, SEEK_SET) != 0) { ok = 0; break; }
        if (fread(ent, 1, ENT_SIZE, f) != ENT_SIZE) { ok = 0; break; }
        memset(name, 0, sizeof(name));
        memcpy(name, ent, NAME_LEN - 1);
        memcpy(&o64, ent + NAME_LEN, 8);
        memcpy(&s64, ent + NAME_LEN + 8, 8);
        off = (unsigned long)o64;
        sz = (unsigned long)s64;
        snprintf(rel, sizeof(rel), "%s", name);
        for (j = 0; rel[j]; j++) if (rel[j] == '/') rel[j] = '\\';
        snprintf(target, sizeof(target), "%s\\%s", dir, rel);
#ifdef _WIN32
        {
            char parent[1500];
            char *slash = strrchr(target, '\\');
            snprintf(parent, sizeof(parent), "%s", target);
            if (slash) parent[(size_t)(slash - target)] = 0;
            mkdirs(parent);
        }
#endif
        if (fsize(target) == sz) continue;
        o = bl_fopen(target, "wb");
        if (!o) { ok = 0; break; }
        fseek(f, (long)a->payload_off + (long)off, SEEK_SET);
        while (done < sz) {
            size_t want = (sz - done) < sizeof(buf) ? (size_t)(sz - done) : sizeof(buf);
            size_t got = fread(buf, 1, want, f);
            if (got == 0) break;
            if (fwrite(buf, 1, got, o) != got) break;
            done += (unsigned long)got;
        }
        fclose(o);
        if (done != sz) { ok = 0; break; }
    }
    fclose(f);
    if (ok) {
        FILE *m = bl_fopen(marker, "wb");
        if (m) { fputs("ok", m); fclose(m); }
    }
    return ok;
}

#ifdef _WIN32
static int spawn(const char *exe, const char *args, const char *cwd) {
    char cmd[2400];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 1;

    if (exe && exe[0]) snprintf(cmd, sizeof(cmd), "\"%s\" %s", exe, args);
    else snprintf(cmd, sizeof(cmd), "%s %s", args, "");

    memset(&si, 0, sizeof(si));
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL,
                        (cwd && cwd[0]) ? cwd : NULL, &si, &pi)) {
        return 127;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code > 255 ? 1 : (int)code;
}
#endif

static char g_class[200] = "Main";

int pack_run_if_app(const char *self, int argc, char **argv) {
    App a;
    char dir[1200];
    char arg[1400];
    (void)argc;
    (void)argv;

    if (!read_footer(self, &a)) return -1;

#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif

#if BL_STAGE >= 2
    if (a.kind == PK_JS) {
        unsigned char *src;
        long n = 0;
        int rc;
        src = get_entry(self, &a, "main.js", &n);
        if (!src) {
            fprintf(stderr, "exe 里找不到 main.js，重打一次\n");
            return 1;
        }
        rc = js_run_source(src, n);
        free(src);
        return rc;
    }
#else
    if (a.kind == PK_JS) {
        fprintf(stderr, "这个 exe 里的 JS 引擎要求 0.7.0 以上的 blc\\n");
        return 1;
    }
#endif

    if (!extract_all(self, &a, dir, sizeof(dir))) {
        fprintf(stderr, "解包没成功：%s\n", dir);
        return 1;
    }

#ifdef _WIN32
    {
        unsigned char *mb;
        long ml = 0;
        mb = get_entry(self, &a, "_mainclass", &ml);
        if (mb && ml > 0 && ml < (long)sizeof(g_class)) {
            memcpy(g_class, mb, (size_t)ml);
            g_class[ml] = 0;
        }
        if (mb) free(mb);
    }
    if (a.kind == PK_PY) {
        char exe[1400];
        snprintf(exe, sizeof(exe), "%s\\python.exe", dir);
        snprintf(arg, sizeof(arg), "\"%s\\main.py\"", dir);
        return spawn(exe, arg, dir);
    }
    if (a.kind == PK_JAVA_SYS) {
        snprintf(arg, sizeof(arg), "java -Dstdout.encoding=UTF-8 -cp \"%s\\classes\" %s", dir, g_class);
        return spawn(NULL, arg, dir);
    }
    if (a.kind == PK_JAVA_BUNDLE) {
        char exe[1400];
        snprintf(exe, sizeof(exe), "%s\\bin\\java.exe", dir);
        snprintf(arg, sizeof(arg), "-Dstdout.encoding=UTF-8 -cp \"%s\\classes\" %s", dir, g_class);
        return spawn(exe, arg, dir);
    }
#endif
    fprintf(stderr, "不认识的应用类型：%d\n", a.kind);
    return 1;
}








