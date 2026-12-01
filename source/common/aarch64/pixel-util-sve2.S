/*****************************************************************************
 * Copyright (C) 2022-2023 MulticoreWare, Inc
 *
 * Authors: David Chen <david.chen@myais.com.cn>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02111, USA.
 *
 * This program is also available under a commercial proprietary license.
 * For more information, contact us at license @ x265.com.
 *****************************************************************************/

#include "asm-sve.S"

.arch armv8-a+sve2

#ifdef __APPLE__
.section __RODATA,__rodata
#else
.section .rodata
#endif

.align 4

.text

function PFX(getResidual16_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    bgt             .vl_gt_16_getResidual16
    lsl             x4, x3, #1
.rept 8
    ld1             {v0.16b}, [x0], x3
    ld1             {v1.16b}, [x1], x3
    ld1             {v2.16b}, [x0], x3
    ld1             {v3.16b}, [x1], x3
    usubl           v4.8h, v0.8b, v1.8b
    usubl2          v5.8h, v0.16b, v1.16b
    usubl           v6.8h, v2.8b, v3.8b
    usubl2          v7.8h, v2.16b, v3.16b
    st1             {v4.8h-v5.8h}, [x2], x4
    st1             {v6.8h-v7.8h}, [x2], x4
.endr
    ret
.vl_gt_16_getResidual16:
    ptrue           p0.h, vl16
.rept 16
    ld1b            {z0.h}, p0/z, [x0]
    ld1b            {z2.h}, p0/z, [x1]
    add             x0, x0, x3
    add             x1, x1, x3
    sub             z4.h, z0.h, z2.h
    st1h            {z4.h}, p0, [x2]
    add             x2, x2, x3, lsl #1
.endr
    ret
endfunc

function PFX(getResidual32_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    bgt             .vl_gt_16_getResidual32
    lsl             x4, x3, #1
    mov             w12, #4
.Loop_residual_32:
    sub             w12, w12, #1
.rept 4
    ld1             {v0.16b-v1.16b}, [x0], x3
    ld1             {v2.16b-v3.16b}, [x1], x3
    ld1             {v4.16b-v5.16b}, [x0], x3
    ld1             {v6.16b-v7.16b}, [x1], x3
    usubl           v16.8h, v0.8b, v2.8b
    usubl2          v17.8h, v0.16b, v2.16b
    usubl           v18.8h, v1.8b, v3.8b
    usubl2          v19.8h, v1.16b, v3.16b
    usubl           v20.8h, v4.8b, v6.8b
    usubl2          v21.8h, v4.16b, v6.16b
    usubl           v22.8h, v5.8b, v7.8b
    usubl2          v23.8h, v5.16b, v7.16b
    st1             {v16.8h-v19.8h}, [x2], x4
    st1             {v20.8h-v23.8h}, [x2], x4
.endr
    cbnz            w12, .Loop_residual_32
    ret
.vl_gt_16_getResidual32:
    cmp             x9, #48
    bgt             .vl_gt_48_getResidual32
    ptrue           p0.b, vl32
.rept 32
    ld1b            {z0.b}, p0/z, [x0]
    ld1b            {z2.b}, p0/z, [x1]
    add             x0, x0, x3
    add             x1, x1, x3
    usublb          z4.h, z0.b, z2.b
    usublt          z5.h, z0.b, z2.b
    st2h            {z4.h, z5.h}, p0, [x2]
    add             x2, x2, x3, lsl #1
.endr
    ret
.vl_gt_48_getResidual32:
    ptrue           p0.h, vl32
.rept 32
    ld1b            {z0.h}, p0/z, [x0]
    ld1b            {z4.h}, p0/z, [x1]
    add             x0, x0, x3
    add             x1, x1, x3
    sub             z16.h, z0.h, z4.h
    st1h            {z16.h}, p0, [x2]
    add             x2, x2, x3, lsl #1
.endr
    ret
endfunc

function PFX(pixel_sub_ps_32x32_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    bgt             .vl_gt_16_pixel_sub_ps_32x32
    lsl             x1, x1, #1
    mov             w12, #4
.Loop_sub_ps_32_sve2:
    sub             w12, w12, #1
.rept 4
    ld1             {v0.16b-v1.16b}, [x2], x4
    ld1             {v2.16b-v3.16b}, [x3], x5
    ld1             {v4.16b-v5.16b}, [x2], x4
    ld1             {v6.16b-v7.16b}, [x3], x5
    usubl           v16.8h, v0.8b, v2.8b
    usubl2          v17.8h, v0.16b, v2.16b
    usubl           v18.8h, v1.8b, v3.8b
    usubl2          v19.8h, v1.16b, v3.16b
    usubl           v20.8h, v4.8b, v6.8b
    usubl2          v21.8h, v4.16b, v6.16b
    usubl           v22.8h, v5.8b, v7.8b
    usubl2          v23.8h, v5.16b, v7.16b
    st1             {v16.8h-v19.8h}, [x0], x1
    st1             {v20.8h-v23.8h}, [x0], x1
.endr
    cbnz            w12, .Loop_sub_ps_32_sve2
    ret
.vl_gt_16_pixel_sub_ps_32x32:
    cmp             x9, #48
    bgt             .vl_gt_48_pixel_sub_ps_32x32
    ptrue           p0.b, vl32
    mov             w12, #8
.vl_gt_16_loop_sub_ps_32_sve2:
    sub             w12, w12, #1
.rept 4
    ld1b            {z0.b}, p0/z, [x2]
    ld1b            {z2.b}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    usublb          z16.h, z0.b, z2.b
    usublt          z17.h, z0.b, z2.b
    st2h            {z16.h, z17.h}, p0, [x0]
    add             x0, x0, x1, lsl #1
.endr
    cbnz            w12, .vl_gt_16_loop_sub_ps_32_sve2
    ret
.vl_gt_48_pixel_sub_ps_32x32:
    ptrue           p0.h, vl32
    mov             w12, #8
.vl_gt_48_loop_sub_ps_32_sve2:
    sub             w12, w12, #1
.rept 4
    ld1b            {z0.h}, p0/z, [x2]
    ld1b            {z4.h}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    sub             z16.h, z0.h, z4.h
    st1h            {z16.h}, p0, [x0]
    add             x0, x0, x1, lsl #1
.endr
    cbnz            w12, .vl_gt_48_loop_sub_ps_32_sve2
    ret
endfunc

function PFX(pixel_sub_ps_64x64_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    bgt             .vl_gt_16_pixel_sub_ps_64x64
    lsl             x1, x1, #1
    sub             x1, x1, #64
    mov             w12, #16
.Loop_sub_ps_64_sve2:
    sub             w12, w12, #1
.rept 4
    ld1             {v0.16b-v3.16b}, [x2], x4
    ld1             {v4.16b-v7.16b}, [x3], x5
    usubl           v16.8h, v0.8b, v4.8b
    usubl2          v17.8h, v0.16b, v4.16b
    usubl           v18.8h, v1.8b, v5.8b
    usubl2          v19.8h, v1.16b, v5.16b
    usubl           v20.8h, v2.8b, v6.8b
    usubl2          v21.8h, v2.16b, v6.16b
    usubl           v22.8h, v3.8b, v7.8b
    usubl2          v23.8h, v3.16b, v7.16b
    st1             {v16.8h-v19.8h}, [x0], #64
    st1             {v20.8h-v23.8h}, [x0], x1
.endr
    cbnz            w12, .Loop_sub_ps_64_sve2
    ret
.vl_gt_16_pixel_sub_ps_64x64:
    rdvl            x9, #1
    cmp             x9, #32
    bgt             .vl_gt_48_pixel_sub_ps_64x64
    ptrue           p0.b, vl32
    mov             w12, #16
.vl_gt_16_loop_sub_ps_64_sve2:
    sub             w12, w12, #1
.rept 4
    ld1b            {z0.b}, p0/z, [x2]
    ld1b            {z1.b}, p0/z, [x2, #1, mul vl]
    ld1b            {z4.b}, p0/z, [x3]
    ld1b            {z5.b}, p0/z, [x3, #1, mul vl]
    add             x2, x2, x4
    add             x3, x3, x5
    usublb          z16.h, z0.b, z4.b
    usublt          z17.h, z0.b, z4.b
    usublb          z18.h, z1.b, z5.b
    usublt          z19.h, z1.b, z5.b
    st2h            {z16.h, z17.h}, p0, [x0]
    st2h            {z18.h, z19.h}, p0, [x0, #2, mul vl]
    add             x0, x0, x1, lsl #1
.endr
    cbnz            w12, .vl_gt_16_loop_sub_ps_64_sve2
    ret
.vl_gt_48_pixel_sub_ps_64x64:
    cmp             x9, #112
    bgt             .vl_gt_112_pixel_sub_ps_64x64
    ptrue           p0.b, vl64
    mov             w12, #16
.vl_gt_48_loop_sub_ps_64_sve2:
    sub             w12, w12, #1
.rept 4
    ld1b            {z0.b}, p0/z, [x2]
    ld1b            {z4.b}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    usublb          z16.h, z0.b, z4.b
    usublt          z17.h, z0.b, z4.b
    st2h            {z16.h, z17.h}, p0, [x0]
    add             x0, x0, x1, lsl #1
.endr
    cbnz            w12, .vl_gt_48_loop_sub_ps_64_sve2
    ret
.vl_gt_112_pixel_sub_ps_64x64:
    ptrue           p0.h, vl64
    mov             w12, #16
.vl_gt_112_loop_sub_ps_64_sve2:
    sub             w12, w12, #1
.rept 4
    ld1b            {z0.h}, p0/z, [x2]
    ld1b            {z4.h}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    sub             z16.h, z0.h, z4.h
    st1h            {z16.h}, p0, [x0]
    add             x0, x0, x1, lsl #1
.endr
    cbnz            w12, .vl_gt_112_loop_sub_ps_64_sve2
    ret
endfunc

function PFX(pixel_sub_ps_32x64_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    bgt             .vl_gt_16_pixel_sub_ps_32x64
    lsl             x1, x1, #1
    mov             w12, #8
.Loop_sub_ps_32x64_sve2:
    sub             w12, w12, #1
.rept 4
    ld1             {v0.16b-v1.16b}, [x2], x4
    ld1             {v2.16b-v3.16b}, [x3], x5
    ld1             {v4.16b-v5.16b}, [x2], x4
    ld1             {v6.16b-v7.16b}, [x3], x5
    usubl           v16.8h, v0.8b, v2.8b
    usubl2          v17.8h, v0.16b, v2.16b
    usubl           v18.8h, v1.8b, v3.8b
    usubl2          v19.8h, v1.16b, v3.16b
    usubl           v20.8h, v4.8b, v6.8b
    usubl2          v21.8h, v4.16b, v6.16b
    usubl           v22.8h, v5.8b, v7.8b
    usubl2          v23.8h, v5.16b, v7.16b
    st1             {v16.8h-v19.8h}, [x0], x1
    st1             {v20.8h-v23.8h}, [x0], x1
.endr
    cbnz            w12, .Loop_sub_ps_32x64_sve2
    ret
.vl_gt_16_pixel_sub_ps_32x64:
    cmp             x9, #48
    bgt             .vl_gt_48_pixel_sub_ps_32x64
    ptrue           p0.b, vl32
    mov             w12, #8
.vl_gt_16_loop_sub_ps_32x64_sve2:
    sub             w12, w12, #1
.rept 8
    ld1b            {z0.b}, p0/z, [x2]
    ld1b            {z2.b}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    usublb          z16.h, z0.b, z2.b
    usublt          z17.h, z0.b, z2.b
    st2h            {z16.h, z17.h}, p0, [x0]
    add             x0, x0, x1, lsl #1
.endr
    cbnz            w12, .vl_gt_16_loop_sub_ps_32x64_sve2
    ret
.vl_gt_48_pixel_sub_ps_32x64:
    ptrue           p0.h, vl32
    mov             w12, #8
.vl_gt_48_loop_sub_ps_32x64_sve2:
    sub             w12, w12, #1
.rept 8
    ld1b            {z0.h}, p0/z, [x2]
    ld1b            {z4.h}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    sub             z16.h, z0.h, z4.h
    st1h            {z16.h}, p0, [x0]
    add             x0, x0, x1, lsl #1
.endr
    cbnz            w12, .vl_gt_48_loop_sub_ps_32x64_sve2
    ret
endfunc

// void scale1D_128to64(pixel *dst, const pixel *src)
function PFX(scale1D_128to64_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    bgt             .vl_gt_16_scale1D_128to64
    ptrue           p0.b, vl16
.rept 2
    ld2b            {z0.b, z1.b}, p0/z, [x1]
    ld2b            {z2.b, z3.b}, p0/z, [x1, #2, mul vl]
    ld2b            {z4.b, z5.b}, p0/z, [x1, #4, mul vl]
    ld2b            {z6.b, z7.b}, p0/z, [x1, #6, mul vl]
    add             x1, x1, #128
    urhadd          z0.b, p0/m, z0.b, z1.b
    urhadd          z2.b, p0/m, z2.b, z3.b
    urhadd          z4.b, p0/m, z4.b, z5.b
    urhadd          z6.b, p0/m, z6.b, z7.b
    st1b            {z0.b}, p0, [x0]
    st1b            {z2.b}, p0, [x0, #1, mul vl]
    st1b            {z4.b}, p0, [x0, #2, mul vl]
    st1b            {z6.b}, p0, [x0, #3, mul vl]
    add             x0, x0, #64
.endr
    ret
.vl_gt_16_scale1D_128to64:
    cmp             x9, #48
    bgt             .vl_gt_48_scale1D_128to64
    ptrue           p0.b, vl32
.rept 2
    ld2b            {z0.b, z1.b}, p0/z, [x1]
    ld2b            {z2.b, z3.b}, p0/z, [x1, #2, mul vl]
    add             x1, x1, #128
    urhadd          z0.b, p0/m, z0.b, z1.b
    urhadd          z2.b, p0/m, z2.b, z3.b
    st1b            {z0.b}, p0, [x0]
    st1b            {z2.b}, p0, [x0, #1, mul vl]
    add             x0, x0, #64
.endr
    ret
.vl_gt_48_scale1D_128to64:
    ptrue           p0.b, vl64
.rept 2
    ld2b            {z0.b, z1.b}, p0/z, [x1]
    add             x1, x1, #128
    urhadd          z0.b, p0/m, z0.b, z1.b
    st1b            {z0.b}, p0, [x0]
    add             x0, x0, #64
.endr
    ret
endfunc

// void dequant_normal_c(const int16_t* quantCoef, int16_t* coef, int num, int scale, int shift)
function PFX(dequant_normal_sve2)
//  X265_CHECK(num >= 4 * 4, "dequant num %d too small\n", num);
//  X265_CHECK(num <= 32 * 32, "dequant num %d too large\n", num);
//  X265_CHECK((num % 16) == 0, "dequant num %d not multiple of 16\n", num);
#if HIGH_BIT_DEPTH
    cmp             w3, #32768
    blt             .dqn_skip
    lsr             w3, w3, #(BIT_DEPTH - 8)
    sub             w4, w4, #(BIT_DEPTH - 8)
.dqn_skip:
#endif
    neg             w4, w4
    mov             z0.h, w3
    mov             z1.s, w4
    rdvl            x9, #1
    cmp             x9, #16
    bgt             .vl_gt_16_dequant_normal_sve2
.dqn_loop1_sve2:
    ld1             {v2.8h, v3.8h}, [x0], #32
    smull           v16.4s, v2.4h, v0.4h
    smull2          v17.4s, v2.8h, v0.8h
    smull           v18.4s, v3.4h, v0.4h
    smull2          v19.4s, v3.8h, v0.8h

    srshl           v16.4s, v16.4s, v1.4s
    srshl           v17.4s, v17.4s, v1.4s
    srshl           v18.4s, v18.4s, v1.4s
    srshl           v19.4s, v19.4s, v1.4s

    sqxtn           v2.4h, v16.4s
    sqxtn2          v2.8h, v17.4s
    sqxtn           v3.4h, v18.4s
    sqxtn2          v3.8h, v19.4s

    sub             w2, w2, #16
    st1             {v2.8h, v3.8h}, [x1], #32
    cbnz            w2, .dqn_loop1_sve2
    ret
.vl_gt_16_dequant_normal_sve2:
    ptrue           p0.h, vl16
.gt_16_dqn_loop1_sve2:
    ld1h            {z2.h}, p0/z, [x0]
    add             x0, x0, #32
    smullb          z16.s, z2.h, z0.h
    smullt          z17.s, z2.h, z0.h

    srshl           z16.s, p0/m, z16.s, z1.s
    srshl           z17.s, p0/m, z17.s, z1.s

    sqxtnb          z2.h, z16.s
    sqxtnt          z2.h, z17.s

    sub             w2, w2, #16
    st1h            {z2.h}, p0, [x1]
    add             x1, x1, #32
    cbnz            w2, .gt_16_dqn_loop1_sve2
    ret

endfunc

// void ssim_4x4x2_core(const pixel* pix1, intptr_t stride1, const pixel* pix2, intptr_t stride2, int sums[2][4])
function PFX(dequant_scaling_sve2)
    add             x5, x5, #4
    lsr             x3, x3, #4
    cmp             x5, x4
    ble             .dequant_scaling_sve2_ls

    mov             x12, #1
    sub             x6, x5, x4
    sub             x7, x6, #1
    lsl             x7, x12, x7
    dup             v4.4s, w7
    sub             x8, x4, x5
    dup             v5.4s, w8

.dequant_scaling_sve2_rs_loop:
    ld1             {v16.8h, v17.8h}, [x0], #32
    ld1             {v0.4s, v1.4s, v2.4s, v3.4s}, [x1], #64
    sub             x3, x3, #1

    sxtl            v18.4s, v16.4h
    sxtl2           v19.4s, v16.8h
    sxtl            v20.4s, v17.4h
    sxtl2           v21.4s, v17.8h

    mul             v18.4s, v18.4s, v0.4s
    mul             v19.4s, v19.4s, v1.4s
    mul             v20.4s, v20.4s, v2.4s
    mul             v21.4s, v21.4s, v3.4s

    add             v18.4s, v18.4s, v4.4s
    add             v19.4s, v19.4s, v4.4s
    add             v20.4s, v20.4s, v4.4s
    add             v21.4s, v21.4s, v4.4s

    sshl            v18.4s, v18.4s, v5.4s
    sshl            v19.4s, v19.4s, v5.4s
    sshl            v20.4s, v20.4s, v5.4s
    sshl            v21.4s, v21.4s, v5.4s

    sqxtn           v16.4h, v18.4s
    sqxtn2          v16.8h, v19.4s
    sqxtn           v17.4h, v20.4s
    sqxtn2          v17.8h, v21.4s

    st1             {v16.8h, v17.8h}, [x2], #32
    cbnz            x3, .dequant_scaling_sve2_rs_loop
    ret

.dequant_scaling_sve2_ls:
    sub             x6, x4, x5
    cbz             x6, .dequant_scaling_sve2_ls0
    dup             v4.8h, w6

.dequant_scaling_sve2_ls_loop:
    ld1             {v16.8h, v17.8h}, [x0], #32
    ld1             {v0.4s, v1.4s, v2.4s, v3.4s}, [x1], #64
    sub             x3, x3, #1

    sxtl            v18.4s, v16.4h
    sxtl2           v19.4s, v16.8h
    sxtl            v20.4s, v17.4h
    sxtl2           v21.4s, v17.8h

    mul             v18.4s, v18.4s, v0.4s
    mul             v19.4s, v19.4s, v1.4s
    mul             v20.4s, v20.4s, v2.4s
    mul             v21.4s, v21.4s, v3.4s

    sqxtn           v16.4h, v18.4s
    sqxtn2          v16.8h, v19.4s
    sqxtn           v17.4h, v20.4s
    sqxtn2          v17.8h, v21.4s

    sqshl           v16.8h, v16.8h, v4.8h
    sqshl           v17.8h, v17.8h, v4.8h

    st1             {v16.8h, v17.8h}, [x2], #32
    cbnz            x3, .dequant_scaling_sve2_ls_loop
    ret

.dequant_scaling_sve2_ls0:
.dequant_scaling_sve2_ls0_loop:
    ld1             {v16.8h, v17.8h}, [x0], #32
    ld1             {v0.4s, v1.4s, v2.4s, v3.4s}, [x1], #64
    sub             x3, x3, #1

    sxtl            v18.4s, v16.4h
    sxtl2           v19.4s, v16.8h
    sxtl            v20.4s, v17.4h
    sxtl2           v21.4s, v17.8h

    mul             v18.4s, v18.4s, v0.4s
    mul             v19.4s, v19.4s, v1.4s
    mul             v20.4s, v20.4s, v2.4s
    mul             v21.4s, v21.4s, v3.4s

    sqxtn           v16.4h, v18.4s
    sqxtn2          v16.8h, v19.4s
    sqxtn           v17.4h, v20.4s
    sqxtn2          v17.8h, v21.4s

    st1             {v16.8h, v17.8h}, [x2], #32
    cbnz            x3, .dequant_scaling_sve2_ls0_loop
    ret
endfunc

function PFX(quant_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    b.ne            .quant_sve2_compatible
    cmp             w4, #16
    b.ge            .quant_sve2_fast
.quant_sve2_compatible:
    mov             w10, #0
    lsr             w6, w6, #2
    cbz             w6, .quant_sve2_done
    neg             w9, w4
    dup             v16.4s, w9
    add             w9, w9, #8
    dup             v17.4s, w9
    dup             v18.4s, w5
    mov             w9, #1
    lsl             w9, w9, w4
    dup             v19.4s, w9
.Loop_quant_sve2:
    ldr             d0, [x0], #8
    ldr             q1, [x1], #16
    sshll           v2.4s, v0.4h, #0
    abs             v3.4s, v2.4s
    mul             v3.4s, v3.4s, v1.4s
    add             v4.4s, v3.4s, v18.4s
    sshl            v4.4s, v4.4s, v16.4s
    cmeq            v5.4s, v4.4s, #0
    mvn             v5.16b, v5.16b
    ushr            v5.4s, v5.4s, #31
    addv            s5, v5.4s
    fmov            w11, s5
    add             w10, w10, w11
    mls             v3.4s, v4.4s, v19.4s
    sshl            v3.4s, v3.4s, v17.4s
    str             q3, [x2], #16
    sshr            v2.4s, v2.4s, #31
    eor             v4.16b, v4.16b, v2.16b
    sub             v4.4s, v4.4s, v2.4s
    sqxtn           v4.4h, v4.4s
    str             d4, [x3], #8
    subs            w6, w6, #1
    b.ne            .Loop_quant_sve2
.quant_sve2_done:
    mov             w0, w10
    ret

.quant_sve2_fast:
    cmp             x9, #16
    mov             w9, #1
    lsl             w9, w9, w4
    mov             z0.s, w9
    neg             w10, w4
    dup             v1.4s, w10
    add             w11, w10, #8
    dup             v2.4s, w11
    mov             z3.s, w5
    mov             z30.s, w4
    sub             w12, w4, #8
    mov             z29.s, w12
    movi            v31.2d, #0

    mov             x10, #0
    bgt             2f

    stp             d10, d11, [sp, #-32]!
    stp             d12, d13, [sp, #16]
    ptrue           p0.h, vl8
    lsr             w8, w6, #5
    and             w7, w6, #31
    cbz             w8, 1f

.Loop_quant_sve2_32:
    ld1             {v18.8h, v19.8h}, [x0], #32
    ld1             {v20.4s, v21.4s, v22.4s, v23.4s}, [x1], #64
    ld1             {v4.8h, v5.8h}, [x0], #32
    ld1             {v10.4s, v11.4s, v12.4s, v13.4s}, [x1], #64

    sabdl           v6.4s,  v18.4h, v31.4h
    sabdl2          v7.4s,  v18.8h, v31.8h
    sabdl           v16.4s, v19.4h, v31.4h
    sabdl2          v17.4s, v19.8h, v31.8h
    sabdl           v24.4s, v4.4h,  v31.4h
    sabdl2          v25.4s, v4.8h,  v31.8h
    sabdl           v26.4s, v5.4h,  v31.4h
    sabdl2          v27.4s, v5.8h,  v31.8h

    mul             v6.4s,  v6.4s,  v20.4s
    mul             v7.4s,  v7.4s,  v21.4s
    mul             v16.4s, v16.4s, v22.4s
    mul             v17.4s, v17.4s, v23.4s
    add             v20.4s, v6.4s,  v3.4s
    add             v21.4s, v7.4s,  v3.4s
    mul             v24.4s, v24.4s, v10.4s
    mul             v25.4s, v25.4s, v11.4s
    add             v22.4s, v16.4s, v3.4s
    add             v23.4s, v17.4s, v3.4s
    mul             v26.4s, v26.4s, v12.4s
    mul             v27.4s, v27.4s, v13.4s
    add             v10.4s, v24.4s, v3.4s
    add             v11.4s, v25.4s, v3.4s
    sshl            v20.4s, v20.4s, v1.4s
    sshl            v21.4s, v21.4s, v1.4s
    add             v12.4s, v26.4s, v3.4s
    add             v13.4s, v27.4s, v3.4s
    sshl            v22.4s, v22.4s, v1.4s
    sshl            v23.4s, v23.4s, v1.4s
    sshl            v10.4s, v10.4s, v1.4s
    sshl            v11.4s, v11.4s, v1.4s
    mls             v6.4s,  v20.4s, v0.4s
    mls             v7.4s,  v21.4s, v0.4s
    sshl            v12.4s, v12.4s, v1.4s
    sshl            v13.4s, v13.4s, v1.4s
    mls             v16.4s, v22.4s, v0.4s
    mls             v17.4s, v23.4s, v0.4s
    mls             v24.4s, v10.4s, v0.4s
    mls             v25.4s, v11.4s, v0.4s
    sshl            v6.4s,  v6.4s,  v2.4s
    sshl            v7.4s,  v7.4s,  v2.4s
    mls             v26.4s, v12.4s, v0.4s
    mls             v27.4s, v13.4s, v0.4s
    sshl            v16.4s, v16.4s, v2.4s
    sshl            v17.4s, v17.4s, v2.4s
    sshl            v24.4s, v24.4s, v2.4s
    sshl            v25.4s, v25.4s, v2.4s
    sshl            v26.4s, v26.4s, v2.4s
    sshl            v27.4s, v27.4s, v2.4s

    st1             {v6.4s, v7.4s}, [x2], #32
    uzp1            v28.8h, v20.8h, v21.8h
    st1             {v16.4s, v17.4s}, [x2], #32
    uzp1            v29.8h, v22.8h, v23.8h
    cmpne           p1.h, p0/z, z28.h, #0
    incp            x10, p1.h
    cmplt           p2.h, p0/z, z18.h, #0
    sqneg           z28.h, p2/m, z28.h
    st1             {v24.4s, v25.4s}, [x2], #32
    cmpne           p1.h, p0/z, z29.h, #0
    incp            x10, p1.h
    cmplt           p2.h, p0/z, z19.h, #0
    sqneg           z29.h, p2/m, z29.h
    uzp1            v6.8h,  v10.8h, v11.8h
    uzp1            v7.8h,  v12.8h, v13.8h
    st1             {v26.4s, v27.4s}, [x2], #32
    cmpne           p1.h, p0/z, z6.h, #0
    incp            x10, p1.h
    cmplt           p2.h, p0/z, z4.h, #0
    sqneg           z6.h, p2/m, z6.h
    cmpne           p1.h, p0/z, z7.h, #0
    incp            x10, p1.h
    cmplt           p2.h, p0/z, z5.h, #0
    sqneg           z7.h, p2/m, z7.h
    st1             {v28.8h, v29.8h}, [x3], #32
    st1             {v6.8h, v7.8h}, [x3], #32

    subs            w8, w8, #1
    b.ne            .Loop_quant_sve2_32

1:
    cbz             w7, 3f
    ld1             {v18.8h, v19.8h}, [x0], #32
    ld1             {v20.4s, v21.4s, v22.4s, v23.4s}, [x1], #64
    sabdl           v6.4s,  v18.4h, v31.4h
    sabdl2          v7.4s,  v18.8h, v31.8h
    sabdl           v16.4s, v19.4h, v31.4h
    sabdl2          v17.4s, v19.8h, v31.8h
    mul             v6.4s,  v6.4s,  v20.4s
    mul             v7.4s,  v7.4s,  v21.4s
    mul             v16.4s, v16.4s, v22.4s
    mul             v17.4s, v17.4s, v23.4s
    add             v20.4s, v6.4s,  v3.4s
    add             v21.4s, v7.4s,  v3.4s
    add             v22.4s, v16.4s, v3.4s
    add             v23.4s, v17.4s, v3.4s
    sshl            v20.4s, v20.4s, v1.4s
    sshl            v21.4s, v21.4s, v1.4s
    sshl            v22.4s, v22.4s, v1.4s
    sshl            v23.4s, v23.4s, v1.4s
    mls             v6.4s,  v20.4s, v0.4s
    mls             v7.4s,  v21.4s, v0.4s
    mls             v16.4s, v22.4s, v0.4s
    mls             v17.4s, v23.4s, v0.4s
    sshl            v6.4s,  v6.4s,  v2.4s
    sshl            v7.4s,  v7.4s,  v2.4s
    sshl            v16.4s, v16.4s, v2.4s
    sshl            v17.4s, v17.4s, v2.4s
    st1             {v6.4s, v7.4s}, [x2], #32
    st1             {v16.4s, v17.4s}, [x2], #32
    uzp1            v28.8h, v20.8h, v21.8h
    uzp1            v29.8h, v22.8h, v23.8h
    cmpne           p1.h, p0/z, z28.h, #0
    incp            x10, p1.h
    cmplt           p2.h, p0/z, z18.h, #0
    sqneg           z28.h, p2/m, z28.h
    cmpne           p1.h, p0/z, z29.h, #0
    incp            x10, p1.h
    cmplt           p2.h, p0/z, z19.h, #0
    sqneg           z29.h, p2/m, z29.h
    st1             {v28.8h, v29.8h}, [x3], #32
3:
    mov             w0, w10
    ldp             d12, d13, [sp, #16]
    ldp             d10, d11, [sp], #32
    ret

2:
    push_vec_regs
    mov             z4.d, z30.d
    mov             z5.d, z29.d
    ptrue           p0.h, vl16
    ptrue           p1.s, vl8
    lsr             w7, w6, #4
.Loop_quant_sve2_wide:
    ld1h            {z18.h}, p0/z, [x0]
    add             x0, x0, #32
    cmplt           p2.h, p0/z, z18.h, #0
    abs             z19.h, p0/m, z18.h
    sunpklo         z6.s, z19.h
    sunpkhi         z7.s, z19.h
    ld1w            {z20.s}, p1/z, [x1]
    add             x1, x1, #32
    ld1w            {z21.s}, p1/z, [x1]
    add             x1, x1, #32
    mul             z6.s, p1/m, z6.s, z20.s
    mul             z7.s, p1/m, z7.s, z21.s
    mov             z24.d, z6.d
    mov             z25.d, z7.d
    add             z24.s, z24.s, z3.s
    add             z25.s, z25.s, z3.s
    asr             z24.s, p1/m, z24.s, z4.s
    asr             z25.s, p1/m, z25.s, z4.s
    mov             z16.d, z6.d
    mov             z17.d, z7.d
    mls             z16.s, p1/m, z24.s, z0.s
    mls             z17.s, p1/m, z25.s, z0.s
    asr             z16.s, p1/m, z16.s, z5.s
    asr             z17.s, p1/m, z17.s, z5.s
    st1w            {z16.s}, p1, [x2]
    add             x2, x2, #32
    st1w            {z17.s}, p1, [x2]
    add             x2, x2, #32
    uzp1            z28.h, z24.h, z25.h
    cmpne           p3.h, p0/z, z28.h, #0
    incp            x10, p3.h
    neg             z29.h, p0/m, z28.h
    sel             z28.h, p2, z29.h, z28.h
    st1h            {z28.h}, p0, [x3]
    add             x3, x3, #32
    subs            w7, w7, #1
    b.ne            .Loop_quant_sve2_wide
    mov             w0, w10
    pop_vec_regs
    ret
endfunc

function PFX(nquant_sve2)
    rdvl            x9, #1
    cmp             x9, #16
    b.ne            .nquant_sve2_compatible
    cmp             w3, #16
    b.ge            .nquant_sve2_fast
.nquant_sve2_compatible:
    mov             w10, #0
    lsr             w5, w5, #2
    cbz             w5, .nquant_sve2_done
    neg             w9, w3
    dup             v16.4s, w9
    dup             v17.4s, w4
.Loop_nquant_sve2:
    ldr             d0, [x0], #8
    ldr             q1, [x1], #16
    sshll           v2.4s, v0.4h, #0
    abs             v3.4s, v2.4s
    mul             v3.4s, v3.4s, v1.4s
    add             v3.4s, v3.4s, v17.4s
    sshl            v3.4s, v3.4s, v16.4s
    cmeq            v4.4s, v3.4s, #0
    mvn             v4.16b, v4.16b
    ushr            v4.4s, v4.4s, #31
    addv            s4, v4.4s
    fmov            w11, s4
    add             w10, w10, w11
    sshr            v2.4s, v2.4s, #31
    eor             v3.16b, v3.16b, v2.16b
    sub             v3.4s, v3.4s, v2.4s
    sqxtn           v3.4h, v3.4s
    abs             v3.4h, v3.4h
    str             d3, [x2], #8
    subs            w5, w5, #1
    b.ne            .Loop_nquant_sve2
.nquant_sve2_done:
    mov             w0, w10
    ret

.nquant_sve2_fast:
    neg             w12, w3
    mov             z0.s, w12
    mov             z1.s, w4
    mov             z4.s, w3
    movi            v5.2d, #0

    mov             x10, #0
    cmp             x9, #16
    bgt             2f

    stp             d10, d11, [sp, #-48]!
    stp             d12, d13, [sp, #16]
    stp             d14, d15, [sp, #32]
    lsr             w8, w5, #5
    and             w6, w5, #31
    ptrue           p0.h, vl8
    cbz             w8, 1f

.Loop_nquant_sve2_32:
    ld1             {v16.8h, v17.8h}, [x0], #32
    ld1             {v18.4s, v19.4s, v20.4s, v21.4s}, [x1], #64
    ld1             {v2.8h, v3.8h}, [x0], #32
    ld1             {v10.4s, v11.4s, v12.4s, v13.4s}, [x1], #64

    sabdl           v22.4s, v16.4h, v5.4h
    sabdl2          v23.4s, v16.8h, v5.8h
    sabdl           v24.4s, v17.4h, v5.4h
    sabdl2          v25.4s, v17.8h, v5.8h
    sabdl           v14.4s, v2.4h,  v5.4h
    sabdl2          v15.4s, v2.8h,  v5.8h
    sabdl           v6.4s,  v3.4h,  v5.4h
    sabdl2          v7.4s,  v3.8h,  v5.8h

    mul             v22.4s, v22.4s, v18.4s
    mul             v23.4s, v23.4s, v19.4s
    mul             v24.4s, v24.4s, v20.4s
    mul             v25.4s, v25.4s, v21.4s
    mul             v14.4s, v14.4s, v10.4s
    mul             v15.4s, v15.4s, v11.4s
    mul             v6.4s,  v6.4s,  v12.4s
    mul             v7.4s,  v7.4s,  v13.4s

    add             v22.4s, v22.4s, v1.4s
    add             v23.4s, v23.4s, v1.4s
    add             v24.4s, v24.4s, v1.4s
    add             v25.4s, v25.4s, v1.4s
    add             v14.4s, v14.4s, v1.4s
    add             v15.4s, v15.4s, v1.4s
    add             v6.4s,  v6.4s,  v1.4s
    add             v7.4s,  v7.4s,  v1.4s
    sshl            v22.4s, v22.4s, v0.4s
    sshl            v23.4s, v23.4s, v0.4s
    sshl            v24.4s, v24.4s, v0.4s
    sshl            v25.4s, v25.4s, v0.4s
    sshl            v14.4s, v14.4s, v0.4s
    sshl            v15.4s, v15.4s, v0.4s
    sshl            v6.4s,  v6.4s,  v0.4s
    sshl            v7.4s,  v7.4s,  v0.4s

    uzp1            v26.8h, v22.8h, v23.8h
    uzp1            v27.8h, v24.8h, v25.8h
    uzp1            v18.8h, v14.8h, v15.8h
    uzp1            v19.8h, v6.8h,  v7.8h

    cmpne           p1.h, p0/z, z26.h, #0
    incp            x10, p1.h
    cmpne           p1.h, p0/z, z27.h, #0
    incp            x10, p1.h
    cmpne           p1.h, p0/z, z18.h, #0
    incp            x10, p1.h
    cmpne           p1.h, p0/z, z19.h, #0
    incp            x10, p1.h

    cmlt            v20.8h, v16.8h, #0
    cmlt            v21.8h, v17.8h, #0
    cmlt            v10.8h, v2.8h, #0
    cmlt            v11.8h, v3.8h, #0
    eor             v26.16b, v26.16b, v20.16b
    eor             v27.16b, v27.16b, v21.16b
    eor             v18.16b, v18.16b, v10.16b
    eor             v19.16b, v19.16b, v11.16b
    sqsub           v26.8h, v26.8h, v20.8h
    sqsub           v27.8h, v27.8h, v21.8h
    sqsub           v18.8h, v18.8h, v10.8h
    sqsub           v19.8h, v19.8h, v11.8h
    abs             v26.8h, v26.8h
    abs             v27.8h, v27.8h
    abs             v18.8h, v18.8h
    abs             v19.8h, v19.8h
    st1             {v26.8h, v27.8h}, [x2], #32
    st1             {v18.8h, v19.8h}, [x2], #32

    subs            w8, w8, #1
    b.ne            .Loop_nquant_sve2_32

1:
    cbz             w6, 3f
    ld1             {v16.8h, v17.8h}, [x0], #32
    ld1             {v18.4s, v19.4s, v20.4s, v21.4s}, [x1], #64
    sabdl           v22.4s, v16.4h, v5.4h
    sabdl2          v23.4s, v16.8h, v5.8h
    sabdl           v24.4s, v17.4h, v5.4h
    sabdl2          v25.4s, v17.8h, v5.8h
    mul             v22.4s, v22.4s, v18.4s
    mul             v23.4s, v23.4s, v19.4s
    mul             v24.4s, v24.4s, v20.4s
    mul             v25.4s, v25.4s, v21.4s
    add             v22.4s, v22.4s, v1.4s
    add             v23.4s, v23.4s, v1.4s
    add             v24.4s, v24.4s, v1.4s
    add             v25.4s, v25.4s, v1.4s
    sshl            v22.4s, v22.4s, v0.4s
    sshl            v23.4s, v23.4s, v0.4s
    sshl            v24.4s, v24.4s, v0.4s
    sshl            v25.4s, v25.4s, v0.4s
    uzp1            v26.8h, v22.8h, v23.8h
    uzp1            v27.8h, v24.8h, v25.8h
    cmpne           p1.h, p0/z, z26.h, #0
    incp            x10, p1.h
    cmpne           p1.h, p0/z, z27.h, #0
    incp            x10, p1.h
    cmlt            v18.8h, v16.8h, #0
    cmlt            v19.8h, v17.8h, #0
    eor             v26.16b, v26.16b, v18.16b
    eor             v27.16b, v27.16b, v19.16b
    sqsub           v26.8h, v26.8h, v18.8h
    sqsub           v27.8h, v27.8h, v19.8h
    abs             v26.8h, v26.8h
    abs             v27.8h, v27.8h
    st1             {v26.8h, v27.8h}, [x2], #32
3:
    mov             w0, w10
    ldp             d14, d15, [sp, #32]
    ldp             d12, d13, [sp, #16]
    ldp             d10, d11, [sp], #48
    ret

2:
    ptrue           p0.h, vl16
    ptrue           p1.s, vl8
    lsr             w6, w5, #4
.Loop_nquant_sve2_wide:
    ld1h            {z16.h}, p0/z, [x0]
    add             x0, x0, #32
    cmplt           p2.h, p0/z, z16.h, #0
    abs             z17.h, p0/m, z16.h
    sunpklo         z22.s, z17.h
    sunpkhi         z23.s, z17.h
    ld1w            {z18.s}, p1/z, [x1]
    add             x1, x1, #32
    ld1w            {z19.s}, p1/z, [x1]
    add             x1, x1, #32
    mul             z22.s, p1/m, z22.s, z18.s
    mul             z23.s, p1/m, z23.s, z19.s
    add             z22.s, z22.s, z1.s
    add             z23.s, z23.s, z1.s
    asr             z22.s, p1/m, z22.s, z4.s
    asr             z23.s, p1/m, z23.s, z4.s
    uzp1            z26.h, z22.h, z23.h
    cmpne           p3.h, p0/z, z26.h, #0
    cntp            x11, p0, p3.h
    add             x10, x10, x11
    neg             z27.h, p0/m, z26.h
    sel             z26.h, p2, z27.h, z26.h
    abs             z26.h, p0/m, z26.h
    st1h            {z26.h}, p0, [x2]
    add             x2, x2, #32
    subs            w6, w6, #1
    b.ne            .Loop_nquant_sve2_wide
    mov             w0, w10
    ret
endfunc

function PFX(ssim_4x4x2_core_sve2)
    ptrue           p0.b, vl16
    movi            v30.2d, #0
    movi            v31.2d, #0

    ld1b            {z0.h}, p0/z, [x0]
    add             x0, x0, x1
    ld1b            {z1.h}, p0/z, [x0]
    add             x0, x0, x1
    ld1b            {z2.h}, p0/z, [x0]
    add             x0, x0, x1
    ld1b            {z3.h}, p0/z, [x0]
    add             x0, x0, x1

    ld1b            {z4.h}, p0/z, [x2]
    add             x2, x2, x3
    ld1b            {z5.h}, p0/z, [x2]
    add             x2, x2, x3
    ld1b            {z6.h}, p0/z, [x2]
    add             x2, x2, x3
    ld1b            {z7.h}, p0/z, [x2]
    add             x2, x2, x3

    mul             z16.h, z0.h, z0.h
    mul             z17.h, z1.h, z1.h
    mul             z18.h, z2.h, z2.h
    uaddlp          v30.4s, v16.8h

    mul             z19.h, z3.h, z3.h
    mul             z20.h, z4.h, z4.h
    mul             z21.h, z5.h, z5.h
    uadalp          v30.4s, v17.8h

    mul             z22.h, z6.h, z6.h
    mul             z23.h, z7.h, z7.h
    mul             z24.h, z0.h, z4.h
    uadalp          v30.4s, v18.8h

    mul             z25.h, z1.h, z5.h
    mul             z26.h, z2.h, z6.h
    mul             z27.h, z3.h, z7.h
    uadalp          v30.4s, v19.8h

    add             z28.h, z0.h, z1.h
    add             z29.h, z4.h, z5.h
    uadalp          v30.4s, v20.8h
    uaddlp          v31.4s, v24.8h

    add             z28.h, z28.h, z2.h
    add             z29.h, z29.h, z6.h
    uadalp          v30.4s, v21.8h
    uadalp          v31.4s, v25.8h

    add             z28.h, z28.h, z3.h
    add             z29.h, z29.h, z7.h
    uadalp          v30.4s, v22.8h
    uadalp          v31.4s, v26.8h

    // Better use NEON instructions here
    uaddlp          v28.4s, v28.8h
    uaddlp          v29.4s, v29.8h
    uadalp          v30.4s, v23.8h
    uadalp          v31.4s, v27.8h

    addp            v28.4s, v28.4s, v28.4s
    addp            v29.4s, v29.4s, v29.4s
    addp            v30.4s, v30.4s, v30.4s
    addp            v31.4s, v31.4s, v31.4s

    st4             {v28.2s, v29.2s, v30.2s, v31.2s}, [x4]
    ret
endfunc
