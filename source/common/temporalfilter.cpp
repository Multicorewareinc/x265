/*****************************************************************************
* Copyright (C) 2013-2021 MulticoreWare, Inc
*
 * Authors: Ashok Kumar Mishra <ashok@multicorewareinc.com>
 *
* This program is free software; you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation; either version 2 of the License, or
* (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License
* along with this program; if not, write to the Free Software
* Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02111, USA.
*
* This program is also available under a commercial proprietary license.
* For more information, contact us at license @ x265.com.
*****************************************************************************/
#include "common.h"
#include "temporalfilter.h"
#include "primitives.h"
#include "threadpool.h"
#include "frame.h"
#include "slice.h"
#include "framedata.h"
#include "analysis.h"

#include <algorithm>
#include <vector>

/* "Content not found": a reference block whose luma SSD exceeds
 * MCSTF_NOT_FOUND_FACTOR x the frame's 25th-percentile best-match SSD
 * (the noise floor; unmatched content sits far above it). Also requires
 * the MV-spread test. */
#define MCSTF_NOT_FOUND_FACTOR 32

/* Min per-ref velocity spread (1/16-pel per frame) for a high-SSD block to count as not found */
#define MCSTF_NOTFOUND_MV_SPREAD 40.0
#define MCSTF_MV_AT_REACH_PCT 20

#define MCSTF_REACH_MATCH_RATIO 1.5

using namespace X265_NS;

namespace X265_NS {

    /* MCSTF scalar fallbacks - used when the runtime CPU lacks the required ISA.*/

    static int motionErrorLumaFrac_c(
        const pixel* origOrigin, intptr_t origStride,
        const pixel* buffOrigin, intptr_t buffStride,
        int x, int y, int dx, int dy,
        int bs, int besterror, int bitDepth)
    {
        const int* xFilter = s_interpolationFilter[dx & 0xF];
        const int* yFilter = s_interpolationFilter[dy & 0xF];
        int tempArray[64 + 8][64];
        int error = 0;

        for (int y1 = 1; y1 < bs + 7; y1++)
        {
            const int yOffset = y + y1 + (dy >> 4) - 3;
            const pixel* sourceRow = buffOrigin + yOffset * buffStride;
            for (int x1 = 0; x1 < bs; x1++)
            {
                int iBase = x + x1 + (dx >> 4) - 3;
                const pixel* rowStart = sourceRow + iBase;
                int iSum = 0;
                iSum += xFilter[1] * rowStart[1];
                iSum += xFilter[2] * rowStart[2];
                iSum += xFilter[3] * rowStart[3];
                iSum += xFilter[4] * rowStart[4];
                iSum += xFilter[5] * rowStart[5];
                iSum += xFilter[6] * rowStart[6];
                tempArray[y1][x1] = iSum;
            }
        }

        const int maxSampleValue = (1 << bitDepth) - 1;
        for (int y1 = 0; y1 < bs; y1++)
        {
            const pixel* origRow = origOrigin + (y + y1) * origStride;
            for (int x1 = 0; x1 < bs; x1++)
            {
                int iSum = 0;
                iSum += yFilter[1] * tempArray[y1 + 1][x1];
                iSum += yFilter[2] * tempArray[y1 + 2][x1];
                iSum += yFilter[3] * tempArray[y1 + 3][x1];
                iSum += yFilter[4] * tempArray[y1 + 4][x1];
                iSum += yFilter[5] * tempArray[y1 + 5][x1];
                iSum += yFilter[6] * tempArray[y1 + 6][x1];
                iSum = (iSum + (1 << 11)) >> 12;
                iSum = iSum < 0 ? 0 : (iSum > maxSampleValue ? maxSampleValue : iSum);

                int diff = iSum - origRow[x + x1];
                error += diff * diff;
            }
            if (error > besterror)
                return error;
        }
        return error;
    }

    static int motionErrorLumaInt_c(const pixel* fenc, intptr_t fencStride, const pixel* ref, intptr_t refStride, int bs)
    {
        int error = 0;
        for (int y1 = 0; y1 < bs; y1++, fenc += fencStride, ref += refStride)
        {
            for (int x1 = 0; x1 < bs; x1++)
            {
                int diff = fenc[x1] - ref[x1];
                error += diff * diff;
            }
        }
        return error;
    }

    static int motionSearchLumaFrac_c(
        const pixel* origOrigin, intptr_t origStride,
        const pixel* buffOrigin, intptr_t buffStride,
        int x, int y, int cx, int cy, int range,
        int bs, int leastError, int bitDepth, MV* bestMv)
    {
        X265_CHECK(range <= MCSTF_FRAC_MAX_RANGE && bs <= 16, "unsupported fractional search\n");

        /* The window spans at most two integer rows (range < 16), so one horizontal pass per
         * column position covers every row position: temp row t holds source row y + t + baseDy - 3 */
        const int baseDy = (cy - range) >> 4;
        const int numRows = bs + 5 + ((cy + range) >> 4) - baseDy;
        int tempArray[2 * MCSTF_FRAC_MAX_RANGE + 1][16 + 8][16];

        for (int i = 0; i <= 2 * range; i++)
        {
            const int dx = cx - range + i;
            const int* xFilter = s_interpolationFilter[dx & 0xF];
            for (int t = 1; t <= numRows; t++)
            {
                const pixel* sourceRow = buffOrigin + (y + t + baseDy - 3) * buffStride;
                for (int x1 = 0; x1 < bs; x1++)
                {
                    const pixel* rowStart = sourceRow + x + x1 + (dx >> 4) - 3;
                    int iSum = 0;
                    iSum += xFilter[1] * rowStart[1];
                    iSum += xFilter[2] * rowStart[2];
                    iSum += xFilter[3] * rowStart[3];
                    iSum += xFilter[4] * rowStart[4];
                    iSum += xFilter[5] * rowStart[5];
                    iSum += xFilter[6] * rowStart[6];
                    tempArray[i][t][x1] = iSum;
                }
            }
        }

        const int maxSampleValue = (1 << bitDepth) - 1;
        for (int dy = cy - range; dy <= cy + range; dy++)
        {
            const int* yFilter = s_interpolationFilter[dy & 0xF];
            const int rowOffset = (dy >> 4) - baseDy;
            for (int i = 0; i <= 2 * range; i++)
            {
                int (*temp)[16] = tempArray[i] + rowOffset;
                int error = 0;
                for (int y1 = 0; y1 < bs && error <= leastError; y1++)
                {
                    const pixel* origRow = origOrigin + (y + y1) * origStride;
                    for (int x1 = 0; x1 < bs; x1++)
                    {
                        int iSum = 0;
                        iSum += yFilter[1] * temp[y1 + 1][x1];
                        iSum += yFilter[2] * temp[y1 + 2][x1];
                        iSum += yFilter[3] * temp[y1 + 3][x1];
                        iSum += yFilter[4] * temp[y1 + 4][x1];
                        iSum += yFilter[5] * temp[y1 + 5][x1];
                        iSum += yFilter[6] * temp[y1 + 6][x1];
                        iSum = (iSum + (1 << 11)) >> 12;
                        iSum = iSum < 0 ? 0 : (iSum > maxSampleValue ? maxSampleValue : iSum);

                        int diff = iSum - origRow[x + x1];
                        error += diff * diff;
                    }
                }
                if (error < leastError)
                {
                    bestMv->set(cx - range + i, dy);
                    leastError = error;
                }
            }
        }
        return leastError;
    }

