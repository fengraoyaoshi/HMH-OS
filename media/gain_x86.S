/* SysV x86-64: rdi=PCM, rsi=count (multiple of 8), edx=percent, ecx=Q16.
 * No floating point or assumptions about MXCSR rounding. The unsigned
 * reciprocal underestimates by at most one sample unit. Subtract q*100
 * from the low product to recover a remainder < 150, then correct q.
 * Accumulate peak minus one, so all values fit a signed word. */
#if defined(HMH_ASM) && defined(__x86_64__) && defined(__ELF__)
.intel_syntax noprefix
.text
.p2align 4
.globl hmh_gain8
.hidden hmh_gain8
.type hmh_gain8,@function
hmh_gain8:
.cfi_startproc
    movd xmm4, edx
    pshuflw xmm4, xmm4, 0
    pshufd xmm4, xmm4, 0
    movd xmm5, ecx
    pshuflw xmm5, xmm5, 0
    pshufd xmm5, xmm5, 0
    mov eax, 100
    movd xmm6, eax
    pshuflw xmm6, xmm6, 0
    pshufd xmm6, xmm6, 0
    pcmpeqw xmm7, xmm7
    movdqa xmm8, xmm6
    paddw xmm8, xmm7
    movdqa xmm9, xmm7
.p2align 4
.Lgain:
    movdqu xmm0, [rdi]
    movdqa xmm1, xmm0
    psraw xmm1, 15
    pxor xmm0, xmm1
    psubw xmm0, xmm1
    movdqa xmm2, xmm0
    pmulhuw xmm2, xmm5
    pmullw xmm0, xmm4
    movdqa xmm3, xmm2
    pmullw xmm3, xmm6
    psubw xmm0, xmm3
    pcmpgtw xmm0, xmm8
    psubw xmm2, xmm0
    movdqa xmm0, xmm2
    paddw xmm0, xmm7
    pmaxsw xmm9, xmm0
    pxor xmm2, xmm1
    psubw xmm2, xmm1
    movdqu [rdi], xmm2
    add rdi, 16
    sub rsi, 8
    jnz .Lgain
    pshufd xmm0, xmm9, 0x4e
    pmaxsw xmm9, xmm0
    pshufd xmm0, xmm9, 0xb1
    pmaxsw xmm9, xmm0
    pshuflw xmm0, xmm9, 0xb1
    pmaxsw xmm9, xmm0
    pextrw eax, xmm9, 0
    movsx eax, ax
    add eax, 1
    ret
.cfi_endproc
.size hmh_gain8,.-hmh_gain8
.att_syntax prefix
#endif
#if defined(__ELF__)
.section .note.GNU-stack,"",@progbits
#endif
