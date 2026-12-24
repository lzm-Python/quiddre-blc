# QK 侧要加的一段：打开 FPU/SSE（不然 .qe 里跑浮点就是 #UD）

B.L. 的数字只有一种——双精度。QK 0.2 现在的用户程序（`boot/usr/c` 那套）编译时带
`-mno-sse -mno-80387`，谁都不碰浮点，所以内核里 CR0/CR4 一直是「FPU 关着」的状态。
`.qe` 里只要有 `3.5`、`总分 / 长(分)` 这种，第一条 SSE 指令就撞 **EXCEPTION 6 invalid opcode**。

在 `kernel/vmm.c` 里加一个函数，`vmm_init()` 里调一次就行：

```c
/* 用户态要跑浮点：B.L. 的数字只有一种——双精度。
 * 不打开 FPU/SSE，ring3 的第一条 SSE 指令就是 #UD。 */
static void enable_sse(void) {
    uint64_t cr0, cr4;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~((1ull << 2) | (1ull << 3));   /* EM=0 TS=0 */
    cr0 |= (1ull << 1) | (1ull << 5);      /* MP=1 NE=1 */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0));
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ull << 9) | (1ull << 10);     /* OSFXSR, OSXMMEXCPT */
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4));
    __asm__ volatile("fninit");
    kprintf("[vmm] sse/fpu on, ring3 可以跑浮点\n");
}
```

然后在 `vmm_init()` 里，`enable_smap();` 后面加一行 `enable_sse();`。

## 还差一步（多任务才需要）

现在没有 `fxsave/fxrstor`，也就是任务切换不保存 XMM/x87 现场。一个进程自己算自己的没问题；
两个程序同时在算浮点就会互相踩。要彻底解决，就在 `sched.c` 的 `switch_to` 前后补 FPU 现场
（每个任务 512 字节 FXSAVE 区，切出去 `fxsave`、切回来 `fxrstor`）。

B.L. 1.8.0 的 `.qe` 验证用的是这套：QK 0.2 命令行版（`DESKTOP=0`）+ 上面这 10 行，
`run 你好.qe` 输出正常（列表求和、字典遍历、试/捕、现在() 全对）。