    static void applyMotion_c(
        const pixel* pSrcImage, int srcStride,
        pixel* pDstImage, int dstStride,
        int width, int height,
        int blockSizeX, int blockSizeY,
        uint32_t mvsStride, const MV* mvs,
        int csx, int csy,
        int blockRow, int rowSize, int vShift)
    {
        static const int numFilterTaps = 7;
        static const int centreTapOffset = 3;
        const int maxValue = (1 << X265_DEPTH) - 1;

        const int blkRowStart = (!rowSize) ? 0 : (blockRow * rowSize) >> vShift;
        const int blkRowEnd   = (!rowSize) ? height : X265_MIN((blockRow * rowSize + rowSize) >> vShift, height);
        int       blockNumY   = (!rowSize) ? 0 : blkRowStart / blockSizeY;

        for (int y = blkRowStart;
            y + blockSizeY <= blkRowEnd;
            y += blockSizeY, blockNumY++)
        {
            for (int x = 0, blockNumX = 0;
                x + blockSizeX <= width;
                x += blockSizeX, blockNumX++)
            {
                const int mvIdx = blockNumY * (int)mvsStride + blockNumX;
                const MV& mv = mvs[mvIdx];

                const int dx = mv.x >> csx;
                const int dy = mv.y >> csy;
                const int xInt = mv.x >> (4 + csx);
                const int yInt = mv.y >> (4 + csy);

                const int* xFilter = s_interpolationFilter[dx & 0xf];
                const int* yFilter = s_interpolationFilter[dy & 0xf];

                int tempArray[8 + numFilterTaps][8];

                for (int by = 1; by < blockSizeY + numFilterTaps; by++)
                {
                    const int yOffset = y + by + yInt - centreTapOffset;
                    const pixel* sourceRow = pSrcImage + yOffset * srcStride;

                    for (int bx = 0; bx < blockSizeX; bx++)
                    {
                        int iBase = x + bx + xInt - centreTapOffset;
                        const pixel* rowStart = sourceRow + iBase;

                        int iSum = 0;
                        iSum += xFilter[1] * rowStart[1];
                        iSum += xFilter[2] * rowStart[2];
                        iSum += xFilter[3] * rowStart[3];
                        iSum += xFilter[4] * rowStart[4];
                        iSum += xFilter[5] * rowStart[5];
                        iSum += xFilter[6] * rowStart[6];

                        tempArray[by][bx] = iSum;
                    }
                }

                pixel* pDstRow = pDstImage + y * dstStride;

                for (int by = 0; by < blockSizeY; by++, pDstRow += dstStride)
                {
                    pixel* pDstPel = pDstRow + x;

                    for (int bx = 0; bx < blockSizeX; bx++, pDstPel++)
                    {
                        int iSum = 0;

                        iSum += yFilter[1] * tempArray[by + 1][bx];
                        iSum += yFilter[2] * tempArray[by + 2][bx];
                        iSum += yFilter[3] * tempArray[by + 3][bx];
                        iSum += yFilter[4] * tempArray[by + 4][bx];
                        iSum += yFilter[5] * tempArray[by + 5][bx];
                        iSum += yFilter[6] * tempArray[by + 6][bx];

                        iSum = (iSum + (1 << 11)) >> 12;
                        iSum = iSum < 0 ? 0 : (iSum > maxValue ? maxValue : iSum);

                        *pDstPel = (pixel)iSum;
                    }
                }
            }
        }
    }

    static void computeBlockStats_c(
        const pixel* srcPel, intptr_t srcStride,
        const pixel* refPel, intptr_t refStride,
        int blkSize, int* outVariance, int* outDiffsum)
    {
        int variance = 0, diffsum = 0;
        for (int y1 = 0; y1 < blkSize; y1++)
        {
            for (int x1 = 0; x1 < blkSize; x1++)
            {
                int diff = *(srcPel + srcStride * y1 + x1)
                    - *(refPel + refStride * y1 + x1);
                variance += diff * diff;
                if (x1 != blkSize - 1)
                {
                    int diffR = *(srcPel + srcStride * y1 + x1 + 1)
                        - *(refPel + refStride * y1 + x1 + 1);
                    diffsum += (diffR - diff) * (diffR - diff);
                }
                if (y1 != blkSize - 1)
                {
                    int diffD = *(srcPel + srcStride * (y1 + 1) + x1)
                        - *(refPel + refStride * (y1 + 1) + x1);
                    diffsum += (diffD - diff) * (diffD - diff);
                }
            }
        }
        *outVariance = variance;
        *outDiffsum = diffsum;
    }

