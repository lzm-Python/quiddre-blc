/* B.L. 代码生成器
 * 输入语法树，输出一份 C 源码字符串
 * 生成出来的 C 只依赖 blrt.h / blrt.c，值语义跟解释器一致
 *
 * 几个约定：
 *   全局变量  gv_名字
 *   函数指针  gf_名字 / fn_名字
 *   函数内变量 v_名字
 *   中间结果   t1 t2 t3 ...
 * 汉字变量名会被改写成 _uXXXX 形式，保证是合法的 C 标识符
 */

#include "bl.h"
#include <stdarg.h>

int g_qe_mode = 0;   /* 1 = 出 .qe，不写 windows.h */
int g_lib_mode = 0;  /* 1 = 出 .so/.dll，不写 main，改成可被宿主调的出口 */

/* ---------------- 缓冲 ---------------- */

typedef struct {
    char *p;
    int n;
    int cap;
} Buf;

static void bgrow(Buf *b, int need) {
    if (b->n + need + 1 > b->cap) {
        int cap = b->cap ? b->cap : 256;
        while (cap < b->n + need + 1) cap = cap * 2;
        b->p = xrealloc(b->p, (size_t)cap);
        b->cap = cap;
    }
}

static void bs(Buf *b, const char *s) {
    int n = (int)strlen(s);
    bgrow(b, n);
    memcpy(b->p + b->n, s, (size_t)n);
    b->n += n;
    b->p[b->n] = 0;
}

static void bf(Buf *b, const char *fmt, ...) {
    char tmp[1024];
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof(tmp)) n = (int)sizeof(tmp) - 1;
    bgrow(b, n);
    memcpy(b->p + b->n, tmp, (size_t)n);
    b->n += n;
    b->p[b->n] = 0;
}

/* ---------------- 名字改写 ---------------- */

/* 把任意名字换成 ASCII 标识符：字母数字下划线保留，其余字节写成 _uXX */
/* 名字统一长度上限：所有调用点的缓冲都 >= 512，所以截断只在这里发生，
   不会再出现“声明用长名、引用用短名”对不上的情况；超长时补 8 位哈希保唯一 */
#define BLM 300

static unsigned bl_hash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static void mangle(const char *s, char *out, int cap) {
    int i = 0, j = 0;
    unsigned char c;
    char full[BLM * 8 + 8];
    int fj = 0;
    while (s[i] && fj < (int)sizeof(full) - 6) {
        c = (unsigned char)s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_') {
            full[fj++] = (char)c;
        } else {
            fj += snprintf(full + fj, sizeof(full) - (size_t)fj, "_u%02x", c);
        }
        i++;
    }
    full[fj] = 0;
    if (fj <= BLM) {
        snprintf(out, (size_t)cap, "%s", full);
        return;
    }
    memcpy(out, full, (size_t)(BLM - 9));
    snprintf(out + (BLM - 9), (size_t)(cap - (BLM - 9)), "_%08x", bl_hash(s));
}

/* 把一个字符串写成 C 字面量，非 ASCII 字节用 \xHH 转义 */
static void cstr(Buf *b, const char *p, int n) {
    int i;
    char tmp[8];
    bs(b, "\"");
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c == '"') bs(b, "\\\"");
        else if (c == '\\') bs(b, "\\\\");
        else if (c == '\n') bs(b, "\\n");
        else if (c == '\t') bs(b, "\\t");
        else if (c == '\r') bs(b, "\\r");
        else if (c >= 0x20 && c < 0x7F) {
            tmp[0] = (char)c;
            tmp[1] = 0;
            bs(b, tmp);
        } else {
            snprintf(tmp, sizeof(tmp), "\\x%02X", c);
            bs(b, tmp);
            bs(b, "\"\"");      /* 防止后面的十六进制字符被吞进转义 */
        }
    }
    bs(b, "\"");
}

/* ---------------- 全局表 ---------------- */

typedef struct {
    char *nm;
    Node *nd;
} GFn;

static GFn *GF;
static int NGF;
static char **GV;
static int NGV;

static void add_fn(const char *nm, Node *nd) {
    GF = xrealloc(GF, sizeof(GFn) * (size_t)(NGF + 1));
    GF[NGF].nm = xstrdup2(nm);
    GF[NGF].nd = nd;
    NGF++;
}

static void add_gv(const char *nm) {
    int i;
    for (i = 0; i < NGV; i++)
        if (strcmp(GV[i], nm) == 0) return;
    GV = xrealloc(GV, sizeof(char *) * (size_t)(NGV + 1));
    GV[NGV] = xstrdup2(nm);
    NGV++;
}

static int is_native(const char *nm);

/* 收集所有函数定义，顺便找全局变量名
 * in_func 为真表示已经进了函数体，这时候的 let 都是局部变量，不算全局
 */
