/* B.L. 词法分析
 * 输入一段源码，输出一串词（token）
 * 汉字按 UTF-8 多字节处理：所有 >= 0x80 的字节都算标识符的一部分
 *
 * 语言 0.2 新增：冒号 :（字典、切片）、点 .（方法调用）、幂 **、
 *               增强赋值 += -= *= /= %=（K_OPASSIGN，op 记着是哪种运算）
 * 语言 0.4 新增：多语言写法。中文、英文永远可用；日/韩/俄/法/德/西/葡/阿
 *               按文件第一行的 #!xx 指令（或 BL_LANG、bl -l）启用。
 *               内置函数也带了本地名字，词法阶段就把别名换成中文正名，
 *               所以解释器和 blc 编译出来的 exe 行为完全一致。
 */

#include "bl.h"

/* ---------------- 语言表 ---------------- */

#define LANG_N 10
#define LANG_ALL (-1)   /* 全部语言一起上，关键字容易撞，试的时候用 */
#define LANG_KEEP (-3)  /* 没说用哪门（源文件里没写指令） */
#define LANG_BAD (-4)   /* 不认识的语言代号 */

const char *BL_LANG_CODE[LANG_N] = {"zh", "en", "ja", "ko", "ru", "fr", "de", "es", "pt", "ar"};
const char *BL_LANG_NAME[LANG_N] = {"中文", "English", "日本語", "한국어", "Русский",
                                    "Français", "Deutsch", "Español", "Português", "العربية"};

int bl_lang_count(void) { return LANG_N; }
const char *bl_lang_code(int i) { return (i >= 0 && i < LANG_N) ? BL_LANG_CODE[i] : ""; }
const char *bl_lang_name(int i) { return (i >= 0 && i < LANG_N) ? BL_LANG_NAME[i] : ""; }