    static void bilateralFilter_c(
        const pixel* srcBlk, intptr_t srcStride,
        int             numRefs,
        const pixel* const* refBlks,
        const intptr_t* refStrides,
        const double* vww,
        const double* vsw,
        double          bdw,
        double          maxSample,
        int             blkSize,
        pixel* dstBlk, intptr_t dstStride)
    {
        for (int y = 0; y < blkSize; y++)
        {
            for (int x = 0; x < blkSize; x++)
            {
                const int orgVal = (int)srcBlk[y * srcStride + x];
                double temporalWeightSum = 1.0;
                double newVal = (double)orgVal;
                for (int i = 0; i < numRefs; i++)
                {
                    const int refVal = (int)refBlks[i][y * refStrides[i] + x];
                    double diff = (double)(refVal - orgVal) * bdw;
                    double diffSq = diff * diff;
                    const double weight = vww[i] * exp(-diffSq / vsw[i]);
                    newVal += weight * refVal;
                    temporalWeightSum += weight;
                }
                newVal /= temporalWeightSum;
                double sampleVal = round(newVal);
                sampleVal = (sampleVal < 0 ? 0 : (sampleVal > maxSample ? maxSample : sampleVal));
                dstBlk[y * dstStride + x] = (pixel)sampleVal;
            }
        }
    }

    /* Global MCSTF primitives table */
    MCSTFPrimitives mcstfPrim;

    void setupMCSTFPrimitives_scalar(MCSTFPrimitives& p)
    {
        p.motionErrorLumaFrac = motionErrorLumaFrac_c;
        p.motionErrorLumaInt = motionErrorLumaInt_c;
        p.motionSearchLumaFrac = motionSearchLumaFrac_c;
        p.applyMotion = applyMotion_c;
        p.computeBlockStats = computeBlockStats_c;
        p.bilateralFilter = bilateralFilter_c;
    }
}/* namespace X265_NS */

void OrigPicBuffer::addPicture(Frame* inFrame)
{
    m_mcstfPicList.pushFrontMCSTF(*inFrame);
}

void OrigPicBuffer::addEncPicture(Frame* inFrame)
{
    m_mcstfOrigPicFreeList.pushFrontMCSTF(*inFrame);
}

void OrigPicBuffer::addEncPictureToPicList(Frame* inFrame)
{
    m_mcstfOrigPicList.pushFrontMCSTF(*inFrame);
}

OrigPicBuffer::~OrigPicBuffer()
{
    while (!m_mcstfOrigPicList.empty())
    {
        Frame* curFrame = m_mcstfOrigPicList.popBackMCSTF();
        curFrame->destroy();
        delete curFrame;
    }

    while (!m_mcstfOrigPicFreeList.empty())
    {
        Frame* curFrame = m_mcstfOrigPicFreeList.popBackMCSTF();
        curFrame->destroy();
        delete curFrame;
    }
}

void OrigPicBuffer::setOrigPicList(Frame* inFrame, int frameCnt)
{
    Slice* slice = inFrame->m_encData->m_slice;
    uint8_t j = 0;
    for (int iterPOC = (inFrame->m_poc - inFrame->m_mcstf->m_range);
        iterPOC <= (inFrame->m_poc + inFrame->m_mcstf->m_range); iterPOC++)
    {
        if (iterPOC != inFrame->m_poc)
        {
            if (iterPOC < 0)
                continue;
            if (iterPOC >= frameCnt)
                break;

            Frame *iterFrame = m_mcstfPicList.getPOCMCSTF(iterPOC);
            X265_CHECK(iterFrame, "Reference frame not found in OPB");
            if (iterFrame != NULL)
            {
                slice->m_mcstfRefFrameList[1][j] = iterFrame;
                iterFrame->m_refPicCnt[1]--;
            }

            iterFrame = m_mcstfOrigPicList.getPOCMCSTF(iterPOC);
            if (iterFrame != NULL)
            {

                slice->m_mcstfRefFrameList[1][j] = iterFrame;

                iterFrame->m_refPicCnt[1]--;
                Frame *cFrame = m_mcstfOrigPicList.getPOCMCSTF(inFrame->m_poc);
                X265_CHECK(cFrame, "Reference frame not found in encoded OPB");
                cFrame->m_refPicCnt[1]--;
            }
            j++;
        }
    }
}

void OrigPicBuffer::recycleOrigPicList()
{
    Frame *iterFrame = m_mcstfPicList.first();

    while (iterFrame)
    {
        Frame *curFrame = iterFrame;
        iterFrame = iterFrame->m_nextMCSTF;
        if (!curFrame->m_refPicCnt[1])
        {
            m_mcstfPicList.removeMCSTF(*curFrame);
            iterFrame = m_mcstfPicList.first();
        }
    }

    iterFrame = m_mcstfOrigPicList.first();

    while (iterFrame)
    {
        Frame *curFrame = iterFrame;
        iterFrame = iterFrame->m_nextMCSTF;
        if (!curFrame->m_refPicCnt[1])
        {
            m_mcstfOrigPicList.removeMCSTF(*curFrame);
            *curFrame->m_isSubSampled = false;
            m_mcstfOrigPicFreeList.pushFrontMCSTF(*curFrame);
            iterFrame = m_mcstfOrigPicList.first();
        }
    }
}

void OrigPicBuffer::addPictureToFreelist(Frame* inFrame)
{
    m_mcstfOrigPicFreeList.pushBack(*inFrame);
}

TemporalFilter::TemporalFilter()
{
    m_sourceWidth = 0;
    m_sourceHeight = 0,
    m_QP = 0;
    m_sliceTypeConfig = 3;
    m_numRef = 0;

    m_range = 2;
    m_chromaFactor = 0.55;
    m_sigmaMultiplier = 9.0;
    m_sigmaZeroPoint = 10.0;
    m_overallStrength = 0.95;
    m_notFoundSsd = 0;
    memset(m_refUntracked, 0, sizeof(m_refUntracked));
    m_metld = NULL;
    m_blockVariance = NULL;
    m_blockVarStride = 0;
    m_blockGridStride = 0;
    m_blockGridRows = 0;
}

TemporalFilter::~TemporalFilter()
{
    if (m_metld)
        delete m_metld;
    X265_FREE(m_blockVariance);
}

