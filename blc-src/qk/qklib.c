/* B.L. → QE 的最小 C 库实现
 * 全部靠 int 0x80，不链接 glibc，不引用任何宿主头文件（只用 stddef/stdarg）。
 */

#include "qklib.h"

/* ---------------- 系统调用 ---------------- */

long qk_sys3(long n, long a, long b, long c) {
    register long rax __asm__("rax") = n;
    __asm__ volatile("int $0x80"
                     : "+a"(rax)
                     : "D"(a), "S"(b), "d"(c)
                     : "memory", "rcx", "r11");
    return rax;
}

long qk_sys4(long n, long a, long b, long c, long d) {
    register long rax __asm__("rax") = n;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("int $0x80"
                     : "+a"(rax)
                     : "D"(a), "S"(b), "d"(c), "r"(r10)
                     : "memory", "rcx", "r11");
    return rax;
}

long sys_write(int fd, const void *buf, size_t len) {
    return qk_sys3(QK_SYS_WRITE, fd, (long)buf, (long)len);
}
long sys_read(int fd, void *buf, size_t len) {
    return qk_sys3(QK_SYS_READ, fd, (long)buf, (long)len);
}
long sys_connect(const char *name) { return qk_sys3(QK_SYS_CONNECT, (long)name, 0, 0); }
void sys_sleep(int ms) { qk_sys3(QK_SYS_SLEEP, ms, 0, 0); }
long sys_time(void *t) { return qk_sys3(QK_SYS_TIME, (long)t, 0, 0); }
void *sys_mmap(unsigned long len, int prot) {
    return (void *)qk_sys3(QK_SYS_MMAP, (long)len, prot, 0);
}
unsigned long sys_clock(void) { return (unsigned long)qk_sys3(QK_SYS_CLOCK, 0, 0, 0); }

/* 1.9.2：画布 + 非阻塞管道。文件不再走核心 syscall（kfile_open 直接 -38），
 * .qe 里读文件是问 ring3 的 fsd（fs.req/fs.rep），写文件经桌面外壳转发。 */
/* 1.9.9：事件走共享画布页，不走 syscall 回写。
   内核往用户内存回写、以及 syscall 返回值，在这台机器上都是"第一次有效、
   第二次失效"；而 dsk 和画布程序共享同一块物理页（内核 93 号），dsk 把
   kind/x/y 写在画布的最后一个像素里，这边直接读，绝对看得见。
   编码：kind<<22 | x<<11 | y。 */
#define QK_SURF_VA 0x7000000u
static int g_qk_cells;

long sys_surface(int w, int h) {
    long r = qk_sys3(QK_SYS_SURFACE, w, h, 0);
    if (r >= 0) {
        g_qk_cells = w * h;
    }
    return r;
}
long sys_set_nonblock(int fd, int on) { return qk_sys3(QK_SYS_SET_NONBLOCK, fd, on, 0); }
long sys_evt_get(int *out) {
    if (g_qk_cells <= 0) {
        out[0] = 0;
        out[1] = 0;
        out[2] = 0;
        return 0;
    }
    volatile unsigned *slot = (volatile unsigned *)(QK_SURF_VA + (unsigned)(g_qk_cells - 1) * 4u);
    unsigned raw = *slot;
    if (raw == 0) {
        out[0] = 0;
        out[1] = 0;
        out[2] = 0;
        return 0;
    }
    *slot = 0;
    out[0] = (int)((raw >> 22) & 0x7F);
    out[1] = (int)((raw >> 11) & 0x7FF);
    out[2] = (int)(raw & 0x7FF);
    return 1;
}

/* QK 内核自带一份 __stack_chk_fail（在内核里），ring3 没有；这里补一个，
 * 万一编译时开了 stack protector 也不会缺符号 */
unsigned long __stack_chk_guard = 0x00000F1E5A17C0DEull;
void __stack_chk_fail(void) {
    qk_write("stack smashing detected\n", 24);
    qk_sys3(QK_SYS_EXIT, 127, 0, 0);
    for (;;) {
    }
}

/* ---------------- 字符串 ---------------- */

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    if (*a == *b) return 0;
    return *a < *b ? -1 : 1;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    size_t i;
    for (i = 0; i < n; i++)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++) != 0) {
    }
    return r;
}

void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    size_t i;
    for (i = 0; i < n; i++) dd[i] = ss[i];
    return d;
}

