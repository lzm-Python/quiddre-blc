/* B.L. → QE 的入口。QK 内核 iret 到 ring3 时只给了 rsp，没有 argc/argv */
    .section .text
    .global _start
_start:
    xorl    %ebp, %ebp
    xorl    %edi, %edi
    xorl    %esi, %esi
    call    main
    movl    %eax, %edi
    movl    $2, %eax
    int     $0x80
1:  jmp     1b