void TemporalFilter::init(const x265_param* param)
{
    m_param = param;
    m_bitDepth = param->internalBitDepth;
    m_sourceWidth = param->sourceWidth;
    m_sourceHeight = param->sourceHeight;
    m_internalCsp = param->internalCsp;
    m_numComponents = (m_internalCsp != X265_CSP_I400) ? MAX_NUM_COMPONENT : 1;

    m_metld = new MotionEstimatorTLD;

    /* one entry per motionEstimationLumaDoubleRes block (half the ME block size) */
    const int varBlockSize = m_metld->m_blockSize / 2;
    m_blockVarStride = m_sourceWidth / varBlockSize;
    m_blockVariance = X265_MALLOC(double, m_blockVarStride * (m_sourceHeight / varBlockSize));

    /* mvs, error and ssd are indexed per 8x8 luma block, also by the chroma planes in
     * bilateralFilterCore. The grid is sized for the larger of that and the 4x4 chroma
     * block grid, which 4:2:2 and 4:4:4 used to index; only the luma part is read. */
    m_blockGridStride = m_sourceWidth / 8;
    m_blockGridRows = m_sourceHeight / 8;
    if (m_numComponents > 1)
    {
        const int csx = CHROMA_H_SHIFT(m_internalCsp);
        const int csy = CHROMA_V_SHIFT(m_internalCsp);
        m_blockGridStride = X265_MAX(m_blockGridStride, (uint32_t)((m_sourceWidth >> csx) / 4));
        m_blockGridRows = X265_MAX(m_blockGridRows, (uint32_t)((m_sourceHeight >> csy) / 4));
    }
}

int TemporalFilter::createRefPicInfo(TemporalFilterRefPicInfo* refFrame)
{
    const uint32_t numBlocks = m_blockGridStride * m_blockGridRows;
    const uint32_t numBlocks16 = (m_sourceWidth / 16) * (m_sourceHeight / 16);

    // cppcheck-suppress cstyleCast
    CHECKED_MALLOC_ZERO(refFrame->mvs, MV, numBlocks);
    refFrame->mvsStride = m_blockGridStride;
    // cppcheck-suppress cstyleCast
    CHECKED_MALLOC_ZERO(refFrame->mvs0, MV, numBlocks16);
    refFrame->mvsStride0 = m_sourceWidth / 16;
    // cppcheck-suppress cstyleCast
    CHECKED_MALLOC_ZERO(refFrame->mvs1, MV, numBlocks16);
    refFrame->mvsStride1 = m_sourceWidth / 16;
    // cppcheck-suppress cstyleCast
    CHECKED_MALLOC_ZERO(refFrame->mvs2, MV, numBlocks16);
    refFrame->mvsStride2 = m_sourceWidth / 16;

    // cppcheck-suppress cstyleCast
    CHECKED_MALLOC_ZERO(refFrame->error, int, numBlocks);
    // cppcheck-suppress cstyleCast
    CHECKED_MALLOC_ZERO(refFrame->ssd, int, numBlocks);

    refFrame->slicetype = X265_TYPE_AUTO;

    return 1;
fail:
    return 0;
}

void TemporalFilter::resetRefPicInfo(TemporalFilterRefPicInfo* refFrame)
{
    const uint32_t numBlocks = m_blockGridStride * m_blockGridRows;
    const uint32_t numBlocks16 = (m_sourceWidth / 16) * (m_sourceHeight / 16);

    memset(refFrame->mvs0, 0, sizeof(MV) * numBlocks16);
    memset(refFrame->mvs1, 0, sizeof(MV) * numBlocks16);
    memset(refFrame->mvs2, 0, sizeof(MV) * numBlocks16);
    memset(refFrame->mvs, 0, sizeof(MV) * numBlocks);
    memset(refFrame->error, 0, sizeof(int) * numBlocks);
    memset(refFrame->ssd, 0, sizeof(int) * numBlocks);
}

int MotionEstimatorTLD::motionErrorLumaSSD(pixel* src,
    int stride,
    pixel* buf,
    int x,
    int y,
    int dx,
    int dy,
    int bs,
    int besterror)
{

    pixel* origOrigin = src;
    intptr_t origStride = stride;
    pixel *buffOrigin = buf;
    intptr_t buffStride = stride;
    int error = 0;// dx * 10 + dy * 10;
    if (((dx | dy) & 0xF) == 0)
    {
        dx /= m_motionVectorFactor;
        dy /= m_motionVectorFactor;

        const pixel* bufferRowStart = buffOrigin + (y + dy) * buffStride + (x + dx);
        error = mcstfPrim.motionErrorLumaInt(me.fencPUYuv.m_buf[0], FENC_STRIDE, bufferRowStart, buffStride, bs);
        if (error > besterror)
        {
            return error;
        }
    }
    else
    {
        error = mcstfPrim.motionErrorLumaFrac(
            origOrigin, origStride, buffOrigin, buffStride,
            x, y, dx, dy, bs, besterror, m_bitDepth);
        if (error > besterror) return error;
    }
    return error;
}

void TemporalFilter::applyMotion(MV *mvs, uint32_t mvsStride, PicYuv *input, PicYuv *output, const int blockRow, const int rowSize)
{
    static const int lumaBlockSize = 8;
    int srcStride = 0;
    int dstStride = 0;
    int csx = 0, csy = 0;
    for (int c = 0; c < m_numComponents; c++)
    {

        const pixel* pSrcImage = input->m_picOrg[c];
        pixel* pDstImage = output->m_picOrg[c];

        if (!c)
        {
            srcStride = (int)input->m_stride;
            dstStride = (int)output->m_stride;
        }
        else
        {
            srcStride = (int)input->m_strideC;
            dstStride = (int)output->m_strideC;
            csx = CHROMA_H_SHIFT(m_internalCsp);
            csy = CHROMA_V_SHIFT(m_internalCsp);
        }
        const int blockSizeX = lumaBlockSize >> csx;
        const int blockSizeY = lumaBlockSize >> csy;
        const int height = input->m_picHeight >> csy;
        const int width = input->m_picWidth >> csx;

        const int vShift = (!c) ? 0 : csy;

        mcstfPrim.applyMotion(pSrcImage, srcStride, pDstImage, dstStride, width, height, blockSizeX, blockSizeY, mvsStride, mvs, csx, csy, blockRow, rowSize, vShift);
    }
}

