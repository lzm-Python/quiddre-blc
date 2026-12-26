/* B.L. 编译版的运行时（blrt）
 * 编译器把 B.L. 程序翻译成 C，生成出来的 C 文件只依赖这个头文件和 blrt.c
 * 值模型、内置函数、运算符语义跟解释器 bl-src/interp.c 保持一致
 *
 * 语言 0.2：加字典、切片、方法调用、成员判断、50 个内置函数
 */

#ifndef BLR_H
#define BLR_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <setjmp.h>

typedef struct BVal BVal;
typedef struct BStr BStr;
typedef struct BList BList;
typedef struct BDict BDict;

typedef enum {
    BT_NULL, BT_NUM, BT_STR, BT_LIST, BT_DICT, BT_FUNC, BT_NATIVE
} BTag;

/* 字符串：p 永远指向 n+1 字节，p[n] 恒为 0（1.9.5 起写死这条保证）。
 * n 是不含那个 0 的长度，所以「长度」照旧用 n，要传给 C 的 printf/strlen 直接传 p 就行。
 * 只有 bl_str() 一个地方分配字符串，它每次都多要一个字节并写 0。 */
struct BStr {
    char *p;
    int n;
};

struct BList {
    int n;
    int cap;
    BVal *it;
};

/* 函数值：自己写的函数由编译器生成函数指针填进来 */
typedef BVal (*BFnPtr)(BVal *a, int n);

typedef struct {
    BFnPtr fn;
    char *name;
    int np;
} BFn;

/* 内置函数 */
typedef BVal (*BNatPtr)(BVal *a, int n);

typedef struct {
    const char *name;
    BNatPtr fn;
    int min;
    int max;
} BNat;

struct BVal {
    BTag t;
    union {
        double n;
        BStr *s;
        BList *l;
        BDict *d;
        BFn *f;
        BNat *nat;
    } u;
};

typedef struct BPair {
    BVal k;
    BVal v;
} BPair;

struct BDict {
    int n;
    int cap;
    BPair *it;
};

/* 运算符编码，跟语法树里的 OP_* 一一对齐 */
enum {
    BOP_ADD, BOP_SUB, BOP_MUL, BOP_DIV, BOP_MOD, BOP_POW,
    BOP_EQ, BOP_NE, BOP_LT, BOP_LE, BOP_GT, BOP_GE,
    BOP_AND, BOP_OR, BOP_NEG, BOP_NOT, BOP_IN, BOP_NOTIN
};

/* 当前语句行号，编译器在每个语句前赋值，出错时用来报行号 */
extern int bl_ln;

/* 出错就打印并退出，跟解释器一致；有 试 块在，就跳到捕获那里 */
void bl_fail(int ln, const char *fmt, ...);

/* 异常：试 块用。setjmp 必须在用到它的那个函数里展开，所以拆成两句 */
int bl_try_enter(void);            /* 层数加一 */
jmp_buf *bl_try_buf(void);         /* 当前层的跳转点，配合 setjmp 用 */
const char *bl_try_msg(void);
int bl_try_level(void);            /* 现在的嵌套层数，先存下来 */
void bl_try_leave(int level);      /* 退回到存下来的层数，重复调用不要紧 */
void bl_rethrow(BVal v);           /* 把异常继续往外抛 */

/* 值构造 */
BVal bl_null(void);
BVal bl_num(double d);
BVal bl_str(const char *p, int n);
BVal bl_newlist(void);
void bl_list_add(BVal v, BVal item);
BVal bl_newdict(void);
void bl_dict_set(BVal d, BVal k, BVal v);
BVal bl_makefunc(BFnPtr fn, const char *name, int np);
BVal bl_getnative(const char *name);

/* 基本判断 */
int bl_truth(BVal v);
int bl_eq(BVal a, BVal b);
const char *bl_typename(BVal v);

/* 运算 */
BVal bl_op(int op, BVal a, BVal b, int ln);
BVal bl_un(int op, BVal a, int ln);

/* 下标、切片、遍历、调用 */
BVal bl_index(BVal o, BVal i, int ln);
void bl_setindex(BVal o, BVal i, BVal v, int ln);
BVal bl_slice(BVal o, BVal s, BVal e, int ln);
int bl_iter_count(BVal v, int ln);
BVal bl_iter_at(BVal v, int i, int ln);
BVal bl_iter2_a(BVal v, int i, int ln);
BVal bl_iter2_b(BVal v, int i, int ln);
BVal bl_call(BVal f, BVal *a, int n, int ln);
BVal bl_method(BVal recv, const char *name, BVal *a, int n, int ln);

/* 打印 */
void bl_print_val(BVal v, int quote);

/* 动态库出口用：值 -> 以 0 结尾的文本（malloc 出来，调用方 free）；
   文本 -> 值（看着像数字就当数字，否则当字符串） */
char *bl_text_c(BVal v);
BVal bl_from_text(const char *p, int n);

#endif
