/* B.L. 编译版运行时实现
 * 跟解释器共用同一套语义：数字只有一种，真就是 1、假就是 0
 * 语言 0.2：字典、切片、方法调用、50 个内置函数
 */

#include "blrt.h"
#include <stdarg.h>
#include <time.h>
#include <wchar.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <direct.h>
#else
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#endif

int bl_ln = 0;

/* ---------------- 异常 ---------------- */

#define BL_TRY_MAX 64
static jmp_buf g_jb[BL_TRY_MAX];
static int g_jd = 0;
static char g_jmsg[520];

int bl_try_enter(void) {
    if (g_jd >= BL_TRY_MAX) {
        fflush(stdout);
        fprintf(stderr, "错误：试 块嵌得太深了，最多 %d 层\n", BL_TRY_MAX);
        exit(1);
    }
    g_jd++;
    return g_jd;
}

jmp_buf *bl_try_buf(void) {
    return &g_jb[g_jd - 1];
}

int bl_try_level(void) {
    return g_jd;
}

void bl_try_leave(int level) {
    g_jd = (level < 0) ? 0 : (level > BL_TRY_MAX ? BL_TRY_MAX : level);
}

const char *bl_try_msg(void) {
    return g_jmsg;
}

static BStr *bl_text(BVal v, int quote);   /* 实现在下面 */

void bl_rethrow(BVal v) {
    BStr *t = bl_text(v, 0);
    bl_fail(0, "%s", t->p);
}

/* ---------------- 报错 ---------------- */

void bl_fail(int ln, const char *fmt, ...) {
    va_list ap;
    char b[460];
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    if (g_jd > 0) {
        /* 有 试 块接着：把话存起来跳过去 */
        snprintf(g_jmsg, sizeof(g_jmsg), "%s", b);
        fflush(stdout);
        longjmp(g_jb[g_jd - 1], 1);
    }
    fflush(stdout);
    if (ln > 0)
        fprintf(stderr, "错误：第 %d 行：%s\n", ln, b);
    else
        fprintf(stderr, "错误：%s\n", b);
    exit(1);
}

/* ---------------- 内存 ---------------- */

static void *m_alloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "内存不够了\n");
        exit(1);
    }
    return p;
}

static void *m_realloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        fprintf(stderr, "内存不够了\n");
        exit(1);
    }
    return q;
}

/* ---------------- UTF-8 ---------------- */

static int u8len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static int u8count(const char *p, int n) {
    int i = 0, c = 0;
    while (i < n) {
        i += u8len((unsigned char)p[i]);
        c++;
    }
    return c;
}

static int u8off(const char *p, int n, int ci) {
    int i = 0, c = 0;
    while (i < n && c < ci) {
        i += u8len((unsigned char)p[i]);
        c++;
    }
    return i;
}

/* ---------------- 构造 ---------------- */

BVal bl_null(void) {
    BVal v;
    v.t = BT_NULL;
    v.u.n = 0;
    return v;
}

BVal bl_num(double d) {
    BVal v;
    v.t = BT_NUM;
    v.u.n = d;
    return v;
}

/* 全程序唯一造字符串的地方：永远分配 n+1 字节，p[n] 写 0。
 * 所以每个 BStr 的 p 都能当普通 C 字符串用（blrt.h 里那条保证就靠这一处成立）。 */
BVal bl_str(const char *p, int n) {
    BVal v;
    BStr *s = m_alloc(sizeof(BStr));
    s->p = m_alloc((size_t)n + 1);
    if (n > 0) memcpy(s->p, p, (size_t)n);
    s->p[n] = 0;
    s->n = n;
    v.t = BT_STR;
    v.u.s = s;
    return v;
}

BVal bl_newlist(void) {
    BVal v;
    BList *l = m_alloc(sizeof(BList));
    l->n = 0;
    l->cap = 4;
    l->it = m_alloc(sizeof(BVal) * 4);
    v.t = BT_LIST;
    v.u.l = l;
    return v;
}

void bl_list_add(BVal v, BVal item) {
    BList *l;
    if (v.t != BT_LIST) bl_fail(bl_ln, "内部错误：往非列表里塞元素");
    l = v.u.l;
    if (l->n == l->cap) {
        l->cap = l->cap * 2;
        l->it = m_realloc(l->it, sizeof(BVal) * (size_t)l->cap);
    }
    l->it[l->n] = item;
    l->n = l->n + 1;
}

BVal bl_newdict(void) {
    BVal v;
    BDict *d = m_alloc(sizeof(BDict));
    d->n = 0;
    d->cap = 4;
    d->it = m_alloc(sizeof(BPair) * 4);
    v.t = BT_DICT;
    v.u.d = d;
    return v;
}

static int bl_dict_find(BDict *d, BVal k) {
    int i;
    for (i = 0; i < d->n; i++)
        if (bl_eq(d->it[i].k, k)) return i;
    return -1;
}

void bl_dict_set(BVal dv, BVal k, BVal v) {
    BDict *d;
    int i;
    if (dv.t != BT_DICT) bl_fail(bl_ln, "内部错误：往非字典里塞键值");
    d = dv.u.d;
    i = bl_dict_find(d, k);
    if (i >= 0) {
        d->it[i].v = v;
        return;
    }
    if (d->n == d->cap) {
        d->cap = d->cap * 2;
        d->it = m_realloc(d->it, sizeof(BPair) * (size_t)d->cap);
    }
    d->it[d->n].k = k;
    d->it[d->n].v = v;
    d->n = d->n + 1;
}

static int bl_dict_del(BDict *d, BVal k) {
    int i = bl_dict_find(d, k);
    if (i < 0) return 0;
    memmove(&d->it[i], &d->it[i + 1], sizeof(BPair) * (size_t)(d->n - i - 1));
    d->n = d->n - 1;
    return 1;
}

BVal bl_makefunc(BFnPtr fn, const char *name, int np) {
    BVal v;
    BFn *f = m_alloc(sizeof(BFn));
    int n = (int)strlen(name);
    f->fn = fn;
    f->name = m_alloc((size_t)n + 1);
    memcpy(f->name, name, (size_t)n + 1);
    f->np = np;
    v.t = BT_FUNC;
    v.u.f = f;
    return v;
}

/* ---------------- 判断与打印 ---------------- */

int bl_truth(BVal v) {
    if (v.t == BT_NULL) return 0;
    if (v.t == BT_NUM) return v.u.n != 0;
    if (v.t == BT_STR) return v.u.s->n > 0;
    if (v.t == BT_LIST) return v.u.l->n > 0;
    if (v.t == BT_DICT) return v.u.d->n > 0;
    return 1;
}

int bl_eq(BVal a, BVal b) {
    if (a.t != b.t) return 0;
    switch (a.t) {
    case BT_NULL: return 1;
    case BT_NUM: return a.u.n == b.u.n;
    case BT_STR:
        return a.u.s->n == b.u.s->n && memcmp(a.u.s->p, b.u.s->p, (size_t)a.u.s->n) == 0;
    case BT_LIST: {
        int i;
        if (a.u.l->n != b.u.l->n) return 0;
        for (i = 0; i < a.u.l->n; i++)
            if (!bl_eq(a.u.l->it[i], b.u.l->it[i])) return 0;
        return 1;
    }
    case BT_DICT: {
        int i;
        if (a.u.d->n != b.u.d->n) return 0;
        for (i = 0; i < a.u.d->n; i++) {
            int j = bl_dict_find(b.u.d, a.u.d->it[i].k);
            if (j < 0 || !bl_eq(a.u.d->it[i].v, b.u.d->it[j].v)) return 0;
        }
        return 1;
    }
    case BT_FUNC: return a.u.f == b.u.f;
    case BT_NATIVE: return a.u.nat == b.u.nat;
    }
    return 0;
}

const char *bl_typename(BVal v) {
    switch (v.t) {
    case BT_NULL: return "空";
    case BT_NUM: return "数字";
    case BT_STR: return "字符串";
    case BT_LIST: return "列表";
    case BT_DICT: return "字典";
    case BT_FUNC: return "函数";
    case BT_NATIVE: return "函数";
    }
    return "未知";
}

typedef struct {
    char *p;
    int n;
    int cap;
} Buf;

static void bput(Buf *b, const char *s, int n) {
    if (b->n + n + 1 > b->cap) {
        int cap = b->cap ? b->cap : 64;
        while (cap < b->n + n + 1) cap = cap * 2;
        b->p = m_realloc(b->p, (size_t)cap);
        b->cap = cap;
    }
    memcpy(b->p + b->n, s, (size_t)n);
    b->n = b->n + n;
    b->p[b->n] = 0;
}

static void bputs(Buf *b, const char *s) {
    bput(b, s, (int)strlen(s));
}

static void bputc(Buf *b, char c) {
    bput(b, &c, 1);
}

static void num_text(char *out, int cap, double d) {
    if (d != d) {
        snprintf(out, (size_t)cap, "非数字");
        return;
    }
    if (d == 0) d = fabs(d);
    if (d == floor(d) && fabs(d) < 1e15)
        snprintf(out, (size_t)cap, "%.0f", d);
    else
        snprintf(out, (size_t)cap, "%.15g", d);
}

/* 值 -> 文本。结果最后都走 bl_str()，所以返回的 p 也是 0 结尾的。
 * （1.9.4 的说明里曾写「不保证 0 结尾」，那是沿用的旧说法，实测不成立，1.9.5 改口。） */
static BStr *bl_text(BVal v, int quote) {
    Buf b;
    char tmp[40];
    int i;
    b.p = NULL;
    b.n = 0;
    b.cap = 0;
    switch (v.t) {
    case BT_NULL:
        bputs(&b, "空");
        break;
    case BT_NUM:
        num_text(tmp, (int)sizeof(tmp), v.u.n);
        bputs(&b, tmp);
        break;
    case BT_STR:
        if (quote) bputc(&b, '"');
        bput(&b, v.u.s->p, v.u.s->n);
        if (quote) bputc(&b, '"');
        break;
    case BT_LIST:
        bputc(&b, '[');
        for (i = 0; i < v.u.l->n; i++) {
            BStr *s;
            if (i > 0) bputs(&b, ", ");
            s = bl_text(v.u.l->it[i], 1);
            bput(&b, s->p, s->n);
        }
        bputc(&b, ']');
        break;
    case BT_DICT:
        bputc(&b, '{');
        for (i = 0; i < v.u.d->n; i++) {
            BStr *ks, *vs;
            if (i > 0) bputs(&b, ", ");
            ks = bl_text(v.u.d->it[i].k, 1);
            bput(&b, ks->p, ks->n);
            bputs(&b, ": ");
            vs = bl_text(v.u.d->it[i].v, 1);
            bput(&b, vs->p, vs->n);
        }
        bputc(&b, '}');
        break;
    case BT_FUNC:
        bputs(&b, "<函数 ");
        bputs(&b, v.u.f->name);
        bputc(&b, '>');
        break;
    case BT_NATIVE:
        bputs(&b, "<内置函数 ");
        bputs(&b, v.u.nat->name);
        bputc(&b, '>');
        break;
    }
    if (!b.p) return bl_str("", 0).u.s;
    return bl_str(b.p, b.n).u.s;
}

void bl_print_val(BVal v, int quote) {
    BStr *s = bl_text(v, quote);
    fwrite(s->p, 1, (size_t)s->n, stdout);
}

/* ---------------- 比较 ---------------- */

static int str_cmp(BStr *a, BStr *b) {
    int n = a->n < b->n ? a->n : b->n;
    int c = n > 0 ? memcmp(a->p, b->p, (size_t)n) : 0;
    if (c != 0) return c < 0 ? -1 : 1;
    if (a->n == b->n) return 0;
    return a->n < b->n ? -1 : 1;
}

static int cmp_val(BVal a, BVal b, int *ok) {
    *ok = 1;
    if (a.t == BT_NUM && b.t == BT_NUM) {
        if (a.u.n < b.u.n) return -1;
        if (a.u.n > b.u.n) return 1;
        return 0;
    }
    if (a.t == BT_STR && b.t == BT_STR) return str_cmp(a.u.s, b.u.s);
    *ok = 0;
    return 0;
}

/* 成员判断 */
static int contains(BVal o, BVal x) {
    int i;
    if (o.t == BT_LIST) {
        for (i = 0; i < o.u.l->n; i++)
            if (bl_eq(o.u.l->it[i], x)) return 1;
        return 0;
    }
    if (o.t == BT_STR) {
        if (x.t != BT_STR) return 0;
        if (x.u.s->n == 0) return 1;
        for (i = 0; i + x.u.s->n <= o.u.s->n; i++)
            if (memcmp(o.u.s->p + i, x.u.s->p, (size_t)x.u.s->n) == 0) return 1;
        return 0;
    }
    if (o.t == BT_DICT) return bl_dict_find(o.u.d, x) >= 0;
    return 0;
}

/* ---------------- 运算 ---------------- */

