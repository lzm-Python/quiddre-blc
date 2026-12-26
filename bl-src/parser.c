/* B.L. 语法分析
 * 手写递归下降：一个函数对应一条语法规则，从最外层语句一层层往下拆
 * 出错就置 bad 标记，一路往回返 NULL，最后由 parse_program 统一收口
 *
 * 语言 0.2 新增：
 *   字典字面量 {"a": 1}
 *   切片 a[1:3] / a[:3] / a[1:]
 *   方法调用 s.切分(",")（内部就是拿接收者当第一个参数调内置函数）
 *   成员判断 k in d / not in
 *   增强赋值 x += 1、a[i] -= 2
 *   函数默认参数 func f(a, b = 2)
 *   双变量遍历 for k, v in 字典
 */

#include "bl.h"

static Tok *ts;
static int tn;
static int pos;
static int bad;

/* ---------------- 词表操作 ---------------- */

static Tok *cur(void) {
    return &ts[pos];
}

static int at(KTag k) {
    return ts[pos].k == k;
}

static int at_op(int o) {
    return ts[pos].k == K_OP && ts[pos].op == o;
}

static Tok *adv(void) {
    Tok *t = &ts[pos];
    if (pos < tn - 1) pos = pos + 1;
    return t;
}

static void skipnl(void) {
    while (at(K_NL) || at(K_SEMI)) adv();
}

/* 给报错用的符号名 */
static const char *tname(Tok *t) {
    switch (t->k) {
    case K_EOF:  return "文件结束";
    case K_NL:   return "换行";
    case K_NUM:  return "数字";
    case K_STR:  return "字符串";
    case K_NAME: return t->s;
    case K_OP:   return t->s ? t->s : "运算符";
    case K_OPASSIGN: return t->s ? t->s : "增强赋值";
    case K_ASSIGN: return "=";
    case K_LP: return "(";
    case K_RP: return ")";
    case K_LB: return "[";
    case K_RB: return "]";
    case K_LC: return "{";
    case K_RC: return "}";
    case K_COMMA: return ",";
    case K_SEMI: return ";";
    case K_COLON: return ":";
    case K_DOT: return ".";
    default: return t->s ? t->s : "关键字";
    }
}

static void fail(const char *what) {
    if (bad) return;
    err_set(cur()->ln, "这里应该是%s，实际是 %s", what, tname(cur()));
    bad = 1;
}

static Tok *want(KTag k, const char *what) {
    if (!at(k)) {
        fail(what);
        return cur();
    }
    return adv();
}

/* ---------------- 节点 ---------------- */

static Node *node(NKind k, int ln) {
    Node *n = xmalloc(sizeof(Node));
    n->k = k;
    n->ln = ln;
    n->num = 0;
    n->name = NULL;
    n->name2 = NULL;
    n->op = 0;
    n->a = NULL;
    n->b = NULL;
    n->c = NULL;
    n->v = NULL;
    n->n = 0;
    return n;
}

static void add(Node *p, Node *c) {
    p->v = xrealloc(p->v, sizeof(Node *) * (p->n + 1));
    p->v[p->n] = c;
    p->n = p->n + 1;
}

/* ---------------- 语句 ---------------- */

static Node *stmt(void);
static Node *block(void);
static Node *expr(void);
static Node *mkbin(int op, Node *a, Node *b, int ln);

static Node *block(void) {
    Node *b = node(N_BLOCK, cur()->ln);
    want(K_LC, "左花括号 {");
    if (bad) return b;
    skipnl();
    while (!at(K_RC) && !at(K_EOF) && !bad) {
        Node *s = stmt();
        if (!s) break;
        add(b, s);
        skipnl();
    }
    if (at(K_RC)) {
        adv();
    } else if (!bad) {
        err_set(cur()->ln, "花括号没有闭合，少一个 }");
        bad = 1;
    }
    return b;
}

/* 参数表：名字后面可以带 = 默认值 */
static void params(Node *n) {
    want(K_LP, "左括号 (");
    if (bad) return;
    if (!at(K_RP)) {
        while (!bad) {
            Tok *pn = want(K_NAME, "参数名");
            Node *pv;
            if (bad) return;
            pv = node(N_VAR, pn->ln);
            pv->name = pn->s;
            if (at(K_ASSIGN)) {
                adv();
                pv->a = expr();     /* 默认值挂在参数节点上 */
                if (bad) return;
            }
            add(n, pv);
            if (at(K_COMMA)) {
                adv();
                continue;
            }
            break;
        }
    }
    want(K_RP, "右括号 )");
    if (bad) return;
    /* 有默认值的必须排在后面 */
    {
        int i, seen = 0;
        for (i = 0; i < n->n; i++) {
            if (n->v[i]->a) seen = 1;
            else if (seen) {
                err_set(n->v[i]->ln, "参数 %s 有默认值的参数后面不能再跟没默认值的", n->v[i]->name);
                bad = 1;
                return;
            }
        }
    }
}