void *memset(void *d, int c, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    size_t i;
    for (i = 0; i < n; i++) dd[i] = (unsigned char)c;
    return d;
}

void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    size_t i;
    if (dd == ss || n == 0) return d;
    if (dd < ss) {
        for (i = 0; i < n; i++) dd[i] = ss[i];
    } else {
        for (i = n; i > 0; i--) dd[i - 1] = ss[i - 1];
    }
    return d;
}

/* ---------------- 内存 ----------------
 * QK 的用户堆是从 0x3000000 往上顶的，缺页由内核按需补（libc.c 同款做法）。
 * 每个块前面挂 16 字节头记大小，这样 realloc 能原样搬家；free 只记不管，
 * 一个进程活的时间短，够用。 */

#define QK_HEAP_START 0x3000000UL
static unsigned long g_brk = QK_HEAP_START;

typedef struct QBlk {
    unsigned long size;
    unsigned long pad;
} QBlk;

void *malloc(size_t n) {
    unsigned long p = (g_brk + 15) & ~15UL;
    QBlk *b;
    if (n == 0) n = 1;
    g_brk = p + sizeof(QBlk) + ((unsigned long)n + 15) / 16 * 16;
    b = (QBlk *)p;
    b->size = (unsigned long)n;
    return (void *)(p + sizeof(QBlk));
}

void free(void *p) { (void)p; }

void *realloc(void *p, size_t n) {
    QBlk *b;
    void *q;
    if (!p) return malloc(n);
    b = (QBlk *)((unsigned long)p - sizeof(QBlk));
    if (b->size >= n) return p;
    q = malloc(n);
    if (q) memcpy(q, p, (size_t)b->size);
    return q;
}

/* ---------------- 输出 ---------------- */

/* wm 起来以后控制台是它注册的 console 服务；连上了输出就落在窗口里，
 * 连不上退回 fd 1（串口）。这套判断跟 QK 的 libc.c 一致。 */
static int g_con = -2;

static void console_write(const char *b, int n) {
    if (n <= 0) return;
    if (g_con == -2) {
        long fd = sys_connect("console");
        g_con = fd >= 0 ? (int)fd : -1;
    }
    if (g_con >= 0 && g_con != 1 && g_con != 2) {
        if (sys_write(g_con, b, (size_t)n) == (long)n) return;
    }
    sys_write(1, b, (size_t)n);
}

void qk_console_off(void) { g_con = -1; }

void qk_write(const char *p, int n) {
    while (n > 0) {  /* 一次最多送 2 KiB，长串分段 */
        int k = n > 2048 ? 2048 : n;
        console_write(p, k);
        p += k;
        n -= k;
    }
}

int qk_putc(int c) {
    char ch = (char)c;
    console_write(&ch, 1);
    return c;
}

int qk_printf(const char *fmt, ...) {
    va_list ap;
    char buf[1024];
    int n;
    va_start(ap, fmt);
    n = qk_vsnprintf(buf, (int)sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) qk_write(buf, n);
    return n;
}

void qk_eprintf(const char *fmt, ...) {
    va_list ap;
    char buf[600];
    int n;
    va_start(ap, fmt);
    n = qk_vsnprintf(buf, (int)sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) sys_write(2, buf, (size_t)n);
}

int qk_snprintf(char *out, int cap, const char *fmt, ...) {
    va_list ap;
    int n;
    if (cap <= 0) return 0;
    va_start(ap, fmt);
    n = qk_vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}