BVal bl_op(int op, BVal a, BVal b, int ln) {
    switch (op) {
    case BOP_ADD:
        if (a.t == BT_NUM && b.t == BT_NUM) return bl_num(a.u.n + b.u.n);
        if (a.t == BT_LIST && b.t == BT_LIST) {
            BVal r = bl_newlist();
            int i;
            for (i = 0; i < a.u.l->n; i++) bl_list_add(r, a.u.l->it[i]);
            for (i = 0; i < b.u.l->n; i++) bl_list_add(r, b.u.l->it[i]);
            return r;
        }
        if (a.t == BT_DICT && b.t == BT_DICT) {
            BVal r = bl_newdict();
            int i;
            for (i = 0; i < a.u.d->n; i++) bl_dict_set(r, a.u.d->it[i].k, a.u.d->it[i].v);
            for (i = 0; i < b.u.d->n; i++) bl_dict_set(r, b.u.d->it[i].k, b.u.d->it[i].v);
            return r;
        }
        if (a.t == BT_STR || b.t == BT_STR) {
            BStr *x = bl_text(a, 0);
            BStr *y = bl_text(b, 0);
            char *p = m_alloc((size_t)x->n + (size_t)y->n + 1);
            memcpy(p, x->p, (size_t)x->n);
            memcpy(p + x->n, y->p, (size_t)y->n);
            p[x->n + y->n] = 0;
            return bl_str(p, x->n + y->n);
        }
        bl_fail(ln, "%s和%s不能相加", bl_typename(a), bl_typename(b));

    case BOP_SUB:
    case BOP_MUL:
    case BOP_DIV:
    case BOP_MOD:
    case BOP_POW:
        if (a.t != BT_NUM || b.t != BT_NUM)
            bl_fail(ln, "这个运算两边都得是数字，现在左边是%s，右边是%s",
                    bl_typename(a), bl_typename(b));
        if (op == BOP_SUB) return bl_num(a.u.n - b.u.n);
        if (op == BOP_MUL) return bl_num(a.u.n * b.u.n);
        if (op == BOP_POW) return bl_num(pow(a.u.n, b.u.n));
        if (b.u.n == 0) bl_fail(ln, "除数不能是 0");
        if (op == BOP_DIV) return bl_num(a.u.n / b.u.n);
        return bl_num(fmod(a.u.n, b.u.n));

    case BOP_EQ: return bl_num(bl_eq(a, b) ? 1 : 0);
    case BOP_NE: return bl_num(bl_eq(a, b) ? 0 : 1);
    case BOP_IN: return bl_num(contains(b, a) ? 1 : 0);
    case BOP_NOTIN: return bl_num(contains(b, a) ? 0 : 1);

    case BOP_LT:
    case BOP_LE:
    case BOP_GT:
    case BOP_GE: {
        int c;
        double x = 0, y = 0;
        if (a.t == BT_NUM && b.t == BT_NUM) {
            x = a.u.n;
            y = b.u.n;
        } else if (a.t == BT_STR && b.t == BT_STR) {
            int r = str_cmp(a.u.s, b.u.s);
            x = r < 0 ? -1 : (r > 0 ? 1 : 0);
            y = 0;
        } else {
            bl_fail(ln, "%s和%s不能比大小", bl_typename(a), bl_typename(b));
        }
        if (x < y) c = -1;
        else if (x > y) c = 1;
        else c = 0;
        if (op == BOP_LT) return bl_num(c < 0 ? 1 : 0);
        if (op == BOP_LE) return bl_num(c <= 0 ? 1 : 0);
        if (op == BOP_GT) return bl_num(c > 0 ? 1 : 0);
        return bl_num(c >= 0 ? 1 : 0);
    }
    }
    bl_fail(ln, "内部错误：不认识的运算符");
    return bl_null();
}

BVal bl_un(int op, BVal a, int ln) {
    if (op == BOP_NOT) return bl_num(bl_truth(a) ? 0 : 1);
    if (a.t != BT_NUM) bl_fail(ln, "负号只能用在数字上，这个是%s", bl_typename(a));
    return bl_num(-a.u.n);
}

/* ---------------- 下标、切片、遍历 ---------------- */

BVal bl_index(BVal o, BVal i, int ln) {
    if (o.t == BT_DICT) {
        int k = bl_dict_find(o.u.d, i);
        if (k < 0) {
            BStr *s = bl_text(i, 0);
            bl_fail(ln, "字典里没有键 %s", s->p);
        }
        return o.u.d->it[k].v;
    }
    if (o.t != BT_LIST && o.t != BT_STR)
        bl_fail(ln, "%s不能用下标取值", bl_typename(o));
    if (i.t != BT_NUM) bl_fail(ln, "下标必须是数字，这个是%s", bl_typename(i));
    if (i.u.n != floor(i.u.n)) bl_fail(ln, "下标必须是整数");
    if (o.t == BT_LIST) {
        int len = o.u.l->n;
        int k = (int)i.u.n;
        if (k < 0) k = k + len;
        if (k < 0 || k >= len) bl_fail(ln, "下标 %d 越界了，这个列表只有 %d 项", (int)i.u.n, len);
        return o.u.l->it[k];
    } else {
        int cnt = u8count(o.u.s->p, o.u.s->n);
        int k = (int)i.u.n;
        int off, off2;
        if (k < 0) k = k + cnt;
        if (k < 0 || k >= cnt) bl_fail(ln, "下标 %d 越界了，这个字符串只有 %d 个字", (int)i.u.n, cnt);
        off = u8off(o.u.s->p, o.u.s->n, k);
        off2 = u8off(o.u.s->p, o.u.s->n, k + 1);
        return bl_str(o.u.s->p + off, off2 - off);
    }
}

void bl_setindex(BVal o, BVal i, BVal v, int ln) {
    int len, k;
    if (o.t == BT_DICT) {
        if (i.t != BT_STR && i.t != BT_NUM)
            bl_fail(ln, "字典的键只能是字符串或数字，这个是%s", bl_typename(i));
        bl_dict_set(o, i, v);
        return;
    }
    if (o.t != BT_LIST) bl_fail(ln, "%s不能用下标赋值", bl_typename(o));
    if (i.t != BT_NUM || i.u.n != floor(i.u.n)) bl_fail(ln, "下标必须是整数");
    len = o.u.l->n;
    k = (int)i.u.n;
    if (k < 0) k = k + len;
    if (k < 0 || k >= len) bl_fail(ln, "下标 %d 越界了，这个列表只有 %d 项", (int)i.u.n, len);
    o.u.l->it[k] = v;
}

BVal bl_slice(BVal o, BVal sv, BVal ev, int ln) {
    int cnt, s = 0, t;
    if (o.t != BT_LIST && o.t != BT_STR)
        bl_fail(ln, "%s不能切片", bl_typename(o));
    cnt = (o.t == BT_LIST) ? o.u.l->n : u8count(o.u.s->p, o.u.s->n);
    if (sv.t != BT_NULL) {
        if (sv.t != BT_NUM || sv.u.n != floor(sv.u.n)) bl_fail(ln, "切片的起点必须是整数");
        s = (int)sv.u.n;
        if (s < 0) s = s + cnt;
        if (s < 0) s = 0;
        if (s > cnt) s = cnt;
    }
    t = cnt;
    if (ev.t != BT_NULL) {
        if (ev.t != BT_NUM || ev.u.n != floor(ev.u.n)) bl_fail(ln, "切片的终点必须是整数");
        t = (int)ev.u.n;
        if (t < 0) t = t + cnt;
        if (t < 0) t = 0;
        if (t > cnt) t = cnt;
    }
    if (t < s) t = s;
    if (o.t == BT_LIST) {
        BVal r = bl_newlist();
        int i;
        for (i = s; i < t; i++) bl_list_add(r, o.u.l->it[i]);
        return r;
    }
    {
        int o1 = u8off(o.u.s->p, o.u.s->n, s);
        int o2 = u8off(o.u.s->p, o.u.s->n, t);
        return bl_str(o.u.s->p + o1, o2 - o1);
    }
}

int bl_iter_count(BVal v, int ln) {
    if (v.t == BT_LIST) return v.u.l->n;
    if (v.t == BT_DICT) return v.u.d->n;
    if (v.t == BT_STR) return u8count(v.u.s->p, v.u.s->n);
    bl_fail(ln, "for 只能遍历列表、字符串、字典，这个是%s", bl_typename(v));
    return 0;
}

BVal bl_iter_at(BVal v, int i, int ln) {
    (void)ln;
    if (v.t == BT_LIST) return v.u.l->it[i];
    if (v.t == BT_DICT) return v.u.d->it[i].k;
    {
        int o1 = u8off(v.u.s->p, v.u.s->n, i);
        int o2 = u8off(v.u.s->p, v.u.s->n, i + 1);
        return bl_str(v.u.s->p + o1, o2 - o1);
    }
}

/* 双变量遍历的第一项：列表是序号，字典是键，字符串是序号 */
BVal bl_iter2_a(BVal v, int i, int ln) {
    (void)ln;
    if (v.t == BT_LIST) return bl_num(i);
    if (v.t == BT_DICT) return v.u.d->it[i].k;
    return bl_num(i);
}

/* 双变量遍历的第二项：列表是元素，字典是值，字符串是那个字 */
BVal bl_iter2_b(BVal v, int i, int ln) {
    (void)ln;
    if (v.t == BT_LIST) return v.u.l->it[i];
    if (v.t == BT_DICT) return v.u.d->it[i].v;
    {
        int o1 = u8off(v.u.s->p, v.u.s->n, i);
        int o2 = u8off(v.u.s->p, v.u.s->n, i + 1);
        return bl_str(v.u.s->p + o1, o2 - o1);
    }
}

/* ---------------- 内置函数 ---------------- */

static int arity(int ln, BNat *nt, int n) {
    if (n < nt->min || (nt->max >= 0 && n > nt->max))
        bl_fail(ln, "内置函数 %s 的参数个数不对：给了 %d 个", nt->name, n);
    return 1;
}

static BVal n_print(BVal *a, int n) {
    int i;
    for (i = 0; i < n; i++) {
        if (i > 0) fputc(' ', stdout);
        bl_print_val(a[i], 0);
    }
    fputc('\n', stdout);
    return bl_null();
}

static BVal n_input(BVal *a, int n) {
    char buf[1024];
    int len;
    if (n > 0) {
        bl_print_val(a[0], 0);
        fflush(stdout);
    }
    if (!fgets(buf, sizeof(buf), stdin)) return bl_str("", 0);
    len = (int)strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[len - 1] = 0;
        len--;
    }
    return bl_str(buf, len);
}

static BVal n_len(BVal *a, int n) {
    (void)n;
    if (a[0].t == BT_STR) return bl_num(u8count(a[0].u.s->p, a[0].u.s->n));
    if (a[0].t == BT_LIST) return bl_num(a[0].u.l->n);
    if (a[0].t == BT_DICT) return bl_num(a[0].u.d->n);
    bl_fail(bl_ln, "长() 只能用在字符串、列表、字典上，这个是%s", bl_typename(a[0]));
    return bl_null();
}

static BVal n_range(BVal *a, int n) {
    double s, e, st = 1;
    int i, cnt;
    BVal r;
    if (a[0].t != BT_NUM || a[n - 1].t != BT_NUM)
        bl_fail(bl_ln, "范围() 的参数必须是数字");
    s = n == 1 ? 0 : a[0].u.n;
    e = n == 1 ? a[0].u.n : a[1].u.n;
    if (n == 3) {
        st = a[2].u.n;
        if (st == 0) bl_fail(bl_ln, "范围() 的步长不能是 0");
    }
    r = bl_newlist();
    if (st > 0) cnt = (int)ceil((e - s) / st);
    else cnt = (int)ceil((s - e) / -st);
    if (cnt < 0) cnt = 0;
    if (cnt > 1000000) bl_fail(bl_ln, "范围() 太大了，超过一百万个数");
    for (i = 0; i < cnt; i++) bl_list_add(r, bl_num(s + i * st));
    return r;
}

static BVal n_push(BVal *a, int n) {
    int i;
    if (a[0].t != BT_LIST)
        bl_fail(bl_ln, "追加() 的第一个参数必须是列表，这个是%s", bl_typename(a[0]));
    for (i = 1; i < n; i++) bl_list_add(a[0], a[i]);
    return a[0];
}

static BVal n_pop(BVal *a, int n) {
    if (a[0].t != BT_LIST)
        bl_fail(bl_ln, "弹出() 的参数必须是列表，这个是%s", bl_typename(a[0]));
    if (a[0].u.l->n == 0) bl_fail(bl_ln, "空列表没有东西可以弹出");
    if (n >= 2) {
        int k = (int)a[1].u.n;
        BVal v;
        if (k < 0) k = k + a[0].u.l->n;
        if (k < 0 || k >= a[0].u.l->n) bl_fail(bl_ln, "弹出() 的下标越界了");
        v = a[0].u.l->it[k];
        memmove(&a[0].u.l->it[k], &a[0].u.l->it[k + 1],
                sizeof(BVal) * (size_t)(a[0].u.l->n - k - 1));
        a[0].u.l->n = a[0].u.l->n - 1;
        return v;
    }
    a[0].u.l->n = a[0].u.l->n - 1;
    return a[0].u.l->it[a[0].u.l->n];
}

static BVal n_num(BVal *a, int n) {
    (void)n;
    if (a[0].t == BT_NUM) return a[0];
    if (a[0].t == BT_STR) {
        const char *p = a[0].u.s->p;
        char *end;
        double d = strtod(p, &end);
        while (*end == ' ') end++;
        if (end == p || *end != 0) bl_fail(bl_ln, "%s 不是数字", p);
        return bl_num(d);
    }
    bl_fail(bl_ln, "数() 不能把%s转成数字", bl_typename(a[0]));
    return bl_null();
}

static BVal n_str(BVal *a, int n) {
    BStr *s;
    (void)n;
    s = bl_text(a[0], 0);
    return bl_str(s->p, s->n);
}

static BVal n_type(BVal *a, int n) {
    (void)n;
    return bl_str(bl_typename(a[0]), (int)strlen(bl_typename(a[0])));
}

static BVal n_abs(BVal *a, int n) {
    (void)n;
    if (a[0].t != BT_NUM) bl_fail(bl_ln, "绝对值() 只能用在数字上，这个是%s", bl_typename(a[0]));
    return bl_num(fabs(a[0].u.n));
}

static BVal n_min(BVal *a, int n) {
    BVal best;
    int i, ok;
    if (n == 1 && a[0].t == BT_LIST) {
        if (a[0].u.l->n == 0) bl_fail(bl_ln, "空列表没有最小值");
        best = a[0].u.l->it[0];
        for (i = 1; i < a[0].u.l->n; i++)
            if (cmp_val(a[0].u.l->it[i], best, &ok) < 0 && ok) best = a[0].u.l->it[i];
        return best;
    }
    best = a[0];
    for (i = 1; i < n; i++)
        if (cmp_val(a[i], best, &ok) < 0 && ok) best = a[i];
    return best;
}

