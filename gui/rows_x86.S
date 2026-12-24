/* Hand-written SSE2, ELF x86-64 System V ABI. All XMM registers
 * here are caller-saved. The C entry points handle zero sizes and tails.
 * No data alignment assumptions beyond the C pixel type. */
#if defined(HMH_ASM) && defined(__x86_64__) && defined(__ELF__)
.intel_syntax noprefix
.section .rodata
.p2align 4
.Lrgb: .long 0x00ffffff,0x00ffffff,0x00ffffff,0x00ffffff
.Llow24: .quad 0x0000000000ffffff,0x0000000000ffffff
.Lhigh24: .quad 0x0000ffffff000000,0x0000ffffff000000
.Lone: .short 1,1,1,1,1,1,1,1
.Lscale: .short 257,257,257,257,257,257,257,257
.Lmax: .short 255,255,255,255,255,255,255,255
.Lred: .long 0xf800,0xf800,0xf800,0xf800
.Lgreen: .long 0x7e0,0x7e0,0x7e0,0x7e0
.Lblue: .long 31,31,31,31

.text
.macro begin name
.p2align 4
.globl \name
.hidden \name
.type \name,@function
\name:
.cfi_startproc
.endm
.macro finish name
    ret
.cfi_endproc
.size \name,.-\name
.endm

.macro weights alpha
    pxor xmm7, xmm7
    movd xmm5, \alpha
    pshuflw xmm5, xmm5, 0
    pshufd xmm5, xmm5, 0
    movdqa xmm6, [rip+.Lmax]
    psubw xmm6, xmm5
    movdqa xmm8, [rip+.Lone]
    movdqa xmm9, [rip+.Lscale]
    movdqa xmm10, [rip+.Lrgb]
.endm

/* For 0 <= n <= 255*255, floor(n/255) = high16((n+1)*257).
 * The added 1 is folded into the constant foreground for tint. */
.macro output4
    pmulhuw xmm0, xmm9
    pmulhuw xmm1, xmm9
    packuswb xmm0, xmm1
    pand xmm0, xmm10
    movdqu [rdi], xmm0
    add rdi, 16
.endm

/* dst, pixel count, solid color, alpha */
begin hmh_tint4
    weights ecx
    movd xmm4, edx
    pshufd xmm4, xmm4, 0
    punpcklbw xmm4, xmm7
    pmullw xmm4, xmm5
    paddw xmm4, xmm8
.p2align 4
.Ltint:
    movdqu xmm0, [rdi]
    movdqa xmm1, xmm0
    punpcklbw xmm0, xmm7
    punpckhbw xmm1, xmm7
    pmullw xmm0, xmm6
    pmullw xmm1, xmm6
    paddw xmm0, xmm4
    paddw xmm1, xmm4
    output4
    sub rsi, 4
    jnz .Ltint
    finish hmh_tint4

/* dst, background, foreground, pixel count, alpha */
begin hmh_mix4
    weights r8d
.p2align 4
.Lmix:
    movdqu xmm0, [rsi]
    movdqu xmm2, [rdx]
    movdqa xmm1, xmm0
    movdqa xmm3, xmm2
    punpcklbw xmm0, xmm7
    punpckhbw xmm1, xmm7
    punpcklbw xmm2, xmm7
    punpckhbw xmm3, xmm7
    pmullw xmm0, xmm6
    pmullw xmm1, xmm6
    pmullw xmm2, xmm5
    pmullw xmm3, xmm5
    paddw xmm0, xmm8
    paddw xmm1, xmm8
    paddw xmm0, xmm2
    paddw xmm1, xmm3
    output4
    add rsi, 16
    add rdx, 16
    sub rcx, 4
    jnz .Lmix
    finish hmh_mix4

.macro to565 reg
    movdqa xmm2, \reg
    movdqa xmm3, \reg
    psrld \reg, 8
    psrld xmm2, 5
    psrld xmm3, 3
    pand \reg, xmm4
    pand xmm2, xmm5
    pand xmm3, xmm6
    por \reg, xmm2
    por \reg, xmm3
    /* Sign extend the low word before signed packing. No saturation. */
    pslld \reg, 16
    psrad \reg, 16
.endm
begin hmh_rgb8
    movdqa xmm4, [rip+.Lred]
    movdqa xmm5, [rip+.Lgreen]
    movdqa xmm6, [rip+.Lblue]
.p2align 4
.Lrgbloop:
    movdqu xmm0, [rsi]
    movdqu xmm1, [rsi+16]
    to565 xmm0
    to565 xmm1
    packssdw xmm0, xmm1
    movdqu [rdi], xmm0
    add rsi, 32
    add rdi, 16
    sub rdx, 8
    jnz .Lrgbloop
    finish hmh_rgb8