static void scan(Node *n, int in_func) {
    int i;
    if (!n) return;
    if (n->k == N_FUNC) {
        add_fn(n->name, n);
        scan(n->b, 1);
        return;
    }
    if (n->k == N_LET && !in_func) add_gv(n->name);
    if (n->k == N_TRY && n->name && !in_func) add_gv(n->name);
    if (n->k == N_FOR && !in_func) {
        add_gv(n->name);
        if (n->name2) add_gv(n->name2);
    }
    scan(n->a, in_func);
    scan(n->b, in_func);
    scan(n->c, in_func);
    for (i = 0; i < n->n; i++) scan(n->v[i], in_func);
}

/* 收集某个函数体内声明的变量（不进嵌套函数） */
static void scan_locals(Node *n, char ***arr, int *cnt) {
    int i;
    if (!n) return;
    if (n->k == N_FUNC) return;
    if (n->k == N_LET) {
        int j;
        for (j = 0; j < *cnt; j++)
            if (strcmp((*arr)[j], n->name) == 0) return;
        *arr = xrealloc(*arr, sizeof(char *) * (size_t)(*cnt + 1));
        (*arr)[*cnt] = xstrdup2(n->name);
        (*cnt)++;
        return;
    }
    if (n->k == N_TRY && n->name) {
        int j, has;
        has = 0;
        for (j = 0; j < *cnt; j++)
            if (strcmp((*arr)[j], n->name) == 0) has = 1;
        if (!has) {
            *arr = xrealloc(*arr, sizeof(char *) * (size_t)(*cnt + 1));
            (*arr)[*cnt] = xstrdup2(n->name);
            (*cnt)++;
        }
    }
    if (n->k == N_FOR) {
        int j, has;
        has = 0;
        for (j = 0; j < *cnt; j++)
            if (strcmp((*arr)[j], n->name) == 0) has = 1;
        if (!has) {
            *arr = xrealloc(*arr, sizeof(char *) * (size_t)(*cnt + 1));
            (*arr)[*cnt] = xstrdup2(n->name);
            (*cnt)++;
        }
        if (n->name2) {
            has = 0;
            for (j = 0; j < *cnt; j++)
                if (strcmp((*arr)[j], n->name2) == 0) has = 1;
            if (!has) {
                *arr = xrealloc(*arr, sizeof(char *) * (size_t)(*cnt + 1));
                (*arr)[*cnt] = xstrdup2(n->name2);
                (*cnt)++;
            }
        }
    }
body:
    scan_locals(n->a, arr, cnt);
    scan_locals(n->b, arr, cnt);
    scan_locals(n->c, arr, cnt);
    for (i = 0; i < n->n; i++) scan_locals(n->v[i], arr, cnt);
}

/* 内置函数名表（0.2 已改成“找不到就交给运行时查”，这张表只留给老代码兼容） */
static const char *NATS[] = {
    "印", "print", "读", "input", "长", "len", "范围", "range",
    "追加", "push", "弹出", "pop", "数", "num", "字", "str",
    "类型", "type", "绝对值", "abs", NULL
};

static int is_native(const char *nm) {
    int i;
    for (i = 0; NATS[i]; i++)
        if (strcmp(NATS[i], nm) == 0) return 1;
    return 0;
}

/* ---------------- 生成上下文 ---------------- */

typedef struct {
    char lbl[24];   /* goto 落点 */
    char rv[24];    /* 暂存返回值 / 待重抛的消息 */
    char rf[24];    /* 有没有要返回 */
    char th[24];    /* 有没有要往外重抛 */
} TryCtx;

typedef struct {
    Buf body;
    int tmp;
    char **loc;
    int nloc;
    char **par;
    int npar;
    char **live;    /* 主程序里已经“执行到”的全局变量：内置函数被同名变量盖住要跟着算 */
    int nlive;
    int loop;
    int inmain;
    int ret_ok;
    TryCtx tries[12];   /* 试 块嵌套，return 要先跑 最后 */
    int ntry;
} Fx;

static void tmpname(Fx *f, char *out, size_t cap) {
    f->tmp++;
    snprintf(out, cap, "t%d", f->tmp);
}

/* 主程序里走到一条 let / for 之后，这个名字才“生效”，跟解释器一致 */
static void addlive(Fx *f, const char *nm) {
    int i;
    for (i = 0; i < f->nlive; i++)
        if (strcmp(f->live[i], nm) == 0) return;
    f->live = xrealloc(f->live, sizeof(char *) * (size_t)(f->nlive + 1));
    f->live[f->nlive] = xstrdup2(nm);
    f->nlive++;
}

