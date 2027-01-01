#!/bin/sh
# 从 blc-src/blrt.c 抽出 QE 版运行时（blc-src/qk/blrt_qk.c）
#
# 为什么用脚本而不是手工维护两份：
#   值模型、运算符、下标切片这些语义必须跟解释器和 PC 版 blrt.c 完全一致，
#   手工抄一遍迟早跑偏。所以 QE 版 = 原文件 21..1387 行（异常/报错/内存/UTF-8/
#   构造/判断打印/比较/运算/下标切片遍历/内置函数）原样搬过来，只替换平台相关的那几处：
#     - num_text 里的 %.0f / %.15g，换成 qklib 的 qk_num_text
#     - stdio 名字由 qklib.h 的宏映射顶掉（fprintf/fputc/fwrite/fgets/fflush/stdout/stderr）
#   文件、窗口、线程、Web、三维、网络、SQLite 这些段整段不要（QE 里靠 QK 自己的 syscall）。

set -e
cd "$(dirname "$0")/.."

src=blrt.c
out=qk/blrt_qk.c

{
    echo '/* B.L. → QE 运行时（blc-src/qk/blrt_qk.c）'
    echo ' * 这个文件由 qk/生成-blrt-qk.sh 从 blc-src/blrt.c 自动抽出，别手改。'
    echo ' * 抽的是 21..1387 行（异常/报错/内存/UTF-8/构造/判断打印/比较/运算/下标/内置函数），'
    echo ' * 平台相关的 stdio 名字由 qklib.h 的宏顶上，数字格式化换 qk_num_text。'
    echo ' */'
    echo
    echo '#include "blrt.h"'
    echo
    echo 'int bl_ln = 0;'
    echo
    # 以前这里写的是 sed -n '21,1387p'，行号是死的：blrt.c 上面加两行注释，1387 就切到
    # n_format 肚子里面去，整个 blrt_qk.c 编不过。改成按段落锚点取，到「文件」那一节为止。
    awk 'NR < 21 { next } /文件 ---------------- \*\/$/ { exit } { print }' "$src"
} > "$out"

# num_text 换成 qk_num_text（原来吃 snprintf 的 %0.f / %.15g）
python3 - "$out" <<'PY'
import sys, re
p = sys.argv[1]
s = open(p, encoding='utf-8').read()
old = '''static void num_text(char *out, int cap, double d) {
    if (d != d) {
        snprintf(out, (size_t)cap, "非数字");
        return;
    }
    if (d == 0) d = fabs(d);
    if (d == floor(d) && fabs(d) < 1e15)
        snprintf(out, (size_t)cap, "%.0f", d);
    else
        snprintf(out, (size_t)cap, "%.15g", d);
}'''
new = '''static void num_text(char *out, int cap, double d) {
    qk_num_text(out, cap, d);
}'''
assert old in s, "num_text 没找到，blrt.c 改过就更新这个脚本"
s = s.replace(old, new)
open(p, 'w', encoding='utf-8').write(s)
print("ok: num_text 已换掉")
PY

# 内置函数表 + 调用
cat >> "$out" <<'EOF'

/* ---------------- 抛：原实现落在原文件的文件段，这里原样补一份 ---------------- */

static BVal n_throw(BVal *a, int n) {
    BStr *t;
    if (n < 1) bl_fail(bl_ln, "抛() 要给它一句话，说明出了什么事");
    t = bl_text(a[0], 0);
    bl_fail(bl_ln, "%s", t->p);
    return bl_null();
}

/* --- 画布（1.9.3）：一块映射在 0x7000000 的像素内存，32bpp 0xRRGGBB --- */
#include "font8x16.h"
#include "hz16.h"     /* 1.9.6：16x16 汉字点阵，由 tools/生成-中文点阵.py 生成 */

static int g_cv_w = 0;
static int g_cv_h = 0;

static void qe_px(int x, int y, unsigned c) {
    if (x < 0 || y < 0 || x >= g_cv_w || y >= g_cv_h) return;
    ((volatile unsigned *)0x7000000)[y * g_cv_w + x] = c;
}

static unsigned qe_col(BVal v) {
    BVal t = n_num(&v, 1);
    return (unsigned)((long)t.u.n & 0xFFFFFF);
}

static BVal n_qec_open(BVal *a, int n) {
    int w, h;
    long rc;
    if (n < 2) bl_fail(bl_ln, "开画布() 要给宽和高");
    w = (int)n_num(&a[0], 1).u.n;
    h = (int)n_num(&a[1], 1).u.n;
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024) bl_fail(bl_ln, "画布尺寸要在 1..1024 之间");
    rc = sys_surface(w, h);
    if (rc < 0) bl_fail(bl_ln, "内核不给画布（%ld：可能已经有一块了，或者内存不够）", rc);
    g_cv_w = w;
    g_cv_h = h;
    return bl_num(0);
}

