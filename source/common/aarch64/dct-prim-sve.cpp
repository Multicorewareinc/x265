/*****************************************************************************
 * Copyright (C) 2024 MulticoreWare, Inc
 *
 * Authors: Hari Limaye <hari.limaye@arm.com>
 *          Jonathan Wright <jonathan.wright@arm.com>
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

#include "dct-prim.h"
#include "neon-sve-bridge.h"
#include <arm_neon.h>


namespace
{
using namespace X265_NS;

// First four elements (duplicated) of rows 1, 3, 5 and 7 in g_t8 (8x8 DCT
// matrix.)
const int16_t t8_odd[4][8] =
{
    { 89,  75,  50,  18, 89,  75,  50,  18 },
    { 75, -18, -89, -50, 75, -18, -89, -50 },
    { 50, -89,  18,  75, 50, -89,  18,  75 },
    { 18, -50,  75, -89, 18, -50,  75, -89 },
};

const int16_t t16_eo_s16[16] =
{
    89,  75,  50,  18,  75, -18, -89, -50,
    50, -89,  18,  75,  18, -50,  75, -89
};

const int32_t t16_eo_s32[16] =
{
    89,  75,  50,  18,  75, -18, -89, -50,
    50, -89,  18,  75,  18, -50,  75, -89
};

const int32_t t32_eo_s32[64] =
{
    90,  87,  80,  70,  57,  43,  25,   9,
    87,  57,   9, -43, -80, -90, -70, -25,
    80,   9, -70, -87, -25,  57,  90,  43,
    70, -43, -87,   9,  90,  25, -80, -57,
    57, -80, -25,  90,  -9, -87,  43,  70,
    43, -90,  57,  25, -87,  70,   9, -80,
    25, -70,  90, -80,  43,   9, -57,  87,
     9, -25,  43, -57,  70, -80,  87, -90
};

const int32_t t32_eeo_s32[16] =
{
    89,  75,  50,  18,  75, -18, -89, -50,
    50, -89,  18,  75,  18, -50,  75, -89
};

template<int shift, bool firstPass>
static inline void partialButterfly8_sve(const int16_t *src, int16_t *dst)
{
    const int line = 8;

    int16x8_t O[line / 2];
    int16x8_t H[line / 2];
    int32x4_t EE[line / 2];
    int32x4_t EO[line / 2];

    for (int i = 0; i < line; i += 2)
    {
        int16x8_t s_lo = vcombine_s16(vld1_s16(src + i * line),
                                      vld1_s16(src + (i + 1) * line));
        int16x8_t s_hi = vcombine_s16(
            vrev64_s16(vld1_s16(src + i * line + 4)),
            vrev64_s16(vld1_s16(src + (i + 1) * line + 4)));

        int32x4_t E0 = vaddl_s16(vget_low_s16(s_lo), vget_low_s16(s_hi));
        int32x4_t E1 = vaddl_s16(vget_high_s16(s_lo), vget_high_s16(s_hi));

        O[i / 2] = firstPass ? vsubq_s16(s_lo, s_hi) : s_lo;
        H[i / 2] = s_hi;

        int32x4_t t0 = vreinterpretq_s32_s64(
            vzip1q_s64(vreinterpretq_s64_s32(E0), vreinterpretq_s64_s32(E1)));
        int32x4_t t1 = vrev64q_s32(vreinterpretq_s32_s64(
            vzip2q_s64(vreinterpretq_s64_s32(E0), vreinterpretq_s64_s32(E1))));

        EE[i / 2] = vaddq_s32(t0, t1);
        EO[i / 2] = vsubq_s32(t0, t1);
    }

    int16_t *d = dst;

    int32x4_t c0 = vld1q_s32(t8_even[0]);
    int32x4_t c2 = vld1q_s32(t8_even[1]);
    int32x4_t c4 = vld1q_s32(t8_even[2]);
    int32x4_t c6 = vld1q_s32(t8_even[3]);
    int16x8_t c1 = vld1q_s16(t8_odd[0]);
    int16x8_t c3 = vld1q_s16(t8_odd[1]);
    int16x8_t c5 = vld1q_s16(t8_odd[2]);
    int16x8_t c7 = vld1q_s16(t8_odd[3]);

    for (int j = 0; j < line; j += 4)
    {
        // O
        int64x2_t t01 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 0], c1);
        int64x2_t t23 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 1], c1);
        if (!firstPass)
        {
            const int16x8_t neg_c = vnegq_s16(c1);
            t01 = x265_sdotq_s16(t01, H[j / 2 + 0], neg_c);
            t23 = x265_sdotq_s16(t23, H[j / 2 + 1], neg_c);
        }
        int32x4_t t0123 = vcombine_s32(vmovn_s64(t01), vmovn_s64(t23));
        int16x4_t res1 = vrshrn_n_s32(t0123, shift);
        vst1_s16(d + 1 * line, res1);

        t01 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 0], c3);
        t23 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 1], c3);
        if (!firstPass)
        {
            const int16x8_t neg_c = vnegq_s16(c3);
            t01 = x265_sdotq_s16(t01, H[j / 2 + 0], neg_c);
            t23 = x265_sdotq_s16(t23, H[j / 2 + 1], neg_c);
        }
        t0123 = vcombine_s32(vmovn_s64(t01), vmovn_s64(t23));
        int16x4_t res3 = vrshrn_n_s32(t0123, shift);
        vst1_s16(d + 3 * line, res3);

        t01 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 0], c5);
        t23 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 1], c5);
        if (!firstPass)
        {
            const int16x8_t neg_c = vnegq_s16(c5);
            t01 = x265_sdotq_s16(t01, H[j / 2 + 0], neg_c);
            t23 = x265_sdotq_s16(t23, H[j / 2 + 1], neg_c);
        }
        t0123 = vcombine_s32(vmovn_s64(t01), vmovn_s64(t23));
        int16x4_t res5 = vrshrn_n_s32(t0123, shift);
        vst1_s16(d + 5 * line, res5);

        t01 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 0], c7);
        t23 = x265_sdotq_s16(vdupq_n_s64(0), O[j / 2 + 1], c7);
        if (!firstPass)
        {
            const int16x8_t neg_c = vnegq_s16(c7);
            t01 = x265_sdotq_s16(t01, H[j / 2 + 0], neg_c);
            t23 = x265_sdotq_s16(t23, H[j / 2 + 1], neg_c);
        }
        t0123 = vcombine_s32(vmovn_s64(t01), vmovn_s64(t23));
        int16x4_t res7 = vrshrn_n_s32(t0123, shift);
        vst1_s16(d + 7 * line, res7);

        // EE and EO
        int32x4_t t0 = vpaddq_s32(EE[j / 2 + 0], EE[j / 2 + 1]);
        int32x4_t t1 = vmulq_s32(c0, t0);
        int16x4_t res0 = vrshrn_n_s32(t1, shift);
        vst1_s16(d + 0 * line, res0);

        int32x4_t t2 = vmulq_s32(c2, EO[j / 2 + 0]);
        int32x4_t t3 = vmulq_s32(c2, EO[j / 2 + 1]);
        int16x4_t res2 = vrshrn_n_s32(vpaddq_s32(t2, t3), shift);
        vst1_s16(d + 2 * line, res2);

        int32x4_t t4 = vmulq_s32(c4, EE[j / 2 + 0]);
        int32x4_t t5 = vmulq_s32(c4, EE[j / 2 + 1]);
        int16x4_t res4 = vrshrn_n_s32(vpaddq_s32(t4, t5), shift);
        vst1_s16(d + 4 * line, res4);

        int32x4_t t6 = vmulq_s32(c6, EO[j / 2 + 0]);
        int32x4_t t7 = vmulq_s32(c6, EO[j / 2 + 1]);
        int16x4_t res6 = vrshrn_n_s32(vpaddq_s32(t6, t7), shift);
        vst1_s16(d + 6 * line, res6);

        d += 4;
    }
}

template<int shift, int line = 16>
static inline void odd16_sve(int16_t *dst, int16x8_t o0, int16x8_t o1,
                             int16x8_t o2, int16x8_t o3)
{
    const int16x8_t odd01_low = vcombine_s16(vget_low_s16(o0), vget_low_s16(o1));
    const int16x8_t odd01_high = vcombine_s16(vget_high_s16(o0), vget_high_s16(o1));
    const int16x8_t odd23_low = vcombine_s16(vget_low_s16(o2), vget_low_s16(o3));
    const int16x8_t odd23_high = vcombine_s16(vget_high_s16(o2), vget_high_s16(o3));

    for (int k = 1; k < 16; k += 2)
    {
        const int16x8_t c = vld1q_s16(&g_t16[k][0]);

        int64x2_t tt01 = x265_sdotq_lane_s16(vdupq_n_s64(0), odd01_low, c, 0);
        int64x2_t tt23 = x265_sdotq_lane_s16(vdupq_n_s64(0), odd23_low, c, 0);
        tt01 = x265_sdotq_lane_s16(tt01, odd01_high, c, 1);
        tt23 = x265_sdotq_lane_s16(tt23, odd23_high, c, 1);

        int32x4_t v = vcombine_s32(vmovn_s64(tt01), vmovn_s64(tt23));
        int16x4_t res = vrshrn_n_s32(v, shift);
        vst1_s16(dst + k * line, res);
    }
}

#if X265_DEPTH == 8
template<int shift, int stride>
static inline void pass1Even8_sve(int16_t *dst, int16x8_t e0, int16x8_t e1,
                                 int16x8_t e2, int16x8_t e3)
{
    const int16x8_t lo01 = vcombine_s16(vget_low_s16(e0), vget_low_s16(e1));
    const int16x8_t lo23 = vcombine_s16(vget_low_s16(e2), vget_low_s16(e3));
    const int16x8_t hi01 = vrev64q_s16(vcombine_s16(vget_high_s16(e0), vget_high_s16(e1)));
    const int16x8_t hi23 = vrev64q_s16(vcombine_s16(vget_high_s16(e2), vget_high_s16(e3)));
    const int16x8_t o01 = vsubq_s16(lo01, hi01);
    const int16x8_t o23 = vsubq_s16(lo23, hi23);

    for (int k = 1; k < 8; k += 4)
    {
        const int16x8_t c = vld1q_s16(&t16_eo_s16[(k - 1) * 2]);
        int64x2_t t01 = x265_sdotq_lane_s16(vdupq_n_s64(0), o01, c, 0);
        int64x2_t t23 = x265_sdotq_lane_s16(vdupq_n_s64(0), o23, c, 0);
        int32x4_t t = vcombine_s32(vmovn_s64(t01), vmovn_s64(t23));
        vst1_s16(dst + k * stride, vrshrn_n_s32(t, shift));

        t01 = x265_sdotq_lane_s16(vdupq_n_s64(0), o01, c, 1);
        t23 = x265_sdotq_lane_s16(vdupq_n_s64(0), o23, c, 1);
        t = vcombine_s32(vmovn_s64(t01), vmovn_s64(t23));
        vst1_s16(dst + (k + 2) * stride, vrshrn_n_s32(t, shift));
    }

    const int32x4_t ee01 = vreinterpretq_s32_s16(vaddq_s16(lo01, hi01));
    const int32x4_t ee23 = vreinterpretq_s32_s16(vaddq_s16(lo23, hi23));
    const int16x8_t lo = vreinterpretq_s16_s32(vuzp1q_s32(ee01, ee23));
    const int16x8_t hi = vrev32q_s16(vreinterpretq_s16_s32(vuzp2q_s32(ee01, ee23)));
    const int16x8_t ee = vaddq_s16(lo, hi);
    const int16x8_t eo = vsubq_s16(lo, hi);
    const int16x4_t a = vuzp1_s16(vget_low_s16(ee), vget_high_s16(ee));
    const int16x4_t b = vuzp2_s16(vget_low_s16(ee), vget_high_s16(ee));
    const int16x4_t x = vuzp1_s16(vget_low_s16(eo), vget_high_s16(eo));
    const int16x4_t y = vuzp2_s16(vget_low_s16(eo), vget_high_s16(eo));

    vst1_s16(dst, vshl_n_s16(vadd_s16(a, b), 6 - shift));
    vst1_s16(dst + 4 * stride, vshl_n_s16(vsub_s16(a, b), 6 - shift));
    int32x4_t t2 = vmull_n_s16(x, t8_even[1][0]);
    int32x4_t t6 = vmull_n_s16(x, t8_even[3][0]);
    t2 = vmlal_n_s16(t2, y, t8_even[1][1]);
    t6 = vmlal_n_s16(t6, y, t8_even[3][1]);
    vst1_s16(dst + 2 * stride, vrshrn_n_s32(t2, shift));
    vst1_s16(dst + 6 * stride, vrshrn_n_s32(t6, shift));
}
#endif // X265_DEPTH == 8

static inline void pass1Butterfly16_sve(const int16_t *src, int16_t *dst, intptr_t srcStride)
{
    const int shift = 3 + X265_DEPTH - 8;
    const int line = 16;

    for (int i = 0; i < line; i += 4)
    {
        int16x8x2_t in0 = vld1q_s16_x2(src + (i + 0) * srcStride);
        int16x8x2_t in1 = vld1q_s16_x2(src + (i + 1) * srcStride);
        int16x8x2_t in2 = vld1q_s16_x2(src + (i + 2) * srcStride);
        int16x8x2_t in3 = vld1q_s16_x2(src + (i + 3) * srcStride);

        int16x8_t s0_lo = in0.val[0];
        int16x8_t s0_hi = rev16(in0.val[1]);
        int16x8_t s1_lo = in1.val[0];
        int16x8_t s1_hi = rev16(in1.val[1]);
        int16x8_t s2_lo = in2.val[0];
        int16x8_t s2_hi = rev16(in2.val[1]);
        int16x8_t s3_lo = in3.val[0];
        int16x8_t s3_hi = rev16(in3.val[1]);

#if X265_DEPTH == 8
        odd16_sve<shift>(dst, vsubq_s16(s0_lo, s0_hi), vsubq_s16(s1_lo, s1_hi),
                         vsubq_s16(s2_lo, s2_hi), vsubq_s16(s3_lo, s3_hi));
        pass1Even8_sve<shift, 2 * line>(dst, vaddq_s16(s0_lo, s0_hi), vaddq_s16(s1_lo, s1_hi),
                                       vaddq_s16(s2_lo, s2_hi), vaddq_s16(s3_lo, s3_hi));
#else
        const int32x4_t c2 = vld1q_s32(t8_even[1]);
        const int32x4_t c6 = vld1q_s32(t8_even[3]);

        int32x4_t e00 = vaddl_s16(vget_low_s16(s0_lo), vget_low_s16(s0_hi));
        int32x4_t e01 = vaddl_s16(vget_high_s16(s0_lo), vget_high_s16(s0_hi));
        int32x4_t e10 = vaddl_s16(vget_low_s16(s1_lo), vget_low_s16(s1_hi));
        int32x4_t e11 = vaddl_s16(vget_high_s16(s1_lo), vget_high_s16(s1_hi));
        int32x4_t e20 = vaddl_s16(vget_low_s16(s2_lo), vget_low_s16(s2_hi));
        int32x4_t e21 = vaddl_s16(vget_high_s16(s2_lo), vget_high_s16(s2_hi));
        int32x4_t e30 = vaddl_s16(vget_low_s16(s3_lo), vget_low_s16(s3_hi));
        int32x4_t e31 = vaddl_s16(vget_high_s16(s3_lo), vget_high_s16(s3_hi));

        int16x8_t o0 = vsubq_s16(s0_lo, s0_hi);
        int16x8_t o1 = vsubq_s16(s1_lo, s1_hi);
        int16x8_t o2 = vsubq_s16(s2_lo, s2_hi);
        int16x8_t o3 = vsubq_s16(s3_lo, s3_hi);

        int32x4_t r01 = rev32(e01);
        int32x4_t r11 = rev32(e11);
        int32x4_t r21 = rev32(e21);
        int32x4_t r31 = rev32(e31);

        int32x4_t ee0 = vaddq_s32(e00, r01);
        int32x4_t ee1 = vaddq_s32(e10, r11);
        int32x4_t ee2 = vaddq_s32(e20, r21);
        int32x4_t ee3 = vaddq_s32(e30, r31);

        int16x8_t eo01 =
            vcombine_s16(vmovn_s32(vsubq_s32(e00, r01)), vmovn_s32(vsubq_s32(e10, r11)));
        int16x8_t eo23 =
            vcombine_s16(vmovn_s32(vsubq_s32(e20, r21)), vmovn_s32(vsubq_s32(e30, r31)));

        int32x4_t t0 = vcombine_s32(vget_low_s32(ee0), vget_low_s32(ee1));
        int32x4_t t1 = vrev64q_s32(vcombine_s32(vget_high_s32(ee0), vget_high_s32(ee1)));
        int32x4_t t2 = vcombine_s32(vget_low_s32(ee2), vget_low_s32(ee3));
        int32x4_t t3 = vrev64q_s32(vcombine_s32(vget_high_s32(ee2), vget_high_s32(ee3)));
        int32x4_t eee0 = vaddq_s32(t0, t1);
        int32x4_t eee1 = vaddq_s32(t2, t3);
        int32x4_t eeo0 = vsubq_s32(t0, t1);
        int32x4_t eeo1 = vsubq_s32(t2, t3);

        // Odd parts (k = 1,3,5,7,9,11,13,15)
        odd16_sve<shift>(dst, o0, o1, o2, o3);

        // EO parts (k = 2,6,10,14)
        for (int k = 2; k < 16; k += 8)
        {
            const int16x8_t c01 = vld1q_s16(&t16_eo_s16[k - 2]);

            int64x2_t tt0 = x265_sdotq_lane_s16(vdupq_n_s64(0), eo01, c01, 0);
            int64x2_t tt1 = x265_sdotq_lane_s16(vdupq_n_s64(0), eo23, c01, 0);
            int32x4_t t01 = vcombine_s32(vmovn_s64(tt0), vmovn_s64(tt1));
            int16x4_t res2 = vrshrn_n_s32(t01, shift);

            tt0 = x265_sdotq_lane_s16(vdupq_n_s64(0), eo01, c01, 1);
            tt1 = x265_sdotq_lane_s16(vdupq_n_s64(0), eo23, c01, 1);
            t01 = vcombine_s32(vmovn_s64(tt0), vmovn_s64(tt1));
            int16x4_t res6 = vrshrn_n_s32(t01, shift);

            vst1_s16(dst + (k + 0) * line, res2);
            vst1_s16(dst + (k + 4) * line, res6);
        }

        // EE parts (k = 0,4,8,12)
        int32x4_t sum = vpaddq_s32(eee0, eee1);
        int16x4_t res0 = vmovn_s32(vrshlq_s32(sum, vdupq_n_s32(11 - X265_DEPTH)));
        vst1_s16(dst + 0 * line, res0);

        int32x4_t res4_lo = vmulq_s32(c2, eeo0);
        int32x4_t res4_hi = vmulq_s32(c2, eeo1);
        int16x4_t res4 = vrshrn_n_s32(vpaddq_s32(res4_lo, res4_hi), shift);
        vst1_s16(dst + 4 * line, res4);

        int32x4_t diff_lo = vsubq_s32(eee0, vrev64q_s32(eee0));
        int32x4_t diff_hi = vsubq_s32(eee1, vrev64q_s32(eee1));
        int32x4_t diff = vuzp1q_s32(diff_lo, diff_hi);
        int16x4_t res8 = vmovn_s32(vrshlq_s32(diff, vdupq_n_s32(11 - X265_DEPTH)));
        vst1_s16(dst + 8 * line, res8);

        int32x4_t res12_lo = vmulq_s32(c6, eeo0);
        int32x4_t res12_hi = vmulq_s32(c6, eeo1);
        int16x4_t res12 = vrshrn_n_s32(vpaddq_s32(res12_lo, res12_hi), shift);
        vst1_s16(dst + 12 * line, res12);
#endif // X265_DEPTH == 8

        dst += 4;
    }
}

static inline void pass2Butterfly16_sve(const int16_t *src, int16_t *dst)
{
    const int shift = 10;
    const int line = 16;

    const int32x4_t c2 = vld1q_s32(t8_even[1]);
    const int32x4_t c6 = vld1q_s32(t8_even[3]);

    for (int i = 0; i < line; i += 4)
    {
        int16x8x2_t in0 = vld1q_s16_x2(src + (i + 0) * line);
        int16x8x2_t in1 = vld1q_s16_x2(src + (i + 1) * line);
        int16x8x2_t in2 = vld1q_s16_x2(src + (i + 2) * line);
        int16x8x2_t in3 = vld1q_s16_x2(src + (i + 3) * line);

        int16x8_t s0_lo = in0.val[0];
        int16x8_t s0_hi = rev16(in0.val[1]);
        int16x8_t s1_lo = in1.val[0];
        int16x8_t s1_hi = rev16(in1.val[1]);
        int16x8_t s2_lo = in2.val[0];
        int16x8_t s2_hi = rev16(in2.val[1]);
        int16x8_t s3_lo = in3.val[0];
        int16x8_t s3_hi = rev16(in3.val[1]);

        int32x4_t e00 = vaddl_s16(vget_low_s16(s0_lo), vget_low_s16(s0_hi));
        int32x4_t e01 = vaddl_s16(vget_high_s16(s0_lo), vget_high_s16(s0_hi));
        int32x4_t e10 = vaddl_s16(vget_low_s16(s1_lo), vget_low_s16(s1_hi));
        int32x4_t e11 = vaddl_s16(vget_high_s16(s1_lo), vget_high_s16(s1_hi));
        int32x4_t e20 = vaddl_s16(vget_low_s16(s2_lo), vget_low_s16(s2_hi));
        int32x4_t e21 = vaddl_s16(vget_high_s16(s2_lo), vget_high_s16(s2_hi));
        int32x4_t e30 = vaddl_s16(vget_low_s16(s3_lo), vget_low_s16(s3_hi));
        int32x4_t e31 = vaddl_s16(vget_high_s16(s3_lo), vget_high_s16(s3_hi));

        int32x4_t r01 = rev32(e01);
        int32x4_t r11 = rev32(e11);
        int32x4_t r21 = rev32(e21);
        int32x4_t r31 = rev32(e31);

        int32x4_t ee0 = vaddq_s32(e00, r01);
        int32x4_t ee1 = vaddq_s32(e10, r11);
        int32x4_t ee2 = vaddq_s32(e20, r21);
        int32x4_t ee3 = vaddq_s32(e30, r31);

        int32x4_t eo0 = vsubq_s32(e00, r01);
        int32x4_t eo1 = vsubq_s32(e10, r11);
        int32x4_t eo2 = vsubq_s32(e20, r21);
        int32x4_t eo3 = vsubq_s32(e30, r31);

        int32x4_t t0 = vcombine_s32(vget_low_s32(ee0), vget_low_s32(ee1));
        int32x4_t t1 = vrev64q_s32(vcombine_s32(vget_high_s32(ee0), vget_high_s32(ee1)));
        int32x4_t t2 = vcombine_s32(vget_low_s32(ee2), vget_low_s32(ee3));
        int32x4_t t3 = vrev64q_s32(vcombine_s32(vget_high_s32(ee2), vget_high_s32(ee3)));
        int32x4_t eee0 = vaddq_s32(t0, t1);
        int32x4_t eee1 = vaddq_s32(t2, t3);
        int32x4_t eeo0 = vsubq_s32(t0, t1);
        int32x4_t eeo1 = vsubq_s32(t2, t3);

        // Odd parts (k = 1,3,5,7,9,11,13,15)
        const int16x8_t range0 = vorrq_s16(vabdq_s16(s0_lo, s0_hi), vabdq_s16(s1_lo, s1_hi));
        const int16x8_t range1 = vorrq_s16(vabdq_s16(s2_lo, s2_hi), vabdq_s16(s3_lo, s3_hi));
        const int16x8_t flags = vorrq_s16(range0, range1);
        if (vminvq_s16(flags) >= 0)
        {
            const int16x8_t o0 = vsubq_s16(s0_lo, s0_hi);
            const int16x8_t o1 = vsubq_s16(s1_lo, s1_hi);
            const int16x8_t o2 = vsubq_s16(s2_lo, s2_hi);
            const int16x8_t o3 = vsubq_s16(s3_lo, s3_hi);
            odd16_sve<shift>(dst, o0, o1, o2, o3);
        }
        else
        {
            for (int k = 1; k < 16; k += 2)
            {
                const int16x8_t c = vld1q_s16(&g_t16[k][0]);
                const int16x8_t neg_c = vnegq_s16(c);

                int64x2_t tt0 = x265_sdotq_s16(vdupq_n_s64(0), c, s0_lo);
                int64x2_t tt1 = x265_sdotq_s16(vdupq_n_s64(0), c, s1_lo);
                int64x2_t tt2 = x265_sdotq_s16(vdupq_n_s64(0), c, s2_lo);
                int64x2_t tt3 = x265_sdotq_s16(vdupq_n_s64(0), c, s3_lo);
                tt0 = x265_sdotq_s16(tt0, neg_c, s0_hi);
                tt1 = x265_sdotq_s16(tt1, neg_c, s1_hi);
                tt2 = x265_sdotq_s16(tt2, neg_c, s2_hi);
                tt3 = x265_sdotq_s16(tt3, neg_c, s3_hi);
                int32x4_t t01 = vcombine_s32(vmovn_s64(tt0), vmovn_s64(tt1));
                int32x4_t t23 = vcombine_s32(vmovn_s64(tt2), vmovn_s64(tt3));

                int16x4_t res = vrshrn_n_s32(vpaddq_s32(t01, t23), shift);
                vst1_s16(dst + k * line, res);
            }
        }

        // EO parts (k = 2,6,10,14)
        for (int k = 2; k < 16; k += 4)
        {
            const int32x4_t c = vld1q_s32(&t16_eo_s32[k - 2]);

            int32x4_t tt0 = vmulq_s32(c, eo0);
            int32x4_t tt1 = vmulq_s32(c, eo1);
            int32x4_t tt2 = vmulq_s32(c, eo2);
            int32x4_t tt3 = vmulq_s32(c, eo3);
            int32x4_t tt = vpaddq_s32(vpaddq_s32(tt0, tt1), vpaddq_s32(tt2, tt3));

            int16x4_t res = vrshrn_n_s32(tt, shift);
            vst1_s16(dst + k * line, res);
        }

        // EE parts (k = 0,4,8,12)
        int32x4_t sum = vpaddq_s32(eee0, eee1);
        int16x4_t res0 = vrshrn_n_s32(sum, 4);
        vst1_s16(dst + 0 * line, res0);

        int32x4_t res4_lo = vmulq_s32(c2, eeo0);
        int32x4_t res4_hi = vmulq_s32(c2, eeo1);
        int16x4_t res4 = vrshrn_n_s32(vpaddq_s32(res4_lo, res4_hi), shift);
        vst1_s16(dst + 4 * line, res4);

        int32x4_t diff_lo = vsubq_s32(eee0, vrev64q_s32(eee0));
        int32x4_t diff_hi = vsubq_s32(eee1, vrev64q_s32(eee1));
        int32x4_t diff = vuzp1q_s32(diff_lo, diff_hi);
        int16x4_t res8 = vrshrn_n_s32(diff, 4);
        vst1_s16(dst + 8 * line, res8);

        int32x4_t res12_lo = vmulq_s32(c6, eeo0);
        int32x4_t res12_hi = vmulq_s32(c6, eeo1);
        int16x4_t res12 = vrshrn_n_s32(vpaddq_s32(res12_lo, res12_hi), shift);
        vst1_s16(dst + 12 * line, res12);

        dst += 4;
    }
}

template<int shift>
static inline void odd32_sve(int16_t *dst, int16x8_t o00, int16x8_t o01,
                             int16x8_t o10, int16x8_t o11,
                             int16x8_t o20, int16x8_t o21,
                             int16x8_t o30, int16x8_t o31)
{
    const int line = 32;
    const int16x8_t odd0_lo = vcombine_s16(vget_low_s16(o00),
                                           vget_low_s16(o10));
    const int16x8_t odd0_hi = vcombine_s16(vget_high_s16(o00),
                                           vget_high_s16(o10));
    const int16x8_t odd1_lo = vcombine_s16(vget_low_s16(o01),
                                           vget_low_s16(o11));
    const int16x8_t odd1_hi = vcombine_s16(vget_high_s16(o01),
                                           vget_high_s16(o11));
    const int16x8_t odd2_lo = vcombine_s16(vget_low_s16(o20),
                                           vget_low_s16(o30));
    const int16x8_t odd2_hi = vcombine_s16(vget_high_s16(o20),
                                           vget_high_s16(o30));
    const int16x8_t odd3_lo = vcombine_s16(vget_low_s16(o21),
                                           vget_low_s16(o31));
    const int16x8_t odd3_hi = vcombine_s16(vget_high_s16(o21),
                                           vget_high_s16(o31));

#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
    for (int k = 1; k < 32; k += 2)
    {
        const int16x8x2_t c01 = vld1q_s16_x2(&g_t32[k][0]);

        int64x2_t tt01 = x265_sdotq_lane_s16(vdupq_n_s64(0), odd0_lo, c01.val[0], 0);
        int64x2_t tt23 = x265_sdotq_lane_s16(vdupq_n_s64(0), odd2_lo, c01.val[0], 0);
        tt01 = x265_sdotq_lane_s16(tt01, odd0_hi, c01.val[0], 1);
        tt23 = x265_sdotq_lane_s16(tt23, odd2_hi, c01.val[0], 1);
        tt01 = x265_sdotq_lane_s16(tt01, odd1_lo, c01.val[1], 0);
        tt23 = x265_sdotq_lane_s16(tt23, odd3_lo, c01.val[1], 0);
        tt01 = x265_sdotq_lane_s16(tt01, odd1_hi, c01.val[1], 1);
        tt23 = x265_sdotq_lane_s16(tt23, odd3_hi, c01.val[1], 1);

        int32x4_t tt0123 = vcombine_s32(vmovn_s64(tt01), vmovn_s64(tt23));
        int16x4_t res = vrshrn_n_s32(tt0123, shift);
        vst1_s16(dst + k * line, res);
    }
}

static inline void pass1Butterfly32_sve(const int16_t *src, int16_t *dst, intptr_t srcStride)
{
    const int shift = 4 + X265_DEPTH - 8;
    const int line = 32;

    for (int i = 0; i < line; i += 4)
    {
        int16x8x4_t in0 = vld1q_s16_x4(src + (i + 0) * srcStride);
        int16x8x4_t in1 = vld1q_s16_x4(src + (i + 1) * srcStride);
        int16x8x4_t in2 = vld1q_s16_x4(src + (i + 2) * srcStride);
        int16x8x4_t in3 = vld1q_s16_x4(src + (i + 3) * srcStride);

        in0.val[2] = rev16(in0.val[2]);
        in0.val[3] = rev16(in0.val[3]);
        in1.val[2] = rev16(in1.val[2]);
        in1.val[3] = rev16(in1.val[3]);
        in2.val[2] = rev16(in2.val[2]);
        in2.val[3] = rev16(in2.val[3]);
        in3.val[2] = rev16(in3.val[2]);
        in3.val[3] = rev16(in3.val[3]);

#if X265_DEPTH == 8
        odd32_sve<shift>(dst, vsubq_s16(in0.val[0], in0.val[3]), vsubq_s16(in0.val[1], in0.val[2]),
                         vsubq_s16(in1.val[0], in1.val[3]), vsubq_s16(in1.val[1], in1.val[2]),
                         vsubq_s16(in2.val[0], in2.val[3]), vsubq_s16(in2.val[1], in2.val[2]),
                         vsubq_s16(in3.val[0], in3.val[3]), vsubq_s16(in3.val[1], in3.val[2]));

        const int16x8_t e00 = vaddq_s16(in0.val[0], in0.val[3]);
        const int16x8_t e10 = vaddq_s16(in1.val[0], in1.val[3]);
        const int16x8_t e20 = vaddq_s16(in2.val[0], in2.val[3]);
        const int16x8_t e30 = vaddq_s16(in3.val[0], in3.val[3]);
        const int16x8_t e01 = rev16(vaddq_s16(in0.val[1], in0.val[2]));
        const int16x8_t e11 = rev16(vaddq_s16(in1.val[1], in1.val[2]));
        const int16x8_t e21 = rev16(vaddq_s16(in2.val[1], in2.val[2]));
        const int16x8_t e31 = rev16(vaddq_s16(in3.val[1], in3.val[2]));

        odd16_sve<shift, 2 * line>(dst, vsubq_s16(e00, e01), vsubq_s16(e10, e11),
                                  vsubq_s16(e20, e21), vsubq_s16(e30, e31));
        pass1Even8_sve<shift, 4 * line>(dst, vaddq_s16(e00, e01), vaddq_s16(e10, e11),
                                       vaddq_s16(e20, e21), vaddq_s16(e30, e31));
#else
        int32x4_t e00 = vaddl_s16(vget_low_s16(in0.val[0]),
                                  vget_low_s16(in0.val[3]));
        int32x4_t e01 = vaddl_s16(vget_high_s16(in0.val[0]),
                                  vget_high_s16(in0.val[3]));
        int32x4_t e02 = vaddl_s16(vget_low_s16(in0.val[1]),
                                  vget_low_s16(in0.val[2]));
        int32x4_t e03 = vaddl_s16(vget_high_s16(in0.val[1]),
                                  vget_high_s16(in0.val[2]));

        int32x4_t e10 = vaddl_s16(vget_low_s16(in1.val[0]),
                                  vget_low_s16(in1.val[3]));
        int32x4_t e11 = vaddl_s16(vget_high_s16(in1.val[0]),
                                  vget_high_s16(in1.val[3]));
        int32x4_t e12 = vaddl_s16(vget_low_s16(in1.val[1]),
                                  vget_low_s16(in1.val[2]));
        int32x4_t e13 = vaddl_s16(vget_high_s16(in1.val[1]),
                                  vget_high_s16(in1.val[2]));

        int32x4_t e20 = vaddl_s16(vget_low_s16(in2.val[0]),
                                  vget_low_s16(in2.val[3]));
        int32x4_t e21 = vaddl_s16(vget_high_s16(in2.val[0]),
                                  vget_high_s16(in2.val[3]));
        int32x4_t e22 = vaddl_s16(vget_low_s16(in2.val[1]),
                                  vget_low_s16(in2.val[2]));
        int32x4_t e23 = vaddl_s16(vget_high_s16(in2.val[1]),
                                  vget_high_s16(in2.val[2]));

        int32x4_t e30 = vaddl_s16(vget_low_s16(in3.val[0]),
                                  vget_low_s16(in3.val[3]));
        int32x4_t e31 = vaddl_s16(vget_high_s16(in3.val[0]),
                                  vget_high_s16(in3.val[3]));
        int32x4_t e32 = vaddl_s16(vget_low_s16(in3.val[1]),
                                  vget_low_s16(in3.val[2]));
        int32x4_t e33 = vaddl_s16(vget_high_s16(in3.val[1]),
                                  vget_high_s16(in3.val[2]));

        int16x8_t o00 = vsubq_s16(in0.val[0], in0.val[3]);
        int16x8_t o01 = vsubq_s16(in0.val[1], in0.val[2]);
        int16x8_t o10 = vsubq_s16(in1.val[0], in1.val[3]);
        int16x8_t o11 = vsubq_s16(in1.val[1], in1.val[2]);
        int16x8_t o20 = vsubq_s16(in2.val[0], in2.val[3]);
        int16x8_t o21 = vsubq_s16(in2.val[1], in2.val[2]);
        int16x8_t o30 = vsubq_s16(in3.val[0], in3.val[3]);
        int16x8_t o31 = vsubq_s16(in3.val[1], in3.val[2]);

        int32x4_t r03 = rev32(e03);
        int32x4_t r02 = rev32(e02);
        int32x4_t r13 = rev32(e13);
        int32x4_t r12 = rev32(e12);
        int32x4_t r23 = rev32(e23);
        int32x4_t r22 = rev32(e22);
        int32x4_t r33 = rev32(e33);
        int32x4_t r32 = rev32(e32);

        int32x4_t ee00 = vaddq_s32(e00, r03);
        int32x4_t ee01 = vaddq_s32(e01, r02);
        int32x4_t ee10 = vaddq_s32(e10, r13);
        int32x4_t ee11 = vaddq_s32(e11, r12);
        int32x4_t ee20 = vaddq_s32(e20, r23);
        int32x4_t ee21 = vaddq_s32(e21, r22);
        int32x4_t ee30 = vaddq_s32(e30, r33);
        int32x4_t ee31 = vaddq_s32(e31, r32);

        int16x8_t eo0 = vcombine_s16(vmovn_s32(vsubq_s32(e00, r03)),
                                     vmovn_s32(vsubq_s32(e01, r02)));
        int16x8_t eo1 = vcombine_s16(vmovn_s32(vsubq_s32(e10, r13)),
                                     vmovn_s32(vsubq_s32(e11, r12)));
        int16x8_t eo2 = vcombine_s16(vmovn_s32(vsubq_s32(e20, r23)),
                                     vmovn_s32(vsubq_s32(e21, r22)));
        int16x8_t eo3 = vcombine_s16(vmovn_s32(vsubq_s32(e30, r33)),
                                     vmovn_s32(vsubq_s32(e31, r32)));

        int32x4_t r01 = rev32(ee01);
        int32x4_t r11 = rev32(ee11);
        int32x4_t r21 = rev32(ee21);
        int32x4_t r31 = rev32(ee31);

        int32x4_t eee0 = vaddq_s32(ee00, r01);
        int32x4_t eee1 = vaddq_s32(ee10, r11);
        int32x4_t eee2 = vaddq_s32(ee20, r21);
        int32x4_t eee3 = vaddq_s32(ee30, r31);

        int32x4_t eeo0 = vsubq_s32(ee00, r01);
        int32x4_t eeo1 = vsubq_s32(ee10, r11);
        int32x4_t eeo2 = vsubq_s32(ee20, r21);
        int32x4_t eeo3 = vsubq_s32(ee30, r31);

        int32x4_t t0 = vcombine_s32(vget_low_s32(eee0), vget_low_s32(eee1));
        int32x4_t t1 = vrev64q_s32(vcombine_s32(vget_high_s32(eee0),
                                                vget_high_s32(eee1)));
        int32x4_t t2 = vcombine_s32(vget_low_s32(eee2), vget_low_s32(eee3));
        int32x4_t t3 = vrev64q_s32(vcombine_s32(vget_high_s32(eee2),
                                                vget_high_s32(eee3)));

        int32x4_t eeee0 = vaddq_s32(t0, t1);
        int32x4_t eeee1 = vaddq_s32(t2, t3);

        int32x4_t eeeo0 = vsubq_s32(t0, t1);
        int32x4_t eeeo1 = vsubq_s32(t2, t3);

        odd32_sve<shift>(dst, o00, o01, o10, o11, o20, o21, o30, o31);

        for (int k = 2; k < 32; k += 4)
        {
            const int16x8_t c = vld1q_s16(&g_t32[k][0]);

            int64x2_t tt01 = x265_sdotq_lane_s16(vdupq_n_s64(0),
                                                 vcombine_s16(vget_low_s16(eo0),
                                                              vget_low_s16(eo1)), c, 0);
            int64x2_t tt23 = x265_sdotq_lane_s16(vdupq_n_s64(0),
                                                 vcombine_s16(vget_low_s16(eo2),
                                                              vget_low_s16(eo3)), c, 0);
            tt01 = x265_sdotq_lane_s16(tt01, vcombine_s16(vget_high_s16(eo0),
                                                          vget_high_s16(eo1)), c, 1);
            tt23 = x265_sdotq_lane_s16(tt23, vcombine_s16(vget_high_s16(eo2),
                                                          vget_high_s16(eo3)), c, 1);

            int32x4_t tt0123 = vcombine_s32(vmovn_s64(tt01), vmovn_s64(tt23));
            int16x4_t res = vrshrn_n_s32(tt0123, shift);
            vst1_s16(dst + k * line, res);
        }

        for (int k = 4; k < 32; k += 8)
        {
            const int32x4_t c = vld1q_s32(&t32_eeo_s32[(k / 8) * 4]);

            int32x4_t tt0 = vmulq_s32(c, eeo0);
            int32x4_t tt1 = vmulq_s32(c, eeo1);
            int32x4_t tt2 = vmulq_s32(c, eeo2);
            int32x4_t tt3 = vmulq_s32(c, eeo3);
            int32x4_t tt = vpaddq_s32(vpaddq_s32(tt0, tt1), vpaddq_s32(tt2, tt3));

            int16x4_t res = vrshrn_n_s32(tt, shift);
            vst1_s16(dst + k * line, res);
        }

        const int32x4_t c0 = vld1q_s32(t8_even[0]);
        const int32x4_t c8 = vld1q_s32(t8_even[1]);
        const int32x4_t c16 = vld1q_s32(t8_even[2]);
        const int32x4_t c24 = vld1q_s32(t8_even[3]);

        t0 = vpaddq_s32(eeee0, eeee1);
        int16x4_t res0 = vrshrn_n_s32(vmulq_s32(c0, t0), shift);
        vst1_s16(dst + 0 * line, res0);

        int16x4_t res8 = vrshrn_n_s32(vpaddq_s32(vmulq_s32(c8, eeeo0),
                                                 vmulq_s32(c8, eeeo1)), shift);
        vst1_s16(dst + 8 * line, res8);

        int16x4_t res16 = vrshrn_n_s32(vpaddq_s32(vmulq_s32(c16, eeee0),
                                                  vmulq_s32(c16, eeee1)), shift);
        vst1_s16(dst + 16 * line, res16);

        int16x4_t res24 = vrshrn_n_s32(vpaddq_s32(vmulq_s32(c24, eeeo0),
                                                  vmulq_s32(c24, eeeo1)), shift);
        vst1_s16(dst + 24 * line, res24);
#endif // X265_DEPTH == 8

        dst += 4;
    }
}

static inline void pass2Butterfly32_sve(const int16_t *src, int16_t *dst)
{
    const int shift = 11;
    const int line = 32;

    for (int i = 0; i < line; i += 4)
    {
        int16x8x4_t in0 = vld1q_s16_x4(src + (i + 0) * line);
        int16x8x4_t in1 = vld1q_s16_x4(src + (i + 1) * line);
        int16x8x4_t in2 = vld1q_s16_x4(src + (i + 2) * line);
        int16x8x4_t in3 = vld1q_s16_x4(src + (i + 3) * line);

        in0.val[2] = rev16(in0.val[2]);
        in0.val[3] = rev16(in0.val[3]);
        in1.val[2] = rev16(in1.val[2]);
        in1.val[3] = rev16(in1.val[3]);
        in2.val[2] = rev16(in2.val[2]);
        in2.val[3] = rev16(in2.val[3]);
        in3.val[2] = rev16(in3.val[2]);
        in3.val[3] = rev16(in3.val[3]);

        const int16x8_t range0 = vorrq_s16(vabdq_s16(in0.val[0], in0.val[3]),
                                          vabdq_s16(in0.val[1], in0.val[2]));
        const int16x8_t range1 = vorrq_s16(vabdq_s16(in1.val[0], in1.val[3]),
                                          vabdq_s16(in1.val[1], in1.val[2]));
        const int16x8_t range2 = vorrq_s16(vabdq_s16(in2.val[0], in2.val[3]),
                                          vabdq_s16(in2.val[1], in2.val[2]));
        const int16x8_t range3 = vorrq_s16(vabdq_s16(in3.val[0], in3.val[3]),
                                          vabdq_s16(in3.val[1], in3.val[2]));
        const int16x8_t flags = vorrq_s16(vorrq_s16(range0, range1), vorrq_s16(range2, range3));
        if (vminvq_s16(flags) >= 0)
        {
            const int16x8_t o00 = vsubq_s16(in0.val[0], in0.val[3]);
            const int16x8_t o01 = vsubq_s16(in0.val[1], in0.val[2]);
            const int16x8_t o10 = vsubq_s16(in1.val[0], in1.val[3]);
            const int16x8_t o11 = vsubq_s16(in1.val[1], in1.val[2]);
            const int16x8_t o20 = vsubq_s16(in2.val[0], in2.val[3]);
            const int16x8_t o21 = vsubq_s16(in2.val[1], in2.val[2]);
            const int16x8_t o30 = vsubq_s16(in3.val[0], in3.val[3]);
            const int16x8_t o31 = vsubq_s16(in3.val[1], in3.val[2]);
            odd32_sve<shift>(dst, o00, o01, o10, o11, o20, o21, o30, o31);
        }
        else
        {
            for (int k = 1; k < 32; k += 2)
            {
                const int16x8x2_t c01 = vld1q_s16_x2(&g_t32[k][0]);

                const int16x8_t neg_c0 = vnegq_s16(c01.val[0]);
                const int16x8_t neg_c1 = vnegq_s16(c01.val[1]);

                int64x2_t tt0 = x265_sdotq_s16(vdupq_n_s64(0), in0.val[0], c01.val[0]);
                int64x2_t tt1 = x265_sdotq_s16(vdupq_n_s64(0), in1.val[0], c01.val[0]);
                int64x2_t tt2 = x265_sdotq_s16(vdupq_n_s64(0), in2.val[0], c01.val[0]);
                int64x2_t tt3 = x265_sdotq_s16(vdupq_n_s64(0), in3.val[0], c01.val[0]);
                tt0 = x265_sdotq_s16(tt0, in0.val[1], c01.val[1]);
                tt1 = x265_sdotq_s16(tt1, in1.val[1], c01.val[1]);
                tt2 = x265_sdotq_s16(tt2, in2.val[1], c01.val[1]);
                tt3 = x265_sdotq_s16(tt3, in3.val[1], c01.val[1]);
                tt0 = x265_sdotq_s16(tt0, in0.val[3], neg_c0);
                tt1 = x265_sdotq_s16(tt1, in1.val[3], neg_c0);
                tt2 = x265_sdotq_s16(tt2, in2.val[3], neg_c0);
                tt3 = x265_sdotq_s16(tt3, in3.val[3], neg_c0);
                tt0 = x265_sdotq_s16(tt0, in0.val[2], neg_c1);
                tt1 = x265_sdotq_s16(tt1, in1.val[2], neg_c1);
                tt2 = x265_sdotq_s16(tt2, in2.val[2], neg_c1);
                tt3 = x265_sdotq_s16(tt3, in3.val[2], neg_c1);

                int32x4_t t01 = vcombine_s32(vmovn_s64(tt0), vmovn_s64(tt1));
                int32x4_t t23 = vcombine_s32(vmovn_s64(tt2), vmovn_s64(tt3));
                int16x4_t res = vrshrn_n_s32(vpaddq_s32(t01, t23), shift);
                vst1_s16(dst + k * line, res);
            }
        }

        int32x4_t e00 = vaddl_s16(vget_low_s16(in0.val[0]),
                                  vget_low_s16(in0.val[3]));
        int32x4_t e01 = vaddl_s16(vget_high_s16(in0.val[0]),
                                  vget_high_s16(in0.val[3]));
        int32x4_t e02 = vaddl_s16(vget_low_s16(in0.val[1]),
                                  vget_low_s16(in0.val[2]));
        int32x4_t e03 = vaddl_s16(vget_high_s16(in0.val[1]),
                                  vget_high_s16(in0.val[2]));

        int32x4_t e10 = vaddl_s16(vget_low_s16(in1.val[0]),
                                  vget_low_s16(in1.val[3]));
        int32x4_t e11 = vaddl_s16(vget_high_s16(in1.val[0]),
                                  vget_high_s16(in1.val[3]));
        int32x4_t e12 = vaddl_s16(vget_low_s16(in1.val[1]),
                                  vget_low_s16(in1.val[2]));
        int32x4_t e13 = vaddl_s16(vget_high_s16(in1.val[1]),
                                  vget_high_s16(in1.val[2]));

        int32x4_t e20 = vaddl_s16(vget_low_s16(in2.val[0]),
                                  vget_low_s16(in2.val[3]));
        int32x4_t e21 = vaddl_s16(vget_high_s16(in2.val[0]),
                                  vget_high_s16(in2.val[3]));
        int32x4_t e22 = vaddl_s16(vget_low_s16(in2.val[1]),
                                  vget_low_s16(in2.val[2]));
        int32x4_t e23 = vaddl_s16(vget_high_s16(in2.val[1]),
                                  vget_high_s16(in2.val[2]));

        int32x4_t e30 = vaddl_s16(vget_low_s16(in3.val[0]),
                                  vget_low_s16(in3.val[3]));
        int32x4_t e31 = vaddl_s16(vget_high_s16(in3.val[0]),
                                  vget_high_s16(in3.val[3]));
        int32x4_t e32 = vaddl_s16(vget_low_s16(in3.val[1]),
                                  vget_low_s16(in3.val[2]));
        int32x4_t e33 = vaddl_s16(vget_high_s16(in3.val[1]),
                                  vget_high_s16(in3.val[2]));

        int32x4_t r02 = rev32(e02);
        int32x4_t r03 = rev32(e03);
        int32x4_t r12 = rev32(e12);
        int32x4_t r13 = rev32(e13);
        int32x4_t r22 = rev32(e22);
        int32x4_t r23 = rev32(e23);
        int32x4_t r32 = rev32(e32);
        int32x4_t r33 = rev32(e33);

        int32x4_t ee00 = vaddq_s32(e00, r03);
        int32x4_t ee01 = vaddq_s32(e01, r02);
        int32x4_t ee10 = vaddq_s32(e10, r13);
        int32x4_t ee11 = vaddq_s32(e11, r12);
        int32x4_t ee20 = vaddq_s32(e20, r23);
        int32x4_t ee21 = vaddq_s32(e21, r22);
        int32x4_t ee30 = vaddq_s32(e30, r33);
        int32x4_t ee31 = vaddq_s32(e31, r32);

        int32x4_t eo00 = vsubq_s32(e00, r03);
        int32x4_t eo01 = vsubq_s32(e01, r02);
        int32x4_t eo10 = vsubq_s32(e10, r13);
        int32x4_t eo11 = vsubq_s32(e11, r12);
        int32x4_t eo20 = vsubq_s32(e20, r23);
        int32x4_t eo21 = vsubq_s32(e21, r22);
        int32x4_t eo30 = vsubq_s32(e30, r33);
        int32x4_t eo31 = vsubq_s32(e31, r32);

        int32x4_t r01 = rev32(ee01);
        int32x4_t r11 = rev32(ee11);
        int32x4_t r21 = rev32(ee21);
        int32x4_t r31 = rev32(ee31);

        int32x4_t eee0 = vaddq_s32(ee00, r01);
        int32x4_t eee1 = vaddq_s32(ee10, r11);
        int32x4_t eee2 = vaddq_s32(ee20, r21);
        int32x4_t eee3 = vaddq_s32(ee30, r31);

        int32x4_t eeo0 = vsubq_s32(ee00, r01);
        int32x4_t eeo1 = vsubq_s32(ee10, r11);
        int32x4_t eeo2 = vsubq_s32(ee20, r21);
        int32x4_t eeo3 = vsubq_s32(ee30, r31);

        int32x4_t t0 = vcombine_s32(vget_low_s32(eee0), vget_low_s32(eee1));
        int32x4_t t1 = vrev64q_s32(vcombine_s32(vget_high_s32(eee0),
                                                vget_high_s32(eee1)));
        int32x4_t t2 = vcombine_s32(vget_low_s32(eee2), vget_low_s32(eee3));
        int32x4_t t3 = vrev64q_s32(vcombine_s32(vget_high_s32(eee2),
                                                vget_high_s32(eee3)));

        int32x4_t eeee0 = vaddq_s32(t0, t1);
        int32x4_t eeee1 = vaddq_s32(t2, t3);

        int32x4_t eeeo0 = vsubq_s32(t0, t1);
        int32x4_t eeeo1 = vsubq_s32(t2, t3);

        for (int k = 2; k < 32; k += 4)
        {
            const int32x4_t c0 = vld1q_s32(&t32_eo_s32[(k / 4) * 8]);
            const int32x4_t c1 = vld1q_s32(&t32_eo_s32[(k / 4) * 8 + 4]);

            int32x4_t tt0 = vmulq_s32(c0, eo00);
            int32x4_t tt1 = vmulq_s32(c0, eo10);
            int32x4_t tt2 = vmulq_s32(c0, eo20);
            int32x4_t tt3 = vmulq_s32(c0, eo30);
            tt0 = vmlaq_s32(tt0, c1, eo01);
            tt1 = vmlaq_s32(tt1, c1, eo11);
            tt2 = vmlaq_s32(tt2, c1, eo21);
            tt3 = vmlaq_s32(tt3, c1, eo31);

            int32x4_t tt0123 = vpaddq_s32(vpaddq_s32(tt0, tt1), vpaddq_s32(tt2, tt3));
            int16x4_t res = vrshrn_n_s32(tt0123, shift);
            vst1_s16(dst + k * line, res);
        }

        for (int k = 4; k < 32; k += 8)
        {
            const int32x4_t c = vld1q_s32(&t32_eeo_s32[(k / 8) * 4]);

            int32x4_t tt0 = vmulq_s32(c, eeo0);
            int32x4_t tt1 = vmulq_s32(c, eeo1);
            int32x4_t tt2 = vmulq_s32(c, eeo2);
            int32x4_t tt3 = vmulq_s32(c, eeo3);

            int32x4_t tt = vpaddq_s32(vpaddq_s32(tt0, tt1), vpaddq_s32(tt2, tt3));
            int16x4_t res = vrshrn_n_s32(tt, shift);
            vst1_s16(dst + k * line, res);
        }

        const int32x4_t c0 = vld1q_s32(t8_even[0]);
        const int32x4_t c8 = vld1q_s32(t8_even[1]);
        const int32x4_t c16 = vld1q_s32(t8_even[2]);
        const int32x4_t c24 = vld1q_s32(t8_even[3]);

        t0 = vpaddq_s32(eeee0, eeee1);
        int16x4_t res0 = vrshrn_n_s32(vmulq_s32(c0, t0), shift);
        vst1_s16(dst + 0 * line, res0);

        int16x4_t res8 = vrshrn_n_s32(vpaddq_s32(vmulq_s32(c8, eeeo0),
                                                 vmulq_s32(c8, eeeo1)), shift);
        vst1_s16(dst + 8 * line, res8);

        int16x4_t res16 = vrshrn_n_s32(vpaddq_s32(vmulq_s32(c16, eeee0),
                                                  vmulq_s32(c16, eeee1)), shift);
        vst1_s16(dst + 16 * line, res16);

        int16x4_t res24 = vrshrn_n_s32(vpaddq_s32(vmulq_s32(c24, eeeo0),
                                                  vmulq_s32(c24, eeeo1)), shift);
        vst1_s16(dst + 24 * line, res24);

        dst += 4;
    }
}

}


namespace X265_NS
{
// x265 private namespace
void dct8_sve(const int16_t *src, int16_t *dst, intptr_t srcStride)
{
    const int shift_pass1 = 2 + X265_DEPTH - 8;
    const int shift_pass2 = 9;

    ALIGN_VAR_32(int16_t, coef[8 * 8]);
    ALIGN_VAR_32(int16_t, block[8 * 8]);

    for (int i = 0; i < 8; i++)
    {
        memcpy(&block[i * 8], &src[i * srcStride], 8 * sizeof(int16_t));
    }

    partialButterfly8_sve<shift_pass1, true>(block, coef);
    partialButterfly8_sve<shift_pass2, false>(coef, dst);
}

void dct16_sve(const int16_t *src, int16_t *dst, intptr_t srcStride)
{
    ALIGN_VAR_32(int16_t, coef[16 * 16]);

    pass1Butterfly16_sve(src, coef, srcStride);
    pass2Butterfly16_sve(coef, dst);
}

void dct32_sve(const int16_t *src, int16_t *dst, intptr_t srcStride)
{
    ALIGN_VAR_32(int16_t, coef[32 * 32]);

    pass1Butterfly32_sve(src, coef, srcStride);
    pass2Butterfly32_sve(coef, dst);
}

void setupDCTPrimitives_sve(EncoderPrimitives &p)
{
    p.cu[BLOCK_8x8].dct   = dct8_sve;
    p.cu[BLOCK_16x16].dct = dct16_sve;
    p.cu[BLOCK_32x32].dct = dct32_sve;
}

};