static Node *stmt(void) {
    Tok *t = cur();
    int ln = t->ln;
    Node *n;

    if (bad) return NULL;

    if (t->k == K_LET) {
        Tok *nm;
        adv();
        nm = want(K_NAME, "变量名");
        if (bad) return NULL;
        want(K_ASSIGN, "等号 =");
        if (bad) return NULL;
        n = node(N_LET, ln);
        n->name = nm->s;
        n->a = expr();
        return n;
    }

    if (t->k == K_FUNC) {
        Tok *nm;
        adv();
        nm = want(K_NAME, "函数名");
        if (bad) return NULL;
        n = node(N_FUNC, ln);
        n->name = nm->s;
        params(n);
        if (bad) return NULL;
        n->b = block();
        return n;
    }

    if (t->k == K_IF) {
        adv();
        n = node(N_IF, ln);
        n->a = expr();
        if (bad) return NULL;
        n->b = block();
        if (bad) return NULL;
        /* 花括号后面可以换行再写 else */
        {
            int save = pos;
            skipnl();
            if (at(K_ELSE)) {
                adv();
                if (at(K_IF)) {
                    n->c = stmt();
                } else {
                    n->c = block();
                }
            } else {
                pos = save;
            }
        }
        return n;
    }

    if (t->k == K_TRY) {
        adv();
        n = node(N_TRY, ln);
        n->a = block();                 /* 正常要跑的块 */
        if (bad) return NULL;
        /* 可选：catch 变量 块 */
        {
            int save = pos;
            skipnl();
            if (at(K_CATCH)) {
                Tok *nm;
                adv();
                if (at(K_LP)) {
                    adv();
                    nm = want(K_NAME, "异常变量名");
                    if (bad) return NULL;
                    want(K_RP, "右括号 )");
                } else {
                    nm = want(K_NAME, "异常变量名");
                }
                if (bad) return NULL;
                n->name = nm->s;
                n->b = block();
                if (bad) return NULL;
            } else {
                pos = save;
            }
        }
        /* 可选：finally 块 */
        {
            int save = pos;
            skipnl();
            if (at(K_FINALLY)) {
                adv();
                n->c = block();
                if (bad) return NULL;
            } else {
                pos = save;
            }
        }
        if (!n->name && !n->c) {
            err_set(ln, "尝试块后面要跟 捕获 或 最后，一个都没有就等于白写");
            bad = 1;
            return NULL;
        }
        return n;
    }

    if (t->k == K_WHILE) {
        adv();
        n = node(N_WHILE, ln);
        n->a = expr();
        if (bad) return NULL;
        n->b = block();
        return n;
    }

    if (t->k == K_FOR) {
        Tok *nm;
        adv();
        nm = want(K_NAME, "循环变量名");
        if (bad) return NULL;
        n = node(N_FOR, ln);
        n->name = nm->s;
        if (at(K_COMMA)) {
            Tok *nm2;
            adv();
            nm2 = want(K_NAME, "第二个循环变量名");
            if (bad) return NULL;
            n->name2 = nm2->s;
        }
        want(K_IN, "in");
        if (bad) return NULL;
        n->a = expr();
        if (bad) return NULL;
        n->b = block();
        return n;
    }

    if (t->k == K_RETURN) {
        adv();
        n = node(N_RETURN, ln);
        if (!at(K_NL) && !at(K_SEMI) && !at(K_RC) && !at(K_EOF))
            n->a = expr();
        return n;
    }

    if (t->k == K_BREAK) {
        adv();
        return node(N_BREAK, ln);
    }

    if (t->k == K_CONTINUE) {
        adv();
        return node(N_CONTINUE, ln);
    }

    /* 剩下的只能是表达式，或者赋值 */
    if (t->k == K_OP) {
        /* 以前这种写法是静默丢掉的：上一行的表达式已经算完，这一行以 + 开头，
         * un_() 把它当一元加号吃掉，值直接扔了，看起来「拼接没生效」。 */
        err_set(t->ln, "这一行以运算符 %s 开头，左边没有表达式；要接着上一行写，"
                "就把运算符放到上一行末尾，或者用括号把整段括起来",
                t->s ? t->s : "?");
        bad = 1;
        return NULL;
    }
    {
        Node *e = expr();
        int op;
        if (bad || !e) return NULL;

        if (at(K_ASSIGN) || at(K_OPASSIGN)) {
            int aug = at(K_OPASSIGN);
            op = cur()->op;
            adv();
            if (e->k == N_VAR) {
                n = node(N_SET, ln);
                n->name = e->name;
                n->a = aug ? mkbin(op, e, expr(), ln) : expr();
                return n;
            }
            if (e->k == N_INDEX) {
                n = node(N_SETIDX, ln);
                n->a = e->a;
                n->b = e->b;
                n->c = aug ? mkbin(op, e, expr(), ln) : expr();
                return n;
            }
            err_set(ln, "等号左边只能写变量、列表元素或者字典的键");
            bad = 1;
            return NULL;
        }
        n = node(N_EXPR, ln);
        n->a = e;
        return n;
    }
}

