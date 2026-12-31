/* B.L. → QE（QK 0.2 ring3 程序）用的最小 C 库
 *
 * 为什么不直接抄 QK 的 boot/usr/c/libc.c：
 *   那份 libc 的 printf 只用 128 字节静态缓冲、不支持 %f/%g、没有 realloc/memmove/strtod，
 *   而 B.L. 的运行时（blrt）要的正是这些。所以这里按 QK 的系统调用号自己写一套，
 *   只依赖 int 0x80，不碰 glibc。
 *
 * 头文件里顺手把 blrt 老代码里的 stdio 名字映射过来，这样 blrt_qk.c 能尽量原样沿用，
 * 少改一处就少一处跟解释器语义跑偏的机会。
 */

#ifndef QKLIB_H
#define QKLIB_H

#include <stddef.h>
#include <stdarg.h>

/* ---------------- QK 系统调用 ---------------- */

#define QK_SYS_READ      0
#define QK_SYS_WRITE     1
#define QK_SYS_EXIT      2
#define QK_SYS_CONNECT   12
#define QK_SYS_SLEEP     14
#define QK_SYS_TIME      28
#define QK_SYS_MMAP      36
#define QK_SYS_CLOCK     42
#define QK_SYS_SURFACE   15
#define QK_SYS_SET_NONBLOCK 13
#define QK_SYS_EVT_GET  92

long qk_sys3(long n, long a, long b, long c);
long qk_sys4(long n, long a, long b, long c, long d);

long sys_write(int fd, const void *buf, size_t len);
long sys_read(int fd, void *buf, size_t len);
long sys_connect(const char *name);
void sys_sleep(int ms);
long sys_time(void *t);
void *sys_mmap(unsigned long len, int prot);
unsigned long sys_clock(void);
long sys_surface(int w, int h);
long sys_evt_get(int *out);   /* 1.9.8：桌面把点击投过来，一次取一条 {kind,x,y} */
long sys_set_nonblock(int fd, int on);

/* ---------------- 内存 ---------------- */

void *malloc(size_t n);
void *realloc(void *p, size_t n);
void free(void *p);

/* ---------------- 字符串 ---------------- */

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int memcmp(const void *a, const void *b, size_t n);
char *strcpy(char *d, const char *s);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);

/* ---------------- 输出 ---------------- */

void qk_write(const char *p, int n);
int qk_putc(int c);
int qk_printf(const char *fmt, ...);
void qk_eprintf(const char *fmt, ...);          /* 错误走 fd 2 */
int qk_snprintf(char *out, int cap, const char *fmt, ...);
int qk_vsnprintf(char *out, int cap, const char *fmt, va_list ap);
void qk_num_text(char *out, int cap, double d); /* 数字转文本，替代 %.15g */
char *fgets(char *buf, int n, void *f);         /* blrt 里的 读() 用，f 不用传 */
int qk_read(char *buf, int n);

/* ---------------- 数学 ---------------- */

double fabs(double x);
double floor(double x);
double ceil(double x);
double fmod(double x, double y);
double pow(double x, double y);
double sqrt(double x);
double round(double x);
double atof(const char *s);
double strtod(const char *s, char **end);
int abs(int x);
long labs(long x);

/* ---------------- 杂项 ---------------- */

int rand(void);
void srand(unsigned s);
#define RAND_MAX 0x7FFFFFFF

typedef long time_t;
struct tm {
    int tm_year, tm_mon, tm_mday, tm_hour, tm_min, tm_sec, tm_wday;
};
time_t time(time_t *p);
struct tm *localtime(const time_t *p);

void exit(int code);

/* ---------------- 异常：用 gcc 内建跳转 ----------------
 * QK 没有信号、也没有 sigsetjmp；__builtin_setjmp/__builtin_longjmp 是纯栈操作，
 * 在 freestanding 下也能用，正好顶替 试 块要的那点事。 */
typedef void *jmp_buf[8];
#define setjmp(b) __builtin_setjmp(b)
#define longjmp(b, v) __builtin_longjmp(b, v)

/* ---------------- blrt 老代码的 stdio 名字映射 ---------------- */

#ifndef QK_NO_FD_MAP
#define stdout ((void *)0)
#define stdin ((void *)0)
#define stderr ((void *)0)
#define fprintf(f, ...) qk_eprintf(__VA_ARGS__)
#define printf(...) qk_printf(__VA_ARGS__)
#define snprintf qk_snprintf
#define vsnprintf qk_vsnprintf
#define fputc(c, f) qk_putc(c)
#define fflush(f) 0
#define fwrite(p, sz, n, f) qk_write((const char *)(p), (int)((sz) * (n)))
#endif

#endif /* QKLIB_H */
