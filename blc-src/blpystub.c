/* B.L. Linux 版 .py 启动器（1.7.3 起）
 *
 * 用法上对用户透明：blc 程序.py -o 名字 会先把这份源码用静态 libpython 编成一个
 * 自带解释器的空壳，再把「main.py + py.zip（stdlib 压缩包）」追加到壳尾巴上
 * （和 Windows 那条路同一个 BL 尾表格式）。
 *
 * 这份程序运行时干三件事：
 *   1. 读自己的尾巴，把 payload 解到 ~/.cache/BL/<hash8>/
 *   2. Py_SetPath 指向解出来的 py.zip，CPython 的 stdlib 就从这个压缩包里 import
 *   3. 跑 main.py
 *
 * 因为 libpython 是静态链进来的、stdlib 在包里，目标机器不装 Python 也能跑。
 * 注意：C 扩展模块（_sqlite3 / _ssl 之类）是 .so，压缩包里放不下，这一版不带。
 */

#include <Python.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define MAGIC     "BLAPP001"
#define FOOT_SIZE 48
#define NAME_LEN  96
#define ENT_SIZE  (NAME_LEN + 8 + 8)

typedef struct {
    int kind;
    int count;
    unsigned long payload_off;
    unsigned long table_off;
    unsigned long hash;
} App;

static int read_footer(const char *exe, App *a) {
    FILE *f = fopen(exe, "rb");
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
    if (c32 == 0 || c32 > 64 || po >= (unsigned long long)sz) return 0;
    a->kind = (int)k32;
    a->count = (int)c32;
    a->table_off = (unsigned long)to;
    a->payload_off = (unsigned long)po;
    a->hash = hv;
    return 1;
}

static void mkdir_p(const char *path) {
    char buf[1500];
    size_t i, n = strlen(path);
    if (n == 0 || n >= sizeof(buf)) return;
    memcpy(buf, path, n + 1);
    for (i = 1; i < n; i++) {
        if (buf[i] == '/') {
            buf[i] = 0;
            mkdir(buf, 0755);
            buf[i] = '/';
        }
    }
    mkdir(buf, 0755);
}

static long fsize_of(const char *p) {
    struct stat st;
    if (stat(p, &st) != 0) return -1;
    return (long)st.st_size;
}

/* 把尾巴里的文件都解到 dir 下；同名同大小就跳过（第二次启动直接命中） */
static int extract_all(const char *exe, App *a, char *dir, size_t cap) {
    FILE *f = fopen(exe, "rb");
    const char *home = getenv("HOME");
    char nomark[1600];
    int i, ok = 1;

    if (!f) return 0;
    if (!home || !home[0]) home = "/tmp";
    snprintf(dir, cap, "%s/.cache/BL/%08lX", home, a->hash);
    snprintf(nomark, sizeof(nomark), "%s/_ready", dir);

    mkdir_p(dir);
    fseek(f, (long)a->table_off, SEEK_SET);
    for (i = 0; i < a->count && ok; i++) {
        unsigned char ent[ENT_SIZE];
        char name[NAME_LEN + 1], target[1700];
        unsigned long long o64 = 0, s64 = 0;
        unsigned long off, sz, done = 0;
        unsigned char buf[65536];
        FILE *o;

        /* 每轮都重新定位到表头：读 payload 会把文件位置带走 */
        if (fseek(f, (long)a->table_off + (long)i * ENT_SIZE, SEEK_SET) != 0) { ok = 0; break; }
        if (fread(ent, 1, ENT_SIZE, f) != ENT_SIZE) { ok = 0; break; }
        memset(name, 0, sizeof(name));
        memcpy(name, ent, NAME_LEN - 1);
        memcpy(&o64, ent + NAME_LEN, 8);
        memcpy(&s64, ent + NAME_LEN + 8, 8);
        off = (unsigned long)o64;
        sz = (unsigned long)s64;
        snprintf(target, sizeof(target), "%s/%s", dir, name);

        if (fsize_of(target) == (long)sz) continue;   /* 已经解过 */

        o = fopen(target, "wb");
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
    return ok;
}

int main(int argc, char **argv) {
    App a;
    char self[1200], dir[1500], zippath[1700], mainpy[1700];
    long n;
    wchar_t *wpath;

    (void)argc;

    n = (long)readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n <= 0) {
        fprintf(stderr, "读不出自己的路径，跑不了\n");
        return 1;
    }
    self[n] = 0;

    if (!read_footer(self, &a)) {
        fprintf(stderr, "这个 exe 里没有 B.L. 的尾表，可能打包时出错了，重打一次\n");
        return 1;
    }
    if (!extract_all(self, &a, dir, sizeof(dir))) {
        fprintf(stderr, "解包没成功：%s\n", dir);
        return 1;
    }
    snprintf(zippath, sizeof(zippath), "%s/py.zip", dir);
    snprintf(mainpy, sizeof(mainpy), "%s/main.py", dir);

    wpath = (wchar_t *)PyMem_RawMalloc(sizeof(wchar_t) * (strlen(zippath) + 1));
    if (!wpath) {
        fprintf(stderr, "内存不够\n");
        return 1;
    }
    {
        size_t i, m = strlen(zippath);
        for (i = 0; i < m; i++) wpath[i] = (wchar_t)(unsigned char)zippath[i];
        wpath[m] = 0;
    }
    Py_SetPath(wpath);
    setenv("BL_MAIN", mainpy, 1);
    /* 终端 locale 是 C/POSIX 时 stdout 默认 ascii，中文 print 会炸；强制 UTF-8 */
    setenv("PYTHONUTF8", "1", 1);
    setenv("PYTHONIOENCODING", "utf-8", 1);      /* 路径走环境变量，省得拼进代码里被引号绊住 */
    {   /* 参数也走环境变量，\x1f 当分隔符 */
        char join[8000];
        size_t used = 0;
        int i;
        join[0] = 0;
        for (i = 1; i < argc && used + 2 < sizeof(join); i++) {
            size_t len = strlen(argv[i]);
            if (used + len + 2 >= sizeof(join)) break;
            if (i > 1) join[used++] = '\x1f';
            memcpy(join + used, argv[i], len);
            used += len;
            join[used] = 0;
        }
        setenv("BL_ARGV", join, 1);
    }
    Py_Initialize();

    /* main.py 用 UTF-8 读，按 __main__ 跑 */
    {
        int rc = PyRun_SimpleString(
            "import os, sys\n"
            "p = os.environ['BL_MAIN']\n"
            "sys.argv = [p] + [a for a in os.environ.get('BL_ARGV', '').split('\\x1f') if a]\n"
            "g = {'__name__': '__main__', '__file__': p, '__builtins__': __builtins__}\n"
            "exec(compile(open(p, encoding='utf-8').read(), p, 'exec'), g)\n");
        Py_Finalize();
        return rc == 0 ? 0 : 1;
    }
}