static BVal n_qec_clear(BVal *a, int n) {
    unsigned c = n > 0 ? qe_col(a[0]) : 0;
    int i, tot;
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再清屏()");
    tot = g_cv_w * g_cv_h;
    for (i = 0; i < tot; i++) ((volatile unsigned *)0x7000000)[i] = c;
    return bl_null();
}

static BVal n_qec_line(BVal *a, int n) {
    int x0, y0, x1, y1, dx, dy, sx, sy, e, e2;
    unsigned c;
    if (n < 4) bl_fail(bl_ln, "画线() 要 x1 y1 x2 y2（第 5 个是颜色）");
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再画线()");
    x0 = (int)n_num(&a[0], 1).u.n;
    y0 = (int)n_num(&a[1], 1).u.n;
    x1 = (int)n_num(&a[2], 1).u.n;
    y1 = (int)n_num(&a[3], 1).u.n;
    c = n > 4 ? qe_col(a[4]) : 0xFFFFFF;
    dx = x1 > x0 ? x1 - x0 : x0 - x1;
    dy = y1 > y0 ? y1 - y0 : y0 - y1;
    sx = x0 < x1 ? 1 : -1;
    sy = y0 < y1 ? 1 : -1;
    e = dx - dy;
    for (;;) {
        qe_px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        e2 = e * 2;
        if (e2 > -dy) { e -= dy; x0 += sx; }
        if (e2 < dx) { e += dx; y0 += sy; }
    }
    return bl_null();
}

static BVal n_qec_rect(BVal *a, int n) {
    int x, y, w, h, i;
    unsigned c;
    if (n < 4) bl_fail(bl_ln, "画矩形() 要 x y 宽 高（第 5 个是颜色）");
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再画矩形()");
    x = (int)n_num(&a[0], 1).u.n;
    y = (int)n_num(&a[1], 1).u.n;
    w = (int)n_num(&a[2], 1).u.n;
    h = (int)n_num(&a[3], 1).u.n;
    c = n > 4 ? qe_col(a[4]) : 0xFFFFFF;
    for (i = 0; i < w; i++) { qe_px(x + i, y, c); qe_px(x + i, y + h - 1, c); }
    for (i = 0; i < h; i++) { qe_px(x, y + i, c); qe_px(x + w - 1, y + i, c); }
    return bl_null();
}

static BVal n_qec_circle(BVal *a, int n) {
    int cx, cy, r, i;
    unsigned c;
    if (n < 3) bl_fail(bl_ln, "画圆() 要 x y 半径（第 4 个是颜色）");
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再画圆()");
    cx = (int)n_num(&a[0], 1).u.n;
    cy = (int)n_num(&a[1], 1).u.n;
    r = (int)n_num(&a[2], 1).u.n;
    c = n > 3 ? qe_col(a[3]) : 0xFFFFFF;
    if (r <= 0) { qe_px(cx, cy, c); return bl_null(); }
    for (i = -r; i <= r; i++) {
        double d = (double)(r * r - i * i);
        int x = (int)(sqrt(d) + 0.5);
        qe_px(cx + x, cy + i, c);
        qe_px(cx - x, cy + i, c);
    }
    return bl_null();
}

/* 读像素：把画布上某一点的 0xRRGGBB 取回来。画错了、要核对、要做取色，都靠它。 */
static BVal n_qec_pixel(BVal *a, int n) {
    int x, y;
    if (n < 2) bl_fail(bl_ln, "读像素() 要 x y");
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再读像素()");
    x = (int)n_num(&a[0], 1).u.n;
    y = (int)n_num(&a[1], 1).u.n;
    if (x < 0 || y < 0 || x >= g_cv_w || y >= g_cv_h) return bl_num(-1);
    return bl_num((double)((volatile unsigned *)0x7000000)[y * g_cv_w + x]);
}

/* 1.9.8：桌面浮层把点击投给画布，程序自己分寸 */
/* 1.9.9：松开和拖动也投进来 —— 队列一次取空，按下/松开/移动各留最新一条 */
static volatile int g_ck_on = 0, g_ck_x = 0, g_ck_y = 0;
static volatile int g_up_on = 0, g_up_x = 0, g_up_y = 0;
static volatile int g_mv_on = 0, g_mv_x = 0, g_mv_y = 0;
/* 1.9.10：滚轮。kind 4，x 里带方向（1 上 / 2 下） */
static volatile int g_wh_on = 0, g_wh_dir = 0, g_wh_n = 0;

static int g_ev[3];

static void qk_evt_pull(void) {
    int *e = g_ev;
    while (sys_evt_get(e) > 0) {
        if (e[0] == 1) { g_ck_on = 1; g_ck_x = e[1]; g_ck_y = e[2]; }
        else if (e[0] == 2) { g_up_on = 1; g_up_x = e[1]; g_up_y = e[2]; }
        else if (e[0] == 3) { g_mv_on = 1; g_mv_x = e[1]; g_mv_y = e[2]; }
        else if (e[0] == 4) {
            g_wh_on = 1;
            g_wh_dir = (e[1] == 1) ? 1 : -1;
            g_wh_n += g_wh_dir;
        }
    }
}

