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
    sed -n '21,1387p' "$src"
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

/* ---------------- 内置函数表（QE 版：只留不碰文件、网络、窗口的那些） ---------------- */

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
