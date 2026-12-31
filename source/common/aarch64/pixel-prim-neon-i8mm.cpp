/*****************************************************************************
 * Copyright (C) 2026 MulticoreWare, Inc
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

#include "pixel-prim.h"

#include <arm_neon.h>

using namespace X265_NS;

namespace
{
#if !HIGH_BIT_DEPTH
// Two columns of the 8-point Walsh-Hadamard matrix per USMMLA, DC last.
static const int8_t kHadamard[4][16] = {
    { 1, -1, -1,  1, -1,  1,  1, -1,  1,  1, -1, -1, -1, -1,  1,  1 },
    { 1, -1,  1, -1, -1,  1, -1,  1,  1,  1,  1,  1, -1, -1, -1, -1 },
    { 1, -1, -1,  1,  1, -1, -1,  1,  1,  1, -1, -1,  1,  1, -1, -1 },
    { 1, -1,  1, -1,  1, -1,  1, -1,  1,  1,  1,  1,  1,  1,  1,  1 }
};

template<bool residual>
#if defined(__clang__)
__attribute__((noinline))
#endif
uint16x8_t hadamard16x8_i8mm(const uint8_t *p, intptr_t stride, const uint8_t *q,
                             intptr_t qstride, int32x4_t *dc)
{
    int16x8_t a[8], b[8];
#if defined(__clang__)
#pragma clang loop unroll_count(2)
#endif
    for (int i = 0; i < 8; i++)
    {
        const uint8x16_t x = vld1q_u8(p + i * stride);
        const uint8x16_t y = residual ? vld1q_u8(q + i * qstride) : vdupq_n_u8(0);
        int32x4_t h[4];
        for (int j = 0; j < 4; j++)
        {
            const int8x16_t c = vld1q_s8(kHadamard[j]);
            h[j] = vusmmlaq_s32(vdupq_n_s32(0), x, c);
            if (residual)
                h[j] = vusmmlaq_s32(h[j], y, vnegq_s8(c));
        }
        a[i] = vuzp1q_s16(vreinterpretq_s16_s32(h[0]), vreinterpretq_s16_s32(h[1]));
        b[i] = vuzp1q_s16(vreinterpretq_s16_s32(h[2]), vreinterpretq_s16_s32(h[3]));
    }

    uint16x8_t sums[2];
    for (int j = 0; j < 2; j++)
    {
        const int16x8_t *v = j ? b : a;
        int16x8_t t[8];
        for (int i = 0; i < 8; i += 2)
            sumsubq_s16(&t[i], &t[i + 1], v[i], v[i + 1]);
        if (!residual && j)
            *dc = vaddl_high_s16(vaddq_s16(t[0], t[2]), vaddq_s16(t[4], t[6]));
        uint16x8_t m[4];
        for (int i = 0; i < 2; i++)
        {
            int16x8_t s0, d0, s1, d1;
            abssumsubq_s16(&s0, &d0, t[i], t[i + 2]);
            abssumsubq_s16(&s1, &d1, t[i + 4], t[i + 6]);
            m[i] = vreinterpretq_u16_s16(vmaxq_s16(s0, s1));
            m[i + 2] = vreinterpretq_u16_s16(vmaxq_s16(d0, d1));
        }
        sums[j] = vaddq_u16(vaddq_u16(m[0], m[1]), vaddq_u16(m[2], m[3]));
    }
    return vaddq_u16(sums[0], sums[1]);
}

static inline int pixel_sa8d_16x32_i8mm(const uint8_t *pix1, intptr_t stride_pix1,
                                        const uint8_t *pix2, intptr_t stride_pix2)
{
    uint32x4_t sums[2] = { vdupq_n_u32(0), vdupq_n_u32(0) };
    for (int i = 0; i < 32; i += 8)
    {
        const uint16x8_t val = hadamard16x8_i8mm<true>(
            pix1 + i * stride_pix1, stride_pix1, pix2 + i * stride_pix2, stride_pix2, NULL);
        sums[i / 16] = vpadalq_u16(sums[i / 16], val);
    }

    uint32x4_t pairs = vpaddq_u32(sums[0], sums[1]);
    uint32x2_t sum = vpadd_u32(vget_low_u32(pairs), vget_high_u32(pairs));
    return vaddv_u32(vrshr_n_u32(sum, 1));
}

static inline int32x4_t calc_energy_16x16_i8mm(const uint8_t *source, intptr_t sstride)
{
    int32x4_t dc0, dc1;
    const uint16x8_t top = hadamard16x8_i8mm<false>(source, sstride, NULL, 0, &dc0);
    const uint16x8_t bot = hadamard16x8_i8mm<false>(source + 8 * sstride, sstride, NULL, 0, &dc1);
    const int32x4_t dc = vshrq_n_s32(vuzp2q_s32(dc0, dc1), 2);
    const uint64x2_t t = vreinterpretq_u64_u16(top);
    const uint64x2_t b = vreinterpretq_u64_u16(bot);
    const uint16x8_t lo = vreinterpretq_u16_u64(vzip1q_u64(t, b));
    const uint16x8_t hi = vreinterpretq_u16_u64(vzip2q_u64(t, b));
    const uint32x4_t sum = vpaddlq_u16(vaddq_u16(lo, hi));
    return vsubq_s32(vreinterpretq_s32_u32(vrshrq_n_u32(sum, 1)), dc);
}

template<int w, int h>
int sa8d16x32_i8mm(const pixel *pix1, intptr_t i_pix1, const pixel *pix2, intptr_t i_pix2)
{
    int cost = 0;

    for (int y = 0; y < h; y += 32)
    {
        for (int x = 0; x < w; x += 16)
        {
            cost += pixel_sa8d_16x32_i8mm(pix1 + i_pix1 * y + x, i_pix1,
                                          pix2 + i_pix2 * y + x, i_pix2);
        }
    }
    return cost;
}

template<int size>
int psyCost_pp_i8mm(const pixel *source, intptr_t sstride, const pixel *recon,
                    intptr_t rstride)
{
    const int dim = 1 << (size + 2);
    int32x4_t totEnergy = vdupq_n_s32(0);
    for (int i = 0; i < dim; i += 16)
    {
        for (int j = 0; j < dim; j += 16)
        {
            int32x4_t sourceEnergy =
                calc_energy_16x16_i8mm(source + i * sstride + j, sstride);
            int32x4_t reconEnergy =
                calc_energy_16x16_i8mm(recon + i * rstride + j, rstride);

            totEnergy = vabaq_s32(totEnergy, sourceEnergy, reconEnergy);
        }
    }
    return vaddvq_u32(vreinterpretq_u32_s32(totEnergy));
}
#endif // !HIGH_BIT_DEPTH
}

namespace X265_NS
{
#if HIGH_BIT_DEPTH
void setupPixelPrimitives_neon_i8mm(EncoderPrimitives &)
{
}
#else // !HIGH_BIT_DEPTH
void setupPixelPrimitives_neon_i8mm(EncoderPrimitives &p)
{
    p.cu[BLOCK_32x32].sa8d = sa8d16x32_i8mm<32, 32>;
    p.cu[BLOCK_64x64].sa8d = sa8d16x32_i8mm<64, 64>;

    p.chroma[X265_CSP_I420].cu[BLOCK_64x64].sa8d = sa8d16x32_i8mm<32, 32>;

    p.chroma[X265_CSP_I422].cu[BLOCK_32x32].sa8d = sa8d16x32_i8mm<16, 32>;
    p.chroma[X265_CSP_I422].cu[BLOCK_64x64].sa8d = sa8d16x32_i8mm<32, 64>;
    p.chroma[X265_CSP_I422].cu[BLOCK_422_16x32].sa8d = sa8d16x32_i8mm<16, 32>;
    p.chroma[X265_CSP_I422].cu[BLOCK_422_32x64].sa8d = sa8d16x32_i8mm<32, 64>;

    p.cu[BLOCK_16x16].psy_cost_pp = psyCost_pp_i8mm<BLOCK_16x16>;
    p.cu[BLOCK_32x32].psy_cost_pp = psyCost_pp_i8mm<BLOCK_32x32>;
    p.cu[BLOCK_64x64].psy_cost_pp = psyCost_pp_i8mm<BLOCK_64x64>;
}
#endif // HIGH_BIT_DEPTH
}
