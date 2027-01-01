/* B.L. → QE 运行时（blc-src/qk/blrt_qk.c）
 * 这个文件由 qk/生成-blrt-qk.sh 从 blc-src/blrt.c 自动抽出，别手改。
 * 抽的是 21..1387 行（异常/报错/内存/UTF-8/构造/判断打印/比较/运算/下标/内置函数），
 * 平台相关的 stdio 名字由 qklib.h 的宏顶上，数字格式化换 qk_num_text。
 */

#include "blrt.h"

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
    qk_num_text(out, cap, d);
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
