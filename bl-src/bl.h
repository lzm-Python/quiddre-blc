/* B.L. 语言公共头文件
 * 这里放所有数据结构定义和函数声明，五个 .c 文件都靠它对齐
 *
 * 1.0.0 之后语言本体单独走版本号：BL_LANG_VERSION
 * 0.2 的重点是数据结构和内建函数对齐 Python 核心（不含第三方库）
 */

#ifndef BL_H
#define BL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* 编译器版本按阶段切：
 * 1=0.6.0（只到 py）2=0.7.0（加 js）3=0.8.0（加 java）4=0.9.0（加 c++）
 * 5=0.10.0（加 rust/fortran/汇编/c#/vb/f#/go/html）6=1.0.0（收口版）
 * 7=1.1.0（语言 0.2：字典/切片/方法/50 内建函数）8=1.2.0（语言 0.3：文件读写 + 异常）
 * 9=1.3.0（语言 0.4：十种语言的写法） */
#ifndef BL_STAGE
#define BL_STAGE 27
#endif

#if BL_STAGE == 1
#define BL_VERSION "0.6.0"
#elif BL_STAGE == 2
#define BL_VERSION "0.7.0"
#elif BL_STAGE == 3
#define BL_VERSION "0.8.0"
#elif BL_STAGE == 4
#define BL_VERSION "0.9.0"
#elif BL_STAGE == 5
#define BL_VERSION "0.10.0"
#elif BL_STAGE == 6
#define BL_VERSION "1.0.0"
#elif BL_STAGE == 7
#define BL_VERSION "1.1.0"
#elif BL_STAGE == 8
#define BL_VERSION "1.2.0"
#elif BL_STAGE == 9
#define BL_VERSION "1.3.0"
#elif BL_STAGE == 10
#define BL_VERSION "1.4.0"
#elif BL_STAGE == 11
#define BL_VERSION "1.5.0"
#elif BL_STAGE == 12
#define BL_VERSION "1.6.0"
#elif BL_STAGE == 13
#define BL_VERSION "1.7.0"
#elif BL_STAGE == 14
#define BL_VERSION "1.7.1"
#elif BL_STAGE == 15
#define BL_VERSION "1.7.2"
#elif BL_STAGE == 16
#define BL_VERSION "1.7.3"
#elif BL_STAGE == 17
#define BL_VERSION "1.8.0"
#elif BL_STAGE == 18
#define BL_VERSION "1.9.0"
#elif BL_STAGE == 19
#define BL_VERSION "1.9.2"
#elif BL_STAGE == 20
#define BL_VERSION "1.9.3"
#elif BL_STAGE == 21
#define BL_VERSION "1.9.4"
#elif BL_STAGE == 22
#define BL_VERSION "1.9.5"
#elif BL_STAGE == 23
#define BL_VERSION "1.9.6"
#elif BL_STAGE == 24
#define BL_VERSION "1.9.7"
#elif BL_STAGE == 25
#define BL_VERSION "1.9.8"
#elif BL_STAGE == 26
#define BL_VERSION "1.9.9"
#else
#define BL_VERSION "1.9.10"
#endif

/* 这次的输出目标是 QK 的 .qe：codegen 里要据此不写 windows.h */
extern int g_qe_mode;

/* 这次出的是动态库（.so/.dll）：codegen 里不写 main，改成可被宿主调用的出口 */
extern int g_lib_mode;

/* 生成后读顶层 func 清单（main.c 出完 .so/.dll 打给人看用） */
int bl_fn_count(void);
const char *bl_fn_name(int i);
int bl_fn_arity(int i);
int bl_fn_need(int i);

/* 语言本体版本，跟编译器版本分开走 */
#define BL_LANG_VERSION "0.4"

/* 跑一条命令：Windows 上把 UTF-8 命令行转成 UTF-16 再交给系统，
   否则 cmd 按 936 代码页解释，中文路径（尤其是 -o 的输出名）会变乱码 */
int bl_system(const char *cmd8);
/* UTF-8 路径的文件操作：Windows 下走 _wfopen/_wmkdir/_wremove，中文路径才认 */
FILE *bl_fopen(const char *path, const char *mode);
int bl_mkdir(const char *path);
int bl_remove(const char *path);
/* 建某个文件所在的多级目录（只建到父目录） */
void bl_mkdirs_for(const char *filepath);

/* ---------------- 值 ---------------- */

typedef struct Value Value;
typedef struct Str Str;
typedef struct List List;
typedef struct Dict Dict;
typedef struct Func Func;
typedef struct Native Native;
typedef struct Env Env;
typedef struct Node Node;
typedef struct Tok Tok;

typedef enum {
    T_NULL,     /* 空 */
    T_NUM,      /* 数字 */
    T_STR,      /* 字符串 */
    T_LIST,     /* 列表 */
    T_DICT,     /* 字典 */
    T_FUNC,     /* 自己写的函数 */
    T_NATIVE    /* 内置函数 */
} TTag;

struct Str {
    char *p;    /* 内容，末尾补 0，方便当 C 字符串用 */
    int n;      /* 字节长度 */
};

struct List {
    int n;      /* 用了几格 */
    int cap;    /* 一共几格 */
    Value *it;
};

/* 字典：键只能是数字或字符串，线性查，够用而且稳。
 * 结构体定义放在 Value 后面，因为里面要装 Value 本身。 */
typedef struct Pair Pair;

