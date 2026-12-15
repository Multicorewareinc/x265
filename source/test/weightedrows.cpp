// SPDX-License-Identifier: GPL-2.0-or-later
// Test the exclusive-end row contract in x265 PR 1062.
#include "common.h"
#include "primitives.h"
#include "slice.h"
#include "reference.h"
#include <algorithm>
#include <cstdio>

using namespace X265_NS;

static bool checkRows(int slices, int& comparisons)
{
    x265_param p = {};
    p.sourceWidth = 64;
    p.sourceHeight = 64 * slices;
    p.maxCUSize = 64;
    p.maxSlices = slices;
    p.internalCsp = X265_CSP_I400;
    PicYuv pic;
    if (!pic.create(&p))
        return false;

    MotionReference ref;
    WeightParam wp[3] = {};
    wp[0].wtPresent = 1;
    wp[0].inputWeight = 1;
    wp[0].log2WeightDenom = 1;
    if (ref.init(&pic, wp, p) || !ref.weightBuffer[0])
    {
        pic.destroy();
        return false;
    }

    const intptr_t stride = pic.m_stride;
    pixel* dst = ref.fpelPlane[0];
    for (int y = 0; y < p.sourceHeight; ++y)
        std::fill_n(pic.m_picOrg[0] + y * stride, p.sourceWidth, pixel(2 * (y + 1) - 1));
    // Initialise the active rows plus the first row of bottom padding.
    std::fill_n(dst, stride * (p.sourceHeight + 1), pixel(0));

    // Start at the last slice. Earlier slices must still be untouched.
    const int first = slices - 1;
    ref.applyWeight(slices, first, slices, first);
    for (int y = 0; y <= p.sourceHeight; ++y)
    {
        int expected = y < first * 64 ? 0 : (y == p.sourceHeight ? y : y + 1);
        for (int x = 0; x < p.sourceWidth; ++x)
        {
            int actual = dst[y * stride + x];
            ++comparisons;
            if (actual != expected)
            {
                fprintf(stderr, "slices=%d at (%d,%d): expected %d got %d\n",
                        slices, x, y, expected, actual);
                pic.destroy();
                return false;
            }
        }
    }
    pic.destroy();
    return true;
}

int main()
{
    setupCPrimitives(primitives);
    int comparisons = 0;
    bool one = checkRows(1, comparisons);
    bool two = checkRows(2, comparisons);
    if (!one || !two || comparisons != (65 + 129) * 64)
        return 1;
    printf("Weighted rows: %d comparisons passed\n", comparisons);
    return 0;
}