/* 只做 blrt 真正用到的那几种：%s %d %u %x %c %p %f，带宽度和补零 */
int qk_vsnprintf(char *out, int cap, const char *fmt, va_list ap) {
    int n = 0;
    char *p = out;
    int left = cap - 1;

#define PUT(ch)                     \
    do {                            \
        if (left > 0) {             \
            *p++ = (char)(ch);      \
            left--;                 \
            n++;                    \
        }                           \
    } while (0)

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            PUT(*fmt);
            continue;
        }
        fmt++;
        int zero = 0, pad = 0, lng = 1;
        if (*fmt == '0') {
            zero = 1;
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            pad = pad * 10 + (*fmt - '0');
            fmt++;
        }
        if (*fmt == 'l') {
            fmt++;
            lng = 2;
            if (*fmt == 'l') fmt++;
        }
        if (*fmt == 'f') {
            double d = va_arg(ap, double);
            char tmp[48];
            qk_num_text(tmp, (int)sizeof(tmp), d);
            {
                const char *s = tmp;
                int padn = pad - (int)strlen(tmp);
                while (padn-- > 0) PUT(zero ? '0' : ' ');
                while (*s) PUT(*s++);
            }
            continue;
        }
        switch (*fmt) {
        case 'd': {
            long v = (lng == 1) ? (long)va_arg(ap, int) : va_arg(ap, long);
            unsigned long u;
            char tmp[24];
            int k = 0, padn;
            if (v < 0) {
                PUT('-');
                u = (unsigned long)(-(v + 1)) + 1;
            } else {
                u = (unsigned long)v;
            }
            if (u == 0) tmp[k++] = '0';
            while (u) {
                tmp[k++] = (char)('0' + (int)(u % 10));
                u /= 10;
            }
            padn = pad - k;
            while (padn-- > 0) PUT(zero ? '0' : ' ');
            while (k) PUT(tmp[--k]);
            break;
        }
        case 'u':
        case 'x': {
            unsigned long u = (lng == 1) ? (unsigned long)va_arg(ap, unsigned int)
                                         : va_arg(ap, unsigned long);
            int base = (*fmt == 'x') ? 16 : 10;
            char tmp[24];
            int k = 0, padn;
            if (u == 0) tmp[k++] = '0';
            while (u) {
                int d = (int)(u % (unsigned long)base);
                tmp[k++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
                u /= (unsigned long)base;
            }
            padn = pad - k;
            while (padn-- > 0) PUT(zero ? '0' : ' ');
            while (k) PUT(tmp[--k]);
            break;
        }
        case 'p': {
            unsigned long u = (unsigned long)va_arg(ap, void *);
            char tmp[24];
            int k = 0;
            if (u == 0) tmp[k++] = '0';
            while (u) {
                int d = (int)(u % 16);
                tmp[k++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
                u /= 16;
            }
            PUT('0');
            PUT('x');
            while (k) PUT(tmp[--k]);
            break;
        }
        case 'c': {
            int c = va_arg(ap, int);
            int padn = pad - 1;
            while (padn-- > 0) PUT(' ');
            PUT(c);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            int len, padn;
            if (!s) s = "(null)";
            len = (int)strlen(s);
            padn = pad - len;
            while (padn-- > 0) PUT(' ');
            while (*s) PUT(*s++);
            break;
        }
        case '%':
            PUT('%');
            break;
        default:
            PUT('?');
            break;
        }
    }
    *p = 0;
    return n;
#undef PUT
}

/* 数字转文本：顶替原来 snprintf 的 "%.0f" / "%.15g"。
 * 整数值打整数；小数留 12 位有效数字、末尾的 0 抹掉；
 * 大于 1e15 或小于 1e-5 走 e 记法。末位可能跟解释器差一点点，显示足够用。 */