/* ---------------- 表达式，从低到高 ---------------- */

static Node *or_(void);
static Node *and_(void);
static Node *not_(void);
static Node *cmp_(void);
static Node *add_(void);
static Node *mul_(void);
static Node *un_(void);
static Node *pow_(void);
static Node *post(void);
static Node *prim(void);

static Node *mkbin(int op, Node *a, Node *b, int ln) {
    Node *n = node(N_BIN, ln);
    n->op = op;
    n->a = a;
    n->b = b;
    return n;
}

/* 运算符后面跟换行＝这一行还没写完，接着下一行读。
 * 有了这个，长表达式可以写成：
 *   let s = "abc" +
 *       "def"
 * 括号里的换行由词法层面直接吃掉（见 lexer.c 的 nl_depth）。 */
static void optnl(void) {
    if (at(K_NL)) skipnl();
}

static Node *expr(void) {
    return or_();
}

static Node *or_(void) {
    Node *e = and_();
    while (!bad && at(K_OR)) {
        int ln = cur()->ln;
        adv();
        optnl();
        e = mkbin(OP_OR, e, and_(), ln);
    }
    return e;
}

static Node *and_(void) {
    Node *e = not_();
    while (!bad && at(K_AND)) {
        int ln = cur()->ln;
        adv();
        optnl();
        e = mkbin(OP_AND, e, not_(), ln);
    }
    return e;
}

static Node *not_(void) {
    if (at(K_NOT)) {
        int ln = cur()->ln;
        Node *n;
        adv();
        n = node(N_UN, ln);
        n->op = OP_NOT;
        n->a = not_();      /* not 后面整段一起取反，not x in d 就是 not (x in d) */
        return n;
    }
    return cmp_();
}

static Node *cmp_(void) {
    Node *e = add_();
    if (bad) return e;
    if (at_op(OP_EQ)) { int ln = cur()->ln; adv(); optnl(); return mkbin(OP_EQ, e, add_(), ln); }
    if (at_op(OP_NE)) { int ln = cur()->ln; adv(); optnl(); return mkbin(OP_NE, e, add_(), ln); }
    if (at_op(OP_LT)) { int ln = cur()->ln; adv(); optnl(); return mkbin(OP_LT, e, add_(), ln); }
    if (at_op(OP_LE)) { int ln = cur()->ln; adv(); optnl(); return mkbin(OP_LE, e, add_(), ln); }
    if (at_op(OP_GT)) { int ln = cur()->ln; adv(); optnl(); return mkbin(OP_GT, e, add_(), ln); }
    if (at_op(OP_GE)) { int ln = cur()->ln; adv(); optnl(); return mkbin(OP_GE, e, add_(), ln); }
    if (at(K_IN)) { int ln = cur()->ln; adv(); optnl(); return mkbin(OP_IN, e, add_(), ln); }
    return e;
}

static Node *add_(void) {
    Node *e = mul_();
    while (!bad && (at_op(OP_ADD) || at_op(OP_SUB))) {
        int op = cur()->op;
        int ln = cur()->ln;
        adv();
        optnl();
        e = mkbin(op, e, mul_(), ln);
    }
    return e;
}

static Node *mul_(void) {
    Node *e = un_();
    while (!bad && (at_op(OP_MUL) || at_op(OP_DIV) || at_op(OP_MOD))) {
        int op = cur()->op;
        int ln = cur()->ln;
        adv();
        optnl();
        e = mkbin(op, e, un_(), ln);
    }
    return e;
}

static Node *un_(void) {
    if (at_op(OP_SUB)) {
        int ln = cur()->ln;
        Node *n;
        adv();
        n = node(N_UN, ln);
        n->op = OP_NEG;
        n->a = un_();
        return n;
    }
    if (at_op(OP_ADD)) {
        adv();
        return un_();
    }
    return pow_();
}

/* 幂：右结合，2 ** 3 ** 2 = 2 ** 9 */
static Node *pow_(void) {
    Node *e = post();
    if (!bad && at_op(OP_POW)) {
        int ln = cur()->ln;
        adv();
        optnl();
        return mkbin(OP_POW, e, un_(), ln);
    }
    return e;
}

