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

.arch armv8-a+sve

#ifdef __APPLE__
.section __RODATA,__rodata
#else
.section .rodata
#endif

.align 4

.text

function PFX(pixel_sub_ps_8x16_sve)
    lsl             x1, x1, #1
    ptrue           p0.h, vl8
.rept 8
    ld1b            {z0.h}, p0/z, [x2]
    ld1b            {z1.h}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    ld1b            {z2.h}, p0/z, [x2]
    ld1b            {z3.h}, p0/z, [x3]
    add             x2, x2, x4
    add             x3, x3, x5
    sub             z4.h, z0.h, z1.h
    sub             z5.h, z2.h, z3.h
    st1             {v4.8h}, [x0], x1
    st1             {v5.8h}, [x0], x1
.endr
    ret
endfunc

function PFX(count_nonzero_8_sve)
    ptrue           p0.h, vl8
    dup             z16.h, #1
    ld1             {v0.8h, v1.8h, v2.8h, v3.8h}, [x0], #64
    cmpne           p1.h, p0/z, z0.h, #0
    cmpne           p2.h, p0/z, z1.h, #0
    mov             z4.h, p1/z, #1
    mov             z5.h, p2/z, #1
    cmpne           p1.h, p0/z, z2.h, #0
    cmpne           p2.h, p0/z, z3.h, #0
    add             z4.h, p1/m, z4.h, z16.h
    add             z5.h, p2/m, z5.h, z16.h
    ld1             {v0.8h, v1.8h, v2.8h, v3.8h}, [x0], #64
    cmpne           p1.h, p0/z, z0.h, #0
    cmpne           p2.h, p0/z, z1.h, #0
    cmpne           p3.h, p0/z, z2.h, #0
    add             z4.h, p1/m, z4.h, z16.h
    add             z5.h, p2/m, z5.h, z16.h
    add             z4.h, p3/m, z4.h, z16.h
    cmpne           p3.h, p0/z, z3.h, #0
    add             z5.h, p3/m, z5.h, z16.h
    add             z4.h, z4.h, z5.h
    addv            h0, v4.8h
    fmov            w0, h0
    ret
endfunc