void TemporalFilter::bilateralFilterCore(Frame* frame, TemporalFilterRefPicInfo* m_mcstfRefList, PicYuv** compensatedPics, int numRefs, int blockRow, int rowSize)
{

    int refStrengthRow = 0;

    const double lumaSigmaSq = (m_QP - m_sigmaZeroPoint) * (m_QP - m_sigmaZeroPoint) * m_sigmaMultiplier;
    const double chromaSigmaSq = 30 * 30;
    PicYuv* orgPic = frame->m_fencPic;
    const int atReach = m_metld->searchReach() - m_metld->m_motionVectorFactor;

    /* only the rows compensated here are read below, so compensatedPics never leak another frame's pixels */
    for (int i = 0; i < numRefs; i++)
        applyMotion(m_mcstfRefList[i].mvs, m_mcstfRefList[i].mvsStride, m_mcstfRefList[i].picBuffer, compensatedPics[i], blockRow, rowSize);

    for (int c = 0; c < m_numComponents; c++)
    {
        const int csx = (!c) ? 0 : CHROMA_H_SHIFT(m_internalCsp);
        const int csy = (!c) ? 0 : CHROMA_V_SHIFT(m_internalCsp);
        const int height = (!c) ? orgPic->m_picHeight : orgPic->m_picHeight >> csy;
        const int width = (!c) ? orgPic->m_picWidth : orgPic->m_picWidth >> csx;
        pixel* srcPelPlane = orgPic->m_picOrg[c];
        const intptr_t srcStride = (!c) ? orgPic->m_stride : (intptr_t)orgPic->m_strideC;

        const double sigmaSq = (!c) ? lumaSigmaSq : chromaSigmaSq;
        /* zero sigma (luma at QP == m_sigmaZeroPoint): filtering is a no-op, and
         * exp(-diffSq / vsw) would be 0/0 = NaN for pixels equal to the reference */
        if (sigmaSq <= 0)
            continue;

        const double weightScaling = m_overallStrength * ((!c) ? 0.4 : m_chromaFactor);
        const double maxSampleValue = (1 << m_bitDepth) - 1;
        const double bitDepthDiffWeighting = 1024.0 / (maxSampleValue + 1);
        const int blkSize = (!c) ? 8 : 4;

        const int vShift = (!c) ? 0 : csy;
        const int planeRowStart = (!rowSize) ? 0 : (blockRow * rowSize) >> vShift;
        const int planeRowEnd =  (!rowSize) ? height : X265_MIN((blockRow * rowSize + rowSize) >> vShift, height);
        const int blkRowStart = (planeRowStart / blkSize) * blkSize;
        const int blkRowEnd = X265_MIN(((planeRowEnd + blkSize - 1) / blkSize) * blkSize, height);

        for (int by = blkRowStart; by + blkSize <= blkRowEnd; by += blkSize)
        {
            for (int bx = 0; bx + blkSize <= width; bx += blkSize)
            {
                const pixel* srcPel = srcPelPlane + by * srcStride + bx;
                /* mvs, error and ssd come from the luma motion search: index them by the
                 * co-located 8x8 luma block, whatever the plane's block size and subsampling */
                const int lumaBlkRow = (by << csy) / 8;
                const int lumaBlkCol = (bx << csx) / 8;

                // Step 1: noise computation via SIMD primitive
                /* Per block scratch: the row jobs run in parallel and, with 4:2:2 or 4:4:4
                 * chroma, a job's chroma blocks map onto other jobs' rows of any shared grid. */
                int blockNoise[MCSTF_MAX_REFS];
                double minError = DBL_MAX;
                for (int i = 0; i < numRefs; i++)
                {
                    TemporalFilterRefPicInfo* refPicInfo = &m_mcstfRefList[i];
                    const intptr_t refStride = (!c) ? compensatedPics[i]->m_stride
                        : compensatedPics[i]->m_strideC;
                    const pixel* refPel = compensatedPics[i]->m_picOrg[c]
                        + by * refStride + bx;

                    int iVariance = 0, iDiffsum = 0;
                    mcstfPrim.computeBlockStats(
                        srcPel, srcStride, refPel, refStride,
                        blkSize, &iVariance, &iDiffsum);

                    const int cntV = blkSize * blkSize;
                    const int cntD = 2 * cntV - blkSize - blkSize;
                    blockNoise[i] = (int)round((15.0 * cntD / cntV * iVariance + 5.0) / (iDiffsum + 5.0));
                    /* an unused reference must not scale the weights of the others */
                    if (!m_refUntracked[i])
                        minError = X265_MIN(minError, (double)refPicInfo->error[lumaBlkRow * refPicInfo->mvsStride + lumaBlkCol]);
                }

                // Step 2: pre-compute vww / vsw (block-level)
                double vww[MCSTF_MAX_REFS] = {};
                double vsw[MCSTF_MAX_REFS] = {};

                 /* motion reliability for this block: spread of per-frame velocity (mv / origOffset)
                 * across references, read from the co-located luma 8x8 block. ~0 for static or a
                 * coherent pan (grain/detail -> keep filtering), large when motion search could not
                 * track the block (ghost/incorrect blend -> allow the not-found test to drop it). */
                double vsumx = 0, vsumy = 0, vsqx = 0, vsqy = 0;
                int vn = 0;
                for (int i = 0; i < numRefs; i++)
                {
                    TemporalFilterRefPicInfo *rp = &m_mcstfRefList[i];
                    if (!rp->origOffset || m_refUntracked[i]) continue;
                    const int li = lumaBlkRow * rp->mvsStride + lumaBlkCol;
                    const double vx = (double)rp->mvs[li].x / rp->origOffset;
                    const double vy = (double)rp->mvs[li].y / rp->origOffset;
                    vsumx += vx;
                    vsumy += vy;
                    vsqx += vx * vx;
                    vsqy += vy * vy;
                    vn++;
                }
                double mvSpread = 0;
                if (vn > 1)
                {
                    const double mx = vsumx / vn, my = vsumy / vn;
                    mvSpread = sqrt(X265_MAX(0.0, vsqx / vn - mx * mx) + X265_MAX(0.0, vsqy / vn - my * my));
                }

                for (int i = 0; i < numRefs; i++)
                {
                    TemporalFilterRefPicInfo* refPicInfo = &m_mcstfRefList[i];
                    const int error = refPicInfo->error[lumaBlkRow * refPicInfo->mvsStride + lumaBlkCol];
                    const int noise = blockNoise[i];
                    const int index = X265_MIN(3, std::abs(refPicInfo->origOffset) - 1);
                    double ww = 1, sw = 1;
                    ww *= (noise < 25) ? 1 : 1.2;
                    sw *= (noise < 25) ? 1.3 : 0.8;
                    ww *= (error < 50) ? 1.2 : ((error > 100) ? 0.8 : 1);
                    sw *= (error < 50) ? 1.3 : 1;
                    ww *= ((minError + 1) / (error + 1));

                    const int ssdIdx = lumaBlkRow * refPicInfo->mvsStride + lumaBlkCol;
                    /* with <2 usable references mvSpread fall back to
                     * reference's own MV pinned at the search reach. */
                    bool motionUnreliable;
                    if (vn > 1)
                        motionUnreliable = mvSpread > MCSTF_NOTFOUND_MV_SPREAD;
                    else
                    {
                        const MV& mv = refPicInfo->mvs[ssdIdx];
                        motionUnreliable = abs(mv.x) >= atReach || abs(mv.y) >= atReach;
                    }
                    if (m_notFoundSsd && refPicInfo->ssd[ssdIdx] > m_notFoundSsd && motionUnreliable)
                        ww = 0;
                    if (m_refUntracked[i])
                        ww = 0;
                    vww[i] = weightScaling * s_refStrengths[refStrengthRow][index] * ww;
                    vsw[i] = 2 * sw * sigmaSq;
                }

                //  Step 3: pixel filtering via SIMD primitive
                const pixel* refBlkPtrs[MCSTF_MAX_REFS];
                intptr_t     refBlkStrides[MCSTF_MAX_REFS];
                for (int i = 0; i < numRefs; i++)
                {
                    refBlkStrides[i] = (!c) ? compensatedPics[i]->m_stride
                        : compensatedPics[i]->m_strideC;
                    refBlkPtrs[i] = compensatedPics[i]->m_picOrg[c]
                        + by * refBlkStrides[i] + bx;
                }
                mcstfPrim.bilateralFilter(srcPel, srcStride, numRefs, refBlkPtrs, refBlkStrides, vww, vsw, bitDepthDiffWeighting, maxSampleValue,
                    blkSize, srcPelPlane + by * srcStride + bx, srcStride);
            }
        }
    }
}