static BVal n_qec_click(BVal *a, int n) {
    (void)a;
    (void)n;
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再读点击()");
    qk_evt_pull();
    if (!g_ck_on) return bl_num(0);
    g_ck_on = 0;
    return bl_num(1);
}

static BVal n_qec_click_x(BVal *a, int n) {
    (void)a;
    (void)n;
    return bl_num((double)g_ck_x);
}

static BVal n_qec_click_y(BVal *a, int n) {
    (void)a;
    (void)n;
    return bl_num((double)g_ck_y);
}

static BVal n_qec_up(BVal *a, int n) {
    (void)a;
    (void)n;
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再读松开()");
    qk_evt_pull();
    if (!g_up_on) return bl_num(0);
    g_up_on = 0;
    return bl_num(1);
}

static BVal n_qec_up_x(BVal *a, int n) {
    (void)a;
    (void)n;
    return bl_num((double)g_up_x);
}

static BVal n_qec_up_y(BVal *a, int n) {
    (void)a;
    (void)n;
    return bl_num((double)g_up_y);
}

static BVal n_qec_wheel(BVal *a, int n) {
    (void)a;
    (void)n;
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再读滚轮()");
    qk_evt_pull();
    if (!g_wh_on) return bl_num(0);
    g_wh_on = 0;
    return bl_num(1);
}

static BVal n_qec_wheel_dir(BVal *a, int n) {
    (void)a;
    (void)n;
    return bl_num((double)g_wh_dir);
}

static BVal n_qec_wheel_n(BVal *a, int n) {
    int v;
    (void)a;
    (void)n;
    v = g_wh_n;
    g_wh_n = 0;
    return bl_num((double)v);
}

static BVal n_qec_move(BVal *a, int n) {
    (void)a;
    (void)n;
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再读移动()");
    qk_evt_pull();
    if (!g_mv_on) return bl_num(0);
    g_mv_on = 0;
    return bl_num(1);
}

static BVal n_qec_move_x(BVal *a, int n) {
    (void)a;
    (void)n;
    return bl_num((double)g_mv_x);
}

static BVal n_qec_move_y(BVal *a, int n) {
    (void)a;
    (void)n;
    return bl_num((double)g_mv_y);
}