void qk_num_text(char *out, int cap, double d) {
    int n = 0, neg = 0, i, digits;
    long long iv;
    double frac;

    if (d != d) {
        strcpy(out, "非数字");
        return;
    }
    if (d == 0) d = 0; /* -0 拉回 0 */
    if (d < 0) {
        neg = 1;
        d = -d;
    }
    if (d > 1.0e300) {
        if (neg) out[n++] = '-';
        {
            const char *s2 = "无穷";
            while (*s2) out[n++] = *s2++;
        }
        out[n] = 0;
        return;
    }
    if (neg) out[n++] = '-';

    if (d == 0) {
        out[n++] = '0';
        out[n] = 0;
        return;
    }

    if (d >= 1.0e15 || d < 1.0e-5) {
        /* e 记法：一位整数 + 11 位小数 + e±NN */
        int e = 0, k = 0;
        char tmp[24];
        while (d >= 10.0) { d /= 10.0; e++; }
        while (d < 1.0) { d *= 10.0; e--; }
        tmp[k++] = (char)('0' + (int)d);
        d -= (double)(int)d;
        tmp[k++] = '.';
        for (i = 0; i < 11; i++) {
            int dig;
            d *= 10.0;
            dig = (int)d;
            if (dig < 0) dig = 0;
            if (dig > 9) dig = 9;
            tmp[k++] = (char)('0' + dig);
            d -= (double)dig;
        }
        while (k > 2 && tmp[k - 1] == '0') k--;
        while (k > 2 && tmp[k - 1] == '.') k--;
        for (i = 0; i < k && n < cap - 8; i++) out[n++] = tmp[i];
        out[n++] = 'e';
        out[n++] = e < 0 ? '-' : '+';
        if (e < 0) e = -e;
        if (e >= 100) out[n++] = (char)('0' + e / 100);
        if (e >= 10) out[n++] = (char)('0' + (e / 10) % 10);
        out[n++] = (char)('0' + e % 10);
        out[n] = 0;
        return;
    }

    iv = (long long)d;
    frac = d - (double)iv;
    /* 整数部分 */
    {
        char b[24];
        int k = 0;
        long long u = iv;
        if (u == 0) b[k++] = '0';
        while (u > 0) { b[k++] = (char)('0' + (int)(u % 10)); u /= 10; }
        while (k > 0 && n < cap - 2) out[n++] = b[--k];
    }
    /* 小数部分：整数位数越少，小数留的位越多，总的有效数字控制在 12 位 */
    {
        int intlen = 0;
        long long t = iv;
        while (t > 0) { intlen++; t /= 10; }
        digits = 12 - intlen;
        if (digits < 1) digits = 1;
        if (digits > 15) digits = 15;
        frac = frac + 0.0000000000001; /* 抹掉二进制小数转十进制时的尾巴误差 */
        if (frac >= 1.0) frac = 0.999999999999;
        if (frac > 0.0) {
            char f[20];
            int k = 0;
            for (i = 0; i < digits; i++) {
                int dig;
                frac *= 10.0;
                dig = (int)frac;
                if (dig < 0) dig = 0;
                if (dig > 9) dig = 9;
                f[k++] = (char)('0' + dig);
                frac -= (double)dig;
            }
            while (k > 0 && f[k - 1] == '0') k--;
            if (k > 0) {
                if (n < cap - 2) out[n++] = '.';
                for (i = 0; i < k && n < cap - 1; i++) out[n++] = f[i];
            }
        }
    }
    out[n] = 0;
}

/* ---------------- 输入 ---------------- */

char *fgets(char *buf, int n, void *f) {
    (void)f;
    return qk_read(buf, n) > 0 ? buf : (char *)0;
}

int qk_read(char *buf, int n) {
    /* ring3 拿不到键盘：fd 0 被 kbdsvc 占着，这里只当"读不到"处理，
     * 想接键盘得走 svc_connect("kbd")，留到图形版再说 */
    (void)buf;
    (void)n;
    return 0;
}

/* ---------------- 数学 ---------------- */

double fabs(double x) { return x < 0 ? -x : x; }

double floor(double x) {
    long long i;
    double f;
    if (x != x || x > 9.0e18 || x < -9.0e18) return x;
    i = (long long)x;
    f = (double)i;
    if (f > x) return f - 1.0;
    return f;
}

double ceil(double x) {
    long long i;
    double f;
    if (x != x || x > 9.0e18 || x < -9.0e18) return x;
    i = (long long)x;
    f = (double)i;
    if (f < x) return f + 1.0;
    return f;
}

double round(double x) {
    if (x >= 0) return floor(x + 0.5);
    return -floor(-x + 0.5);
}

double fmod(double x, double y) {
    double q;
    if (y == 0) return x;
    q = x / y;
    q = (q < 0) ? -floor(-q) : floor(q);
    return x - q * y;
}

double sqrt(double x) {
    double g;
    int i;
    if (x < 0) return x; /* 跟 glibc 一样给个 nan，B.L. 里本来就会先报错 */
    if (x == 0) return 0;
    g = x > 1.0 ? x : 1.0;
    for (i = 0; i < 40; i++) {
        double ng = 0.5 * (g + x / g);
        if (ng == g) break;
        g = ng;
    }
    return g;
}

/* exp/log 用级数凑，精度够 B.L. 的 幂() 用在日常，不是科学计算库 */
static double qk_exp(double x) {
    double s = 1.0, t = 1.0;
    int i, k = 0;
    while (x > 0.5) { x *= 0.5; k++; }
    while (x < -0.5) { x *= 0.5; k++; }
    for (i = 1; i < 30; i++) {
        t *= x / (double)i;
        s += t;
    }
    while (k-- > 0) s *= s;
    return s;
}