void TemporalFilter::computeNotFoundThreshold(Frame* frame, TemporalFilterRefPicInfo* mcstfRefList, int numRef)
{
    const int blkSize = 8;  /* the luma block of motionEstimationLumaDoubleRes */
    const int blocksX = frame->m_fencPic->m_picWidth / blkSize;
    const int blocksY = frame->m_fencPic->m_picHeight / blkSize;
    const uint32_t stride = mcstfRefList[0].mvsStride;

    std::vector<int> bestSsd;
    bestSsd.reserve((size_t)blocksX * blocksY);
    for (int by = 0; by < blocksY; by++)
    {
        for (int bx = 0; bx < blocksX; bx++)
        {
            int best = INT_MAX;
            for (int i = 0; i < numRef; i++)
                if (!m_refUntracked[i])
                    best = X265_MIN(best, mcstfRefList[i].ssd[by * stride + bx]);
            bestSsd.push_back(best);
        }
    }

    if (bestSsd.empty())
    {
        m_notFoundSsd = 0;
        return;
    }

    std::vector<int>::iterator q = bestSsd.begin() + bestSsd.size() / 4;
    std::nth_element(bestSsd.begin(), q, bestSsd.end());
    const int64_t matchSsd = *q;

    const int64_t floorSsd = (int64_t)(blkSize * blkSize) * (4LL << (2 * (m_bitDepth - 8)));
    m_notFoundSsd = X265_MAX(MCSTF_NOT_FOUND_FACTOR * matchSsd, floorSsd);
}

int TemporalFilter::markUntrackedRefs(Frame *frame, TemporalFilterRefPicInfo *mcstfRefList, int numRef)
{
    const int blkSize = 8; /* the luma block of motionEstimationLumaDoubleRes */
    const int blocksX = frame->m_fencPic->m_picWidth / blkSize;
    const int blocksY = frame->m_fencPic->m_picHeight / blkSize;
    const int numBlocks = blocksX * blocksY;
    const int atReach = m_metld->searchReach() - m_metld->m_motionVectorFactor; /* within one pel of it */
    double reachPct[MCSTF_MAX_REFS];
    int medianSsd[MCSTF_MAX_REFS];
    std::vector<int> ssd(numBlocks);

    int bestSsd = INT_MAX; /* best median SSD among the references under the share */
    for (int i = 0; i < numRef; i++)
    {
        const TemporalFilterRefPicInfo &ref = mcstfRefList[i];
        int count = 0;
        for (int by = 0; by < blocksY; by++)
        {
            for (int bx = 0; bx < blocksX; bx++)
            {
                const MV &mv = ref.mvs[by * ref.mvsStride + bx];
                count += abs(mv.x) >= atReach || abs(mv.y) >= atReach;
                ssd[by * blocksX + bx] = ref.ssd[by * ref.mvsStride + bx];
            }
        }
        std::nth_element(ssd.begin(), ssd.begin() + numBlocks / 2, ssd.end());
        medianSsd[i] = ssd[numBlocks / 2];
        reachPct[i] = 100.0 * count / numBlocks;
        m_refUntracked[i] = count * 100 > numBlocks * MCSTF_MV_AT_REACH_PCT;
        if (!m_refUntracked[i])
            bestSsd = X265_MIN(bestSsd, medianSsd[i]);
    }

    int numTracked = 0;
    for (int i = 0; i < numRef; i++)
    {
        if (m_refUntracked[i] && bestSsd != INT_MAX && medianSsd[i] <= MCSTF_REACH_MATCH_RATIO * bestSsd)
        {
            m_refUntracked[i] = false;
            x265_log(frame->m_param, X265_LOG_DEBUG, "MCSTF: POC %d reference %+d kept, %.1f%% of MVs at the search reach, median SSD %.2fx the best\n",
                     frame->m_poc, mcstfRefList[i].origOffset, reachPct[i], (double)medianSsd[i] / X265_MAX(bestSsd, 1));
        }
        if (m_refUntracked[i])
            x265_log(frame->m_param, X265_LOG_DEBUG, "MCSTF: POC %d reference %+d not used, %.1f%% of MVs at the search reach\n",
                     frame->m_poc, mcstfRefList[i].origOffset, reachPct[i]);
        else
            numTracked++;
    }
    return numTracked;
}