struct Value {
    TTag t;
    union {
        double n;
        Str *s;
        List *l;
        Dict *d;
        Func *f;
        Native *nat;
    } u;
};

struct Pair {
    Value k;
    Value v;
};

struct Dict {
    int n;
    int cap;
    Pair *it;
};

struct Func {
    char *name;
    int np;         /* 参数总个数 */
    int nr;         /* 必须给的个数（有默认值的可以不传） */
    char **ps;      /* 参数名 */
    Node **ds;      /* 默认值表达式，没默认值的填 NULL */
    Node *body;     /* 函数体，是个 N_BLOCK */
    Env *env;       /* 定义时所在的环境 */
};

typedef Value (*NativeFn)(Value *a, int n);

struct Native {
    const char *name;
    NativeFn fn;
    int min;        /* 最少几个参数 */
    int max;        /* 最多几个参数，-1 表示不限 */
};

/* ---------------- 变量表 ---------------- */

typedef struct Bind {
    char *name;
    Value v;
    struct Bind *next;
} Bind;

struct Env {
    Bind *b;
    Env *up;
};

/* ---------------- 语法树 ---------------- */

typedef enum {
    N_NUM, N_STR, N_NULL, N_VAR,
    N_LIST, N_DICT, N_UN, N_BIN, N_CALL, N_INDEX, N_SLICE, N_METHOD,
    N_LET, N_SET, N_SETIDX, N_EXPR,
    N_IF, N_WHILE, N_FOR, N_FUNC,
    N_RETURN, N_BREAK, N_CONTINUE, N_BLOCK, N_TRY
} NKind;

/* 运算符编码 */
enum {
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW,
    OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_AND, OP_OR, OP_NEG, OP_NOT,
    OP_IN, OP_NOTIN
};

struct Node {
    NKind k;
    int ln;         /* 行号，报错用 */
    double num;     /* N_NUM 的数字 */
    char *name;     /* 变量名、字符串、函数名、方法名 */
    char *name2;    /* for 双变量时的第二个名字 */
    int op;         /* 运算符 */
    Node *a, *b, *c;
    Node **v;       /* 子节点数组（列表元素、字典键值对、参数、默认值） */
    int n;
};

/* ---------------- 词 ---------------- */

typedef enum {
    K_EOF, K_NL, K_NUM, K_STR, K_NAME,
    K_OP, K_OPASSIGN, K_LP, K_RP, K_LB, K_RB, K_LC, K_RC,
    K_COMMA, K_SEMI, K_ASSIGN, K_COLON, K_DOT,
    K_LET, K_FUNC, K_IF, K_ELSE, K_WHILE, K_FOR, K_IN,
    K_RETURN, K_BREAK, K_CONTINUE, K_TRUE, K_FALSE, K_NULL,
    K_AND, K_OR, K_NOT,
    K_TRY, K_CATCH, K_FINALLY
} KTag;

struct Tok {
    KTag k;
    int op;
    double num;
    char *s;
    int ln;
};

/* ---------------- 执行状态 ---------------- */

typedef enum {
    S_OK, S_RET, S_BRK, S_CNT, S_ERR
} Status;

/* ---------------- 报错 ---------------- */

extern int g_err;
extern char g_msg[520];
extern int g_ln_now;        /* 正在执行的那一行，内置函数报错用 */
void err_set(int ln, const char *fmt, ...);

/* ---------------- 内存 ---------------- */

void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup2(const char *p);

/* ---------------- 值操作 ---------------- */

Str *str_new(const char *p, int n);
Value mk_null(void);
Value mk_num(double d);
Value mk_str(const char *p, int n);
Value mk_cstr(const char *p);
Value mk_list(void);
Value mk_dict(void);
Value mk_func(Func *f);
Value mk_native(Native *nt);
List *list_new(void);
void list_push(List *l, Value v);
int is_num(Value v);
double as_num(Value v);
int truth(Value v);
int val_eq(Value a, Value b);
const char *type_name_cn(Value v);
Str *to_text(Value v, int quote);
void print_value(FILE *f, Value v, int quote);

/* 字典操作 */
int dict_find(Dict *d, Value k);
void dict_set(Dict *d, Value k, Value v);
int dict_del(Dict *d, Value k);
void dict_clear(Dict *d);

/* UTF-8 小工具，几个文件都要用 */
int u8len(unsigned char c);
int u8count(const char *p, int n);
int u8off(const char *p, int n, int ci);

/* ---------------- 词法 ---------------- */

Tok *tokens(const char *src, int *ntok);

/* ---------------- 多语言写法 ---------------- */

int bl_lang_count(void);
const char *bl_lang_code(int i);
const char *bl_lang_name(int i);
int bl_lang_index(const char *s);          /* 语言代号/名字 -> 编号，-1 全部，-4 不认得 */
int bl_lang_set(const char *s);            /* 设默认语言，成功 0，不认得 -1 */
int bl_lang_default(void);                 /* 当前默认：0 中英，2..9 某门，-1 全部 */
const char *bl_lang_default_name(void);
void bl_lang_report(FILE *f, int idx);     /* 打一门语言的关键字表和内置函数表 */

/* ---------------- 语法 ---------------- */

Node *parse_program(Tok *ts, int nt);

/* ---------------- 解释 ---------------- */

Env *env_new(Env *up);
void env_def(Env *e, const char *name, Value v);
int env_get(Env *e, const char *name, Value *out);
int env_set(Env *e, const char *name, Value v);
Env *bl_global(void);
int bl_run(const char *src, Env *e, int echo);

#endif