/* 解析一个变量名，成功返回 1 并把 C 标识符写进 out */
static int resolve(Fx *f, const char *nm, char *out) {
    int i;
    char m[4096];
    if (f->inmain) {
        for (i = 0; i < f->nlive; i++)
            if (strcmp(f->live[i], nm) == 0) {
                mangle(nm, m, sizeof(m));
                snprintf(out, 512, "gv_%s", m);
                return 1;
            }
    } else {
        for (i = 0; i < f->nloc; i++)
            if (strcmp(f->loc[i], nm) == 0) {
                mangle(nm, m, sizeof(m));
                snprintf(out, 512, "v_%s", m);
                return 1;
            }
        for (i = 0; i < f->npar; i++)
            if (strcmp(f->par[i], nm) == 0) {
                mangle(nm, m, sizeof(m));
                snprintf(out, 512, "v_%s", m);
                return 1;
            }
        for (i = 0; i < NGV; i++)
            if (strcmp(GV[i], nm) == 0) {
                mangle(nm, m, sizeof(m));
                snprintf(out, 512, "gv_%s", m);
                return 1;
            }
    }
    for (i = 0; i < NGF; i++)
        if (strcmp(GF[i].nm, nm) == 0) {
            mangle(nm, m, sizeof(m));
            snprintf(out, 512, "gf_%s", m);
            return 1;
        }
    return 0;
}

static void gexpr(Fx *f, Node *n, char *out, size_t cap);
static void gstmt(Fx *f, Node *s);

static void gblock(Fx *f, Node *b) {
    int i;
    if (!b) return;
    for (i = 0; i < b->n; i++) gstmt(f, b->v[i]);
}

/* ---------------- 语句 ---------------- */