//  Splits the frame into 64-row blocks, dispatches jobs to the threadpool via BilateralFilterGroup, then returns.
void TemporalFilter::bilateralFilter(Frame* curFrame, TemporalFilterRefPicInfo* mcstfRefList, PicYuv** compensatedPics, ThreadPool* pool)
{
    const int numRef       = curFrame->m_mcstf->m_numRef;
    const int rowSize      = 64;
    const int frameHeight  = curFrame->m_fencPic->m_picHeight;
    const int numBlockRows = (frameHeight + rowSize - 1) / rowSize;

    if (numRef == 0)
        return;

    if (!markUntrackedRefs(curFrame, mcstfRefList, numRef))
        return;

    computeNotFoundThreshold(curFrame, mcstfRefList, numRef);

    if (!pool)
    {
        bilateralFilterCore(curFrame, mcstfRefList, compensatedPics, numRef, 0, 0);
        return;
    }

    BilateralFilterGroup filterGroup(*this, pool);

    for (int row = 0; row < numBlockRows; row++)
        filterGroup.add(curFrame, mcstfRefList, compensatedPics, numRef, row, rowSize);

    filterGroup.finishBatch();
}

void MotionEstimatorTLD::motionEstimationLuma(MV *mvs, uint32_t mvStride, pixel* src,int stride, int height, int width, pixel* buf,
                                              int row, const int rowSize, const MV* previous, uint32_t prevMvStride, int factor)
{

    int range = m_searchRange;
    int stepSize, blockSize;

    stepSize = blockSize = m_blockSize;

    const int origWidth = width;
    const int origHeight = height;
    int rowStart = row * rowSize;

    if (rowStart > height)
        return;

    int rowEnd = (!rowSize) ? height : X265_MIN(rowStart + rowSize, height);
    int error;

    for (int blockY = rowStart; blockY + blockSize <= rowEnd; blockY += stepSize)
    {
        for (int blockX = 0; blockX + blockSize <= origWidth; blockX += stepSize)
        {
            const intptr_t pelOffset = blockY * stride + blockX;
            me.setSourcePU(src, stride, pelOffset, blockSize, blockSize, X265_HEX_SEARCH, 1);


            MV best(0, 0);
            int leastError = INT_MAX;

            if (previous == NULL)
            {
                range = m_searchRange;
            }
            else
            {

                for (int py = -1; py <= 1; py++)
                {
                    int testy = blockY / (2 * blockSize) + py;

                    for (int px = -1; px <= 1; px++)
                    {

                        int testx = blockX / (2 * blockSize) + px;
                        if ((testx >= 0) && (testx < origWidth / (2 * blockSize)) && (testy >= 0) && (testy < origHeight / (2 * blockSize)))
                        {
                            int mvIdx = testy * prevMvStride + testx;
                            MV old = previous[mvIdx];

                            error = motionErrorLumaSSD(src, stride, buf, blockX, blockY, old.x * factor, old.y * factor, blockSize, leastError);

                            if (error < leastError)
                            {
                                best.set(old.x * factor, old.y * factor);
                                leastError = error;
                            }
                        }
                    }
                }

                error = motionErrorLumaSSD(src, stride, buf, blockX, blockY, 0, 0, blockSize, leastError);

                if (error < leastError)
                {
                    best.set(0, 0);
                    leastError = error;
                }

            }

            MV prevBest = best;
            for (int y2 = prevBest.y / m_motionVectorFactor - range; y2 <= prevBest.y / m_motionVectorFactor + range; y2++)
            {
                for (int x2 = prevBest.x / m_motionVectorFactor - range; x2 <= prevBest.x / m_motionVectorFactor + range; x2++)
                {
                    error = motionErrorLumaSSD(src, stride, buf, blockX, blockY, x2 * m_motionVectorFactor, y2 * m_motionVectorFactor, blockSize, leastError);

                    if (error < leastError)
                    {
                        best.set(x2 * m_motionVectorFactor, y2 * m_motionVectorFactor);
                        leastError = error;
                    }
                }
            }

            /* Removed above block's Motion estimation dependency as the atomicity cost outweighs quality benefit */

            if (blockX > 0)
            {
                int idx = ((blockY / stepSize) * mvStride + (blockX - stepSize) / stepSize);
                MV leftMV = mvs[idx];

                error = motionErrorLumaSSD(src, stride, buf, blockX, blockY, leftMV.x, leftMV.y, blockSize, leastError);

                if (error < leastError)
                {
                    best.set(leftMV.x, leftMV.y);
                    leastError = error;
                }
            }

            int mvIdx = (blockY / stepSize) * mvStride + (blockX / stepSize);
            mvs[mvIdx] = best;
        }
    }
}


void MotionEstimatorTLD::computeBlockVariance(PicYuv* orig, double* blockVariance, uint32_t varStride, int row, const int rowSize)
{
    /* same block walk as motionEstimationLumaDoubleRes */
    const int blockSize  = m_blockSize / 2;
    const int origWidth  = orig->m_picWidth;
    const int origHeight = orig->m_picHeight;
    const int rowStart   = row * rowSize;
    if (rowStart > origHeight)
        return;
    const int rowEnd = (!rowSize) ? origHeight : X265_MIN(rowStart + rowSize, origHeight);

    for (int blockY = rowStart; blockY + blockSize <= rowEnd; blockY += blockSize)
    {
        for (int blockX = 0; blockX + blockSize <= origWidth; blockX += blockSize)
        {
            /* identical formula to motionEstimationLumaDoubleRes's per-reference inline variance,
             * so precomputing it once leaves the filtered output bit-exact */
            const pixel* blkOrigin = orig->m_picOrg[0] + blockY * orig->m_stride + blockX;
            uint64_t sumSqr = primitives.cu[partitionFromSizes(blockSize, blockSize)].var(blkOrigin, orig->m_stride);
            uint32_t sum = (uint32_t)sumSqr;
            uint32_t sqr = (uint32_t)(sumSqr >> 32);
            const int N = blockSize * blockSize;
            blockVariance[(blockY / blockSize) * varStride + (blockX / blockSize)] = (double)sqr - ((double)sum * sum) / N;
        }
    }
}

