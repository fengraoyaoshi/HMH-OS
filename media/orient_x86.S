/* SSE2 transpose of an 8x8 byte tile. Signed source and destination pitch
 * select all four transposed display orientations. Reads and writes exactly
 * eight bytes per row, including short chroma rows at the frame edge. */
#if defined(HMH_ASM) && defined(__x86_64__) && defined(__ELF__)
.intel_syntax noprefix
.text
.p2align 4
.globl hmh_transpose8
.hidden hmh_transpose8
.type hmh_transpose8,@function
hmh_transpose8:
.cfi_startproc
    movq xmm0, [rdx]
    movq xmm1, [rdx+rcx]
    lea rdx, [rdx+rcx*2]
    movq xmm2, [rdx]
    movq xmm3, [rdx+rcx]
    lea rdx, [rdx+rcx*2]
    movq xmm4, [rdx]
    movq xmm5, [rdx+rcx]
    lea rdx, [rdx+rcx*2]
    movq xmm6, [rdx]
    movq xmm7, [rdx+rcx]
    punpcklbw xmm0, xmm1
    punpcklbw xmm2, xmm3
    punpcklbw xmm4, xmm5
    punpcklbw xmm6, xmm7
    movdqa xmm1, xmm0
    movdqa xmm5, xmm4
    punpcklwd xmm0, xmm2
    punpckhwd xmm1, xmm2
    punpcklwd xmm4, xmm6
    punpckhwd xmm5, xmm6
    movdqa xmm2, xmm0
    movdqa xmm3, xmm1
    punpckldq xmm0, xmm4
    punpckhdq xmm2, xmm4
    punpckldq xmm1, xmm5
    punpckhdq xmm3, xmm5
    movq [rdi], xmm0
    movhps [rdi+rsi], xmm0
    lea rdi, [rdi+rsi*2]
    movq [rdi], xmm2
    movhps [rdi+rsi], xmm2
    lea rdi, [rdi+rsi*2]
    movq [rdi], xmm1
    movhps [rdi+rsi], xmm1
    lea rdi, [rdi+rsi*2]
    movq [rdi], xmm3
    movhps [rdi+rsi], xmm3
    ret
.cfi_endproc
.size hmh_transpose8,.-hmh_transpose8
.section .note.GNU-stack,"",@progbits
#endif