static void args(Node *call) {
    if (!at(K_RP)) {
        while (!bad) {
            skipnl();
            add(call, expr());
            if (bad) return;
            skipnl();
            if (at(K_COMMA)) {
                adv();
                continue;
            }
            break;
        }
    }
    want(K_RP, "右括号 )");
}

static Node *post(void) {
    Node *e = prim();
    while (!bad) {
        if (at(K_LP)) {
            int ln = cur()->ln;
            Node *n;
            adv();
            n = node(N_CALL, ln);
            n->a = e;
            args(n);
            e = n;
            continue;
        }
        if (at(K_LB)) {
            int ln = cur()->ln;
            Node *n, *idx = NULL;
            adv();
            skipnl();
            if (!at(K_COLON)) {
                idx = expr();
                if (bad) return e;
            }
            if (at(K_COLON)) {
                n = node(N_SLICE, ln);
                n->a = e;
                n->b = idx;         /* 起点，可能是空 */
                adv();
                skipnl();
                if (!at(K_RB)) {
                    n->c = expr();  /* 终点，可能是空 */
                    if (bad) return e;
                }
                want(K_RB, "右方括号 ]");
                e = n;
                continue;
            }
            n = node(N_INDEX, ln);
            n->a = e;
            n->b = idx;
            want(K_RB, "右方括号 ]");
            e = n;
            continue;
        }
        if (at(K_DOT)) {
            Tok *mn;
            int ln = cur()->ln;
            Node *n;
            adv();
            mn = want(K_NAME, "方法名");
            if (bad) return e;
            if (!at(K_LP)) {
                /* 不带括号的写法当取属性用，0.2 先明确报错 */
                err_set(ln, "方法要带括号调用，比如 文本.切分(\",\")");
                bad = 1;
                return e;
            }
            n = node(N_METHOD, ln);
            n->a = e;
            n->name = mn->s;
            adv();
            args(n);
            e = n;
            continue;
        }
        break;
    }
    return e;
}

static Node *prim(void) {
    Tok *t = cur();
    Node *n;

    if (bad) return NULL;

    if (t->k == K_NUM) {
        adv();
        n = node(N_NUM, t->ln);
        n->num = t->num;
        return n;
    }
    if (t->k == K_STR) {
        adv();
        n = node(N_STR, t->ln);
        n->name = t->s;
        return n;
    }
    if (t->k == K_TRUE) {
        adv();
        n = node(N_NUM, t->ln);
        n->num = 1;
        return n;
    }
    if (t->k == K_FALSE) {
        adv();
        n = node(N_NUM, t->ln);
        n->num = 0;
        return n;
    }
    if (t->k == K_NULL) {
        adv();
        return node(N_NULL, t->ln);
    }
    if (t->k == K_NAME) {
        adv();
        n = node(N_VAR, t->ln);
        n->name = t->s;
        return n;
    }
    if (t->k == K_LP) {
        adv();
        skipnl();
        n = expr();
        skipnl();
        want(K_RP, "右括号 )");
        return n;
    }
    if (t->k == K_LB) {
        adv();
        n = node(N_LIST, t->ln);
        skipnl();
        if (!at(K_RB)) {
            while (!bad) {
                add(n, expr());
                skipnl();
                if (at(K_COMMA)) {
                    adv();
                    skipnl();
                    if (at(K_RB)) break;
                    continue;
                }
                break;
            }
        }
        want(K_RB, "右方括号 ]");
        return n;
    }
    if (t->k == K_LC) {
        adv();
        n = node(N_DICT, t->ln);
        skipnl();
        if (!at(K_RC)) {
            while (!bad) {
                Node *k = expr();
                if (bad) return n;
                add(n, k);
                want(K_COLON, "冒号 :（字典是 键: 值）");
                if (bad) return n;
                add(n, expr());
                skipnl();
                if (at(K_COMMA)) {
                    adv();
                    skipnl();
                    if (at(K_RC)) break;
                    continue;
                }
                break;
            }
        }
        want(K_RC, "右花括号 }");
        return n;
    }

    if (t->k == K_EOF || t->k == K_NL) {
        err_set(t->ln, "这里少了一个值，表达式没写完");
        bad = 1;
        return NULL;
    }

    err_set(t->ln, "这里不该出现 %s", tname(t));
    bad = 1;
    return NULL;
}

/* ---------------- 入口 ---------------- */

Node *parse_program(Tok *toks, int nt) {
    Node *b;
    ts = toks;
    tn = nt;
    pos = 0;
    bad = 0;

    b = node(N_BLOCK, 1);
    skipnl();
    while (!at(K_EOF) && !bad) {
        Node *s = stmt();
        if (!s) break;
        add(b, s);
        skipnl();
    }
    if (bad) return NULL;
    return b;
}