/* PAVGB rounds up. Subtract the per-byte parity for floor average. */
.macro avgfloor a,b
    movdqa xmm6, \a
    pxor xmm6, \b
    pand xmm6, xmm7
    pavgb \a, \b
    psubb \a, xmm6
.endm
.macro expandrow reg,original,between
    movdqu \original, [\reg]
    movdqu xmm5, [\reg+4]
    movdqa \between, \original
    avgfloor \between, xmm5
.endm
.macro interleave
    movdqa xmm4, xmm0
    punpckldq xmm0, xmm1
    punpckhdq xmm4, xmm1
    movdqu [rdi], xmm0
    movdqu [rdi+16], xmm4
    add rsi, 16
    add rdi, 32
    sub rcx, 8
.endm
begin hmh_expand8
    /* 257 in each word equals 1 in each byte. */
    movdqa xmm7, [rip+.Lscale]
    test rdx, rdx
    jz .Leven
.p2align 4
.Lodd:
    expandrow rsi, xmm0, xmm1
    expandrow rdx, xmm2, xmm3
    avgfloor xmm0, xmm2
    avgfloor xmm1, xmm3
    add rdx, 16
    interleave
    jnz .Lodd
    ret
.p2align 4
.Leven:
    expandrow rsi, xmm0, xmm1
    interleave
    jnz .Leven
    finish hmh_expand8

/* Two independent tap pairs, no overread beyond the adjacent pixel.
 * src0 * 256 + (src1 - src0) * t is always in [0,65280]. Intermediate
 * word arithmetic wraps modulo 65536, which preserves the exact result. */
begin hmh_resample2
    pxor xmm7, xmm7
.p2align 4
.Lresample:
    mov eax, [rdx]
    mov r8d, [rdx+8]
    movdqu xmm2, [rdx]
    movq xmm0, [rsi+rax*4]
    movhps xmm0, [rsi+r8*4]
    pshuflw xmm2, xmm2, 0xaa
    pshufhw xmm2, xmm2, 0xaa
    pshufd xmm1, xmm0, 0xdd
    pshufd xmm0, xmm0, 0x88
    punpcklbw xmm1, xmm7
    punpcklbw xmm0, xmm7
    psubw xmm1, xmm0
    psllw xmm0, 8
    pmullw xmm1, xmm2
    paddw xmm0, xmm1
    psrlw xmm0, 8
    packuswb xmm0, xmm0
    movq [rdi], xmm0
    add rdx, 16
    add rdi, 8
    sub rcx, 2
    jnz .Lresample
    finish hmh_resample2

/* Vertical 8.8 interpolation and (for photos) straight BGRA over RGB.
 * Both stages use d*256+(s-d)*t, which always fits in an unsigned word.
 * The signed intermediate may wrap. The final shift is unsigned. */
.macro lerp16 dst,src,weight
    psubw \src, \dst
    psllw \dst, 8
    pmullw \src, \weight
    paddw \dst, \src
    psrlw \dst, 8
.endm
.macro over2 bg,fg,alpha,tmp
    pshuflw \alpha, \fg, 0xff
    pshufhw \alpha, \alpha, 0xff
    movdqa \tmp, \alpha
    pcmpeqw \tmp, xmm11
    psubw \alpha, \tmp
    lerp16 \bg,\fg,\alpha
.endm
.macro filtered4
    movdqu xmm0, [rsi]
    movdqu xmm2, [rdx]
    movdqa xmm1, xmm0
    movdqa xmm3, xmm2
    punpcklbw xmm0, xmm7
    punpckhbw xmm1, xmm7
    punpcklbw xmm2, xmm7
    punpckhbw xmm3, xmm7
    lerp16 xmm0,xmm2,xmm5
    lerp16 xmm1,xmm3,xmm5
.endm
.macro step4 target
    pand xmm0, xmm10
    movdqu [rdi], xmm0
    add rdi, 16
    add rsi, 16
    add rdx, 16
    sub rcx, 4
    jnz \target
.endm

/* dst, top, bottom, pixel count, vertical weight, composite alpha */
begin hmh_present4
    pxor xmm7, xmm7
    movdqa xmm10, [rip+.Lrgb]
    movd xmm5, r8d
    pshuflw xmm5, xmm5, 0
    pshufd xmm5, xmm5, 0
    test r9d, r9d
    jnz .Lphotos
    test r8d, r8d
    jz .Lopaque