static void gstmt(Fx *f, Node *s) {
    char a[512], b2[512], c[512];
    int ln = s->ln;

    if (g_err || !s) return;
    bf(&f->body, "bl_ln = %d;\n", ln);

    switch (s->k) {
    case N_LET:
    case N_SET: {
        char nm[4096];
        gexpr(f, s->a, a, sizeof(a));
        if (s->k == N_LET && f->inmain) addlive(f, s->name);
        if (!resolve(f, s->name, nm)) {
            err_set(ln, "变量 %s 在这里看不到，先用 let 定义（编译版只能访问全局变量和自己函数里的变量）", s->name);
            return;
        }
        bf(&f->body, "%s = %s;\n", nm, a);
        break;
    }

    case N_SETIDX:
        gexpr(f, s->a, a, sizeof(a));
        gexpr(f, s->b, b2, sizeof(b2));
        gexpr(f, s->c, c, sizeof(c));
        bf(&f->body, "bl_setindex(%s, %s, %s, %d);\n", a, b2, c, ln);
        break;

    case N_EXPR:
        gexpr(f, s->a, a, sizeof(a));
        bf(&f->body, "(void)%s;\n", a);
        break;

    case N_IF:
        gexpr(f, s->a, a, sizeof(a));
        bf(&f->body, "if (bl_truth(%s)) {\n", a);
        gblock(f, s->b);
        if (s->c) {
            bs(&f->body, "} else {\n");
            if (s->c->k == N_BLOCK) gblock(f, s->c);
            else gstmt(f, s->c);
        }
        bs(&f->body, "}\n");
        break;

    case N_WHILE:
        bs(&f->body, "for (;;) {\n");
        gexpr(f, s->a, a, sizeof(a));
        bf(&f->body, "if (!bl_truth(%s)) break;\n", a);
        f->loop++;
        gblock(f, s->b);
        f->loop--;
        bs(&f->body, "}\n");
        break;

    case N_FOR: {
        char seq[32], i[24], cnt[24], nm[512], nm2[512];
        gexpr(f, s->a, seq, sizeof(seq));
        tmpname(f, i, sizeof(i));
        tmpname(f, cnt, sizeof(cnt));
        if (f->inmain) addlive(f, s->name);
        if (!resolve(f, s->name, nm)) {
            err_set(ln, "循环变量 %s 在这里看不到", s->name);
            return;
        }
        if (s->name2) {
            if (f->inmain) addlive(f, s->name2);
            if (!resolve(f, s->name2, nm2)) {
                err_set(ln, "循环变量 %s 在这里看不到", s->name2);
                return;
            }
        }
        bs(&f->body, "{\n");
        bf(&f->body, "int %s = 0, %s = bl_iter_count(%s, %d);\n", i, cnt, seq, ln);
        bf(&f->body, "for (; %s < %s; %s++) {\n", i, cnt, i);
        if (s->name2) {
            /* 双变量：列表是 序号/元素，字典是 键/值，字符串是 序号/字 */
            bf(&f->body, "%s = bl_iter2_a(%s, %s, %d);\n", nm, seq, i, ln);
            bf(&f->body, "%s = bl_iter2_b(%s, %s, %d);\n", nm2, seq, i, ln);
        } else {
            bf(&f->body, "%s = bl_iter_at(%s, %s, %d);\n", nm, seq, i, ln);
        }
        f->loop++;
        gblock(f, s->b);
        f->loop--;
        bs(&f->body, "}\n}\n");
        break;
    }

    case N_FUNC:
        break;      /* 函数都在文件开头统一生成，这里跳过 */

    case N_RETURN:
        if (!f->ret_ok) {
            err_set(ln, "return 只能写在函数里面");
            return;
        }
        if (s->a) gexpr(f, s->a, a, sizeof(a));
        else strcpy(a, "bl_null()");
        if (f->ntry > 0) {
            /* 在 试 里面：先把值存起来，跳到收尾处跑完 最后 再真的返回 */
            TryCtx *t = &f->tries[f->ntry - 1];
            bf(&f->body, "%s = %s; %s = 1; goto %s;\n", t->rv, a, t->rf, t->lbl);
        } else {
            bf(&f->body, "return %s;\n", a);
        }
        break;

    case N_BREAK:
        if (f->loop <= 0) {
            err_set(ln, "break 只能写在循环里面");
            return;
        }
        bs(&f->body, "break;\n");
        break;

    case N_CONTINUE:
        if (f->loop <= 0) {
            err_set(ln, "continue 只能写在循环里面");
            return;
        }
        bs(&f->body, "continue;\n");
        break;

    case N_TRY: {
        char nm[4096];
        char lb[24];
        TryCtx *t;
        if (f->ntry >= 12) {
            err_set(ln, "试 嵌得太深了，最多 12 层");
            return;
        }
        t = &f->tries[f->ntry];
        snprintf(t->lbl, sizeof t->lbl, "L_try%d", f->tmp);
        snprintf(t->rv, sizeof t->rv, "rv_t%d", f->tmp);
        snprintf(t->rf, sizeof t->rf, "rf_t%d", f->tmp);
        snprintf(t->th, sizeof t->th, "th_t%d", f->tmp);
        snprintf(lb, sizeof lb, "tv_t%d", f->tmp);
        f->tmp++;
        nm[0] = 0;
        if (s->name) {
            if (f->inmain) addlive(f, s->name);
            if (!resolve(f, s->name, nm)) {
                err_set(ln, "变量 %s 在这里看不到，先用 let 定义（编译版只能访问全局变量和自己函数里的变量）", s->name);
                return;
            }
        }
        bf(&f->body, "{\nBVal %s = bl_null();\nint %s = 0;\nint %s = 0;\nint %s = bl_try_level();\n",
           t->rv, t->rf, t->th, lb);
        bs(&f->body, "bl_try_enter();\n");
        bs(&f->body, "if (setjmp(*bl_try_buf()) == 0) {\n");
        f->ntry++;
        gblock(f, s->a);
        f->ntry--;
        bf(&f->body, "bl_try_leave(%s);\n", lb);
        bs(&f->body, "} else {\n");
        bf(&f->body, "bl_try_leave(%s);\n", lb);
        if (s->name) {
            bf(&f->body, "%s = bl_str(bl_try_msg(), (int)strlen(bl_try_msg()));\n", nm);
            f->ntry++;
            gblock(f, s->b);
            f->ntry--;
        } else {
            /* 没有 捕：先记下来，跑完 最后 再往外抛 */
            bf(&f->body, "%s = bl_str(bl_try_msg(), (int)strlen(bl_try_msg()));\n", t->rv);
            bf(&f->body, "%s = 1;\n", t->th);
        }
        bs(&f->body, "}\n");
        bf(&f->body, "%s: ;\n", t->lbl);
        bf(&f->body, "bl_try_leave(%s);\n", lb);
        if (s->c) gblock(f, s->c);         /* 最后 不在 try 里，return 直接返回 */
        if (!s->name) bf(&f->body, "if (%s) bl_rethrow(%s);\n", t->th, t->rv);
        if (f->ret_ok) bf(&f->body, "if (%s) { ", t->rf);
        if (f->ntry > 0) {
            TryCtx *o = &f->tries[f->ntry - 1];
            bf(&f->body, "%s = %s; %s = 1; goto %s; ", o->rv, t->rv, o->rf, o->lbl);
        } else if (f->ret_ok) {
            bf(&f->body, "return %s; ", t->rv);
        }
        if (f->ret_ok) bs(&f->body, "}\n");
        bs(&f->body, "}\n");
        break;
    }

    case N_BLOCK:
        gblock(f, s);
        break;

    default:
        err_set(ln, "内部错误：不认识的语句");
        break;
    }
}

/* ---------------- 表达式 ---------------- */

static const char *bop_name(int op) {
    switch (op) {
    case OP_ADD: return "BOP_ADD";
    case OP_SUB: return "BOP_SUB";
    case OP_MUL: return "BOP_MUL";
    case OP_DIV: return "BOP_DIV";
    case OP_MOD: return "BOP_MOD";
    case OP_POW: return "BOP_POW";
    case OP_EQ: return "BOP_EQ";
    case OP_NE: return "BOP_NE";
    case OP_LT: return "BOP_LT";
    case OP_LE: return "BOP_LE";
    case OP_GT: return "BOP_GT";
    case OP_GE: return "BOP_GE";
    case OP_IN: return "BOP_IN";
    case OP_NOTIN: return "BOP_NOTIN";
    case OP_NEG: return "BOP_NEG";
    case OP_NOT: return "BOP_NOT";
    }
    return "BOP_ADD";
}