/* 汉字点阵查表：378 个常用字按 cp 升序排，二分找。找不到返回 0，调用方画空心方块。 */
static const unsigned char *hz_find(unsigned cp) {
    int lo = 0, hi = HZ_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (hz16[mid].cp == cp) return hz16[mid].g;
        if (hz16[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

/* 画字：ASCII 走 font8x16（8x16），汉字走 hz16（16x16），UTF-8 按码点解，不再「一个字节一格」。
 * 返回缺了几个字（字库里没有的）：0 表示全都画出来了，程序可以拿它判断字库够不够。 */
static BVal n_qec_text(BVal *a, int n) {
    BStr *t;
    int x, y, i, j, b, 缺 = 0;
    unsigned c;
    if (n < 3) bl_fail(bl_ln, "画字() 要 文字 x y（第 4 个是颜色）");
    if (g_cv_w <= 0) bl_fail(bl_ln, "先开画布() 再画字()");
    t = bl_text(a[0], 0);
    x = (int)n_num(&a[1], 1).u.n;
    y = (int)n_num(&a[2], 1).u.n;
    c = n > 3 ? qe_col(a[3]) : 0xFFFFFF;
    for (i = 0; i < t->n; ) {
        unsigned char ch = (unsigned char)t->p[i];
        unsigned cp;
        int 步 = 1;

        if (ch < 0x80) {
            cp = ch;
        } else if ((ch & 0xE0) == 0xC0 && i + 1 < t->n) {
            cp = ((unsigned)(ch & 0x1F) << 6) | ((unsigned char)t->p[i + 1] & 0x3F);
            步 = 2;
        } else if ((ch & 0xF0) == 0xE0 && i + 2 < t->n) {
            cp = ((unsigned)(ch & 0x0F) << 12) | (((unsigned char)t->p[i + 1] & 0x3F) << 6)
                 | ((unsigned char)t->p[i + 2] & 0x3F);
            步 = 3;
        } else if ((ch & 0xF8) == 0xF0 && i + 3 < t->n) {
            cp = ((unsigned)(ch & 0x07) << 18) | (((unsigned char)t->p[i + 1] & 0x3F) << 12)
                 | (((unsigned char)t->p[i + 2] & 0x3F) << 6) | ((unsigned char)t->p[i + 3] & 0x3F);
            步 = 4;
        } else {
            cp = 0;                   /* 坏 UTF-8：跳过这一字节 */
        }
        i += 步;

        if (cp >= FONT_FIRST && cp <= FONT_LAST) {          /* ASCII 可打印 */
            const unsigned char *g = font8x16[cp - FONT_FIRST];
            for (j = 0; j < FONT_H; j++)
                for (b = 0; b < FONT_W; b++)
                    if (g[j] & (0x80 >> b)) qe_px(x + b, y + j, c);
            x += FONT_W;
        } else if (cp < 0x80) {
            x += FONT_W;                                      /* 控制字符占一格跳过 */
        } else {
            const unsigned char *g = hz_find(cp);
            if (g) {
                for (j = 0; j < HZ_H; j++)
                    for (b = 0; b < HZ_W; b++)
                        if (g[j * 2 + (b >> 3)] & (0x80 >> (b & 7))) qe_px(x + b, y + j, c);
            } else {
                int q;
                缺++;
                for (j = 0; j < HZ_H; j++)
                    for (q = 0; q < HZ_W; q++)
                        if (j == 0 || j == HZ_H - 1 || q == 0 || q == HZ_W - 1) qe_px(x + q, y + j, c);
            }
            x += HZ_W;                                        /* 汉字一个字 16 像素宽 */
        }
    }
    return bl_num((double)缺);
}

/* ---------------- 内置函数表（QE 版：只留不碰文件、网络、窗口的那些） ---------------- */

/* ---------------- 1.9.2 QE 专属：文件 / 画布 ----------------
 * QK 0.2 的文件不在核心里：fsd.qe 是 ring3 的文件服务，客户端往 "fs.req" 写
 * 一条 60 字节请求、从 "fs.rep" 读一条 64 字节答复，内容跟在请求/答复后面走同
 * 一条管道。读（READ）和列目录（LIST）谁都能用；写、删要管理员键，普通程序没有，
 * 只能把活交给桌面外壳（dsk.qe）的写代理 "dsk.rq" / "dsk.rp" 转发——所以
 * .qe 里「写文件」只有桌面版才有，「删除文件」干脆做不了。
 *
 * 画布是一块映射在 0x7000000 的像素内存（32bpp，0xRRGGBB），内核负责把它贴到窗口上。 */

struct qe_fsreq {
    unsigned op, off, len, flags;
    char name[40];
    unsigned pad;
};

struct qe_fsrep {
    int status;
    unsigned len, files, total, used;
    char model[41];
    unsigned char pad[3];
};

struct qe_proxreq {
    unsigned op, len;
    char name[40];
};

struct qe_proxrep {
    int status;
    unsigned len;
};

enum { QE_FS_LIST = 2, QE_FS_READ = 3 };
enum { QE_PX_WRITE = 2 };

#define QE_NAME_MAX   39
#define QE_READ_CHUNK 3000      /* fsd 一次最多给 3000 字节 */
#define QE_LIST_MAX   2048
#define QE_FILE_MAX   60000
#define QE_PROX_MAX   16000

static int g_frq = -1, g_frp = -1;
static int g_prq = -1, g_prp = -1;

/* 文件名太长内核那层就截断了，宁可直接报错 */
static void qe_name(BVal v, char *out, int cap) {
    BStr *t = bl_text(v, 0);
    int n = t->n;
    if (n <= 0) bl_fail(bl_ln, "文件名不能是空的");
    if (n >= cap) bl_fail(bl_ln, "QK 的文件名最长 %d 个字节，这个 %d 个", cap - 1, n);
    memcpy(out, t->p, (size_t)n);
    out[n] = 0;
}

static int qe_fs_svc(void) {
    long a, b;
    if (g_frq >= 0) return 0;
    a = sys_connect("fs.req");
    b = sys_connect("fs.rep");
    if (a < 0 || b < 0) return -1;
    g_frq = (int)a;
    g_frp = (int)b;
    sys_set_nonblock(g_frp, 1);
    return 0;
}

/* 把 len 字节读满；非阻塞管道只能轮询 */
static int qe_fs_wait(int fd, void *dst, int len) {
    unsigned char *p = (unsigned char *)dst;
    int got = 0, t;
    for (t = 0; t < 500 && got < len; t++) {
        long n = sys_read(fd, p + got, (size_t)(len - got));
        if (n > 0) { got += (int)n; t = 0; } else { sys_sleep(2); }
    }
    return got == len ? 0 : -1;
}

static int qe_fs_send(int fd, const char *body, unsigned len) {
    unsigned off = 0;
    while (off < len) {
        unsigned chunk = len - off;
        long w;
        if (chunk > 1024) chunk = 1024;
        w = sys_write(fd, body + off, (size_t)chunk);
        if (w <= 0) return -1;
        off += (unsigned)w;
        sys_sleep(1);
    }
    return 0;
}

/* 一发一收。out 非空时把答复后面的内容读进 out（最多 omax） */
static int qe_fs_call(unsigned op, const char *name, unsigned off, unsigned len,
                      char *out, int omax, int *outlen) {
    struct qe_fsreq q;
    struct qe_fsrep r;
    unsigned char *qp = (unsigned char *)&q;
    unsigned i;
    int want;
    if (qe_fs_svc() != 0) return -20;
    for (i = 0; i < sizeof(q); i++) qp[i] = 0;
    q.op = op;
    q.off = off;
    q.len = len;
    q.flags = 0;
    if (name) {
        int k = 0;
        for (; name[k] && k < QE_NAME_MAX; k++) q.name[k] = name[k];
        q.name[k] = 0;
    }
    if (sys_write(g_frq, &q, (size_t)sizeof(q)) != (long)sizeof(q)) return -21;
    for (i = 0; i < sizeof(r); i++) ((unsigned char *)&r)[i] = 0;
    if (qe_fs_wait(g_frp, &r, (int)sizeof(r)) != 0) return -22;
    *outlen = (int)r.len;
    if (r.status != 0) return r.status;
    if (r.len && out) {
        want = (int)r.len;
        if (want > omax) want = omax;
        if (qe_fs_wait(g_frp, out, want) != 0) return -23;
        *outlen = want;
    }
    return 0;
}

/* 整个文件读进来（分块往前推 off 直到读空） */
static int qe_read_all(const char *name, char **outp, int *outn) {
    char *acc = 0;
    int len = 0, cap = 0, off = 0;
    for (;;) {
        char buf[QE_READ_CHUNK];
        int got = 0;
        int rc = qe_fs_call(QE_FS_READ, name, (unsigned)off, (unsigned)QE_READ_CHUNK, buf, (int)sizeof(buf), &got);
        if (rc != 0) { if (acc) free(acc); return rc; }
        if (got <= 0) break;
        if (len + got > cap) {
            int nc = cap ? cap : 1024;
            char *nw;
            while (nc < len + got) nc *= 2;
            nw = (char *)malloc((size_t)nc);
            if (!nw) { if (acc) free(acc); return -24; }
            if (len > 0) memcpy(nw, acc, (size_t)len);
            if (acc) free(acc);
            acc = nw;
            cap = nc;
        }
        memcpy(acc + len, buf, (size_t)got);
        len += got;
        off += got;
        if (len > QE_FILE_MAX) { if (acc) free(acc); return -25; }
    }
    *outp = acc;
    *outn = len;
    return 0;
}

/* 列目录：fsd 回的是「名字 空格 大小\n」的整段文本 */
static int qe_list_text(char *buf, int cap, int *len) {
    return qe_fs_call(QE_FS_LIST, 0, 0, 0, buf, cap, len);
}

static BVal n_qef_read(BVal *a, int n) {
    char name[40];
    char *data = 0;
    int len = 0;
    int rc;
    BVal v;
    if (n < 1) bl_fail(bl_ln, "读文件() 要给它一个文件名");
    qe_name(a[0], name, sizeof(name));
    rc = qe_read_all(name, &data, &len);
    if (rc == -4) bl_fail(bl_ln, "QK 的盘上没有 %s", name);
    if (rc != 0) bl_fail(bl_ln, "读 %s 失败（%d）", name, rc);
    v = bl_str(data ? data : "", len);
    if (data) free(data);
    return v;
}

static BVal n_qef_exists(BVal *a, int n) {
    char name[40];
    char lb[QE_LIST_MAX];
    int got = 0, i = 0, rc, ln;
    if (n < 1) bl_fail(bl_ln, "存在() 要给它一个文件名");
    qe_name(a[0], name, sizeof(name));
    rc = qe_list_text(lb, (int)sizeof(lb), &got);
    if (rc != 0) bl_fail(bl_ln, "列不了目录（%d）", rc);
    ln = (int)strlen(name);
    while (i < got) {
        int b = i, e;
        while (i < got && lb[i] != ' ') i++;
        e = i;
        if (e - b == ln && memcmp(lb + b, name, (size_t)ln) == 0) return bl_num(1);
        while (i < got && lb[i] != '\n') i++;
        if (i < got) i++;
    }
    return bl_num(0);
}

static BVal n_qef_size(BVal *a, int n) {
    char name[40];
    char lb[QE_LIST_MAX];
    int got = 0, i = 0, rc, ln;
    if (n < 1) bl_fail(bl_ln, "大小() 要给它一个文件名");
    qe_name(a[0], name, sizeof(name));
    rc = qe_list_text(lb, (int)sizeof(lb), &got);
    if (rc != 0) bl_fail(bl_ln, "列不了目录（%d）", rc);
    ln = (int)strlen(name);
    while (i < got) {
        int b = i, e;
        long sz = 0;
        while (i < got && lb[i] != ' ') i++;
        e = i;
        if (e - b == ln && memcmp(lb + b, name, (size_t)ln) == 0) {
            i++;
            while (i < got && lb[i] >= '0' && lb[i] <= '9') { sz = sz * 10 + (lb[i] - '0'); i++; }
            return bl_num((double)sz);
        }
        while (i < got && lb[i] != '\n') i++;
        if (i < got) i++;
    }
    bl_fail(bl_ln, "QK 的盘上没有 %s", name);
    return bl_null();
}

static BVal n_qef_ls(BVal *a, int n) {
    char lb[QE_LIST_MAX];
    int got = 0, i = 0, rc;
    BVal out = bl_newlist();
    (void)a; (void)n;
    rc = qe_list_text(lb, (int)sizeof(lb), &got);
    if (rc != 0) bl_fail(bl_ln, "列不了目录（%d）", rc);
    while (i < got) {
        int b = i;
        while (i < got && lb[i] != ' ') i++;
        if (i > b) bl_list_add(out, bl_str(lb + b, i - b));
        while (i < got && lb[i] != '\n') i++;
        if (i < got) i++;
    }
    return out;
}

/* 写盘必须走桌面外壳的写代理：普通程序没有管理员键 */
static int qe_prox_svc(void) {
    long a, b;
    if (g_prq >= 0) return 0;
    a = sys_connect("dsk.rq");
    b = sys_connect("dsk.rp");
    if (a < 0 || b < 0) return -1;
    g_prq = (int)a;
    g_prp = (int)b;
    sys_set_nonblock(g_prp, 1);
    return 0;
}

static int qe_prox_write(const char *name, const char *body, unsigned len) {
    struct qe_proxreq q;
    struct qe_proxrep r;
    unsigned char *qp = (unsigned char *)&q;
    unsigned i;
    if (qe_prox_svc() != 0) return -30;
    for (i = 0; i < sizeof(q); i++) qp[i] = 0;
    q.op = QE_PX_WRITE;
    q.len = len;
    for (i = 0; name[i] && i < QE_NAME_MAX; i++) q.name[i] = name[i];
    q.name[i] = 0;
    if (sys_write(g_prq, &q, (size_t)sizeof(q)) != (long)sizeof(q)) return -31;
    if (qe_fs_send(g_prq, body, len) != 0) return -32;
    if (qe_fs_wait(g_prp, &r, (int)sizeof(r)) != 0) return -33;
    return r.status;
}

static BVal n_qef_write(BVal *a, int n) {
    char name[40];
    BStr *t;
    int rc;
    if (n < 2) bl_fail(bl_ln, "写文件() 要文件名和内容两样");
    qe_name(a[0], name, sizeof(name));
    t = bl_text(a[1], 0);
    if (t->n > QE_PROX_MAX) bl_fail(bl_ln, "一次最多写 %d 字节，这次 %d 字节", QE_PROX_MAX, t->n);
    rc = qe_prox_write(name, t->p, (unsigned)t->n);
    if (rc == -30) bl_fail(bl_ln, "写盘要桌面外壳转发，现在它没跑（命令行版写不了）");
    if (rc == -13) bl_fail(bl_ln, "外壳说没权限写 %s", name);
    if (rc != 0) bl_fail(bl_ln, "写 %s 失败（%d）", name, rc);
    return bl_null();
}

static BVal n_qef_append(BVal *a, int n) {
    char name[40];
    char *old = 0;
    int olen = 0, rc, total;
    BStr *t;
    char *buf;
    if (n < 2) bl_fail(bl_ln, "追加文件() 要文件名和内容两样");
    qe_name(a[0], name, sizeof(name));
    t = bl_text(a[1], 0);
    rc = qe_read_all(name, &old, &olen);
    if (rc != 0 && rc != -4) bl_fail(bl_ln, "追加前读 %s 失败（%d）", name, rc);
    total = olen + t->n;
    if (total > QE_PROX_MAX) {
        if (old) free(old);
        bl_fail(bl_ln, "追加后超过 %d 字节，写不进去", QE_PROX_MAX);
    }
    buf = (char *)malloc((size_t)(total ? total : 1));
    if (!buf) { if (old) free(old); bl_fail(bl_ln, "内存不够"); }
    if (olen > 0) memcpy(buf, old, (size_t)olen);
    if (t->n > 0) memcpy(buf + olen, t->p, (size_t)t->n);
    rc = qe_prox_write(name, buf, (unsigned)total);
    free(buf);
    if (old) free(old);
    if (rc == -30) bl_fail(bl_ln, "写盘要桌面外壳转发，现在它没跑（命令行版写不了）");
    if (rc != 0) bl_fail(bl_ln, "追加 %s 失败（%d）", name, rc);
    return bl_null();
}

static BVal n_qef_del(BVal *a, int n) {
    char name[40];
    if (n < 1) bl_fail(bl_ln, "删除文件() 要给它一个文件名");
    qe_name(a[0], name, sizeof(name));
    bl_fail(bl_ln, "QK 不让普通程序删 %s：删除要管理员键，只有桌面外壳能删", name);
    return bl_null();
}


static BVal n_qec_sleep(BVal *a, int n) {
    if (n < 1) bl_fail(bl_ln, "睡() 要给毫秒数");
    sys_sleep((int)n_num(&a[0], 1).u.n);
    return bl_null();
}

static BNat NAT[] = {
    {"印", n_print, 0, -1}, {"print", n_print, 0, -1},
    {"读", n_input, 0, 1}, {"input", n_input, 0, 1},
    {"长", n_len, 1, 1}, {"len", n_len, 1, 1},
    {"范围", n_range, 1, 3}, {"range", n_range, 1, 3},
    {"追加", n_push, 2, -1}, {"push", n_push, 2, -1}, {"append", n_push, 2, -1},
    {"弹出", n_pop, 1, 2}, {"pop", n_pop, 1, 2},
    {"数", n_num, 1, 1}, {"num", n_num, 1, 1},
    {"字", n_str, 1, 1}, {"str", n_str, 1, 1}, {"字符串", n_str, 1, 1},
    {"类型", n_type, 1, 1}, {"type", n_type, 1, 1},
    {"绝对值", n_abs, 1, 1}, {"abs", n_abs, 1, 1},
    {"最小", n_min, 1, -1}, {"min", n_min, 1, -1},
    {"最大", n_max, 1, -1}, {"max", n_max, 1, -1},
    {"求和", n_sum, 1, 2}, {"sum", n_sum, 1, 2},
    {"排序", n_sorted, 1, 2}, {"sorted", n_sorted, 1, 2},
    {"倒序", n_reversed, 1, 1}, {"reversed", n_reversed, 1, 1},
    {"合并", n_join, 2, 2}, {"join", n_join, 2, 2},
    {"切分", n_split, 1, 2}, {"split", n_split, 1, 2},
    {"替换", n_replace, 3, 3}, {"replace", n_replace, 3, 3},
    {"查找", n_find, 2, 2}, {"find", n_find, 2, 2},
    {"去空", n_strip, 1, 1}, {"strip", n_strip, 1, 1},
    {"大写", n_upper, 1, 1}, {"upper", n_upper, 1, 1},
    {"小写", n_lower, 1, 1}, {"lower", n_lower, 1, 1},
    {"开头", n_startswith, 2, 2}, {"startswith", n_startswith, 2, 2},
    {"结尾", n_endswith, 2, 2}, {"endswith", n_endswith, 2, 2},
    {"整数", n_int, 1, 1}, {"int", n_int, 1, 1},
    {"小数", n_float, 1, 1}, {"float", n_float, 1, 1},
    {"四舍五入", n_round, 1, 2}, {"round", n_round, 1, 2},
    {"根号", n_sqrt, 1, 1}, {"sqrt", n_sqrt, 1, 1},
    {"幂", n_pow, 2, 2}, {"pow", n_pow, 2, 2},
    {"随机", n_rand, 0, 0}, {"random", n_rand, 0, 0},
    {"随机整数", n_randint, 2, 2}, {"randint", n_randint, 2, 2},
    {"时间", n_time, 0, 0}, {"time", n_time, 0, 0},
    {"现在", n_now, 0, 0}, {"now", n_now, 0, 0},
    {"枚举", n_enumerate, 1, 1}, {"enumerate", n_enumerate, 1, 1},
    {"拉链", n_zip, 2, 2}, {"zip", n_zip, 2, 2},
    {"任一", n_any, 1, 1}, {"any", n_any, 1, 1},
    {"全部", n_all, 1, 1}, {"all", n_all, 1, 1},
    {"字符", n_chr, 1, 1}, {"chr", n_chr, 1, 1},
    {"序号", n_ord, 1, 1}, {"ord", n_ord, 1, 1},
    {"十六进制", n_hex, 1, 1}, {"hex", n_hex, 1, 1},
    {"二进制", n_bin, 1, 1}, {"bin", n_bin, 1, 1},
    {"键", n_keys, 1, 1}, {"keys", n_keys, 1, 1},
    {"值", n_values, 1, 1}, {"values", n_values, 1, 1},
    {"项", n_items, 1, 1}, {"items", n_items, 1, 1},
    {"取", n_get, 2, 3}, {"get", n_get, 2, 3},
    {"删", n_remove, 2, 2}, {"remove", n_remove, 2, 2},
    {"插入", n_insert, 3, 3}, {"insert", n_insert, 3, 3},
    {"清", n_clear, 1, 1}, {"clear", n_clear, 1, 1},
    {"复制", n_copy, 1, 1}, {"copy", n_copy, 1, 1},
    {"格式", n_format, 1, -1}, {"format", n_format, 1, -1},
    {"抛", n_throw, 1, 1}, {"throw", n_throw, 1, 1}, {"raise", n_throw, 1, 1},
    /* 1.9.2：文件（QFS 扁平名字表） */
    {"读文件", n_qef_read, 1, 1}, {"readfile", n_qef_read, 1, 1},
    {"写文件", n_qef_write, 2, 2}, {"writefile", n_qef_write, 2, 2},
    {"追加文件", n_qef_append, 2, 2}, {"appendfile", n_qef_append, 2, 2},
    {"存在", n_qef_exists, 1, 1}, {"exists", n_qef_exists, 1, 1},
    {"删除文件", n_qef_del, 1, 1}, {"deletefile", n_qef_del, 1, 1},
    {"目录", n_qef_ls, 0, 0}, {"listdir", n_qef_ls, 0, 0},
    {"大小", n_qef_size, 1, 1}, {"filesize", n_qef_size, 1, 1},
    {"睡", n_qec_sleep, 1, 1}, {"sleep", n_qec_sleep, 1, 1},
    /* 1.9.3：画布 */
    {"开画布", n_qec_open, 2, 2}, {"openCanvas", n_qec_open, 2, 2},
    {"清屏", n_qec_clear, 0, 1}, {"clearCanvas", n_qec_clear, 0, 1},
    {"画线", n_qec_line, 4, 5}, {"line", n_qec_line, 4, 5},
    {"画矩形", n_qec_rect, 4, 5}, {"rect", n_qec_rect, 4, 5},
    {"画圆", n_qec_circle, 3, 4}, {"circle", n_qec_circle, 3, 4},
    {"画字", n_qec_text, 3, 4}, {"drawText", n_qec_text, 3, 4},
    /* 1.9.6：读回像素（核对画得对不对、取色） */
    {"读像素", n_qec_pixel, 2, 2}, {"readPixel", n_qec_pixel, 2, 2},
    /* 1.9.8：画布收点击（dsk 把卡片里的点击投给这块画布的主人） */
    {"读点击", n_qec_click, 0, 0}, {"readClick", n_qec_click, 0, 0},
    {"点击x", n_qec_click_x, 0, 0}, {"clickX", n_qec_click_x, 0, 0},
    {"点击y", n_qec_click_y, 0, 0}, {"clickY", n_qec_click_y, 0, 0},
    {"读松开", n_qec_up, 0, 0}, {"readUp", n_qec_up, 0, 0},
    {"松开x", n_qec_up_x, 0, 0}, {"upX", n_qec_up_x, 0, 0},
    {"松开y", n_qec_up_y, 0, 0}, {"upY", n_qec_up_y, 0, 0},
    {"读移动", n_qec_move, 0, 0}, {"readMove", n_qec_move, 0, 0},
    {"读滚轮", n_qec_wheel, 0, 0}, {"readWheel", n_qec_wheel, 0, 0},
    {"滚轮方向", n_qec_wheel_dir, 0, 0}, {"wheelDir", n_qec_wheel_dir, 0, 0},
    {"滚轮量", n_qec_wheel_n, 0, 0}, {"wheelDelta", n_qec_wheel_n, 0, 0},
    {"移动x", n_qec_move_x, 0, 0}, {"moveX", n_qec_move_x, 0, 0},
    {"移动y", n_qec_move_y, 0, 0}, {"moveY", n_qec_move_y, 0, 0},
    {NULL, NULL, 0, 0}
};

BVal bl_getnative(const char *name) {
    int i;
    BVal v;
    for (i = 0; NAT[i].name; i++) {
        if (strcmp(NAT[i].name, name) == 0) {
            v.t = BT_NATIVE;
            v.u.nat = &NAT[i];
            return v;
        }
    }
    bl_fail(bl_ln, "变量 %s 还没定义，先用 let 定义", name);
    return bl_null();
}

/* ---------------- 调用 ---------------- */

BVal bl_call(BVal f, BVal *a, int n, int ln) {
    if (f.t == BT_NATIVE) {
        arity(ln, f.u.nat, n);
        return f.u.nat->fn(a, n);
    }
    if (f.t == BT_FUNC) {
        BFn *fn = f.u.f;
        if (n > fn->np)
            bl_fail(ln, "函数 %s 最多 %d 个参数，给了 %d", fn->name, fn->np, n);
        return fn->fn(a, n);
    }
    bl_fail(ln, "%s不是函数，不能调用", bl_typename(f));
    return bl_null();
}

BVal bl_method(BVal recv, const char *name, BVal *a, int n, int ln) {
    BVal f = bl_getnative(name);
    BVal *args;
    BVal r;
    int i;
    args = m_alloc(sizeof(BVal) * (size_t)(n + 1));
    args[0] = recv;
    for (i = 0; i < n; i++) args[i + 1] = a[i];
    r = bl_call(f, args, n + 1, ln);
    free(args);
    return r;
}
EOF

wc -l "$out"