.p2align 4
.Lvideo:
    filtered4
    packuswb xmm0, xmm1
    step4 .Lvideo
    ret
.p2align 4
.Lopaque:
    movdqu xmm0, [rsi]
    step4 .Lopaque
    ret
.Lphotos:
    movdqa xmm11, [rip+.Lmax]
.p2align 4
.Lphoto:
    filtered4
    movdqu xmm2, [rdi]
    movdqa xmm3, xmm2
    punpcklbw xmm2, xmm7
    punpckhbw xmm3, xmm7
    over2 xmm2,xmm0,xmm4,xmm6
    over2 xmm3,xmm1,xmm8,xmm9
    packuswb xmm2, xmm3
    movdqa xmm0, xmm2
    step4 .Lphoto
    finish hmh_present4

/* Pack four XRGB pixels into the low 12 bytes without SSSE3 pshufb.
 * Two groups produce exactly 24 bytes. Never touch the following row. */
.macro triple dst,src
    movdqa \src,\dst
    pand \dst,xmm6
    psrlq \src,8
    pand \src,xmm7
    por \dst,\src
    movdqa \src,\dst
    psrldq \src,8
    movq \dst,\dst
    pslldq \src,6
    por \dst,\src
.endm
begin hmh_bgr8
    movdqa xmm6,[rip+.Llow24]
    movdqa xmm7,[rip+.Lhigh24]
.p2align 4
.Lbgr:
    movdqu xmm0,[rsi]
    movdqu xmm2,[rsi+16]
    triple xmm0,xmm1
    triple xmm2,xmm3
    movdqa xmm3,xmm2
    pslldq xmm3,12
    por xmm0,xmm3
    psrldq xmm2,4
    movdqu [rdi],xmm0
    movq [rdi+16],xmm2
    add rdi,24
    add rsi,32
    sub rdx,8
    jnz .Lbgr
    finish hmh_bgr8

/* Blend a solid RGB color over a row of pixels using independent glyph
 * coverage values. Exact channel rounding matches tint and crossfade.
 * SysV inputs: RGB destination, coverage, pixel count, packed ink. */
begin hmh_glyph4
    pxor xmm7,xmm7
    movd xmm4,ecx
    pshufd xmm4,xmm4,0
    punpcklbw xmm4,xmm7
    movdqa xmm6,[rip+.Lmax]
    movdqa xmm8,[rip+.Lone]
    movdqa xmm9,[rip+.Lscale]
    movdqa xmm10,[rip+.Lrgb]
.p2align 4
.Lglyph:
    movd xmm2,[rsi]
    punpcklbw xmm2,xmm2
    punpcklwd xmm2,xmm2
    movdqa xmm3,xmm2
    punpcklbw xmm2,xmm7
    punpckhbw xmm3,xmm7
    movdqu xmm0,[rdi]
    movdqa xmm1,xmm0
    punpcklbw xmm0,xmm7
    punpckhbw xmm1,xmm7
    movdqa xmm11,xmm4
    movdqa xmm12,xmm4
    psubw xmm11,xmm0
    psubw xmm12,xmm1
    pmullw xmm0,xmm6
    pmullw xmm1,xmm6
    pmullw xmm11,xmm2
    pmullw xmm12,xmm3
    paddw xmm0,xmm8
    paddw xmm1,xmm8
    paddw xmm0,xmm11
    paddw xmm1,xmm12
    output4
    add rsi,4
    sub rdx,4
    jnz .Lglyph
    finish hmh_glyph4


/* 8 luma / 4 chroma pairs per iteration. PMADDWD converts the four
 * signed Cb,Cr pairs to one 32-bit offset per pair for each channel.
 * Duplicate those offsets to match Y before rounding and saturation. */
.section .rodata
.p2align 4
.Ly_offset: .short 16,16,16,16,16,16,16,16
.Lc_offset: .short 128,128,128,128,128,128,128,128
.Lluma:     .short 9539,4096,9539,4096,9539,4096,9539,4096
.L601:
    .short 16525,0,16525,0,16525,0,16525,0
    .short -3209,-6660,-3209,-6660,-3209,-6660,-3209,-6660
    .short 0,13075,0,13075,0,13075,0,13075
.L709:
    .short 17305,0,17305,0,17305,0,17305,0
    .short -1747,-4366,-1747,-4366,-1747,-4366,-1747,-4366
    .short 0,14686,0,14686,0,14686,0,14686