static void gexpr(Fx *f, Node *n, char *out, size_t cap) {
    char a[512], b2[512], t[24];
    int i;

    if (g_err || !n) {
        snprintf(out, cap, "bl_null()");
        return;
    }

    switch (n->k) {
    case N_NUM:
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_num(%.17g);\n", t, n->num);
        snprintf(out, cap, "%s", t);
        break;

    case N_STR:
        tmpname(f, t, sizeof(t));
        bs(&f->body, "BVal ");
        bs(&f->body, t);
        bs(&f->body, " = bl_str(");
        cstr(&f->body, n->name, (int)strlen(n->name));
        bf(&f->body, ", %d);\n", (int)strlen(n->name));
        snprintf(out, cap, "%s", t);
        break;

    case N_NULL:
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_null();\n", t);
        snprintf(out, cap, "%s", t);
        break;

    case N_VAR: {
        char nm[4096];
        if (resolve(f, n->name, nm)) {
            snprintf(out, cap, "%s", nm);
            return;
        }
        /* 找不到就交给运行时当内置函数查，查不到再报“变量没定义” */
        tmpname(f, t, sizeof(t));
        bs(&f->body, "BVal ");
        bs(&f->body, t);
        bs(&f->body, " = bl_getnative(");
        cstr(&f->body, n->name, (int)strlen(n->name));
        bs(&f->body, ");\n");
        snprintf(out, cap, "%s", t);
        break;
    }

    case N_DICT:
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_newdict();\n", t);
        for (i = 0; i + 1 < n->n; i += 2) {
            gexpr(f, n->v[i], a, sizeof(a));
            gexpr(f, n->v[i + 1], b2, sizeof(b2));
            bf(&f->body, "bl_dict_set(%s, %s, %s);\n", t, a, b2);
        }
        snprintf(out, cap, "%s", t);
        break;

    case N_SLICE: {
        char s1[512], s2[512];
        gexpr(f, n->a, a, sizeof(a));
        if (n->b) gexpr(f, n->b, s1, sizeof(s1)); else snprintf(s1, 512, "bl_null()");
        if (n->c) gexpr(f, n->c, s2, sizeof(s2)); else snprintf(s2, 512, "bl_null()");
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_slice(%s, %s, %s, %d);\n", t, a, s1, s2, n->ln);
        snprintf(out, cap, "%s", t);
        break;
    }

    case N_METHOD: {
        char rv[512], av[24];
        gexpr(f, n->a, rv, sizeof(rv));
        tmpname(f, av, sizeof(av));
        bf(&f->body, "BVal %s[%d];\n", av, n->n ? n->n : 1);
        for (i = 0; i < n->n; i++) {
            gexpr(f, n->v[i], a, sizeof(a));
            bf(&f->body, "%s[%d] = %s;\n", av, i, a);
        }
        tmpname(f, t, sizeof(t));
        bs(&f->body, "BVal ");
        bs(&f->body, t);
        bs(&f->body, " = bl_method(");
        bs(&f->body, rv);
        bs(&f->body, ",");
        cstr(&f->body, n->name, (int)strlen(n->name));
        bf(&f->body, ", %s, %d, %d);\n", av, n->n, n->ln);
        snprintf(out, cap, "%s", t);
        break;
    }

    case N_LIST:
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_newlist();\n", t);
        for (i = 0; i < n->n; i++) {
            gexpr(f, n->v[i], a, sizeof(a));
            bf(&f->body, "bl_list_add(%s, %s);\n", t, a);
        }
        snprintf(out, cap, "%s", t);
        break;

    case N_UN:
        gexpr(f, n->a, a, sizeof(a));
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_un(%s, %s, %d);\n", t, bop_name(n->op), a, n->ln);
        snprintf(out, cap, "%s", t);
        break;

    case N_BIN:
        if (n->op == OP_AND || n->op == OP_OR) {
            gexpr(f, n->a, a, sizeof(a));
            tmpname(f, t, sizeof(t));
            bf(&f->body, "BVal %s;\n", t);
            bf(&f->body, "if (%sbl_truth(%s)) {\n",
               n->op == OP_OR ? "" : "!", a);
            bf(&f->body, "%s = %s;\n", t, a);
            bs(&f->body, "} else {\n");
            gexpr(f, n->b, b2, sizeof(b2));
            bf(&f->body, "%s = %s;\n", t, b2);
            bs(&f->body, "}\n");
            snprintf(out, cap, "%s", t);
            break;
        }
        gexpr(f, n->a, a, sizeof(a));
        gexpr(f, n->b, b2, sizeof(b2));
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_op(%s, %s, %s, %d);\n", t, bop_name(n->op), a, b2, n->ln);
        snprintf(out, cap, "%s", t);
        break;

    case N_INDEX:
        gexpr(f, n->a, a, sizeof(a));
        gexpr(f, n->b, b2, sizeof(b2));
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_index(%s, %s, %d);\n", t, a, b2, n->ln);
        snprintf(out, cap, "%s", t);
        break;

    case N_CALL: {
        /* fv 装的是被调函数的表达式/名字，中文名会被拆成 gf__ue6_u94_... 很长，
           不能只给 32 字节，否则名字被截断后生成的 C 代码找不到符号 */
        char fv[512], av[64];
        gexpr(f, n->a, fv, sizeof(fv));
        tmpname(f, av, sizeof(av));
        bf(&f->body, "BVal %s[%d];\n", av, n->n ? n->n : 1);
        for (i = 0; i < n->n; i++) {
            gexpr(f, n->v[i], a, sizeof(a));
            bf(&f->body, "%s[%d] = %s;\n", av, i, a);
        }
        tmpname(f, t, sizeof(t));
        bf(&f->body, "BVal %s = bl_call(%s, %s, %d, %d);\n", t, fv, av, n->n, n->ln);
        snprintf(out, cap, "%s", t);
        break;
    }

    default:
        err_set(n->ln, "内部错误：这个表达式生成不了");
        snprintf(out, cap, "bl_null()");
        break;
    }
}

