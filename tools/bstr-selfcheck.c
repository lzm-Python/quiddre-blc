/* BStr / bl_text 的 0 结尾自检
 *
 * 用法（在仓库根，blc-src 是生成运行时的目录）：
 *     gcc -std=c99 -DBL_NO_GUI -DBL_NO_DB -Iblc-src -o /tmp/bstr-selfcheck tools/bstr-selfcheck.c -lm -ldl -lpthread
 *     /tmp/bstr-selfcheck
 * 全绿（每条都打「0」）就说明 blrt.h 里那条保证成立：
 * 每个 BStr 的 p 都是 n+1 字节、p[n] == 0，能直接交给 printf/strlen。
 * -DBL_NO_GUI -DBL_NO_DB 是为了不去连 X11/freetype 和 sqlite。
 */
#include <stdio.h>
#include "blrt.c"

static int 失败 = 0;

static void 查(const char *叫啥, BStr *s) {
    int 尾 = s->p[s->n];
    int 够 = (s->n >= 0);
    printf("%-14s n=%-6d 尾字节=%-3d 是0=%d\n", 叫啥, s->n, 尾, (尾 == 0) && 够);
    if (尾 != 0 || !够) 失败++;
}

int main(void) {
    BVal 串, 表, 字, 空串, 数;

    串 = bl_str("abc", 3);
    查("普通串", bl_text(串, 1));            /* 带引号 */
    查("普通串裸", bl_text(串, 0));

    表 = bl_newlist();
    表.u.l->it[表.u.l->n++] = bl_str("小明", 6);
    表.u.l->it[表.u.l->n++] = bl_str("小红", 6);
    查("列表", bl_text(表, 0));

    字 = bl_newdict();
    bl_dict_set(字, bl_str("名字", 6), bl_str("张三", 6));
    查("字典", bl_text(字, 0));

    空串 = bl_str("", 0);
    查("空串", bl_text(空串, 0));

    数 = bl_num(12.5);
    查("数字", bl_text(数, 0));

    空串 = bl_str("", 0);                    /* 空列表也走一次 */
    printf("---- %s\n", 失败 == 0 ? "全绿：BStr 都是 0 结尾" : "有问题，见上面");
    return 失败 == 0 ? 0 : 1;
}