static BVal n_max(BVal *a, int n) {
    BVal best;
    int i, ok;
    if (n == 1 && a[0].t == BT_LIST) {
        if (a[0].u.l->n == 0) bl_fail(bl_ln, "空列表没有最大值");
        best = a[0].u.l->it[0];
        for (i = 1; i < a[0].u.l->n; i++)
            if (cmp_val(a[0].u.l->it[i], best, &ok) > 0 && ok) best = a[0].u.l->it[i];
        return best;
    }
    best = a[0];
    for (i = 1; i < n; i++)
        if (cmp_val(a[i], best, &ok) > 0 && ok) best = a[i];
    return best;
}

static BVal n_sum(BVal *a, int n) {
    double s = 0;
    int i;
    if (a[0].t != BT_LIST) bl_fail(bl_ln, "求和() 要的是列表，这个是%s", bl_typename(a[0]));
    for (i = 0; i < a[0].u.l->n; i++) {
        if (a[0].u.l->it[i].t != BT_NUM)
            bl_fail(bl_ln, "求和() 的列表里只能放数字，第 %d 项是%s",
                    i + 1, bl_typename(a[0].u.l->it[i]));
        s = s + a[0].u.l->it[i].u.n;
    }
    if (n >= 2 && a[1].t == BT_NUM) s = s + a[1].u.n;
    return bl_num(s);
}

static BVal n_sorted(BVal *a, int n) {
    BVal r;
    int i, j, ok, desc = 0;
    if (a[0].t != BT_LIST) bl_fail(bl_ln, "排序() 要的是列表，这个是%s", bl_typename(a[0]));
    if (n >= 2) desc = bl_truth(a[1]);
    r = bl_newlist();
    for (i = 0; i < a[0].u.l->n; i++) bl_list_add(r, a[0].u.l->it[i]);
    for (i = 1; i < r.u.l->n; i++) {
        BVal t = r.u.l->it[i];
        j = i - 1;
        while (j >= 0) {
            int c = cmp_val(r.u.l->it[j], t, &ok);
            if (!ok) bl_fail(bl_ln, "排序() 里只能放同一类东西（全是数字或者全是字符串）");
            if (desc ? (c < 0) : (c > 0)) {
                r.u.l->it[j + 1] = r.u.l->it[j];
                j--;
            } else break;
        }
        r.u.l->it[j + 1] = t;
    }
    return r;
}

static BVal n_reversed(BVal *a, int n) {
    int i;
    (void)n;
    if (a[0].t == BT_LIST) {
        BVal r = bl_newlist();
        for (i = a[0].u.l->n - 1; i >= 0; i--) bl_list_add(r, a[0].u.l->it[i]);
        return r;
    }
    if (a[0].t == BT_STR) {
        int cnt = u8count(a[0].u.s->p, a[0].u.s->n);
        char *b = m_alloc((size_t)a[0].u.s->n + 1);
        int at2 = 0;
        for (i = cnt - 1; i >= 0; i--) {
            int o1 = u8off(a[0].u.s->p, a[0].u.s->n, i);
            int o2 = u8off(a[0].u.s->p, a[0].u.s->n, i + 1);
            memcpy(b + at2, a[0].u.s->p + o1, (size_t)(o2 - o1));
            at2 += o2 - o1;
        }
        b[at2] = 0;
        return bl_str(b, at2);
    }
    bl_fail(bl_ln, "倒序() 只能用在列表或字符串上，这个是%s", bl_typename(a[0]));
    return bl_null();
}

static BVal n_join(BVal *a, int n) {
    BStr *sep;
    int i, bn = 0, cap;
    char *b;
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "合并() 的第一个参数是分隔符，要字符串");
    if (a[1].t != BT_LIST) bl_fail(bl_ln, "合并() 的第二个参数要列表");
    sep = a[0].u.s;
    cap = 64;
    b = m_alloc((size_t)cap);
    b[0] = 0;
    for (i = 0; i < a[1].u.l->n; i++) {
        BStr *s = bl_text(a[1].u.l->it[i], 0);
        int need = bn + sep->n + s->n + 1;
        if (need > cap) {
            while (cap < need) cap = cap * 2;
            b = m_realloc(b, (size_t)cap);
        }
        if (i > 0) {
            memcpy(b + bn, sep->p, (size_t)sep->n);
            bn += sep->n;
        }
        memcpy(b + bn, s->p, (size_t)s->n);
        bn += s->n;
        b[bn] = 0;
    }
    return bl_str(b, bn);
}

static BVal n_split(BVal *a, int n) {
    BVal r = bl_newlist();
    BStr *s;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "切分() 要的是字符串，这个是%s", bl_typename(a[0]));
    s = a[0].u.s;
    if (n < 2 || a[1].t == BT_NULL) {
        int i = 0;
        while (i < s->n) {
            int st;
            while (i < s->n && (s->p[i] == ' ' || s->p[i] == '\t' || s->p[i] == '\r' || s->p[i] == '\n')) i++;
            st = i;
            while (i < s->n && !(s->p[i] == ' ' || s->p[i] == '\t' || s->p[i] == '\r' || s->p[i] == '\n')) i++;
            if (i > st) bl_list_add(r, bl_str(s->p + st, i - st));
        }
        return r;
    }
    {
        BStr *sep = a[1].u.s;
        int i = 0, st = 0;
        if (sep->n == 0) bl_fail(bl_ln, "切分() 的分隔符不能是空字符串");
        while (i + sep->n <= s->n) {
            if (memcmp(s->p + i, sep->p, (size_t)sep->n) == 0) {
                bl_list_add(r, bl_str(s->p + st, i - st));
                i += sep->n;
                st = i;
            } else i++;
        }
        bl_list_add(r, bl_str(s->p + st, s->n - st));
        return r;
    }
}

static BVal n_replace(BVal *a, int n) {
    BStr *s, *x, *y;
    char *b;
    int bn = 0, cap, i = 0;
    (void)n;
    if (a[0].t != BT_STR || a[1].t != BT_STR || a[2].t != BT_STR)
        bl_fail(bl_ln, "替换() 三个参数都得是字符串");
    s = a[0].u.s; x = a[1].u.s; y = a[2].u.s;
    if (x->n == 0) bl_fail(bl_ln, "替换() 的旧内容不能是空字符串");
    cap = s->n + 16;
    b = m_alloc((size_t)cap);
    while (i + x->n <= s->n) {
        if (memcmp(s->p + i, x->p, (size_t)x->n) == 0) {
            if (bn + y->n + 1 > cap) {
                while (cap < bn + y->n + 1) cap = cap * 2;
                b = m_realloc(b, (size_t)cap);
            }
            memcpy(b + bn, y->p, (size_t)y->n);
            bn += y->n;
            i += x->n;
        } else {
            if (bn + 2 > cap) {
                cap = cap * 2;
                b = m_realloc(b, (size_t)cap);
            }
            b[bn++] = s->p[i++];
        }
    }
    while (i < s->n) {
        if (bn + 2 > cap) {
            cap = cap * 2;
            b = m_realloc(b, (size_t)cap);
        }
        b[bn++] = s->p[i++];
    }
    b[bn] = 0;
    return bl_str(b, bn);
}

static BVal n_find(BVal *a, int n) {
    BStr *s, *x;
    int i;
    (void)n;
    if (a[0].t != BT_STR || a[1].t != BT_STR) bl_fail(bl_ln, "查找() 两个参数都得是字符串");
    s = a[0].u.s;
    x = a[1].u.s;
    for (i = 0; i + x->n <= s->n; i++)
        if (memcmp(s->p + i, x->p, (size_t)x->n) == 0) return bl_num(u8count(s->p, i));
    return bl_num(-1);
}

static BVal n_strip(BVal *a, int n) {
    BStr *s;
    int st = 0, e;
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "去空() 要的是字符串");
    s = a[0].u.s;
    e = s->n;
    while (st < e && (s->p[st] == ' ' || s->p[st] == '\t' || s->p[st] == '\r' || s->p[st] == '\n')) st++;
    while (e > st && (s->p[e - 1] == ' ' || s->p[e - 1] == '\t' || s->p[e - 1] == '\r' || s->p[e - 1] == '\n')) e--;
    return bl_str(s->p + st, e - st);
}

static BVal n_upper(BVal *a, int n) {
    BStr *s;
    char *b;
    int i;
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "大写() 要的是字符串");
    s = a[0].u.s;
    b = m_alloc((size_t)s->n + 1);
    for (i = 0; i < s->n; i++) {
        char c = s->p[i];
        b[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
    }
    b[s->n] = 0;
    return bl_str(b, s->n);
}

static BVal n_lower(BVal *a, int n) {
    BStr *s;
    char *b;
    int i;
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "小写() 要的是字符串");
    s = a[0].u.s;
    b = m_alloc((size_t)s->n + 1);
    for (i = 0; i < s->n; i++) {
        char c = s->p[i];
        b[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }
    b[s->n] = 0;
    return bl_str(b, s->n);
}

static BVal n_startswith(BVal *a, int n) {
    BStr *s, *x;
    (void)n;
    if (a[0].t != BT_STR || a[1].t != BT_STR) bl_fail(bl_ln, "开头() 两个参数都得是字符串");
    s = a[0].u.s; x = a[1].u.s;
    if (x->n > s->n) return bl_num(0);
    return bl_num(memcmp(s->p, x->p, (size_t)x->n) == 0 ? 1 : 0);
}

static BVal n_endswith(BVal *a, int n) {
    BStr *s, *x;
    (void)n;
    if (a[0].t != BT_STR || a[1].t != BT_STR) bl_fail(bl_ln, "结尾() 两个参数都得是字符串");
    s = a[0].u.s; x = a[1].u.s;
    if (x->n > s->n) return bl_num(0);
    return bl_num(memcmp(s->p + s->n - x->n, x->p, (size_t)x->n) == 0 ? 1 : 0);
}

static BVal n_int(BVal *a, int n) {
    (void)n;
    if (a[0].t == BT_NUM) return bl_num(a[0].u.n < 0 ? ceil(a[0].u.n) : floor(a[0].u.n));
    if (a[0].t == BT_STR) {
        double d = atof(a[0].u.s->p);
        return bl_num(d < 0 ? ceil(d) : floor(d));
    }
    bl_fail(bl_ln, "整数() 不能把%s转成数字", bl_typename(a[0]));
    return bl_null();
}

static BVal n_float(BVal *a, int n) {
    (void)n;
    if (a[0].t == BT_NUM) return a[0];
    if (a[0].t == BT_STR) return bl_num(atof(a[0].u.s->p));
    bl_fail(bl_ln, "小数() 不能把%s转成数字", bl_typename(a[0]));
    return bl_null();
}

static BVal n_round(BVal *a, int n) {
    double d, f;
    int k = 0;
    if (a[0].t != BT_NUM) bl_fail(bl_ln, "四舍五入() 要的是数字");
    if (n >= 2) k = (int)a[1].u.n;
    f = pow(10, k);
    d = a[0].u.n * f;
    d = d < 0 ? -floor(-d + 0.5) : floor(d + 0.5);
    return bl_num(d / f);
}

static BVal n_sqrt(BVal *a, int n) {
    (void)n;
    if (a[0].t != BT_NUM || a[0].u.n < 0) bl_fail(bl_ln, "根号() 要一个非负数字");
    return bl_num(sqrt(a[0].u.n));
}

static BVal n_pow(BVal *a, int n) {
    (void)n;
    if (a[0].t != BT_NUM || a[1].t != BT_NUM) bl_fail(bl_ln, "幂() 两个参数都得是数字");
    return bl_num(pow(a[0].u.n, a[1].u.n));
}

static BVal n_rand(BVal *a, int n) {
    (void)a; (void)n;
    return bl_num((double)rand() / (double)RAND_MAX);
}

static BVal n_randint(BVal *a, int n) {
    int lo, hi;
    (void)n;
    if (a[0].t != BT_NUM || a[1].t != BT_NUM) bl_fail(bl_ln, "随机整数() 两个参数都得是数字");
    lo = (int)a[0].u.n;
    hi = (int)a[1].u.n;
    if (hi < lo) {
        int t = lo; lo = hi; hi = t;
    }
    return bl_num(lo + rand() % (hi - lo + 1));
}

static BVal n_time(BVal *a, int n) {
    (void)a; (void)n;
    return bl_num((double)time(NULL));
}

static BVal n_now(BVal *a, int n) {
    time_t t = time(NULL);
    struct tm *tmv;
    char b[64];
    (void)a; (void)n;
    tmv = localtime(&t);
    snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d:%02d",
             tmv->tm_year + 1900, tmv->tm_mon + 1, tmv->tm_mday,
             tmv->tm_hour, tmv->tm_min, tmv->tm_sec);
    return bl_str(b, (int)strlen(b));
}

static BVal n_enumerate(BVal *a, int n) {
    BVal r = bl_newlist();
    int i;
    (void)n;
    if (a[0].t == BT_LIST) {
        for (i = 0; i < a[0].u.l->n; i++) {
            BVal p = bl_newlist();
            bl_list_add(p, bl_num(i));
            bl_list_add(p, a[0].u.l->it[i]);
            bl_list_add(r, p);
        }
        return r;
    }
    if (a[0].t == BT_DICT) {
        for (i = 0; i < a[0].u.d->n; i++) {
            BVal p = bl_newlist();
            bl_list_add(p, bl_num(i));
            bl_list_add(p, a[0].u.d->it[i].k);
            bl_list_add(r, p);
        }
        return r;
    }
    bl_fail(bl_ln, "枚举() 只能用在列表或字典上");
    return bl_null();
}

static BVal n_zip(BVal *a, int n) {
    BVal r = bl_newlist();
    int i, cnt;
    (void)n;
    if (a[0].t != BT_LIST || a[1].t != BT_LIST) bl_fail(bl_ln, "拉链() 两个参数都得是列表");
    cnt = a[0].u.l->n < a[1].u.l->n ? a[0].u.l->n : a[1].u.l->n;
    for (i = 0; i < cnt; i++) {
        BVal p = bl_newlist();
        bl_list_add(p, a[0].u.l->it[i]);
        bl_list_add(p, a[1].u.l->it[i]);
        bl_list_add(r, p);
    }
    return r;
}

static BVal n_any(BVal *a, int n) {
    int i;
    (void)n;
    if (a[0].t != BT_LIST) bl_fail(bl_ln, "任一() 要的是列表");
    for (i = 0; i < a[0].u.l->n; i++)
        if (bl_truth(a[0].u.l->it[i])) return bl_num(1);
    return bl_num(0);
}