.text
.macro yuv_channel dst,k
    movdqa \dst,xmm2
    pmaddwd \dst,\k
    pshufd xmm6,\dst,0xfa
    pshufd \dst,\dst,0x50
    paddd \dst,xmm0
    paddd xmm6,xmm1
    psrad \dst,13
    psrad xmm6,13
    packssdw \dst,xmm6
    packuswb \dst,xmm7
.endm
begin hmh_yuv8
    lea rax,[rip+.L601]
    lea r10,[rip+.L709]
    test r9d,r9d
    cmovne rax,r10
    pxor xmm7,xmm7
    movdqa xmm8,[rip+.Lone]
    movdqa xmm9,[rip+.Ly_offset]
    movdqa xmm10,[rip+.Lc_offset]
    movdqa xmm11,[rip+.Lluma]
    movdqa xmm12,[rax]
    movdqa xmm13,[rax+16]
    movdqa xmm14,[rax+32]
.p2align 4
.Lyuv8:
    movq xmm0,[rsi]
    movd xmm2,[rdx]
    movd xmm3,[rcx]
    punpcklbw xmm0,xmm7
    punpcklbw xmm2,xmm3
    psubw xmm0,xmm9
    punpcklbw xmm2,xmm7
    movdqa xmm1,xmm0
    psubw xmm2,xmm10
    punpcklwd xmm0,xmm8
    punpckhwd xmm1,xmm8
    pmaddwd xmm0,xmm11
    pmaddwd xmm1,xmm11
    yuv_channel xmm3,xmm12
    yuv_channel xmm4,xmm13
    yuv_channel xmm5,xmm14
    punpcklbw xmm3,xmm4
    punpcklbw xmm5,xmm7
    movdqa xmm4,xmm3
    punpcklwd xmm3,xmm5
    punpckhwd xmm4,xmm5
    movdqu [rdi],xmm3
    movdqu [rdi+16],xmm4
    add rdi,32
    add rsi,8
    add rdx,4
    add rcx,4
    sub r8,8
    jnz .Lyuv8
    finish hmh_yuv8

/* Double a nearest-neighbor scanline for a 2:1 native display. Input
 * and output are distinct. The caller handles up to three tail pixels. */
begin hmh_double4
.Ldouble:
    movdqu xmm0,[rsi]
    movdqa xmm1,xmm0
    punpckldq xmm0,xmm0
    punpckhdq xmm1,xmm1
    movdqu [rdi],xmm0
    movdqu [rdi+16],xmm1
    add rsi,16
    add rdi,32
    sub rdx,4
    jnz .Ldouble
    finish hmh_double4

/* A four-pixel CSS linear-gradient span. Q20 positions keep precision
 * across wide or clipped panels. Expand each clamped weight to B,G,R,X.
 * 256*a + (b-a)*t is always in [0,65280], so word arithmetic is exact. */
begin hmh_ramp4
    pxor xmm7,xmm7
    movd xmm4,edx
    movd xmm5,ecx
    pshufd xmm4,xmm4,0
    pshufd xmm5,xmm5,0
    punpcklbw xmm4,xmm7
    punpcklbw xmm5,xmm7
    psubw xmm5,xmm4
    psllw xmm4,8
    movdqa xmm8,[rip+.Lone]
    psllw xmm8,8
    movdqa xmm9,[rip+.Lrgb]
    movd xmm2,r8d
    lea eax,[r8+r9]
    movd xmm0,eax
    punpckldq xmm2,xmm0
    movd xmm3,r9d
    pshufd xmm3,xmm3,0
    pshufd xmm2,xmm2,0x44
    pslld xmm3,1
    movdqa xmm1,xmm2
    paddd xmm1,xmm3
    punpcklqdq xmm2,xmm1
    pslld xmm3,1
.p2align 4
.Lramp:
    movdqa xmm0,xmm2
    paddd xmm2,xmm3
    psrad xmm0,12
    packssdw xmm0,xmm0
    pmaxsw xmm0,xmm7
    pminsw xmm0,xmm8
    punpcklwd xmm0,xmm0
    movdqa xmm1,xmm0
    punpckldq xmm0,xmm0
    punpckhdq xmm1,xmm1
    pmullw xmm0,xmm5
    pmullw xmm1,xmm5
    paddw xmm0,xmm4
    paddw xmm1,xmm4
    psrlw xmm0,8
    psrlw xmm1,8
    packuswb xmm0,xmm1
    pand xmm0,xmm9
    movdqu [rdi],xmm0
    add rdi,16
    sub rsi,4
    jnz .Lramp
    finish hmh_ramp4

.att_syntax prefix
#endif
#if defined(__ELF__)
.section .note.GNU-stack,"",@progbits
#endif