/* ---------------- 输出整体 ---------------- */

char *blc_gen(Node *prog) {
    Buf gvars, protos, funcs, mainb;
    int i, j;
    char m[4096];

    GF = NULL;
    NGF = 0;
    GV = NULL;
    NGV = 0;

    memset(&gvars, 0, sizeof(gvars));
    memset(&protos, 0, sizeof(protos));
    memset(&funcs, 0, sizeof(funcs));
    memset(&mainb, 0, sizeof(mainb));

    scan(prog, 0);
    if (g_err) return NULL;

    /* 全局变量，零初始化正好是“空” */
    for (i = 0; i < NGV; i++) {
        mangle(GV[i], m, sizeof(m));
        bf(&gvars, "static BVal gv_%s;\n", m);
    }
    for (i = 0; i < NGF; i++) {
        mangle(GF[i].nm, m, sizeof(m));
        bf(&gvars, "static BVal gf_%s;\n", m);
    }

    /* 函数原型 */
    for (i = 0; i < NGF; i++) {
        mangle(GF[i].nm, m, sizeof(m));
        bf(&protos, "static BVal fn_%s(BVal *a, int n);\n", m);
    }

    /* 函数体 */
    for (i = 0; i < NGF; i++) {
        Node *fn = GF[i].nd;
        Fx f;
        char nm[4096];
        int k;

        memset(&f, 0, sizeof(f));
        f.ret_ok = 1;
        scan_locals(fn->b, &f.loc, &f.nloc);
        f.npar = fn->n;
        f.par = xrealloc(NULL, sizeof(char *) * (size_t)(fn->n > 0 ? fn->n : 1));
        for (k = 0; k < fn->n; k++) f.par[k] = fn->v[k]->name;
        /* 参数名不能重复声明：把跟参数同名的局部变量剔掉 */
        {
            int p, q = 0;
            for (p = 0; p < f.nloc; p++) {
                int same = 0;
                for (k = 0; k < fn->n; k++)
                    if (strcmp(f.loc[p], fn->v[k]->name) == 0) same = 1;
                if (!same) f.loc[q++] = f.loc[p];
            }
            f.nloc = q;
        }
        mangle(GF[i].nm, nm, sizeof(nm));

        bf(&funcs, "static BVal fn_%s(BVal *a, int n) {\n", nm);
        bs(&funcs, "    (void)n; (void)a;\n");
        for (k = 0; k < fn->n; k++) {
            char pm[4096];
            mangle(fn->v[k]->name, pm, sizeof(pm));
            if (fn->v[k]->a) {
                /* 有默认值：先把默认表达式算出来，再按调用时给没给挑一个 */
                Buf hold = f.body;
                char dv[512];
                memset(&f.body, 0, sizeof(f.body));
                gexpr(&f, fn->v[k]->a, dv, sizeof(dv));
                if (f.body.p && f.body.n > 0) {
                    bgrow(&funcs, f.body.n);
                    memcpy(funcs.p + funcs.n, f.body.p, (size_t)f.body.n);
                    funcs.n += f.body.n;
                    funcs.p[funcs.n] = 0;
                }
                f.body = hold;
                bf(&funcs, "    BVal v_%s = (n > %d) ? a[%d] : %s;\n", pm, k, k, dv);
            } else {
                bf(&funcs, "    BVal v_%s = a[%d];\n", pm, k);
            }
        }
        for (k = 0; k < f.nloc; k++) {
            char lm[4096];
            mangle(f.loc[k], lm, sizeof(lm));
            bf(&funcs, "    BVal v_%s = bl_null();\n", lm);
        }
        gblock(&f, fn->b);
        bgrow(&funcs, f.body.n);
        memcpy(funcs.p + funcs.n, f.body.p ? f.body.p : "", (size_t)f.body.n);
        funcs.n += f.body.n;
        funcs.p[funcs.n] = 0;
        bs(&funcs, "    return bl_null();\n}\n\n");
        if (g_err) return NULL;
    }

    /* 主函数：全局变量初始化 + 顶层语句 */
    {
        Fx f;
        memset(&f, 0, sizeof(f));
        f.inmain = 1;
        f.ret_ok = 0;
        gblock(&f, prog);
        if (g_err) return NULL;

        if (g_lib_mode) bs(&mainb, "static int bl_body(void) {\n");
        else bs(&mainb, "int main(void) {\n");
#ifdef _WIN32
        bs(&mainb, "    SetConsoleOutputCP(65001);\n");
        bs(&mainb, "    SetConsoleCP(65001);\n");
#endif
        bs(&mainb, "    bl_ln = 0;\n");
        for (j = 0; j < NGF; j++) {
            char fm[4096];
            mangle(GF[j].nm, fm, sizeof(fm));
            bs(&mainb, "    ");
            bs(&mainb, "gf_");
            bs(&mainb, fm);
            bs(&mainb, " = bl_makefunc(fn_");
            bs(&mainb, fm);
            bs(&mainb, ", ");
            cstr(&mainb, GF[j].nm, (int)strlen(GF[j].nm));
            bf(&mainb, ", %d);\n", GF[j].nd->n);
        }
        bgrow(&mainb, f.body.n);
        memcpy(mainb.p + mainb.n, f.body.p ? f.body.p : "", (size_t)f.body.n);
        mainb.n += f.body.n;
        mainb.p[mainb.n] = 0;
        bs(&mainb, "    return 0;\n}\n");
    }

    /* 动态库出口：宿主拿字符串进来、拿字符串回去，参数个数和错误都当场告诉他 */
    if (g_lib_mode) {
        int j2;
        bs(&mainb, "\n/* ---- 动态库出口（blc --so 生成，别手改） ---- */\n");
        bs(&mainb, "#if defined(_WIN32)\n#define BL_EXPORT __declspec(dllexport)\n");
        bs(&mainb, "#else\n#define BL_EXPORT __attribute__((visibility(\"default\")))\n#endif\n\n");
        bs(&mainb, "typedef struct { const char *nm; BFnPtr fn; int np; int nreq; } BLExp;\n");
        bs(&mainb, "static const BLExp bl_exp_tab[] = {\n");
        for (j2 = 0; j2 < NGF; j2++) {
            char fm[4096];
            int k2, req = 0;
            mangle(GF[j2].nm, fm, sizeof(fm));
            for (k2 = 0; k2 < GF[j2].nd->n; k2++) if (!GF[j2].nd->v[k2]->a) req++;
            bs(&mainb, "    { ");
            cstr(&mainb, GF[j2].nm, (int)strlen(GF[j2].nm));
            bf(&mainb, ", fn_%s, %d, %d },\n", fm, GF[j2].nd->n, req);
        }
        bs(&mainb, "    { 0, 0, 0, 0 }\n};\n\n");
        bs(&mainb, "static char bl_exp_err[1200];\n");
        bs(&mainb, "static int bl_exp_hit = 0;\n\n");
        bs(&mainb, "static void bl_exp_seterr(const char *m) {\n");
        bs(&mainb, "    snprintf(bl_exp_err, sizeof(bl_exp_err), \"%s\", m ? m : \"\");\n}\n\n");
        bs(&mainb, "BL_EXPORT const char *bl_lib_version(void) { return ");
        cstr(&mainb, BL_VERSION, (int)strlen(BL_VERSION));
        bs(&mainb, "; }\n");
        bs(&mainb, "BL_EXPORT int bl_lib_count(void) { return (int)(sizeof(bl_exp_tab) / sizeof(bl_exp_tab[0]) - 1); }\n");
        bs(&mainb, "BL_EXPORT const char *bl_lib_name(int i) { return (i >= 0 && i < bl_lib_count()) ? bl_exp_tab[i].nm : 0; }\n");
        bs(&mainb, "BL_EXPORT int bl_lib_arity(int i) { return (i >= 0 && i < bl_lib_count()) ? bl_exp_tab[i].np : -1; }\n");
        bs(&mainb, "BL_EXPORT int bl_lib_need(int i) { return (i >= 0 && i < bl_lib_count()) ? bl_exp_tab[i].nreq : -1; }\n");
        bs(&mainb, "BL_EXPORT const char *bl_lib_error(void) { return bl_exp_err; }\n");
        bs(&mainb, "BL_EXPORT void bl_lib_free(void *p) { if (p) free(p); }\n\n");
        bs(&mainb, "/* 跑一遍 .bl 里的顶层语句（只会跑一次），0 成功 */\n");
        bs(&mainb, "BL_EXPORT int bl_lib_run(void) {\n");
        bs(&mainb, "    int lv; jmp_buf *jb;\n");
        bs(&mainb, "    bl_exp_err[0] = 0;\n");
        bs(&mainb, "    if (bl_exp_hit) { bl_exp_seterr(\"这个库已经跑过一遍了\"); return 2; }\n");
        bs(&mainb, "    bl_exp_hit = 1;\n");
        bs(&mainb, "    lv = bl_try_enter(); jb = bl_try_buf();\n");
        bs(&mainb, "    if (setjmp(*jb)) { bl_try_leave(lv); bl_exp_seterr(bl_try_msg()); return 1; }\n");
        bs(&mainb, "    bl_body();\n");
        bs(&mainb, "    bl_try_leave(lv);\n");
        bs(&mainb, "    return 0;\n}\n\n");
        bs(&mainb, "/* 调一个函数：参数全当文本，返回值也是文本（blc 的 bl_lib_free 放）*/\n");
        bs(&mainb, "BL_EXPORT char *bl_lib_call(const char *fn, int argc, const char *const *argv) {\n");
        bs(&mainb, "    const BLExp *e = 0; BVal *volatile a; BVal r; char *out; int i, lv; jmp_buf *jb;\n");
        bs(&mainb, "    bl_exp_err[0] = 0;\n");
        bs(&mainb, "    if (!fn) { bl_exp_seterr(\"没给函数名\"); return 0; }\n");
        bs(&mainb, "    for (i = 0; i < bl_lib_count(); i++)\n");
        bs(&mainb, "        if (strcmp(bl_exp_tab[i].nm, fn) == 0) { e = &bl_exp_tab[i]; break; }\n");
        bs(&mainb, "    if (!e) { snprintf(bl_exp_err, sizeof(bl_exp_err), \"没有这个函数：%s\", fn); return 0; }\n");
        bs(&mainb, "    if (argc < e->nreq || argc > e->np) {\n");
        bs(&mainb, "        snprintf(bl_exp_err, sizeof(bl_exp_err), \"%s 要 %d~%d 个参数，给了 %d 个\", fn, e->nreq, e->np, argc);\n");
        bs(&mainb, "        return 0; }\n");
        bs(&mainb, "    a = (BVal *)malloc(sizeof(BVal) * (size_t)(argc > 0 ? argc : 1));\n");
        bs(&mainb, "    if (!a) { bl_exp_seterr(\"内存不够\"); return 0; }\n");
        bs(&mainb, "    for (i = 0; i < argc; i++) {\n");
        bs(&mainb, "        const char *p = (argv && argv[i]) ? argv[i] : \"\";\n");
        bs(&mainb, "        a[i] = bl_from_text(p, (int)strlen(p));\n");
        bs(&mainb, "    }\n");
        bs(&mainb, "    lv = bl_try_enter(); jb = bl_try_buf();\n");
        bs(&mainb, "    if (setjmp(*jb)) { bl_try_leave(lv); free((void *)a); bl_exp_seterr(bl_try_msg()); return 0; }\n");
        bs(&mainb, "    r = e->fn((BVal *)a, argc);\n");
        bs(&mainb, "    bl_try_leave(lv);\n");
        bs(&mainb, "    free((void *)a);\n");
        bs(&mainb, "    out = bl_text_c(r);\n");
        bs(&mainb, "    if (!out) { bl_exp_seterr(\"结果转文本失败\"); return 0; }\n");
        bs(&mainb, "    return out;\n}\n");
    }

    /* 拼成一份完整 C 文件 */
    {
        Buf out;
        memset(&out, 0, sizeof(out));
        bs(&out, "/* 这个文件由 B.L. 编译器自动生成，别手改，改 .bl 再重新编 */\n");
        bs(&out, "#include \"blrt.h\"\n");
#ifdef _WIN32
        if (!g_qe_mode) bs(&out, "#include <windows.h>\n");
#endif
        bs(&out, "\n");
        if (gvars.p) bs(&out, gvars.p);
        bs(&out, "\n");
        if (protos.p) bs(&out, protos.p);
        bs(&out, "\n");
        if (funcs.p) bs(&out, funcs.p);
        bs(&out, mainb.p ? mainb.p : "");
        return out.p;
    }
}

/* 出完动态库，main.c 要拿这份清单去打出来给人看，所以开个口子读 GF */
int bl_fn_count(void) { return NGF; }
const char *bl_fn_name(int i) { return (i >= 0 && i < NGF) ? GF[i].nm : 0; }
int bl_fn_arity(int i) { return (i >= 0 && i < NGF) ? GF[i].nd->n : -1; }
int bl_fn_need(int i) {
    int k, n = 0;
    if (i < 0 || i >= NGF) return -1;
    for (k = 0; k < GF[i].nd->n; k++) if (!GF[i].nd->v[k]->a) n++;
    return n;
}