static BVal n_all(BVal *a, int n) {
    int i;
    (void)n;
    if (a[0].t != BT_LIST) bl_fail(bl_ln, "全部() 要的是列表");
    for (i = 0; i < a[0].u.l->n; i++)
        if (!bl_truth(a[0].u.l->it[i])) return bl_num(0);
    return bl_num(1);
}

static BVal n_chr(BVal *a, int n) {
    unsigned cp;
    char b[8];
    int bn = 0;
    (void)n;
    if (a[0].t != BT_NUM) bl_fail(bl_ln, "字符() 要的是数字（码点）");
    cp = (unsigned)a[0].u.n;
    if (cp < 0x80) {
        b[bn++] = (char)cp;
    } else if (cp < 0x800) {
        b[bn++] = (char)(0xC0 | (cp >> 6));
        b[bn++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        b[bn++] = (char)(0xE0 | (cp >> 12));
        b[bn++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[bn++] = (char)(0x80 | (cp & 0x3F));
    } else {
        b[bn++] = (char)(0xF0 | (cp >> 18));
        b[bn++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[bn++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[bn++] = (char)(0x80 | (cp & 0x3F));
    }
    return bl_str(b, bn);
}

static BVal n_ord(BVal *a, int n) {
    const unsigned char *p;
    int len;
    unsigned cp;
    (void)n;
    if (a[0].t != BT_STR || a[0].u.s->n == 0) bl_fail(bl_ln, "序号() 要一个非空字符串");
    p = (const unsigned char *)a[0].u.s->p;
    len = u8len(p[0]);
    if (len == 1) cp = p[0];
    else if (len == 2) cp = ((unsigned)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    else if (len == 3) cp = ((unsigned)(p[0] & 0x0F) << 12) | ((unsigned)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    else cp = ((unsigned)(p[0] & 0x07) << 18) | ((unsigned)(p[1] & 0x3F) << 12) |
              ((unsigned)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
    return bl_num((double)cp);
}

static BVal n_hex(BVal *a, int n) {
    char b[64];
    (void)n;
    if (a[0].t != BT_NUM) bl_fail(bl_ln, "十六进制() 要的是数字");
    snprintf(b, sizeof(b), "0x%llx", (unsigned long long)(long long)a[0].u.n);
    return bl_str(b, (int)strlen(b));
}

static BVal n_bin(BVal *a, int n) {
    char b[80];
    unsigned long long v;
    int i = 0;
    (void)n;
    if (a[0].t != BT_NUM) bl_fail(bl_ln, "二进制() 要的是数字");
    v = (unsigned long long)(long long)a[0].u.n;
    if (v == 0) return bl_str("0b0", 3);
    {
        char t[70];
        int j;
        while (v && i < 63) {
            t[i++] = (char)('0' + (v & 1));
            v >>= 1;
        }
        b[0] = '0';
        b[1] = 'b';
        for (j = 0; j < i; j++) b[2 + j] = t[i - 1 - j];
        b[2 + i] = 0;
    }
    return bl_str(b, (int)strlen(b));
}

static BVal n_keys(BVal *a, int n) {
    BVal r = bl_newlist();
    int i;
    (void)n;
    if (a[0].t != BT_DICT) bl_fail(bl_ln, "键() 要的是字典，这个是%s", bl_typename(a[0]));
    for (i = 0; i < a[0].u.d->n; i++) bl_list_add(r, a[0].u.d->it[i].k);
    return r;
}

static BVal n_values(BVal *a, int n) {
    BVal r = bl_newlist();
    int i;
    (void)n;
    if (a[0].t != BT_DICT) bl_fail(bl_ln, "值() 要的是字典，这个是%s", bl_typename(a[0]));
    for (i = 0; i < a[0].u.d->n; i++) bl_list_add(r, a[0].u.d->it[i].v);
    return r;
}

static BVal n_items(BVal *a, int n) {
    BVal r = bl_newlist();
    int i;
    (void)n;
    if (a[0].t != BT_DICT && a[0].t != BT_LIST)
        bl_fail(bl_ln, "项() 要的是字典或列表，这个是%s", bl_typename(a[0]));
    if (a[0].t == BT_DICT) {
        for (i = 0; i < a[0].u.d->n; i++) {
            BVal p = bl_newlist();
            bl_list_add(p, a[0].u.d->it[i].k);
            bl_list_add(p, a[0].u.d->it[i].v);
            bl_list_add(r, p);
        }
        return r;
    }
    for (i = 0; i < a[0].u.l->n; i++) {
        BVal p = bl_newlist();
        bl_list_add(p, bl_num(i));
        bl_list_add(p, a[0].u.l->it[i]);
        bl_list_add(r, p);
    }
    return r;
}

static BVal n_get(BVal *a, int n) {
    int i;
    if (a[0].t != BT_DICT) bl_fail(bl_ln, "取() 要的是字典，这个是%s", bl_typename(a[0]));
    i = bl_dict_find(a[0].u.d, a[1]);
    if (i < 0) return n >= 3 ? a[2] : bl_null();
    return a[0].u.d->it[i].v;
}

static BVal n_remove(BVal *a, int n) {
    int i;
    (void)n;
    if (a[0].t == BT_LIST) {
        for (i = 0; i < a[0].u.l->n; i++) {
            if (bl_eq(a[0].u.l->it[i], a[1])) {
                memmove(&a[0].u.l->it[i], &a[0].u.l->it[i + 1],
                        sizeof(BVal) * (size_t)(a[0].u.l->n - i - 1));
                a[0].u.l->n = a[0].u.l->n - 1;
                return bl_num(1);
            }
        }
        return bl_num(0);
    }
    if (a[0].t == BT_DICT) return bl_num(bl_dict_del(a[0].u.d, a[1]) ? 1 : 0);
    bl_fail(bl_ln, "删() 只能用在列表或字典上，这个是%s", bl_typename(a[0]));
    return bl_null();
}

static BVal n_insert(BVal *a, int n) {
    int k;
    (void)n;
    if (a[0].t != BT_LIST) bl_fail(bl_ln, "插入() 的第一个参数必须是列表");
    k = (int)a[1].u.n;
    if (k < 0) k = 0;
    if (k > a[0].u.l->n) k = a[0].u.l->n;
    bl_list_add(a[0], bl_null());
    memmove(&a[0].u.l->it[k + 1], &a[0].u.l->it[k], sizeof(BVal) * (size_t)(a[0].u.l->n - k - 1));
    a[0].u.l->it[k] = a[2];
    return a[0];
}

static BVal n_clear(BVal *a, int n) {
    (void)n;
    if (a[0].t == BT_LIST) {
        a[0].u.l->n = 0;
        return bl_null();
    }
    if (a[0].t == BT_DICT) {
        a[0].u.d->n = 0;
        return bl_null();
    }
    bl_fail(bl_ln, "清() 只能用在列表或字典上，这个是%s", bl_typename(a[0]));
    return bl_null();
}

static BVal n_copy(BVal *a, int n) {
    int i;
    (void)n;
    if (a[0].t == BT_LIST) {
        BVal r = bl_newlist();
        for (i = 0; i < a[0].u.l->n; i++) bl_list_add(r, a[0].u.l->it[i]);
        return r;
    }
    if (a[0].t == BT_DICT) {
        BVal r = bl_newdict();
        for (i = 0; i < a[0].u.d->n; i++) bl_dict_set(r, a[0].u.d->it[i].k, a[0].u.d->it[i].v);
        return r;
    }
    bl_fail(bl_ln, "复制() 只能用在列表或字典上，这个是%s", bl_typename(a[0]));
    return bl_null();
}

static BVal n_format(BVal *a, int n) {
    BStr *s;
    char *b;
    int bn = 0, cap, i = 0, ai = 1;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "格式() 的第一个参数要是字符串");
    s = a[0].u.s;
    cap = s->n + 64;
    b = m_alloc((size_t)cap);
    while (i < s->n) {
        if (s->p[i] == '{' && i + 1 < s->n && s->p[i + 1] == '}' && ai < n) {
            BStr *t = bl_text(a[ai], 0);
            if (bn + t->n + 1 > cap) {
                while (cap < bn + t->n + 1) cap = cap * 2;
                b = m_realloc(b, (size_t)cap);
            }
            memcpy(b + bn, t->p, (size_t)t->n);
            bn += t->n;
            ai++;
            i += 2;
            continue;
        }
        if (bn + 2 > cap) {
            cap = cap * 2;
            b = m_realloc(b, (size_t)cap);
        }
        b[bn++] = s->p[i++];
    }
    b[bn] = 0;
    return bl_str(b, bn);
}

/* ---------------- 文件 ---------------- */

static FILE *blf_open(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t wp[1024], wm[16];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wp, 1024) <= 0) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, mode, -1, wm, 16);
    return _wfopen(wp, wm);
#else
    return fopen(path, mode);
#endif
}

static char *read_all(const char *path, int *outn) {
    FILE *f = blf_open(path, "rb");
    long sz;
    char *buf;
    int n, i, j;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    buf = m_alloc((size_t)sz + 1);
    n = (int)fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (n < 0) n = 0;
    buf[n] = 0;
    for (i = 0, j = 0; i < n; i++) {
        if (buf[i] == '\r' && i + 1 < n && buf[i + 1] == '\n') continue;
        buf[j++] = buf[i];
    }
    buf[j] = 0;
    *outn = j;
    return buf;
}

static BVal n_readfile(BVal *a, int n) {
    char *b;
    int len = 0;
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "读文件()的第一个参数要是路径（字符串），这个是%s", bl_typename(a[0]));
    b = read_all(a[0].u.s->p, &len);
    if (!b) bl_fail(bl_ln, "打不开文件 %s（不存在，或者没有权限）", a[0].u.s->p);
    return bl_str(b, len);
}

static BVal write_bytes(BVal *a, const char *mode, const char *who) {
    FILE *f;
    BStr *t;
    int w;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "%s的第一个参数要是路径（字符串）", who);
    t = bl_text(a[1], 0);
    f = blf_open(a[0].u.s->p, mode);
    if (!f) bl_fail(bl_ln, "%s打不开文件 %s（目录不存在，或者没权限）", who, a[0].u.s->p);
    w = (int)fwrite(t->p, 1, (size_t)t->n, f);
    fclose(f);
    if (w != t->n) bl_fail(bl_ln, "%s只写进去 %d 个字节，本来要写 %d 个", who, w, t->n);
    return bl_num(w);
}

static BVal n_writefile(BVal *a, int n) {
    (void)n;
    return write_bytes(a, "wb", "写文件() ");
}

static BVal n_appendfile(BVal *a, int n) {
    (void)n;
    return write_bytes(a, "ab", "追加文件() ");
}

static BVal n_readlines(BVal *a, int n) {
    char *b;
    int len = 0, i, st = 0;
    BVal r;
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "读行()的第一个参数要是路径（字符串）");
    b = read_all(a[0].u.s->p, &len);
    if (!b) bl_fail(bl_ln, "打不开文件 %s（不存在，或者没有权限）", a[0].u.s->p);
    r = bl_newlist();
    for (i = 0; i <= len; i++) {
        if (i == len || b[i] == '\n') {
            if (i > st || i < len) bl_list_add(r, bl_str(b + st, i - st));
            st = i + 1;
        }
    }
    return r;
}

static BVal n_writelines(BVal *a, int n) {
    FILE *f;
    int i;
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "写行()的第一个参数要是路径（字符串）");
    f = blf_open(a[0].u.s->p, "wb");
    if (!f) bl_fail(bl_ln, "写行() 打不开文件 %s", a[0].u.s->p);
    if (a[1].t == BT_LIST) {
        for (i = 0; i < a[1].u.l->n; i++) {
            BStr *t = bl_text(a[1].u.l->it[i], 0);
            fwrite(t->p, 1, (size_t)t->n, f);
            fputc('\n', f);
        }
        fclose(f);
        return bl_num(a[1].u.l->n);
    }
    {
        BStr *t = bl_text(a[1], 0);
        fwrite(t->p, 1, (size_t)t->n, f);
        fputc('\n', f);
    }
    fclose(f);
    return bl_num(1);
}

static BVal n_exists(BVal *a, int n) {
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "存在()的参数要是路径（字符串）");
#ifdef _WIN32
    {
        wchar_t wp[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, a[0].u.s->p, -1, wp, 1024) <= 0) return bl_num(0);
        return bl_num(GetFileAttributesW(wp) != INVALID_FILE_ATTRIBUTES ? 1 : 0);
    }
#else
    return bl_num(access(a[0].u.s->p, 0) == 0 ? 1 : 0);
#endif
}

static BVal n_filedel(BVal *a, int n) {
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "删除文件()的参数要是路径（字符串）");
#ifdef _WIN32
    {
        wchar_t wp[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, a[0].u.s->p, -1, wp, 1024) <= 0) return bl_num(0);
        return bl_num(_wremove(wp) == 0 ? 1 : 0);
    }
#else
    return bl_num(remove(a[0].u.s->p) == 0 ? 1 : 0);
#endif
}

static BVal n_filesize(BVal *a, int n) {
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "大小()的参数要是路径（字符串）");
#ifdef _WIN32
    {
        wchar_t wp[1024];
        WIN32_FILE_ATTRIBUTE_DATA d;
        if (MultiByteToWideChar(CP_UTF8, 0, a[0].u.s->p, -1, wp, 1024) <= 0) return bl_num(-1);
        if (!GetFileAttributesExW(wp, GetFileExInfoStandard, &d)) return bl_num(-1);
        return bl_num((double)((unsigned long long)d.nFileSizeHigh << 32 | d.nFileSizeLow));
    }
#else
    {
        struct stat st;
        if (stat(a[0].u.s->p, &st) != 0) return bl_num(-1);
        return bl_num((double)st.st_size);
    }
#endif
}

