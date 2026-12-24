/* SysV AMD64. Cross-correlation of two S16 windows. n is a positive
 * multiple of eight. Shift first so the pair of extreme negative samples
 * cannot overflow PMADDWD. Sign extend each pair before accumulating. */
.text
.p2align 4
.globl hmh_corr8
.hidden hmh_corr8
.type hmh_corr8,@function
hmh_corr8:
    pxor        %xmm4,%xmm4
    pxor        %xmm5,%xmm5
.p2align 4
1:
    movdqu      (%rdi),%xmm0
    movdqu      (%rsi),%xmm1
    psraw       $1,%xmm0
    psraw       $1,%xmm1
    pmaddwd     %xmm1,%xmm0
    movdqa      %xmm0,%xmm2
    psrad       $31,%xmm2
    movdqa      %xmm0,%xmm3
    punpckldq   %xmm2,%xmm0
    punpckhdq   %xmm2,%xmm3
    paddq       %xmm0,%xmm4
    paddq       %xmm3,%xmm5
    add         $16,%rdi
    add         $16,%rsi
    sub         $8,%rdx
    jne         1b
    paddq       %xmm5,%xmm4
    movdqa      %xmm4,%xmm0
    psrldq      $8,%xmm0
    paddq       %xmm4,%xmm0
    movq        %xmm0,%rax
    ret
.size hmh_corr8, .-hmh_corr8
.section .note.GNU-stack,"",@progbits