void MotionEstimatorTLD::motionEstimationLumaDoubleRes(MV *mvs, uint32_t mvStride, PicYuv *orig, PicYuv *buffer,
                                                       const MV *previous, uint32_t prevMvStride, int factor, int* minError, int* rawSsd, int row, const int rowSize,
                                                       const double* blockVariance, uint32_t varStride)
{

    int range = 0;
    int stepSize, blockSize;

    stepSize = blockSize = m_blockSize / 2;

    const int origWidth  = orig->m_picWidth;
    const int origHeight = orig->m_picHeight;
    int rowStart         = row * rowSize;

    if (rowStart > origHeight)
        return;   // row beyond frame edge — nothing to do

    int rowEnd = (!rowSize) ? origHeight : X265_MIN(rowStart + rowSize, origHeight);

    int error;

    for (int blockY = rowStart; blockY + blockSize <= rowEnd; blockY += stepSize)
    {
        for (int blockX = 0; blockX + blockSize <= origWidth; blockX += stepSize)
        {

            const intptr_t pelOffset = blockY * orig->m_stride + blockX;
            me.setSourcePU(orig->m_picOrg[0], orig->m_stride, pelOffset, blockSize, blockSize, X265_HEX_SEARCH, 1);

            MV best(0, 0);
            int leastError = INT_MAX;

            if (previous == NULL)
            {
                range = 8;
            }
            else
            {

                for (int py = -1; py <= 1; py++)
                {
                    int testy = blockY / (2 * blockSize) + py;

                    for (int px = -1; px <= 1; px++)
                    {

                        int testx = blockX / (2 * blockSize) + px;
                        if ((testx >= 0) && (testx < origWidth / (2 * blockSize)) && (testy >= 0) && (testy < origHeight / (2 * blockSize)))
                        {
                            int mvIdx = testy * prevMvStride + testx;
                            MV old = previous[mvIdx];

                            error = motionErrorLumaSSD(orig->m_picOrg[0], (int)orig->m_stride, buffer->m_picOrg[0], blockX, blockY, old.x * factor, old.y * factor, blockSize, leastError);

                            if (error < leastError)
                            {
                                best.set(old.x * factor, old.y * factor);
                                leastError = error;
                            }
                        }
                    }
                }

                error = motionErrorLumaSSD(orig->m_picOrg[0], (int)orig->m_stride, buffer->m_picOrg[0], blockX, blockY, 0, 0, blockSize, leastError);

                if (error < leastError)
                {
                    best.set(0, 0);
                    leastError = error;
                }

            }

            MV prevBest = best;
            for (int y2 = prevBest.y / m_motionVectorFactor - range; y2 <= prevBest.y / m_motionVectorFactor + range; y2++)
            {
                for (int x2 = prevBest.x / m_motionVectorFactor - range; x2 <= prevBest.x / m_motionVectorFactor + range; x2++)
                {
                    error = motionErrorLumaSSD(orig->m_picOrg[0], (int)orig->m_stride, buffer->m_picOrg[0], blockX, blockY, x2 * m_motionVectorFactor, y2 * m_motionVectorFactor, blockSize, leastError);

                    if (error < leastError)
                    {
                        best.set(x2 * m_motionVectorFactor, y2 * m_motionVectorFactor);
                        leastError = error;
                    }
                }
            }

            prevBest = best;
            const int doubleRange = MCSTF_FRAC_MAX_RANGE;
            leastError = mcstfPrim.motionSearchLumaFrac(orig->m_picOrg[0], orig->m_stride, buffer->m_picOrg[0], orig->m_stride,
                blockX, blockY, prevBest.x, prevBest.y, doubleRange, blockSize, leastError, m_bitDepth, &best);

            /* Using Above block's Motion vector only when above block is available within the same thread */
            if (blockY != rowStart)
            {
                int idx = ((blockY - stepSize) / stepSize) * mvStride + (blockX / stepSize);
                MV aboveMV = mvs[idx];

                error = motionErrorLumaSSD(orig->m_picOrg[0], (int)orig->m_stride, buffer->m_picOrg[0], blockX, blockY, aboveMV.x, aboveMV.y, blockSize, leastError);

                if (error < leastError)
                {
                    best.set(aboveMV.x, aboveMV.y);
                    leastError = error;
                }
            }

            if (blockX > 0)
            {
                int idx = ((blockY / stepSize) * mvStride + (blockX - stepSize) / stepSize);
                MV leftMV = mvs[idx];

                error = motionErrorLumaSSD(orig->m_picOrg[0], (int)orig->m_stride, buffer->m_picOrg[0], blockX, blockY, leftMV.x, leftMV.y, blockSize, leastError);

                if (error < leastError)
                {
                    best.set(leftMV.x, leftMV.y);
                    leastError = error;
                }
            }

            const double variance = blockVariance[(blockY / blockSize) * varStride + (blockX / blockSize)];

            int mvIdx = (blockY / stepSize) * mvStride + (blockX / stepSize);
            rawSsd[mvIdx] = leastError;

            leastError = (int)(20 * ((leastError + 5.0) / (variance + 5.0)) + (leastError / (blockSize * blockSize)) / 50);

            mvs[mvIdx] = best;
            minError[mvIdx] = leastError;
        }
    }
}

void TemporalFilter::destroyRefPicInfo(TemporalFilterRefPicInfo* curFrame)
{
    if (curFrame)
    {
        if (curFrame->mvs)
            X265_FREE(curFrame->mvs);
        if (curFrame->mvs0)
            X265_FREE(curFrame->mvs0);
        if (curFrame->mvs1)
            X265_FREE(curFrame->mvs1);
        if (curFrame->mvs2)
            X265_FREE(curFrame->mvs2);
        if (curFrame->error)
            X265_FREE(curFrame->error);
        if (curFrame->ssd)
            X265_FREE(curFrame->ssd);
    }
}