static BVal n_listdir(BVal *a, int n) {
    BVal r = bl_newlist();
    const char *p;
    (void)n;
    if (a[0].t != BT_STR && a[0].t != BT_NULL) bl_fail(bl_ln, "目录()的参数要是路径（字符串）");
    p = (a[0].t == BT_STR) ? a[0].u.s->p : ".";
#ifdef _WIN32
    {
        wchar_t wp[1024], pat[1100];
        WIN32_FIND_DATAW fd;
        HANDLE h;
        if (MultiByteToWideChar(CP_UTF8, 0, p, -1, wp, 1024) <= 0) return r;
        wcscpy(pat, wp);
        if (wcslen(pat) && pat[wcslen(pat) - 1] != L'\\' && pat[wcslen(pat) - 1] != L'/')
            wcscat(pat, L"\\");
        wcscat(pat, L"*");
        h = FindFirstFileW(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) bl_fail(bl_ln, "打不开目录 %s", p);
        do {
            char u8[1024];
            int k;
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            k = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, u8, 1024, NULL, NULL);
            if (k > 0) bl_list_add(r, bl_str(u8, k - 1));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
#else
    {
        DIR *d = opendir(p);
        struct dirent *de;
        if (!d) bl_fail(bl_ln, "打不开目录 %s", p);
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            bl_list_add(r, bl_str(de->d_name, (int)strlen(de->d_name)));
        }
        closedir(d);
    }
#endif
    return r;
}

static BVal n_mkdir(BVal *a, int n) {
    (void)n;
    if (a[0].t != BT_STR) bl_fail(bl_ln, "建目录()的参数要是路径（字符串）");
#ifdef _WIN32
    {
        wchar_t wp[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, a[0].u.s->p, -1, wp, 1024) <= 0) return bl_num(0);
        if (_wmkdir(wp) == 0) return bl_num(1);
        return bl_num(GetFileAttributesW(wp) != INVALID_FILE_ATTRIBUTES ? 1 : 0);
    }
#else
    if (mkdir(a[0].u.s->p, 0777) == 0) return bl_num(1);
    return bl_num(1);
#endif
}

static BVal n_cwd(BVal *a, int n) {
    (void)a;
    (void)n;
#ifdef _WIN32
    {
        wchar_t wd[1024];
        char u8[4096];
        int k;
        if (!_wgetcwd(wd, 1024)) return bl_str(".", 1);
        k = WideCharToMultiByte(CP_UTF8, 0, wd, -1, u8, 4096, NULL, NULL);
        return bl_str(u8, k > 0 ? k - 1 : 1);
    }
#else
    {
        char b[4096];
        if (!getcwd(b, sizeof b)) return bl_str(".", 1);
        return bl_str(b, (int)strlen(b));
    }
#endif
}

static BVal n_throw(BVal *a, int n) {
    BStr *t;
    if (n < 1) bl_fail(bl_ln, "抛() 要给它一句话，说明出了什么事");
    t = bl_text(a[0], 0);
    bl_fail(bl_ln, "%s", t->p);
    return bl_null();
}

/* ---------------- 1.4.0 窗口（第一版：开窗 / 放字 / 跑窗口） ---------------- */
#ifdef _WIN32
#include <windows.h>

#ifndef BL_NO_GUI
static HWND g_bw = NULL;
static char g_btitle[256] = "B.L.";
static char g_btext[2048] = "";

/* 1.5.0 画布：把画过的图形记下来，窗口每次重画时按记录重绘一遍 */
#define BL_SHAPE_MAX 512
typedef struct { int t, a, b, c, d; } BShape;
static BShape g_sh[BL_SHAPE_MAX];
static int g_shn = 0;

static void bl_paint(HWND h) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    int i;
    for (i = 0; i < g_shn; i++) {
        BShape s = g_sh[i];
        if (s.t == 0) {
            MoveToEx(dc, s.a, s.b, NULL);
            LineTo(dc, s.c, s.d);
        } else if (s.t == 1) {
            Rectangle(dc, s.a, s.b, s.a + s.c, s.b + s.d);
        } else if (s.t == 2) {
            Ellipse(dc, s.a - s.c, s.b - s.c, s.a + s.c, s.b + s.c);
        }
    }
    if (g_btext[0]) {
        wchar_t wt[2048];
        if (MultiByteToWideChar(CP_UTF8, 0, g_btext, -1, wt, 2047) > 0)
            TextOutW(dc, 24, 24, wt, (int)wcslen(wt));
    }
    EndPaint(h, &ps);
}

static int bl_iv(BVal v) {
    BVal t = n_num(&v, 1);
    return (int)t.u.n;
}

static LRESULT CALLBACK bl_wproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT:
        bl_paint(h);
        return 0;
    case WM_CREATE:
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == 2) DestroyWindow(h);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void bl_bwindow_create(void) {
    WNDCLASSEXW wc;
    HINSTANCE ins = GetModuleHandleW(NULL);
    wchar_t wt[512];
    int n;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = bl_wproc;
    wc.hInstance = ins;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"BLWin";
    RegisterClassExW(&wc);
    n = MultiByteToWideChar(CP_UTF8, 0, g_btitle, -1, wt, 511);
    if (n <= 0) wt[0] = 0;
    g_bw = CreateWindowExW(0, L"BLWin", wt, WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT, 540, 360,
                           NULL, NULL, ins, NULL);
    if (!g_bw) bl_fail(bl_ln, "开窗失败");
}

static BVal n_win_open(BVal *a, int n) {
    BStr *t;
    if (n >= 1) {
        t = bl_text(a[0], 0);
        snprintf(g_btitle, sizeof(g_btitle), "%s", t->p);
    }
    bl_bwindow_create();
    return bl_null();
}

static BVal n_win_text(BVal *a, int n) {
    BStr *t;
    wchar_t wt[2048];
    if (n < 1) bl_fail(bl_ln, "放字() 要给它一段文字");
    t = bl_text(a[0], 0);
    snprintf(g_btext, sizeof(g_btext), "%s", t->p);
    if (g_bw) InvalidateRect(g_bw, NULL, TRUE);
    return bl_null();
}

static BVal n_draw_clear(BVal *a, int n) {
    (void)a; (void)n;
    g_shn = 0;
    if (g_bw) InvalidateRect(g_bw, NULL, TRUE);
    return bl_null();
}

static BVal n_draw_line(BVal *a, int n) {
    if (n < 4) bl_fail(bl_ln, "画线() 要四个数：x1, y1, x2, y2");
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 0;
        s.a = bl_iv(a[0]); s.b = bl_iv(a[1]); s.c = bl_iv(a[2]); s.d = bl_iv(a[3]);
        g_sh[g_shn++] = s;
        if (g_bw) InvalidateRect(g_bw, NULL, TRUE);
    }
    return bl_null();
}

static BVal n_draw_rect(BVal *a, int n) {
    if (n < 4) bl_fail(bl_ln, "画矩形() 要四个数：x, y, 宽, 高");
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 1;
        s.a = bl_iv(a[0]); s.b = bl_iv(a[1]); s.c = bl_iv(a[2]); s.d = bl_iv(a[3]);
        g_sh[g_shn++] = s;
        if (g_bw) InvalidateRect(g_bw, NULL, TRUE);
    }
    return bl_null();
}

static BVal n_draw_circle(BVal *a, int n) {
    if (n < 3) bl_fail(bl_ln, "画圆() 要三个数：圆心 x, 圆心 y, 半径");
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 2;
        s.a = bl_iv(a[0]); s.b = bl_iv(a[1]); s.c = bl_iv(a[2]); s.d = 0;
        g_sh[g_shn++] = s;
        if (g_bw) InvalidateRect(g_bw, NULL, TRUE);
    }
    return bl_null();
}