static int low(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (low((unsigned char)*a) != low((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

int bl_lang_index(const char *s) {
    int i;
    if (!s || !*s) return LANG_KEEP;
    if (ieq(s, "all") || strcmp(s, "*") == 0 || strcmp(s, "全部") == 0) return LANG_ALL;
    for (i = 0; i < LANG_N; i++)
        if (ieq(s, BL_LANG_CODE[i]) || strcmp(s, BL_LANG_NAME[i]) == 0) return i;
    return LANG_BAD;
}

static int g_want = 0;      /* 命令行或环境变量指定的那门，0 = 只中英 */
static int g_cur = 0;       /* 这一份源码实际生效的那门 */
static int g_env_done = 0;

int bl_lang_set(const char *s) {
    int k = bl_lang_index(s);
    if (k == LANG_BAD) return -1;
    g_want = k;
    return 0;
}

int bl_lang_default(void) { return g_want; }

const char *bl_lang_default_name(void) {
    if (g_want == LANG_ALL) return "全部语言";
    if (g_want == 0) return "中文/English";
    return BL_LANG_NAME[g_want];
}

static void lang_env(void) {
    const char *e;
    int k;
    if (g_env_done) return;
    g_env_done = 1;
    e = getenv("BL_LANG");
    if (!e || !*e) return;
    k = bl_lang_index(e);
    if (k != LANG_BAD) g_want = k;
}

/* 全角冒号「：」（EF BC 9A） */
static int wide_colon(const char *p, const char *e) {
    if (e - p >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBC &&
        (unsigned char)p[2] == 0x9A)
        return 3;
    return 0;
}

/* 只看前 3 行：#!ja、#lang ja、#语言 ja、#语言：ja 都算 */
static int lang_from_src(const char *src) {
    const char *p = src;
    int line;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
        p += 3;
    for (line = 0; line < 3 && *p; line++) {
        const char *e = p;
        const char *q;
        while (*e && *e != '\n') e++;
        q = p;
        while (q < e && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
        if (q < e && *q == '#') {
            int hit = 0;
            q++;
            if (q < e && *q == '!') {
                q++;
                hit = 1;
            } else if (e - q >= 4 && memcmp(q, "lang", 4) == 0) {
                q += 4;
                hit = 1;
            } else if (e - q >= 6 && memcmp(q, "语言", 6) == 0) {
                q += 6;
                hit = 1;
            }
            if (hit) {
                int w;
                while (q < e) {
                    if (*q == ' ' || *q == '\t' || *q == ':') {
                        q++;
                        continue;
                    }
                    w = wide_colon(q, e);
                    if (w) {
                        q += w;
                        continue;
                    }
                    break;
                }
                if (q < e) {
                    char buf[64];
                    int n = (int)(e - q);
                    int i;
                    while (n > 0 && (q[n - 1] == ' ' || q[n - 1] == '\t' || q[n - 1] == '\r')) n--;
                    if (n > 0 && n < 64) {
                        int k;
                        for (i = 0; i < n; i++) buf[i] = q[i];
                        buf[n] = 0;
                        k = bl_lang_index(buf);
                        if (k != LANG_BAD) return k;
                    }
                }
            }
        }
        p = (*e == '\n') ? e + 1 : e;
    }
    return LANG_KEEP;
}

/* ---------------- 关键字 ---------------- */

/* 中英关键字表，永远生效 */
static const struct {
    const char *w;
    KTag k;
    int op;
} KW[] = {
    {"if", K_IF, 0},          {"若", K_IF, 0},          {"如果", K_IF, 0},
    {"else", K_ELSE, 0},      {"否", K_ELSE, 0},        {"否则", K_ELSE, 0},
    {"while", K_WHILE, 0},    {"当", K_WHILE, 0},
    {"for", K_FOR, 0},        {"遍", K_FOR, 0},
    {"in", K_IN, 0},          {"于", K_IN, 0},          {"在", K_IN, 0},
    {"return", K_RETURN, 0},  {"返", K_RETURN, 0},      {"返回", K_RETURN, 0},
    {"break", K_BREAK, 0},    {"断", K_BREAK, 0},       {"中断", K_BREAK, 0},
    {"continue", K_CONTINUE, 0}, {"续", K_CONTINUE, 0}, {"继续", K_CONTINUE, 0},
    {"func", K_FUNC, 0},      {"函", K_FUNC, 0},        {"函数", K_FUNC, 0},
    {"def", K_FUNC, 0},       {"定义", K_FUNC, 0},
    {"let", K_LET, 0},        {"设", K_LET, 0},         {"让", K_LET, 0},
    {"var", K_LET, 0},        {"变量", K_LET, 0},
    {"true", K_TRUE, 0},      {"真", K_TRUE, 0},
    {"false", K_FALSE, 0},    {"假", K_FALSE, 0},
    {"null", K_NULL, 0},      {"空", K_NULL, 0},
    {"None", K_NULL, 0},      {"nil", K_NULL, 0},
    {"and", K_AND, 0},        {"且", K_AND, 0},
    {"or", K_OR, 0},          {"或", K_OR, 0},
    {"not", K_NOT, 0},        {"非", K_NOT, 0},
    {"try", K_TRY, 0},        {"试", K_TRY, 0},        {"尝试", K_TRY, 0},
    {"catch", K_CATCH, 0},    {"捕", K_CATCH, 0},      {"捕获", K_CATCH, 0},
    {"finally", K_FINALLY, 0}, {"终", K_FINALLY, 0},   {"最后", K_FINALLY, 0},
    {NULL, K_EOF, 0}
};

/* 19 个关键字的次序，八门语言按这个次序排 */
static const KTag KWO[19] = {
    K_IF, K_ELSE, K_WHILE, K_FOR, K_IN, K_RETURN, K_BREAK, K_CONTINUE,
    K_FUNC, K_LET, K_TRUE, K_FALSE, K_NULL, K_AND, K_OR, K_NOT,
    K_TRY, K_CATCH, K_FINALLY
};

/* 中文、英文正名（写文档和 -kw 用） */
static const char *KWZH[19] = {
    "如果", "否则", "当", "遍", "于", "返回", "中断", "继续",
    "函数", "让", "真", "假", "空", "且", "或", "非",
    "试", "捕", "终"
};
static const char *KWEN[19] = {
    "if", "else", "while", "for", "in", "return", "break", "continue",
    "func", "let", "true", "false", "null", "and", "or", "not",
    "try", "catch", "finally"
};

/* 八门语言的关键字：顺序 ja ko ru fr de es pt ar */
static const char *KWL[8][19] = {
    /* 日本語 */
    {"もし", "そうでなければ", "あいだ", "各", "に", "返す", "抜ける", "続ける",
     "関数", "変数", "真", "偽", "空", "かつ", "または", "でない",
     "試す", "捕まえる", "最後に"},
    /* 한국어 */
    {"만약", "아니면", "동안", "각", "에서", "돌려줘", "멈춤", "계속",
     "함수", "변수", "참", "거짓", "없음", "그리고", "또는", "아님",
     "시도", "잡기", "마지막"},
    /* Русский */
    {"если", "иначе", "пока", "для", "в", "вернуть", "прервать", "продолжить",
     "функция", "пусть", "истина", "ложь", "пусто", "и", "или", "не",
     "попробовать", "поймать", "наконец"},
    /* Français */
    {"si", "sinon", "tantque", "pour", "dans", "retourner", "arrêter", "continuer",
     "fonction", "soit", "vrai", "faux", "nul", "et", "ou", "non",
     "essayer", "attraper", "finalement"},
    /* Deutsch */
    {"wenn", "sonst", "solange", "für", "in", "zurück", "abbrechen", "weiter",
     "funktion", "sei", "wahr", "falsch", "nichts", "und", "oder", "nicht",
     "versuchen", "fangen", "schließlich"},
    /* Español */
    {"si", "sino", "mientras", "para", "en", "devolver", "romper", "continuar",
     "función", "sea", "verdadero", "falso", "nulo", "y", "o", "no",
     "intentar", "capturar", "finalmente"},
    /* Português */
    {"se", "senão", "enquanto", "para", "em", "retornar", "parar", "continuar",
     "função", "seja", "verdadeiro", "falso", "nulo", "e", "ou", "não",
     "tentar", "pegar", "finalmente"},
    /* العربية */
    {"إذا", "وإلا", "بينما", "لكل", "في", "إرجاع", "كسر", "متابعة",
     "دالة", "ليكن", "صحيح", "خطأ", "فارغ", "و", "أو", "ليس",
     "حاول", "التقاط", "أخيرا"}
};

/* ---------------- 内置函数（62 个） ---------------- */

#define BI_N 62

/* 中文正名，词法阶段把别名换成这些字，运行时和执行 exe 都认 */
static const char *BIC[BI_N] = {
    "印", "读", "长", "范围", "追加", "弹出", "数", "字",
    "类型", "绝对值", "最小", "最大", "求和", "排序", "倒序", "合并",
    "切分", "替换", "查找", "去空", "大写", "小写", "开头", "结尾",
    "整数", "小数", "四舍五入", "根号", "幂", "随机", "随机整数", "时间",
    "现在", "枚举", "拉链", "任一", "全部", "字符", "序号", "十六进制",
    "二进制", "键", "值", "项", "取", "删", "插入", "清",
    "复制", "格式", "读文件", "写文件", "追加文件", "读行", "写行", "存在",
    "删除文件", "大小", "目录", "建目录", "当前目录", "抛"
};

/* 八门语言的内置函数名，次序跟上面一一对应 */
static const char *BIL[8][BI_N] = {
    /* 日本語 */
    {"表示", "入力", "長さ", "範囲", "追加", "取り出し", "数値", "文字列",
     "型", "絶対値", "最小", "最大", "合計", "整列", "逆順", "結合",
     "分割", "置換", "検索", "空白除去", "大文字", "小文字", "先頭一致", "末尾一致",
     "整数", "小数", "四捨五入", "平方根", "累乗", "乱数", "乱数整数", "時刻",
     "現在", "列挙", "組合わせ", "いずれか", "すべて", "文字", "文字コード", "十六進",
     "二進", "キー", "値", "項目", "取得", "削除", "挿入", "消去",
     "複製", "書式", "読込", "書込", "追記", "行読込", "行書込", "存在",
     "ファイル削除", "サイズ", "一覧", "フォルダ作成", "現在フォルダ", "投げる"},
    /* 한국어 */
    {"출력", "입력", "길이", "범위", "추가", "꺼내기", "숫자", "문자열",
     "타입", "절댓값", "최소", "최대", "합계", "정렬", "역순", "결합",
     "분할", "바꾸기", "찾기", "공백제거", "대문자", "소문자", "시작", "끝",
     "정수", "실수", "반올림", "제곱근", "거듭제곱", "난수", "난수정수", "시각",
     "지금", "열거", "묶기", "하나라도", "모두", "문자", "문자코드", "십육진",
     "이진", "키", "값", "항목", "가져오기", "삭제", "삽입", "비우기",
     "복사", "서식", "파일읽기", "파일쓰기", "파일추가", "줄읽기", "줄쓰기", "존재",
     "파일삭제", "크기", "목록", "폴더만들기", "현재폴더", "던지기"},
    /* Русский */
    {"печать", "ввод", "длина", "диапазон", "добавить", "извлечь", "число", "строка",
     "тип", "модуль", "минимум", "максимум", "сумма", "сортировка", "обратно", "соединить",
     "разделить", "заменить", "найти", "обрезать", "верхний", "нижний", "начинается", "заканчивается",
     "целое", "дробное", "округлить", "корень", "степень", "случайное", "случайное_целое", "время",
     "сейчас", "перечислить", "парами", "любой", "все", "символ", "код", "шестн",
     "двоичн", "ключи", "значения", "элементы", "получить", "удалить", "вставить", "очистить",
     "копия", "формат", "прочитать", "записать", "дописать", "прочитать_строки", "записать_строки", "существует",
     "удалить_файл", "размер", "список", "создать_папку", "текущая_папка", "бросить"},
    /* Français */
    {"afficher", "saisir", "longueur", "plage", "ajouter", "retirer", "nombre", "texte",
     "type", "absolu", "minimum", "maximum", "somme", "trier", "inverser", "joindre",
     "découper", "remplacer", "chercher", "nettoyer", "majuscule", "minuscule", "commence", "termine",
     "entier", "décimal", "arrondir", "racine", "puissance", "aléatoire", "aléatoire_entier", "heure",
     "maintenant", "énumérer", "apparier", "quelconque", "tous", "caractère", "code", "hexa",
     "binaire", "clés", "valeurs", "éléments", "obtenir", "supprimer", "insérer", "vider",
     "copier", "format", "lire_fichier", "écrire_fichier", "ajouter_fichier", "lire_lignes", "écrire_lignes", "existe",
     "supprimer_fichier", "taille", "lister", "créer_dossier", "dossier_courant", "lancer"},
    /* Deutsch */
    {"drucke", "eingabe", "länge", "bereich", "anhängen", "nehmen", "zahl", "text",
     "typ", "betrag", "minimum", "maximum", "summe", "sortiert", "umgekehrt", "verbinden",
     "teilen", "ersetzen", "finden", "trimmen", "groß", "klein", "beginnt", "endet",
     "ganzzahl", "dezimal", "runden", "wurzel", "potenz", "zufall", "zufallszahl", "zeit",
     "jetzt", "aufzählen", "paaren", "irgendein", "alle", "zeichen", "zeichencode", "hexadezimal",
     "binär", "schlüssel", "werte", "einträge", "hole", "entfernen", "einfügen", "leeren",
     "kopie", "format", "datei_lesen", "datei_schreiben", "datei_anhängen", "zeilen_lesen", "zeilen_schreiben", "existiert",
     "datei_löschen", "größe", "auflisten", "ordner_erstellen", "aktueller_ordner", "werfen"},
    /* Español */
    {"imprimir", "leer", "largo", "rango", "agregar", "sacar", "número", "texto",
     "tipo", "absoluto", "mínimo", "máximo", "suma", "ordenar", "invertir", "unir",
     "dividir", "reemplazar", "buscar", "limpiar", "mayúscula", "minúscula", "empieza", "termina",
     "entero", "decimal", "redondear", "raíz", "potencia", "azar", "azar_entero", "hora",
     "ahora", "enumerar", "emparejar", "cualquiera", "todos", "carácter", "código", "hexadecimal",
     "binario", "claves", "valores", "elementos", "obtener", "borrar", "insertar", "vaciar",
     "copiar", "formato", "leer_archivo", "escribir_archivo", "agregar_archivo", "leer_lineas", "escribir_lineas", "existe",
     "borrar_archivo", "tamaño", "listar", "crear_carpeta", "carpeta_actual", "lanzar"},
    /* Português */
    {"imprimir", "ler", "tamanho", "intervalo", "adicionar", "retirar", "número", "texto",
     "tipo", "absoluto", "mínimo", "máximo", "soma", "ordenar", "inverter", "juntar",
     "dividir", "substituir", "procurar", "aparar", "maiúscula", "minúscula", "começa", "termina",
     "inteiro", "decimal", "arredondar", "raiz", "potência", "aleatório", "aleatório_inteiro", "hora",
     "agora", "enumerar", "emparelhar", "qualquer", "todos", "caractere", "código", "hexadecimal",
     "binário", "chaves", "valores", "itens", "obter", "remover", "inserir", "limpar",
     "copiar", "formato", "ler_arquivo", "escrever_arquivo", "anexar_arquivo", "ler_linhas", "escrever_linhas", "existe",
     "apagar_arquivo", "tamanho_arquivo", "listar", "criar_pasta", "pasta_atual", "lançar"},
    /* العربية */
    {"اطبع", "اقرأ", "طول", "مدى", "أضف", "اسحب", "عدد", "نص",
     "نوع", "مطلق", "أصغر", "أكبر", "مجموع", "رتب", "اعكس", "ادمج",
     "قسّم", "استبدل", "ابحث", "شذّب", "كبير", "صغير", "يبدأ", "ينتهي",
     "عدد_صحيح", "عشري", "قرّب", "جذر", "أس", "عشوائي", "عشوائي_صحيح", "وقت",
     "الآن", "عدّد", "ازدواج", "أيّ", "كل", "حرف", "رمز", "ستة_عشر",
     "ثنائي", "مفاتيح", "قيم", "عناصر", "خذ", "احذف", "أدخل", "امسح",
     "انسخ", "نسّق", "اقرأ_ملف", "اكتب_ملف", "أضف_ملف", "اقرأ_أسطر", "اكتب_أسطر", "موجود",
     "احذف_ملف", "حجم", "مجلد", "أنشئ_مجلد", "المجلد_الحالي", "ارمِ"}
};

/* 编译期检查：每门语言都得正好 62 个名字，少一个就编不过 */
typedef char bi_count_check[(sizeof(BIL) / sizeof(BIL[0][0]) == 8 * BI_N) ? 1 : -1];
typedef char kw_count_check[(sizeof(KWL) / sizeof(KWL[0][0]) == 8 * 19) ? 1 : -1];

static int wmatch(const char *w, const char *p, int n) {
    size_t L = strlen(w);
    return (int)L == n && memcmp(w, p, (size_t)n) == 0;
}

/* 中英关键字 */
static int core_lookup(const char *p, int n, KTag *k) {
    int i;
    for (i = 0; KW[i].w; i++) {
        if (wmatch(KW[i].w, p, n)) {
            *k = KW[i].k;
            return 1;
        }
    }
    return 0;
}

/* 本地语言关键字 */
static int lang_lookup(const char *p, int n, KTag *k) {
    int l = g_cur;
    int i;
    if (l == LANG_ALL) {
        int j;
        for (j = 0; j < 8; j++)
            for (i = 0; i < 19; i++)
                if (wmatch(KWL[j][i], p, n)) {
                    *k = KWO[i];
                    return 1;
                }
        return 0;
    }
    if (l < 2) return 0;
    for (i = 0; i < 19; i++)
        if (wmatch(KWL[l - 2][i], p, n)) {
            *k = KWO[i];
            return 1;
        }
    return 0;
}

/* 内置函数的本地名 -> 中文正名 */
static const char *bi_alias(const char *p, int n) {
    int l = g_cur;
    int i;
    if (l == LANG_ALL) {
        int j;
        for (j = 0; j < 8; j++)
            for (i = 0; i < BI_N; i++)
                if (wmatch(BIL[j][i], p, n)) return BIC[i];
        return NULL;
    }
    if (l < 2) return NULL;
    for (i = 0; i < BI_N; i++)
        if (wmatch(BIL[l - 2][i], p, n)) return BIC[i];
    return NULL;
}

/* ---------------- 生成 token ---------------- */

typedef struct {
    Tok *t;
    int n;
    int cap;
    int ln;
} LX;

static void add(LX *x, KTag k, const char *s, double num) {
    Tok *t;
    if (x->n == x->cap) {
        x->cap = x->cap ? x->cap * 2 : 64;
        x->t = xrealloc(x->t, sizeof(Tok) * x->cap);
    }
    t = &x->t[x->n];
    x->n = x->n + 1;
    t->k = k;
    t->op = 0;
    t->s = (char *)s;
    t->num = num;
    t->ln = x->ln;
}

/* 是标识符的一部分吗（包括汉字字节） */
static int idchar(unsigned char c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return 1;
    if (c >= '0' && c <= '9') return 1;
    if (c == '_') return 1;
    if (c >= 0x80) return 1;
    return 0;
}

static int idstart(unsigned char c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return 1;
    if (c == '_') return 1;
    if (c >= 0x80) return 1;
    return 0;
}

Tok *tokens(const char *src, int *ntok) {
    LX x;
    const unsigned char *s = (const unsigned char *)src;
    int n = (int)strlen(src);
    int i = 0;

    x.t = NULL;
    x.n = 0;
    x.cap = 0;
    x.ln = 1;

    /* 先定这份源码用哪门语言：源文件第一行的指令 > 命令行/环境变量 */
    lang_env();
    g_cur = lang_from_src(src);
    if (g_cur == LANG_KEEP) g_cur = g_want;

    /* 跳过 UTF-8 BOM */
    if (n >= 3 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF) i = 3;

    /* 圆括号/方括号里面的换行不算语句结束：
     * 长表达式、多行列表、多行函数调用参数都靠这个。花括号不算——那边是语句块。 */
    int nl_depth = 0;

    while (i < n && !g_err) {
        unsigned char c = s[i];

        if (c == ' ' || c == '\t' || c == '\r') {
            i = i + 1;
            continue;
        }

        if (c == '\n') {
            x.ln = x.ln + 1;
            i = i + 1;
            if (nl_depth > 0) continue;   /* 括号里：换行只是排版 */
            add(&x, K_NL, "\n", 0);
            continue;
        }

        /* 注释 */
        if (c == '/' && i + 1 < n && s[i + 1] == '/') {
            while (i < n && s[i] != '\n') i = i + 1;
            continue;
        }
        /* # 也当行注释，跟 Python 保持一致 */
        if (c == '#') {
            while (i < n && s[i] != '\n') i = i + 1;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            i = i + 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) {
                if (s[i] == '\n') x.ln = x.ln + 1;
                i = i + 1;
            }
            if (i + 1 >= n) {
                err_set(x.ln, "块注释没有闭合，缺一个 */");
                break;
            }
            i = i + 2;
            continue;
        }

        /* 数字 */
        if (c >= '0' && c <= '9') {
            int st = i;
            char tmp[64];
            int len;
            while (i < n && s[i] >= '0' && s[i] <= '9') i = i + 1;
            if (i + 1 < n && s[i] == '.' && s[i + 1] >= '0' && s[i + 1] <= '9') {
                i = i + 1;
                while (i < n && s[i] >= '0' && s[i] <= '9') i = i + 1;
            }
            len = i - st;
            if (len > 60) len = 60;
            memcpy(tmp, s + st, len);
            tmp[len] = 0;
            add(&x, K_NUM, NULL, atof(tmp));
            continue;
        }

        /* 字符串 */
        if (c == '"' || c == '\'') {
            unsigned char q = c;
            int st = x.ln;
            int bcap = 32;
            int bn = 0;
            char *b = xmalloc(bcap);
            i = i + 1;
            while (!g_err) {
                unsigned char ch;
                if (i >= n) {
                    err_set(st, "字符串的引号没有闭合");
                    break;
                }
                ch = s[i];
                if (ch == '\\') {
                    unsigned char e;
                    i = i + 1;
                    if (i >= n) {
                        err_set(st, "反斜杠后面没有东西");
                        break;
                    }
                    e = s[i];
                    if (bn + 2 > bcap) { bcap = bcap * 2; b = xrealloc(b, bcap); }
                    if (e == 'n') b[bn++] = '\n';
                    else if (e == 't') b[bn++] = '\t';
                    else if (e == 'r') b[bn++] = '\r';
                    else if (e == '\\') b[bn++] = '\\';
                    else if (e == '"') b[bn++] = '"';
                    else if (e == '\'') b[bn++] = '\'';
                    else if (e == '0') b[bn++] = '\0';
                    else { b[bn++] = '\\'; b[bn++] = (char)e; }
                    i = i + 1;
                    continue;
                }
                if (ch == q) {
                    i = i + 1;
                    break;
                }
                if (bn + 2 > bcap) { bcap = bcap * 2; b = xrealloc(b, bcap); }
                if (ch == '\n') x.ln = x.ln + 1;
                b[bn++] = (char)ch;
                i = i + 1;
            }
            b[bn] = 0;
            if (!g_err) {
                Tok *t;
                add(&x, K_STR, NULL, 0);
                t = &x.t[x.n - 1];
                t->s = b;
                t->ln = st;
            }
            continue;
        }

        /* 标识符、关键字、内置函数别名 */
        if (idstart(c)) {
            int st = i;
            KTag k;
            while (i < n && idchar(s[i])) i = i + 1;
            if (core_lookup((const char *)s + st, i - st, &k) ||
                lang_lookup((const char *)s + st, i - st, &k)) {
                add(&x, k, NULL, 0);
            } else {
                const char *canon = bi_alias((const char *)s + st, i - st);
                if (canon) {
                    /* 本地函数名换成中文正名，后头就不用管是哪门语言了 */
                    add(&x, K_NAME, xstrdup2(canon), 0);
                } else {
                    char *w = xmalloc(i - st + 1);
                    memcpy(w, s + st, i - st);
                    w[i - st] = 0;
                    add(&x, K_NAME, w, 0);
                }
            }
            continue;
        }

        /* 三个字符的符号 **= */
        if (i + 2 < n && s[i] == '*' && s[i + 1] == '*' && s[i + 2] == '=') {
            add(&x, K_OPASSIGN, "**=", 0);
            x.t[x.n - 1].op = OP_POW;
            i += 3;
            continue;
        }

        /* 两个字符的符号 */
        if (i + 1 < n) {
            char a = (char)s[i];
            char b = (char)s[i + 1];
            if (a == '=' && b == '=') { add(&x, K_OP, "==", 0); x.t[x.n - 1].op = OP_EQ; i += 2; continue; }
            if (a == '!' && b == '=') { add(&x, K_OP, "!=", 0); x.t[x.n - 1].op = OP_NE; i += 2; continue; }
            if (a == '<' && b == '=') { add(&x, K_OP, "<=", 0); x.t[x.n - 1].op = OP_LE; i += 2; continue; }
            if (a == '>' && b == '=') { add(&x, K_OP, ">=", 0); x.t[x.n - 1].op = OP_GE; i += 2; continue; }
            if (a == '&' && b == '&') { add(&x, K_AND, "&&", 0); i += 2; continue; }
            if (a == '|' && b == '|') { add(&x, K_OR, "||", 0); i += 2; continue; }
            if (a == '*' && b == '*') { add(&x, K_OP, "**", 0); x.t[x.n - 1].op = OP_POW; i += 2; continue; }
            if (a == '+' && b == '=') { add(&x, K_OPASSIGN, "+=", 0); x.t[x.n - 1].op = OP_ADD; i += 2; continue; }
            if (a == '-' && b == '=') { add(&x, K_OPASSIGN, "-=", 0); x.t[x.n - 1].op = OP_SUB; i += 2; continue; }
            if (a == '*' && b == '=') { add(&x, K_OPASSIGN, "*=", 0); x.t[x.n - 1].op = OP_MUL; i += 2; continue; }
            if (a == '/' && b == '=') { add(&x, K_OPASSIGN, "/=", 0); x.t[x.n - 1].op = OP_DIV; i += 2; continue; }
            if (a == '%' && b == '=') { add(&x, K_OPASSIGN, "%=", 0); x.t[x.n - 1].op = OP_MOD; i += 2; continue; }
            if (a == '-' && b == '>') { add(&x, K_DOT, "->", 0); i += 2; continue; }
        }

        /* 一个字符的符号 */
        switch (c) {
        case '+': add(&x, K_OP, "+", 0); x.t[x.n - 1].op = OP_ADD; i++; break;
        case '-': add(&x, K_OP, "-", 0); x.t[x.n - 1].op = OP_SUB; i++; break;
        case '*': add(&x, K_OP, "*", 0); x.t[x.n - 1].op = OP_MUL; i++; break;
        case '/': add(&x, K_OP, "/", 0); x.t[x.n - 1].op = OP_DIV; i++; break;
        case '%': add(&x, K_OP, "%", 0); x.t[x.n - 1].op = OP_MOD; i++; break;
        case '<': add(&x, K_OP, "<", 0); x.t[x.n - 1].op = OP_LT; i++; break;
        case '>': add(&x, K_OP, ">", 0); x.t[x.n - 1].op = OP_GT; i++; break;
        case '=': add(&x, K_ASSIGN, "=", 0); i++; break;
        case '!': add(&x, K_NOT, "!", 0); i++; break;
        case '(': add(&x, K_LP, "(", 0); nl_depth++; i++; break;
        case ')': add(&x, K_RP, ")", 0); if (nl_depth > 0) nl_depth--; i++; break;
        case '[': add(&x, K_LB, "[", 0); nl_depth++; i++; break;
        case ']': add(&x, K_RB, "]", 0); if (nl_depth > 0) nl_depth--; i++; break;
        case '{': add(&x, K_LC, "{", 0); i++; break;
        case '}': add(&x, K_RC, "}", 0); i++; break;
        case ',': add(&x, K_COMMA, ",", 0); i++; break;
        case ';': add(&x, K_SEMI, ";", 0); i++; break;
        case ':': add(&x, K_COLON, ":", 0); i++; break;
        case '.': add(&x, K_DOT, ".", 0); i++; break;
        default:
            err_set(x.ln, "看不懂的字符 %c", c);
            break;
        }
    }

    add(&x, K_EOF, "<文件结束>", 0);
    *ntok = x.n;
    return x.t;
}

/* ---------------- 表 ---------------- */

/* bl -kw ja：把一门语言的关键字表和内置函数表打出来，文档直接抄 */
void bl_lang_report(FILE *f, int idx) {
    int i;
    if (idx < 0 || idx >= LANG_N) return;
    fprintf(f, "### %s（%s）\n\n", BL_LANG_NAME[idx], BL_LANG_CODE[idx]);
    if (idx >= 2)
        fprintf(f, "源文件第一行写 `#!%s`，或者 `bl -l %s 文件.bl`。\n\n",
                BL_LANG_CODE[idx], BL_LANG_CODE[idx]);
    else
        fprintf(f, "永远可用，不用声明。\n\n");
    if (idx < 2) {
        fprintf(f, "| 中文 | English |\n|---|---|\n");
        for (i = 0; i < 19; i++) fprintf(f, "| %s | %s |\n", KWZH[i], KWEN[i]);
        fprintf(f, "\n内置函数名就是中文名或英文名（62 个），见 B.L.语法草案.md。\n\n");
        return;
    }
    fprintf(f, "| 中文 | English | %s |\n|---|---|---|\n", BL_LANG_NAME[idx]);
    for (i = 0; i < 19; i++) {
        const char *loc = KWL[idx - 2][i];
        fprintf(f, "| %s | %s | %s |\n", KWZH[i], KWEN[i], loc);
    }
    fprintf(f, "\n内置函数\n\n| 中文 | %s |\n|---|---|\n", BL_LANG_NAME[idx]);
    for (i = 0; i < BI_N; i++) {
        const char *loc = BIL[idx - 2][i];
        fprintf(f, "| %s | %s |\n", BIC[i], loc);
    }
    fprintf(f, "\n");
}