static double qk_log(double x) {
    double s = 0.0, z, t, t2;
    int i, k = 0;
    if (x <= 0) return 0;
    while (x >= 2.0) { x *= 0.5; k++; }
    while (x < 1.0) { x *= 2.0; k--; }
    /* ln(x) = 2 * atanh((x-1)/(x+1)) */
    z = (x - 1.0) / (x + 1.0);
    t = z;
    t2 = z * z;
    for (i = 1; i < 60; i += 2) {
        s += t / (double)i;
        t *= t2;
    }
    return 2.0 * s + (double)k * 0.6931471805599453;
}

double pow(double x, double y) {
    long long n, i;
    double r = 1.0, b = x;
    if (y == 0) return 1.0;
    if (x == 0) return 0.0;
    if (y == floor(y) && y > -9.0e18 && y < 9.0e18) { /* 整数次幂直接乘 */
        n = (long long)y;
        if (n < 0) { b = 1.0 / x; n = -n; }
        while (n) {
            if (n & 1) r *= b;
            b *= b;
            n >>= 1;
        }
        (void)i;
        return r;
    }
    if (x < 0) return 0.0;
    return qk_exp(y * qk_log(x));
}

double atof(const char *s) { return strtod(s, (char **)0); }

double strtod(const char *s, char **end) {
    double v = 0.0, sc = 1.0;
    int neg = 0, any = 0, e = 0, esign = 1;
    const char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') p++;
    while (*p >= '0' && *p <= '9') {
        v = v * 10.0 + (double)(*p - '0');
        p++;
        any = 1;
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            sc *= 0.1;
            v += (double)(*p - '0') * sc;
            p++;
            any = 1;
        }
    }
    if (any && (*p == 'e' || *p == 'E')) {
        const char *q = p + 1;
        if (*q == '-') { esign = -1; q++; }
        else if (*q == '+') q++;
        if (*q >= '0' && *q <= '9') {
            p = q;
            while (*p >= '0' && *p <= '9') { e = e * 10 + (*p - '0'); p++; }
        }
    }
    if (end) *end = (char *)p;
    if (esign < 0) e = -e;
    while (e > 0) { v *= 10.0; e--; }
    while (e < 0) { v *= 0.1; e++; }
    return neg ? -v : v;
}

int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }

/* ---------------- 随机数 ---------------- */

static unsigned long g_seed;

int rand(void) {
    if (!g_seed) g_seed = sys_clock() ^ 0x5A17C0DEL;
    g_seed = g_seed * 6364136223846793005UL + 1442695040888963407UL;
    return (int)((g_seed >> 33) & 0x7FFFFFFF);
}

void srand(unsigned s) { g_seed = s ? s : 1; }

/* ---------------- 时间 ----------------
 * QK 只给日历字段（年 月 日 时 分 秒 星期），没有从 1970 起的秒数，
 * 这里用 days_from_civil 把它折成 Unix 秒，好让 时间() 跟 现在() 都能用。 */

typedef struct {
    int year, mon, day, hour, min, sec, wday;
} QKRtc;

static long long days_from_civil(int y, int m, int d) {
    long long era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (long long)y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

time_t time(time_t *p) {
    QKRtc t;
    long long sec;
    if (sys_time(&t) != 0) {
        if (p) *p = 0;
        return 0;
    }
    sec = days_from_civil(t.year, t.mon, t.day) * 86400LL +
          (long long)t.hour * 3600 + (long long)t.min * 60 + t.sec;
    if (p) *p = (time_t)sec;
    return (time_t)sec;
}

static struct tm g_tm;

struct tm *localtime(const time_t *p) {
    QKRtc t;
    (void)p;
    if (sys_time(&t) != 0) {
        g_tm.tm_year = 70; g_tm.tm_mon = 0; g_tm.tm_mday = 1;
        g_tm.tm_hour = 0; g_tm.tm_min = 0; g_tm.tm_sec = 0; g_tm.tm_wday = 0;
        return &g_tm;
    }
    /* 跟 C 的口径对齐：tm_year 是"从 1900 起过了几年"，tm_mon 是 0..11。
     * blrt 的 现在() 按这个口径 +1900 / +1，填全年份会打出 3926-13-24 这种怪日子。 */
    g_tm.tm_year = t.year - 1900;
    g_tm.tm_mon = t.mon - 1;
    g_tm.tm_mday = t.day;
    g_tm.tm_hour = t.hour;
    g_tm.tm_min = t.min;
    g_tm.tm_sec = t.sec;
    g_tm.tm_wday = t.wday;
    return &g_tm;
}

void exit(int code) {
    qk_sys3(QK_SYS_EXIT, code, 0, 0);
    for (;;) {
    }
}