#else
/* 瘦版（--lite）：窗口那套整段编掉，这里留同名空壳 */
/* bl_iv 原先在窗口段里，瘦版要留一份（Web 服务端要用） */
static int bl_iv(BVal v) { BVal t = n_num(&v, 1); return (int)t.u.n; }
static BVal n_win_open(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_win_text(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_clear(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_line(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_rect(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_circle(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
#endif

/* ---------------- 1.5.0 多线程（开线程 / 等线程） ---------------- */
static HANDLE g_th[64];
static int g_thn = 0;

static DWORD WINAPI bl_th_run(LPVOID p) {
    BFn *f = (BFn *)p;
    f->fn(NULL, 0);
    return 0;
}

static BVal n_spawn(BVal *a, int n) {
    if (n < 1) bl_fail(bl_ln, "开线程() 要给它一个函数");
    if (a[0].t != BT_FUNC) bl_fail(bl_ln, "开线程() 只认函数，别的类型不行");
    if (g_thn >= 64) bl_fail(bl_ln, "开线程()：同时最多 64 条线程");
    g_th[g_thn] = CreateThread(NULL, 0, bl_th_run, (LPVOID)a[0].u.f, 0, NULL);
    if (!g_th[g_thn]) bl_fail(bl_ln, "开线程()：线程起不来");
    g_thn++;
    return bl_null();
}

static BVal n_joinall(BVal *a, int n) {
    int i;
    (void)a; (void)n;
    if (g_thn > 0) {
        WaitForMultipleObjects((DWORD)g_thn, g_th, TRUE, INFINITE);
        for (i = 0; i < g_thn; i++) CloseHandle(g_th[i]);
        g_thn = 0;
    }
    return bl_null();
}

/* ---------------- 1.6.0 Web 服务端（开服务 / 设页面 / 停服务） ---------------- */
#ifdef _WIN32
#define BL_ROUTE_MAX 32
static SOCKET g_ls = INVALID_SOCKET;
static volatile int g_srv_run = 0;
static HANDLE g_srv_th = NULL;
static char g_rp[BL_ROUTE_MAX][128];
static char *g_rb[BL_ROUTE_MAX];
static int g_rn = 0;

static void bl_req(SOCKET c) {
    char req[2048], path[256], head[512], *body = NULL, *p1, *p2;
    int got, i, code = 404;
    got = recv(c, req, sizeof(req) - 1, 0);
    if (got <= 0) return;
    req[got] = 0;
    path[0] = 0;
    p1 = strchr(req, ' ');
    if (p1) { p2 = strchr(p1 + 1, ' '); if (p2) { int k = (int)(p2 - p1 - 1); if (k > 255) k = 255; memcpy(path, p1 + 1, k); path[k] = 0; } }
    for (i = 0; i < g_rn; i++) {
        if (strcmp(g_rp[i], path) == 0) { body = g_rb[i]; code = 200; break; }
    }
    if (!body) body = "<h1>404</h1><p>B.L. 服务端：没有这个页面</p>";
    snprintf(head, sizeof(head),
             "HTTP/1.1 %d %s\r\nContent-Type: text/html; charset=utf-8\r\n"
             "Content-Length: %d\r\nConnection: close\r\n\r\n",
             code, code == 200 ? "OK" : "Not Found", (int)strlen(body));
    send(c, head, (int)strlen(head), 0);
    send(c, body, (int)strlen(body), 0);
}

static DWORD WINAPI bl_srv_loop(LPVOID p) {
    (void)p;
    while (g_srv_run) {
        SOCKET c = accept(g_ls, NULL, NULL);
        if (c == INVALID_SOCKET) break;
        bl_req(c);
        closesocket(c);
    }
    return 0;
}

static BVal n_srv_start(BVal *a, int n) {
    struct sockaddr_in ad;
    unsigned short port;
    WSADATA wd;
    if (n < 1) bl_fail(bl_ln, "开服务() 要给它一个端口号");
    port = (unsigned short)bl_iv(a[0]);
    if (g_srv_run) bl_fail(bl_ln, "开服务()：已经有一个服务在跑了，先 停服务()");
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) bl_fail(bl_ln, "开服务()：网络库起不来");
    g_ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_ls == INVALID_SOCKET) bl_fail(bl_ln, "开服务()：socket 建不出来");
    memset(&ad, 0, sizeof(ad));
    ad.sin_family = AF_INET;
    ad.sin_addr.s_addr = INADDR_ANY;
    ad.sin_port = htons(port);
    if (bind(g_ls, (struct sockaddr *)&ad, sizeof(ad)) != 0)
        bl_fail(bl_ln, "开服务()：端口 %d 被占了或者不能用", (int)port);
    if (listen(g_ls, 16) != 0) bl_fail(bl_ln, "开服务()：监听不上");
    g_srv_run = 1;
    g_srv_th = CreateThread(NULL, 0, bl_srv_loop, NULL, 0, NULL);
    if (!g_srv_th) { g_srv_run = 0; bl_fail(bl_ln, "开服务()：服务线程起不来"); }
    return bl_null();
}

static BVal n_srv_route(BVal *a, int n) {
    BStr *pp, *bb;
    char path[128];
    int k;
    if (n < 2) bl_fail(bl_ln, "设页面() 要两样：路径 和 内容");
    if (g_rn >= BL_ROUTE_MAX) bl_fail(bl_ln, "设页面()：最多 %d 个页面", BL_ROUTE_MAX);
    pp = bl_text(a[0], 0);
    bb = bl_text(a[1], 0);
    k = pp->n < 127 ? pp->n : 127;
    memcpy(path, pp->p, k); path[k] = 0;
    if (path[0] != '/') bl_fail(bl_ln, "设页面()：路径要以 / 开头，比如 \"/\" 或 \"/api\"");
    snprintf(g_rp[g_rn], sizeof(g_rp[0]), "%s", path);
    g_rb[g_rn] = (char *)malloc((size_t)bb->n + 1);
    if (!g_rb[g_rn]) bl_fail(bl_ln, "设页面()：内存不够");
    memcpy(g_rb[g_rn], bb->p, (size_t)bb->n);
    g_rb[g_rn][bb->n] = 0;
    g_rn++;
    return bl_null();
}

static BVal n_srv_stop(BVal *a, int n) {
    int i;
    (void)a; (void)n;
    if (g_srv_run) {
        g_srv_run = 0;
        closesocket(g_ls);
        g_ls = INVALID_SOCKET;
        if (g_srv_th) { WaitForSingleObject(g_srv_th, 3000); CloseHandle(g_srv_th); g_srv_th = NULL; }
    }
    for (i = 0; i < g_rn; i++) { free(g_rb[i]); g_rb[i] = NULL; }
    g_rn = 0;
    return bl_null();
}
#endif

#ifndef BL_NO_GUI
/* ---------------- 1.6.0 三维（透视投影 + 旋转立方体线框） ---------------- */
static double g_camcx = 270, g_camcy = 170, g_camd = 600;

static void bl_proj(double x, double y, double z, int *ox, int *oy) {
    double s = g_camd / (g_camd + z);
    if (s < 0.01) s = 0.01;
    *ox = (int)(g_camcx + x * s);
    *oy = (int)(g_camcy + y * s);
}

static void bl_addline(int x1, int y1, int x2, int y2) {
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 0; s.a = x1; s.b = y1; s.c = x2; s.d = y2;
        g_sh[g_shn++] = s;
    }
}

static BVal n_set3d(BVal *a, int n) {
    if (n < 2) bl_fail(bl_ln, "设三维() 至少给两项：屏幕中心 x, 屏幕中心 y（第三项是视距）");
    g_camcx = (double)bl_iv(a[0]);
    g_camcy = (double)bl_iv(a[1]);
    if (n >= 3) g_camd = (double)bl_iv(a[2]);
    if (g_camd < 50) g_camd = 50;
    return bl_null();
}

static BVal n_line3d(BVal *a, int n) {
    int x1, y1, x2, y2;
    if (n < 6) bl_fail(bl_ln, "画三维线() 要六个数：x1,y1,z1,x2,y2,z2");
    bl_proj((double)bl_iv(a[0]), (double)bl_iv(a[1]), (double)bl_iv(a[2]), &x1, &y1);
    bl_proj((double)bl_iv(a[3]), (double)bl_iv(a[4]), (double)bl_iv(a[5]), &x2, &y2);
    bl_addline(x1, y1, x2, y2);
    if (g_bw) InvalidateRect(g_bw, NULL, TRUE);
    return bl_null();
}

static BVal n_cube3d(BVal *a, int n) {
    double ax, ay, h, cx, cy, cz, sx, cx2, sy, cy2, sz, cz2;
    double px[8], py[8], pz[8];
    int vx[8], vy[8];
    int edges[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},
                        {0,4},{1,5},{2,6},{3,7}};
    int i;
    if (n < 3) bl_fail(bl_ln, "画立方体() 要三项：绕X轴角度, 绕Y轴角度, 半边长");
    ax = (double)bl_iv(a[0]) * 3.14159265358979 / 180.0;
    ay = (double)bl_iv(a[1]) * 3.14159265358979 / 180.0;
    h  = (double)bl_iv(a[2]);
    sx = sin(ax); cx = cos(ax);
    sy = sin(ay); cy = cos(ay);
    for (i = 0; i < 8; i++) {
        double x = (i & 1) ? h : -h;
        double y = (i & 2) ? h : -h;
        double z = (i & 4) ? h : -h;
        double y1, z1, x2, z2;
        y1 = y * cx - z * sx;      /* 绕 X 轴转 */
        z1 = y * sx + z * cx;
        x2 = x * cy + z1 * sy;     /* 绕 Y 轴转 */
        z2 = -x * sy + z1 * cy;
        px[i] = x2; py[i] = y1; pz[i] = z2;
        (void)cx2; (void)cy2; (void)cz2;
        bl_proj(px[i], py[i], pz[i], &vx[i], &vy[i]);
    }
    for (i = 0; i < 12; i++)
        bl_addline(vx[edges[i][0]], vy[edges[i][0]], vx[edges[i][1]], vy[edges[i][1]]);
    if (g_bw) InvalidateRect(g_bw, NULL, TRUE);
    return bl_null();
}

static BVal n_win_run(BVal *a, int n) {
    MSG msg;
    (void)a; (void)n;
    if (!g_bw) bl_fail(bl_ln, "跑窗口() 之前要先开窗()");
    ShowWindow(g_bw, SW_SHOW);
    UpdateWindow(g_bw);
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    g_bw = NULL;
    return bl_null();
}
#else
static BVal n_win_run(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_set3d(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带三维（BL_NO_GUI）"); return bl_null(); }
static BVal n_line3d(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带三维（BL_NO_GUI）"); return bl_null(); }
static BVal n_cube3d(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带三维（BL_NO_GUI）"); return bl_null(); }
#endif
#endif

/* ---------------- 1.4.0 网络（第一版：取网页 = WinHTTP GET） ---------------- */
#ifdef _WIN32
#include <winhttp.h>

static BVal n_http_get(BVal *a, int n) {
    BStr *u;
    wchar_t wu[2048], wh[256], wp[1024];
    URL_COMPONENTS uc;
    HINTERNET hs, hc, hr;
    char *buf, tmp[4096];
    size_t cap = 8192, len = 0;
    DWORD got = 0, total = 0;
    BVal out;

    if (n < 1) bl_fail(bl_ln, "取网页() 要给它一个网址");
    u = bl_text(a[0], 0);
    if (MultiByteToWideChar(CP_UTF8, 0, u->p, -1, wu, 2047) <= 0)
        bl_fail(bl_ln, "网址里有认不出的字符");
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = wh;  uc.dwHostNameLength = 255;
    uc.lpszUrlPath = wp;   uc.dwUrlPathLength = 1023;
    if (!WinHttpCrackUrl(wu, 0, 0, &uc)) bl_fail(bl_ln, "网址看不懂：%s", u->p);

    hs = WinHttpOpen(L"B.L./1.4.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hs) bl_fail(bl_ln, "取网页()：WinHTTP 起不来");
    hc = WinHttpConnect(hs, wh, (INTERNET_PORT)uc.nPort, 0);
    if (!hc) { WinHttpCloseHandle(hs); bl_fail(bl_ln, "连不上 %s（错误码 %lu）", u->p, (unsigned long)GetLastError()); }
    hr = WinHttpOpenRequest(hc, L"GET", wp, NULL, WINHTTP_NO_REFERER,
                            WINHTTP_DEFAULT_ACCEPT_TYPES,
                            uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!hr) { WinHttpCloseHandle(hc); WinHttpCloseHandle(hs); bl_fail(bl_ln, "开不了请求（错误码 %lu）", (unsigned long)GetLastError()); }
    if (!WinHttpSendRequest(hr, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hr, NULL)) {
        WinHttpCloseHandle(hr); WinHttpCloseHandle(hc); WinHttpCloseHandle(hs);
        bl_fail(bl_ln, "取不到 %s（错误码 %lu）", u->p, (unsigned long)GetLastError());
    }

    buf = (char *)malloc(cap);
    if (!buf) { WinHttpCloseHandle(hr); WinHttpCloseHandle(hc); WinHttpCloseHandle(hs); bl_fail(bl_ln, "内存不够"); }
    for (;;) {
        got = 0;
        if (!WinHttpReadData(hr, tmp, sizeof(tmp), &got)) break;
        if (got == 0) break;
        if (len + got + 1 > cap) {
            while (len + got + 1 > cap) cap *= 2;
            buf = (char *)realloc(buf, cap);
            if (!buf) bl_fail(bl_ln, "内存不够");
        }
        memcpy(buf + len, tmp, got);
        len += got;
        total += got;
        if (total > 32u * 1024u * 1024u) break;   /* 32 MB 上限，防止拉爆 */
    }
    buf[len] = 0;
    WinHttpCloseHandle(hr);
    WinHttpCloseHandle(hc);
    WinHttpCloseHandle(hs);
    out = bl_str(buf, (int)len);
    free(buf);
    return out;
}
#endif

/* ---------------- 1.7.0 Linux 侧：线程 / Web 服务 / 取网页 ---------------- */
#ifndef _WIN32
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <dlfcn.h>

/* --- 数字取值（Windows 侧的同名函数在 _WIN32 包里） --- */
static int bl_iv(BVal v) {
    BVal t = n_num(&v, 1);
    return (int)t.u.n;
}

/* --- 多线程 --- */
static pthread_t g_th[64];
static int g_thn = 0;

static void *bl_th_run(void *p) {
    BFn *f = (BFn *)p;
    f->fn(NULL, 0);
    return NULL;
}

static BVal n_spawn(BVal *a, int n) {
    if (n < 1) bl_fail(bl_ln, "开线程() 要给它一个函数");
    if (a[0].t != BT_FUNC) bl_fail(bl_ln, "开线程() 只认函数，别的类型不行");
    if (g_thn >= 64) bl_fail(bl_ln, "开线程()：同时最多 64 条线程");
    if (pthread_create(&g_th[g_thn], NULL, bl_th_run, (void *)a[0].u.f) != 0)
        bl_fail(bl_ln, "开线程()：线程起不来");
    g_thn++;
    return bl_null();
}

static BVal n_joinall(BVal *a, int n) {
    int i;
    (void)a; (void)n;
    for (i = 0; i < g_thn; i++) pthread_join(g_th[i], NULL);
    g_thn = 0;
    return bl_null();
}

/* --- 图形（X11 + Xft 文字） --- */
#ifndef BL_NO_GUI
/* 交叉编（比如 aarch64）时没有 X11 头，就整段编掉，下面给一套只报错的空壳 */
#include <X11/Xlib.h>
#include <X11/Xft/Xft.h>
#include <locale.h>

#define BL_SHAPE_MAX 512
typedef struct { int t, a, b, c, d; } BShape;
static BShape g_sh[BL_SHAPE_MAX];
static int g_shn = 0;
static Display *g_dpy = NULL;
static Window g_win = 0;
static GC g_gc = 0;
static XftDraw *g_xd = NULL;
static XftFont *g_xf = NULL;
static XftColor g_xc;
static char g_btext[2048] = "";
static char g_btitle[256] = "B.L.";
static int g_win_dead = 0;

/* 窗口被外部关掉时，X 会回报“Picture 已失效”之类的无害错误，吞掉即可 */
static int bl_x_err(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

static void bl_x_repaint(void) {
    int i;
    if (!g_dpy || !g_win) return;
    XClearWindow(g_dpy, g_win);
    for (i = 0; i < g_shn; i++) {
        BShape s = g_sh[i];
        if (s.t == 0) {
            XDrawLine(g_dpy, g_win, g_gc, s.a, s.b, s.c, s.d);
        } else if (s.t == 1) {
            if (s.c > 0 && s.d > 0) XDrawRectangle(g_dpy, g_win, g_gc, s.a, s.b, (unsigned)s.c, (unsigned)s.d);
        } else if (s.t == 2) {
            if (s.c > 0) XDrawArc(g_dpy, g_win, g_gc, s.a - s.c, s.b - s.c,
                                  (unsigned)(s.c * 2), (unsigned)(s.c * 2), 0, 360 * 64);
        }
    }
    if (g_btext[0] && g_xd && g_xf)
        XftDrawStringUtf8(g_xd, &g_xc, g_xf, 24, 24 + g_xf->ascent,
                          (const FcChar8 *)g_btext, (int)strlen(g_btext));
    XFlush(g_dpy);
}

static BVal n_win_open(BVal *a, int n) {
    BStr *t;
    int scr;
    XSetWindowAttributes at;
    Atom wmdel;
    char fontname[256];

    if (n >= 1) {
        t = bl_text(a[0], 0);
        { int k = t->n < 255 ? t->n : 255; memcpy(g_btitle, t->p, (size_t)k); g_btitle[k] = 0; }
    }
    if (g_dpy) return bl_null();
    setlocale(LC_ALL, "");
    XSetErrorHandler(bl_x_err);
    g_dpy = XOpenDisplay(NULL);
    if (!g_dpy) bl_fail(bl_ln, "开窗失败：连不上图形界面（DISPLAY 没设置，或者当前是没有桌面的服务器）");
    scr = DefaultScreen(g_dpy);
    at.background_pixel = WhitePixel(g_dpy, scr);
    at.event_mask = ExposureMask | KeyPressMask | StructureNotifyMask;
    g_win = XCreateWindow(g_dpy, RootWindow(g_dpy, scr), 0, 0, 540, 360, 0,
                          CopyFromParent, InputOutput, CopyFromParent,
                          CWBackPixel | CWEventMask, &at);
    if (!g_win) bl_fail(bl_ln, "开窗失败");
    XStoreName(g_dpy, g_win, g_btitle);
    {   /* 现代窗口用 _NET_WM_NAME 才能正确显示中文标题 */
        Atom netname = XInternAtom(g_dpy, "_NET_WM_NAME", False);
        Atom utf8 = XInternAtom(g_dpy, "UTF8_STRING", False);
        XChangeProperty(g_dpy, g_win, netname, utf8, 8, PropModeReplace,
                        (const unsigned char *)g_btitle, (int)strlen(g_btitle));
    }
    wmdel = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(g_dpy, g_win, &wmdel, 1);
    XMapWindow(g_dpy, g_win);
    g_gc = XCreateGC(g_dpy, g_win, 0, NULL);
    XSetForeground(g_dpy, g_gc, BlackPixel(g_dpy, scr));
    XSetLineAttributes(g_dpy, g_gc, 1, LineSolid, CapButt, JoinMiter);
    g_xd = XftDrawCreate(g_dpy, g_win, DefaultVisual(g_dpy, scr), DefaultColormap(g_dpy, scr));
    snprintf(fontname, sizeof(fontname), "Noto Sans CJK SC:size=14");
    g_xf = XftFontOpenName(g_dpy, scr, fontname);
    if (!g_xf) g_xf = XftFontOpenName(g_dpy, scr, "sans:size=14");
    if (!g_xf) g_xf = XftFontOpenName(g_dpy, scr, "fixed");
    if (g_xf) {
        XRenderColor rc;
        rc.red = 0; rc.green = 0; rc.blue = 0; rc.alpha = 0xffff;
        XftColorAllocValue(g_dpy, DefaultVisual(g_dpy, scr), DefaultColormap(g_dpy, scr), &rc, &g_xc);
    }
    XFlush(g_dpy);
    return bl_null();
}

static BVal n_win_text(BVal *a, int n) {
    BStr *t;
    if (n < 1) bl_fail(bl_ln, "放字() 要给它一段文字");
    t = bl_text(a[0], 0);
    { int k = t->n < 2047 ? t->n : 2047; memcpy(g_btext, t->p, (size_t)k); g_btext[k] = 0; }
    bl_x_repaint();
    return bl_null();
}

static BVal n_win_run(BVal *a, int n) {
    XEvent e;
    Atom wmdel;
    (void)a; (void)n;
    if (!g_dpy || !g_win) bl_fail(bl_ln, "跑窗口() 之前要先开窗()");
    wmdel = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
    for (;;) {
        XNextEvent(g_dpy, &e);
        if (e.type == Expose) {
            if (e.xexpose.count == 0) bl_x_repaint();
        } else if (e.type == KeyPress) {
            break;
        } else if (e.type == ClientMessage) {
            if ((Atom)e.xclient.data.l[0] == wmdel) break;
        } else if (e.type == DestroyNotify) {
            g_win_dead = 1;
            break;
        }
    }
    if (!g_win_dead) {
        if (g_xd) { XftDrawDestroy(g_xd); g_xd = NULL; }
        if (g_gc) { XFreeGC(g_dpy, g_gc); g_gc = 0; }
        XDestroyWindow(g_dpy, g_win);
    }
    g_xd = NULL; g_gc = 0;
    if (g_xf) { XftFontClose(g_dpy, g_xf); g_xf = NULL; }
    g_win = 0;
    g_win_dead = 0;
    XCloseDisplay(g_dpy);
    g_dpy = NULL;
    return bl_null();
}

static BVal n_draw_clear(BVal *a, int n) {
    (void)a; (void)n;
    g_shn = 0;
    bl_x_repaint();
    return bl_null();
}

static BVal n_draw_line(BVal *a, int n) {
    if (n < 4) bl_fail(bl_ln, "画线() 要四个数：x1, y1, x2, y2");
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 0;
        s.a = bl_iv(a[0]); s.b = bl_iv(a[1]); s.c = bl_iv(a[2]); s.d = bl_iv(a[3]);
        g_sh[g_shn++] = s;
        bl_x_repaint();
    }
    return bl_null();
}

static BVal n_draw_rect(BVal *a, int n) {
    if (n < 4) bl_fail(bl_ln, "画矩形() 要四个数：x, y, 宽, 高");
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 1;
        s.a = bl_iv(a[0]); s.b = bl_iv(a[1]); s.c = bl_iv(a[2]); s.d = bl_iv(a[3]);
        g_sh[g_shn++] = s;
        bl_x_repaint();
    }
    return bl_null();
}

static BVal n_draw_circle(BVal *a, int n) {
    if (n < 3) bl_fail(bl_ln, "画圆() 要三个数：圆心 x, 圆心 y, 半径");
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 2;
        s.a = bl_iv(a[0]); s.b = bl_iv(a[1]); s.c = bl_iv(a[2]); s.d = 0;
        g_sh[g_shn++] = s;
        bl_x_repaint();
    }
    return bl_null();
}

/* --- 三维（跟 Windows 侧同一套透视投影与旋转） --- */
static double g_camcx = 270, g_camcy = 170, g_camd = 600;

static void bl_proj(double x, double y, double z, int *ox, int *oy) {
    double s = g_camd / (g_camd + z);
    if (s < 0.01) s = 0.01;
    *ox = (int)(g_camcx + x * s);
    *oy = (int)(g_camcy + y * s);
}

static void bl_addline(int x1, int y1, int x2, int y2) {
    if (g_shn < BL_SHAPE_MAX) {
        BShape s; s.t = 0; s.a = x1; s.b = y1; s.c = x2; s.d = y2;
        g_sh[g_shn++] = s;
    }
}

static BVal n_set3d(BVal *a, int n) {
    if (n < 2) bl_fail(bl_ln, "设三维() 至少给两项：屏幕中心 x, 屏幕中心 y（第三项是视距）");
    g_camcx = (double)bl_iv(a[0]);
    g_camcy = (double)bl_iv(a[1]);
    if (n >= 3) g_camd = (double)bl_iv(a[2]);
    if (g_camd < 50) g_camd = 50;
    return bl_null();
}

static BVal n_line3d(BVal *a, int n) {
    int x1, y1, x2, y2;
    if (n < 6) bl_fail(bl_ln, "画三维线() 要六个数：x1,y1,z1,x2,y2,z2");
    bl_proj((double)bl_iv(a[0]), (double)bl_iv(a[1]), (double)bl_iv(a[2]), &x1, &y1);
    bl_proj((double)bl_iv(a[3]), (double)bl_iv(a[4]), (double)bl_iv(a[5]), &x2, &y2);
    bl_addline(x1, y1, x2, y2);
    bl_x_repaint();
    return bl_null();
}

static BVal n_cube3d(BVal *a, int n) {
    double ax, ay, h, sx, cx, sy, cy;
    double px[8], py[8], pz[8];
    int vx[8], vy[8], i;
    int edges[12][2] = {{0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},
                        {0,4},{1,5},{2,6},{3,7}};
    if (n < 3) bl_fail(bl_ln, "画立方体() 要三项：绕X轴角度, 绕Y轴角度, 半边长");
    ax = (double)bl_iv(a[0]) * 3.14159265358979 / 180.0;
    ay = (double)bl_iv(a[1]) * 3.14159265358979 / 180.0;
    h  = (double)bl_iv(a[2]);
    sx = sin(ax); cx = cos(ax);
    sy = sin(ay); cy = cos(ay);
    for (i = 0; i < 8; i++) {
        double x = (i & 1) ? h : -h;
        double y = (i & 2) ? h : -h;
        double z = (i & 4) ? h : -h;
        double y1, z1, x2, z2;
        y1 = y * cx - z * sx;
        z1 = y * sx + z * cx;
        x2 = x * cy + z1 * sy;
        z2 = -x * sy + z1 * cy;
        px[i] = x2; py[i] = y1; pz[i] = z2;
        bl_proj(px[i], py[i], pz[i], &vx[i], &vy[i]);
    }
    for (i = 0; i < 12; i++)
        bl_addline(vx[edges[i][0]], vy[edges[i][0]], vx[edges[i][1]], vy[edges[i][1]]);
    bl_x_repaint();
    return bl_null();
}

#else
static BVal n_win_open(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_win_text(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_win_run(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_clear(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_line(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_rect(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_draw_circle(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带窗口（BL_NO_GUI）"); return bl_null(); }
static BVal n_set3d(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带三维（BL_NO_GUI）"); return bl_null(); }
static BVal n_line3d(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带三维（BL_NO_GUI）"); return bl_null(); }
static BVal n_cube3d(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带三维（BL_NO_GUI）"); return bl_null(); }
#endif

/* --- Web 服务端（POSIX socket） --- */
#define BL_ROUTE_MAX 32
static int g_ls = -1;
static volatile int g_srv_run = 0;
static pthread_t g_srv_th;
static int g_srv_has = 0;
static char g_rp[BL_ROUTE_MAX][128];
static char *g_rb[BL_ROUTE_MAX];
static int g_rn = 0;

static void bl_sendall(int c, const char *b, int len) {
    while (len > 0) {
        ssize_t k = send(c, b, (size_t)len, MSG_NOSIGNAL);
        if (k <= 0) return;
        b += k; len -= (int)k;
    }
}

static void bl_req(int c) {
    char req[2048], path[256], head[512], *body = NULL, *p1, *p2;
    int got, i, code = 404;
    got = (int)recv(c, req, sizeof(req) - 1, 0);
    if (got <= 0) return;
    req[got] = 0;
    path[0] = 0;
    p1 = strchr(req, ' ');
    if (p1) { p2 = strchr(p1 + 1, ' '); if (p2) { int k = (int)(p2 - p1 - 1); if (k > 255) k = 255; memcpy(path, p1 + 1, k); path[k] = 0; } }
    for (i = 0; i < g_rn; i++)
        if (strcmp(g_rp[i], path) == 0) { body = g_rb[i]; code = 200; break; }
    if (!body) body = "<h1>404</h1><p>B.L. 服务端：没有这个页面</p>";
    snprintf(head, sizeof(head),
             "HTTP/1.1 %d %s\r\nContent-Type: text/html; charset=utf-8\r\n"
             "Content-Length: %d\r\nConnection: close\r\n\r\n",
             code, code == 200 ? "OK" : "Not Found", (int)strlen(body));
    bl_sendall(c, head, (int)strlen(head));
    bl_sendall(c, body, (int)strlen(body));
}

static void *bl_srv_loop(void *p) {
    (void)p;
    while (g_srv_run) {
        int c = accept(g_ls, NULL, NULL);
        if (c < 0) break;
        bl_req(c);
        close(c);
    }
    return NULL;
}

static BVal n_srv_start(BVal *a, int n) {
    struct sockaddr_in ad;
    unsigned short port;
    int on = 1;
    if (n < 1) bl_fail(bl_ln, "开服务() 要给它一个端口号");
    port = (unsigned short)bl_iv(a[0]);
    if (g_srv_run) bl_fail(bl_ln, "开服务()：已经有一个服务在跑了，先 停服务()");
    g_ls = socket(AF_INET, SOCK_STREAM, 0);
    if (g_ls < 0) bl_fail(bl_ln, "开服务()：socket 建不出来");
    setsockopt(g_ls, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    memset(&ad, 0, sizeof(ad));
    ad.sin_family = AF_INET;
    ad.sin_addr.s_addr = INADDR_ANY;
    ad.sin_port = htons(port);
    if (bind(g_ls, (struct sockaddr *)&ad, sizeof(ad)) != 0) {
        close(g_ls); g_ls = -1;
        bl_fail(bl_ln, "开服务()：端口 %d 被占了或者不能用", (int)port);
    }
    if (listen(g_ls, 16) != 0) { close(g_ls); g_ls = -1; bl_fail(bl_ln, "开服务()：监听不上"); }
    g_srv_run = 1;
    if (pthread_create(&g_srv_th, NULL, bl_srv_loop, NULL) != 0) {
        g_srv_run = 0; close(g_ls); g_ls = -1;
        bl_fail(bl_ln, "开服务()：服务线程起不来");
    }
    g_srv_has = 1;
    return bl_null();
}

static BVal n_srv_route(BVal *a, int n) {
    BStr *pp, *bb;
    char path[128];
    int k;
    if (n < 2) bl_fail(bl_ln, "设页面() 要两样：路径 和 内容");
    if (g_rn >= BL_ROUTE_MAX) bl_fail(bl_ln, "设页面()：最多 %d 个页面", BL_ROUTE_MAX);
    pp = bl_text(a[0], 0);
    bb = bl_text(a[1], 0);
    k = pp->n < 127 ? pp->n : 127;
    memcpy(path, pp->p, (size_t)k); path[k] = 0;
    if (path[0] != '/') bl_fail(bl_ln, "设页面()：路径要以 / 开头，比如 \"/\" 或 \"/api\"");
    snprintf(g_rp[g_rn], sizeof(g_rp[0]), "%s", path);
    g_rb[g_rn] = (char *)malloc((size_t)bb->n + 1);
    if (!g_rb[g_rn]) bl_fail(bl_ln, "设页面()：内存不够");
    memcpy(g_rb[g_rn], bb->p, (size_t)bb->n);
    g_rb[g_rn][bb->n] = 0;
    g_rn++;
    return bl_null();
}

static BVal n_srv_stop(BVal *a, int n) {
    int i;
    (void)a; (void)n;
    if (g_srv_run) {
        g_srv_run = 0;
        shutdown(g_ls, SHUT_RDWR);
        close(g_ls);
        g_ls = -1;
        if (g_srv_has) { pthread_join(g_srv_th, NULL); g_srv_has = 0; }
    }
    for (i = 0; i < g_rn; i++) { free(g_rb[i]); g_rb[i] = NULL; }
    g_rn = 0;
    return bl_null();
}

/* --- 取网页：http 走原生 socket，https 借系统的 libcurl（运行时动态加载，不强制依赖） --- */
struct bl_sink { char *p; size_t n, cap; };

static size_t bl_curl_sink(char *d, size_t sz, size_t nm, void *ud) {
    struct bl_sink *s = (struct bl_sink *)ud;
    size_t add = sz * nm;
    if (s->n + add + 1 > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 8192;
        char *q;
        while (nc < s->n + add + 1) nc *= 2;
        q = (char *)realloc(s->p, nc);
        if (!q) return 0;
        s->p = q; s->cap = nc;
    }
    memcpy(s->p + s->n, d, add);
    s->n += add;
    s->p[s->n] = 0;
    return add;
}

static int bl_https_curl(const char *url, char **outp, int *outn) {
    void *h;
    void *(*c_init)(void);
    int (*c_setopt)(void *, int, ...);
    int (*c_perform)(void *);
    void (*c_cleanup)(void *);
    struct bl_sink sk;
    void *eh;
    int rc;
    h = dlopen("libcurl.so.4", RTLD_LAZY);
    if (!h) h = dlopen("libcurl.so", RTLD_LAZY);
    if (!h) return 0;
    *(void **)(&c_init) = dlsym(h, "curl_easy_init");
    *(void **)(&c_setopt) = dlsym(h, "curl_easy_setopt");
    *(void **)(&c_perform) = dlsym(h, "curl_easy_perform");
    *(void **)(&c_cleanup) = dlsym(h, "curl_easy_cleanup");
    if (!c_init || !c_setopt || !c_perform) { dlclose(h); return 0; }
    sk.p = NULL; sk.n = 0; sk.cap = 0;
    eh = c_init();
    if (!eh) { dlclose(h); return 0; }
    c_setopt(eh, 10002, url);          /* URL */
    c_setopt(eh, 52, (long)1);         /* FOLLOWLOCATION */
    c_setopt(eh, 13, (long)20);        /* TIMEOUT 秒 */
    c_setopt(eh, 99, (long)1);         /* NOSIGNAL */
    c_setopt(eh, 10102, "");           /* ACCEPT_ENCODING：自动解压 */
    c_setopt(eh, 10018, "B.L./1.7.0");
    c_setopt(eh, 20011, (void *)bl_curl_sink);   /* WRITEFUNCTION */
    c_setopt(eh, 10001, &sk);                    /* WRITEDATA */
    rc = c_perform(eh);
    c_cleanup(eh);
    dlclose(h);
    if (rc != 0) { free(sk.p); return 0; }
    if (!sk.p) { sk.p = (char *)malloc(1); if (!sk.p) return 0; sk.p[0] = 0; sk.n = 0; }
    *outp = sk.p;
    *outn = (int)sk.n;
    return 1;
}

static int bl_http_plain(const char *url, char **outp, int *outn) {
    char host[256], path[1024];
    const char *p, *slash;
    int port = 80, fd, i;
    struct hostent *he;
    struct sockaddr_in ad;
    char req[2048];
    char *buf, *body;
    size_t cap = 8192, len = 0;
    ssize_t got;

    if (strncmp(url, "http://", 7) != 0) return 0;
    p = url + 7;
    slash = strchr(p, '/');
    if (slash) {
        i = (int)(slash - p);
        if (i > 255) i = 255;
        memcpy(host, p, (size_t)i); host[i] = 0;
        snprintf(path, sizeof(path), "%s", slash);
    } else {
        snprintf(host, sizeof(host), "%s", p);
        snprintf(path, sizeof(path), "/");
    }
    {   /* 拆端口 */
        char *c = strchr(host, ':');
        if (c) { *c = 0; port = atoi(c + 1); if (port <= 0) port = 80; }
    }
    he = gethostbyname(host);
    if (!he) return 0;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    memset(&ad, 0, sizeof(ad));
    ad.sin_family = AF_INET;
    ad.sin_port = htons((unsigned short)port);
    memcpy(&ad.sin_addr, he->h_addr_list[0], sizeof(ad.sin_addr));
    if (connect(fd, (struct sockaddr *)&ad, sizeof(ad)) != 0) { close(fd); return 0; }
    snprintf(req, sizeof(req),
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: B.L./1.7.0\r\n"
             "Accept: */*\r\nConnection: close\r\n\r\n", path, host);
    if (send(fd, req, strlen(req), MSG_NOSIGNAL) <= 0) { close(fd); return 0; }
    buf = (char *)malloc(cap);
    if (!buf) { close(fd); return 0; }
    for (;;) {
        if (len + 4096 + 1 > cap) {
            char *q;
            while (len + 4096 + 1 > cap) cap *= 2;
            if (cap > 33u * 1024u * 1024u) break;
            q = (char *)realloc(buf, cap);
            if (!q) break;
            buf = q;
        }
        got = recv(fd, buf + len, 4096, 0);
        if (got <= 0) break;
        len += (size_t)got;
    }
    close(fd);
    buf[len] = 0;
    body = strstr(buf, "\r\n\r\n");
    if (body) {
        size_t off = (size_t)(body + 4 - buf);
        memmove(buf, body + 4, len - off);
        len -= off;
        buf[len] = 0;
    }
    *outp = buf;
    *outn = (int)len;
    return 1;
}

static BVal n_http_get(BVal *a, int n) {
    BStr *u;
    char url[2048], *buf = NULL;
    int len = 0, ok = 0;
    if (n < 1) bl_fail(bl_ln, "取网页() 要给它一个网址");
    u = bl_text(a[0], 0);
    { int k = u->n < 2047 ? u->n : 2047; memcpy(url, u->p, (size_t)k); url[k] = 0; }
    if (strncmp(url, "https://", 8) == 0) ok = bl_https_curl(url, &buf, &len);
    else ok = bl_http_plain(url, &buf, &len);
    if (!ok) bl_fail(bl_ln, "取不到 %s（http 连不上，或 https 时系统里没有 libcurl）", url);
    {
        BVal out = bl_str(buf, len);
        free(buf);
        return out;
    }
}

#endif

#ifndef BL_NO_DB
/* ---------------- 1.5.0 数据库（SQLite，整个程序共用一个库连接） ---------------- */
#include "sqlite3.h"

static sqlite3 *g_db = NULL;

static BVal n_db_open(BVal *a, int n) {
    BStr *p;
    if (n < 1) bl_fail(bl_ln, "打开库() 要给它一个文件名");
    p = bl_text(a[0], 0);
    if (g_db) { sqlite3_close(g_db); g_db = NULL; }
    { char pb[512]; int k = p->n < 511 ? p->n : 511; memcpy(pb, p->p, k); pb[k] = 0;
      if (sqlite3_open(pb, &g_db) != SQLITE_OK) {
#ifdef _WIN32
          /* 相对路径在当前目录找不到时，再按 exe 所在目录找一次 */
          if (!strchr(pb, ':') && strcmp(pb, ":memory:") != 0) {
              char me[512], full[1024];
              char *slash;
              if (GetModuleFileNameA(NULL, me, 511) > 0) {
                  slash = strrchr(me, '\\');
                  if (slash) {
                      *slash = 0;
                      snprintf(full, sizeof(full), "%s\\%s", me, pb);
                      if (g_db) { sqlite3_close(g_db); g_db = NULL; }
                      if (sqlite3_open(full, &g_db) == SQLITE_OK) return bl_null();
                  }
              }
          }
#endif
          bl_fail(bl_ln, "打开库失败：%s", g_db ? sqlite3_errmsg(g_db) : "未知原因");
      }
    }
    return bl_null();
}

static BVal n_db_exec(BVal *a, int n) {
    BStr *s;
    char *err = NULL;
    if (!g_db) bl_fail(bl_ln, "还没打开库，先 打开库(\"文件名\")");
    if (n < 1) bl_fail(bl_ln, "执行() 要给它一条 SQL");
    s = bl_text(a[0], 0);
    if (sqlite3_exec(g_db, s->p, NULL, NULL, &err) != SQLITE_OK) {
        char msg[512];
        snprintf(msg, sizeof(msg), "%s", err ? err : "未知错误");
        sqlite3_free(err);
        bl_fail(bl_ln, "执行失败：%s", msg);
    }
    return bl_num((double)sqlite3_changes(g_db));
}

static BVal n_db_query(BVal *a, int n) {
    BStr *s;
    sqlite3_stmt *st = NULL;
    BVal rows;
    int i;
    if (!g_db) bl_fail(bl_ln, "还没打开库，先 打开库(\"文件名\")");
    if (n < 1) bl_fail(bl_ln, "查询() 要给它一条 SELECT");
    s = bl_text(a[0], 0);
    if (sqlite3_prepare_v2(g_db, s->p, -1, &st, NULL) != SQLITE_OK)
        bl_fail(bl_ln, "查询失败：%s", sqlite3_errmsg(g_db));
    rows = bl_newlist();
    while (sqlite3_step(st) == SQLITE_ROW) {
        BVal row = bl_newlist();
        int c = sqlite3_column_count(st);
        for (i = 0; i < c; i++) {
            const unsigned char *t = sqlite3_column_text(st, i);
            if (!t) bl_list_add(row, bl_str("", 0));
            else bl_list_add(row, bl_str((const char *)t, strlen((const char *)t)));
        }
        bl_list_add(rows, row);
    }
    sqlite3_finalize(st);
    return rows;
}

static BVal n_db_close(BVal *a, int n) {
    (void)a; (void)n;
    if (g_db) { sqlite3_close(g_db); g_db = NULL; }
    return bl_null();
}

#else
static BVal n_db_open(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带数据库（BL_NO_DB）"); return bl_null(); }
static BVal n_db_exec(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带数据库（BL_NO_DB）"); return bl_null(); }
static BVal n_db_query(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带数据库（BL_NO_DB）"); return bl_null(); }
static BVal n_db_close(BVal *a, int n) { (void)a; (void)n; bl_fail(bl_ln, "这个程序编的时候没带数据库（BL_NO_DB）"); return bl_null(); }
#endif

static BNat NAT[] = {
#ifdef _WIN32
    {"开窗", n_win_open, 0, 1}, {"openwin", n_win_open, 0, 1},
    {"放字", n_win_text, 1, 1}, {"puttext", n_win_text, 1, 1},
    {"跑窗口", n_win_run, 0, 0}, {"runwin", n_win_run, 0, 0},
    {"清屏", n_draw_clear, 0, 0}, {"clear", n_draw_clear, 0, 0},
    {"画线", n_draw_line, 4, 4}, {"line", n_draw_line, 4, 4},
    {"画矩形", n_draw_rect, 4, 4}, {"rect", n_draw_rect, 4, 4},
    {"画圆", n_draw_circle, 3, 3}, {"circle", n_draw_circle, 3, 3},
    {"设三维", n_set3d, 2, 3}, {"set3d", n_set3d, 2, 3},
    {"画三维线", n_line3d, 6, 6}, {"line3d", n_line3d, 6, 6},
    {"画立方体", n_cube3d, 3, 3}, {"cube3d", n_cube3d, 3, 3},
    {"开线程", n_spawn, 1, 1}, {"spawn", n_spawn, 1, 1}, {"thread", n_spawn, 1, 1},
    {"等线程", n_joinall, 0, 0}, {"join", n_joinall, 0, 0},
    {"开服务", n_srv_start, 1, 1}, {"serve", n_srv_start, 1, 1},
    {"设页面", n_srv_route, 2, 2}, {"route", n_srv_route, 2, 2},
    {"停服务", n_srv_stop, 0, 0}, {"stopserve", n_srv_stop, 0, 0},
    {"取网页", n_http_get, 1, 1}, {"geturl", n_http_get, 1, 1}, {"httpget", n_http_get, 1, 1},
#else
    {"开窗", n_win_open, 0, 1}, {"openwin", n_win_open, 0, 1},
    {"放字", n_win_text, 1, 1}, {"puttext", n_win_text, 1, 1},
    {"跑窗口", n_win_run, 0, 0}, {"runwin", n_win_run, 0, 0},
    {"清屏", n_draw_clear, 0, 0}, {"clear", n_draw_clear, 0, 0},
    {"画线", n_draw_line, 4, 4}, {"line", n_draw_line, 4, 4},
    {"画矩形", n_draw_rect, 4, 4}, {"rect", n_draw_rect, 4, 4},
    {"画圆", n_draw_circle, 3, 3}, {"circle", n_draw_circle, 3, 3},
    {"设三维", n_set3d, 2, 3}, {"set3d", n_set3d, 2, 3},
    {"画三维线", n_line3d, 6, 6}, {"line3d", n_line3d, 6, 6},
    {"画立方体", n_cube3d, 3, 3}, {"cube3d", n_cube3d, 3, 3},
    {"开线程", n_spawn, 1, 1}, {"spawn", n_spawn, 1, 1}, {"thread", n_spawn, 1, 1},
    {"等线程", n_joinall, 0, 0}, {"join", n_joinall, 0, 0},
    {"开服务", n_srv_start, 1, 1}, {"serve", n_srv_start, 1, 1},
    {"设页面", n_srv_route, 2, 2}, {"route", n_srv_route, 2, 2},
    {"停服务", n_srv_stop, 0, 0}, {"stopserve", n_srv_stop, 0, 0},
    {"取网页", n_http_get, 1, 1}, {"geturl", n_http_get, 1, 1}, {"httpget", n_http_get, 1, 1},
#endif
    {"打开库", n_db_open, 1, 1}, {"dbopen", n_db_open, 1, 1},
    {"执行", n_db_exec, 1, 1}, {"dbexec", n_db_exec, 1, 1},
    {"查询", n_db_query, 1, 1}, {"dbquery", n_db_query, 1, 1},
    {"关库", n_db_close, 0, 0}, {"dbclose", n_db_close, 0, 0},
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
    {"读文件", n_readfile, 1, 1}, {"readfile", n_readfile, 1, 1},
    {"写文件", n_writefile, 2, 2}, {"writefile", n_writefile, 2, 2},
    {"追加文件", n_appendfile, 2, 2}, {"appendfile", n_appendfile, 2, 2},
    {"读行", n_readlines, 1, 1}, {"readlines", n_readlines, 1, 1},
    {"写行", n_writelines, 2, 2}, {"writelines", n_writelines, 2, 2},
    {"存在", n_exists, 1, 1}, {"exists", n_exists, 1, 1},
    {"删除文件", n_filedel, 1, 1}, {"deletefile", n_filedel, 1, 1},
    {"大小", n_filesize, 1, 1}, {"filesize", n_filesize, 1, 1},
    {"目录", n_listdir, 1, 1}, {"listdir", n_listdir, 1, 1},
    {"建目录", n_mkdir, 1, 1}, {"mkdir", n_mkdir, 1, 1},
    {"当前目录", n_cwd, 0, 0}, {"getcwd", n_cwd, 0, 0},
    {"抛", n_throw, 1, 1}, {"throw", n_throw, 1, 1}, {"raise", n_throw, 1, 1},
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
        /* 参数可以少给（有默认值的那些），但不能多给 */
        if (n > fn->np)
            bl_fail(ln, "函数 %s 最多 %d 个参数，给了 %d 个", fn->name, fn->np, n);
        return fn->fn(a, n);
    }
    bl_fail(ln, "%s不是函数，不能调用", bl_typename(f));
    return bl_null();
}

/* 方法调用：接收者当第一个参数，交给同名内置函数 */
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








/* ---------------- 动态库出口（1.9.0） ----------------
 * blc --so 生成的那份 C 里，会拿这两个函数跟宿主交换值：
 * 宿主传进来的是文本，拿回去的也是文本，中间怎么转由这里说了算。
 * 放在文件最后，是为了不动 QE 生成脚本里按行号抠的那一段。 */

char *bl_text_c(BVal v) {
    BStr *s = bl_text(v, 0);
    char *p;
    if (!s) return 0;
    p = (char *)malloc((size_t)s->n + 1);
    if (!p) return 0;
    if (s->n > 0) memcpy(p, s->p, (size_t)s->n);
    p[s->n] = 0;
    return p;
}

/* 看着像个数就当数，否则原样当字符串——空串是空串，不是 null */
BVal bl_from_text(const char *p, int n) {
    char tmp[64];
    char *end;
    double d;
    if (!p) return bl_str("", 0);
    while (n > 0 && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) { p++; n--; }
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\r' || p[n - 1] == '\n')) n--;
    if (n > 0 && n < (int)sizeof(tmp)) {
        memcpy(tmp, p, (size_t)n);
        tmp[n] = 0;
        end = 0;
        d = strtod(tmp, &end);
        if (end && end == tmp + n) return bl_num(d);
    }
    return bl_str(p, n);
}
