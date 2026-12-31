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

#ifndef X265_TEMPORAL_FILTER_H
#define X265_TEMPORAL_FILTER_H

#include "x265.h"
#include "picyuv.h"
#include "mv.h"
#include "piclist.h"
#include "yuv.h"
#include "motion.h"
#include "threadpool.h"
#include <float.h>

const int s_interpolationFilter[16][8] =
{
    {   0,   0,   0,  64,   0,   0,   0,   0 },   //0
    {   0,   1,  -3,  64,   4,  -2,   0,   0 },   //1 -->-->
    {   0,   1,  -6,  62,   9,  -3,   1,   0 },   //2 -->
    {   0,   2,  -8,  60,  14,  -5,   1,   0 },   //3 -->-->
    {   0,   2,  -9,  57,  19,  -7,   2,   0 },   //4
    {   0,   3, -10,  53,  24,  -8,   2,   0 },   //5 -->-->
    {   0,   3, -11,  50,  29,  -9,   2,   0 },   //6 -->
    {   0,   3, -11,  44,  35, -10,   3,   0 },   //7 -->-->
    {   0,   1,  -7,  38,  38,  -7,   1,   0 },   //8
    {   0,   3, -10,  35,  44, -11,   3,   0 },   //9 -->-->
    {   0,   2,  -9,  29,  50, -11,   3,   0 },   //10-->
    {   0,   2,  -8,  24,  53, -10,   3,   0 },   //11-->-->
    {   0,   2,  -7,  19,  57,  -9,   2,   0 },   //12
    {   0,   1,  -5,  14,  60,  -8,   2,   0 },   //13-->-->
    {   0,   1,  -3,   9,  62,  -6,   1,   0 },   //14-->
    {   0,   0,  -2,   4,  64,  -3,   1,   0 }    //15-->-->
};

const double s_refStrengths[3][4] =
{ // abs(POC offset)
  //  1,    2     3     4
  {0.85, 0.57, 0.41, 0.33},  // m_range * 2
  {1.13, 0.97, 0.81, 0.57},  // m_range
  {0.30, 0.30, 0.30, 0.30}   // otherwise
};
#define MCSTF_MAX_REFS 16
#define MCSTF_FRAC_MAX_RANGE 3 /* max +/- 1/16-pel window of motionSearchLumaFrac */
/* fixed geometry of the MCSTF motion search; MotionEstimatorTLD and TemporalFilter both need it, so it
 * lives here instead of in a per-frame MotionEstimatorTLD instance */
#define MCSTF_MV_FACTOR      16
#define MCSTF_SEARCH_RANGE   3
#define MCSTF_ME_BLOCK_SIZE  16
/* Largest MV component, in 1/16 pel at full resolution, the hierarchical search can reach:
 * MCSTF_SEARCH_RANGE at 1/4 resolution (x4), refined by MCSTF_SEARCH_RANGE at 1/2 (x2) and at full
 * resolution, then by the fractional refinement (21 3/16 pel). */
#define MCSTF_SEARCH_REACH   (7 * MCSTF_SEARCH_RANGE * MCSTF_MV_FACTOR + MCSTF_FRAC_MAX_RANGE)

namespace X265_NS {

    /* MCSTF runtime SIMD dispatch
     * Function-pointer table for MCSTF SIMD kernels. Defaults are scalar
     * implementations defined in temporalfilter.cpp; setupIntrinsicMCSTF_avx2
     * (in common/vec/temporalfilter-avx2.cpp) overrides them with AVX2 variants,
     * called from setupIntrinsicPrimitives() when the runtime CPU supports it.*/

    struct MCSTFPrimitives
    {
        int (*motionErrorLumaFrac)(const pixel* origOrigin, intptr_t origStride, const pixel* buffOrigin, intptr_t buffStride, int x, int y,
            int dx, int dy, int bs, int besterror, int bitDepth);

        /* SSE of a bs x bs block against a reference block at any alignment (primitives.cu[].sse_pp
         * needs aligned blocks, which would force a copy of every candidate) */
        int (*motionErrorLumaInt)(const pixel* fenc, intptr_t fencStride, const pixel* ref, intptr_t refStride, int bs);

        /* Tests the (2 * range + 1)^2 positions around (cx, cy) in raster order, the same as calling
         * motionErrorLumaFrac for each of them, but filters every column of the window only once.
         * Returns the lowest error; *bestMv is updated only when a position beats leastError. */
        int (*motionSearchLumaFrac)(const pixel* origOrigin, intptr_t origStride, const pixel* buffOrigin, intptr_t buffStride, int x, int y,
            int cx, int cy, int range, int bs, int leastError, int bitDepth, MV* bestMv);

        void (*applyMotion)(const pixel* pSrcImage, int srcStride, pixel* pDstImage, int dstStride, int width, int height, int blockSizeX,
            int blockSizeY, uint32_t mvsStride, const MV* mvs, int csx, int csy, int blockRow, int rowSize, int vShift);

        void (*computeBlockStats)(const pixel* srcPel, intptr_t srcStride, const pixel* refPel, intptr_t refStride, int blkSize, int* outVariance, int* outDiffsum);

        void (*bilateralFilter)(const pixel* srcBlk, intptr_t srcStride, int numRefs, const pixel* const* refBlks, const intptr_t* refStrides,
            const double* vww, const double* vsw, double bdw, double maxSample, int blkSize, pixel* dstBlk, intptr_t dstStride);
    };

    extern MCSTFPrimitives mcstfPrim;

    void setupMCSTFPrimitives_scalar(MCSTFPrimitives& p);
#if X265_ARCH_X86
    /* defined in common/vec/temporalfilter-avx2.cpp; exposed here so the test
     * bench can exercise it directly without going through the global mcstfPrim */
    void setupIntrinsicMCSTF_avx2(MCSTFPrimitives& p);
#endif

    class OrigPicBuffer
    {
    public:
        PicList    m_mcstfPicList;
        PicList    m_mcstfOrigPicFreeList;
        PicList    m_mcstfOrigPicList;

        ~OrigPicBuffer();
        void addPicture(Frame*);
        void addEncPicture(Frame*);
        void setOrigPicList(Frame*, int);
        void recycleOrigPicList();
        void addPictureToFreelist(Frame*);
        void addEncPictureToPicList(Frame*);
    };

    struct MotionEstimatorTLD
    {
        MotionEstimate  me;

        MotionEstimatorTLD()
        {
            me.init(X265_CSP_I400);
            me.setQP(X265_LOOKAHEAD_QP);
            predPUYuv.create(FENC_STRIDE, X265_CSP_I400);
            m_motionVectorFactor = MCSTF_MV_FACTOR;
            m_searchRange = MCSTF_SEARCH_RANGE;
            m_blockSize = MCSTF_ME_BLOCK_SIZE;
        }

        Yuv  predPUYuv;
        int m_motionVectorFactor;
        int32_t  m_bitDepth;
        int m_searchRange;
        int m_blockSize;

        int searchReach()const{return 7 * m_searchRange * m_motionVectorFactor + MCSTF_FRAC_MAX_RANGE;}

        void init(const x265_param* param);

        void motionEstimationLuma(MV* mvs, uint32_t mvStride, pixel* src, int stride, int height, int width, pixel* buf, int row, const int rowSize,
            const MV* previous = 0, uint32_t prevmvStride = 0, int factor = 1);

        void motionEstimationLumaDoubleRes(MV* mvs, uint32_t mvStride, PicYuv* orig, PicYuv* buffer,
            const MV* previous, uint32_t prevMvStride, int factor, int* minError, int* rawSsd, int row, const int rowSize,
            const double* blockVariance, uint32_t varStride);

        /* variance of every motionEstimationLumaDoubleRes block of the rows it searches for (row, rowSize);
         * it depends only on the source, so it is computed once and shared by all references */
        void computeBlockVariance(PicYuv* orig, double* blockVariance, uint32_t varStride, int row, const int rowSize);

        int motionErrorLumaSSD(pixel* src,
            int stride,
            pixel* buf,
            int x,
            int y,
            int dx,
            int dy,
            int bs,
            int besterror = 8 * 8 * 1024 * 1024);

        ~MotionEstimatorTLD() {
            predPUYuv.destroy();
        }
    };

    struct TemporalFilterRefPicInfo
    {
        PicYuv*    picBuffer;
        MV*        mvs;
        MV*        mvs0;
        MV*        mvs1;
        MV*        mvs2;
        uint32_t   mvsStride;
        uint32_t   mvsStride0;
        uint32_t   mvsStride1;
        uint32_t   mvsStride2;
        int*       error;
        int*       ssd;     /* luma SSD of each 8x8 block at its final motion vector (before the error normalization) */
        int        poc;
        pixel*     lowres;
        pixel*     lowerRes;

        int16_t    origOffset;
        bool       isFilteredFrame;

        int        slicetype;
    };

    class TemporalFilter
    {
    public:
        TemporalFilter();
        ~TemporalFilter();

        void init(const x265_param* param);

        //private:
            // Private static member variables
        const x265_param *m_param;
        int32_t  m_bitDepth;
        int m_range;
        uint8_t m_numRef;
        double m_chromaFactor;
        double m_sigmaMultiplier;
        double m_sigmaZeroPoint;
        int m_padding;

        // Private member variables

        int m_sourceWidth;
        int m_sourceHeight;
        int m_QP;
        bool m_isFiltered;

        int m_internalCsp;
        int m_numComponents;
        uint8_t m_sliceTypeConfig;

        double m_overallStrength;

        /* A reference block is treated as "content not found" when its luma SSD exceeds this AND
         * its per-block motion is unreliable (cross-reference MV spread above
         * MCSTF_NOTFOUND_MV_SPREAD). Such a block gets no weight
         * from that reference, and a block left unfiltered. */
        int64_t  m_notFoundSsd;

        void computeNotFoundThreshold(Frame* frame, TemporalFilterRefPicInfo* mcstfRefList, int numRef);

        /* A reference for which motion search ran out of reach over the frame (motion
         * faster than the search can follow, or a scene cut in between): its MVs pile up at the
         * search reach and its blocks match unrelated content, so it is not blended at all. Set
         * per frame by markUntrackedRefs(), which returns the number of references still used. */
        bool m_refUntracked[MCSTF_MAX_REFS];
        int markUntrackedRefs(Frame *frame, TemporalFilterRefPicInfo *mcstfRefList, int numRef);

        /* the block grid of mvs, error and ssd, indexed per 8x8 luma block; sized for the
         * larger of that and the bilateral filter's 4x4 chroma block grid */
        uint32_t m_blockGridStride;
        uint32_t m_blockGridRows;

        int createRefPicInfo(TemporalFilterRefPicInfo* refFrame);

        /* compensatedPics: one motion-compensated picture per reference, owned by the caller (the
         * frame encoder), since they are only needed while a frame is being filtered */
        void bilateralFilter(Frame*                    frame,
                            TemporalFilterRefPicInfo* mcstfRefList,
                            PicYuv**                  compensatedPics,
                            ThreadPool*               pool);

        void bilateralFilterCore(Frame*                    frame,
                                TemporalFilterRefPicInfo* mcstfRefList,
                                PicYuv**                  compensatedPics,
                                int                       numRef,
                                int                       blockRow,
                                int                       blockSize);

        void resetRefPicInfo(TemporalFilterRefPicInfo* refFrame);

        void destroyRefPicInfo(TemporalFilterRefPicInfo* curFrame);

        void applyMotion(MV *mvs, uint32_t mvsStride, PicYuv *input, PicYuv *output, const int blockRow = 0, const int rowSize = 0);

    };

    class BilateralFilterGroup : public BondedTaskGroup
    {
    public:
        TemporalFilter& m_filter;
        ThreadPool*     m_pool;

        struct FilterJob
        {
            Frame*                    frame;
            TemporalFilterRefPicInfo* mcstfRefList;
            PicYuv**                  compensatedPics;
            int                       numRef;
            int                       blockRow;
            int                       rowSize;
        };

        static const int MAX_FILTER_JOBS = 512;
        FilterJob m_jobs[MAX_FILTER_JOBS];

        BilateralFilterGroup(TemporalFilter& f, ThreadPool* pool)
            : m_filter(f), m_pool(pool), m_jobs() {}

        void add(Frame* frame, TemporalFilterRefPicInfo* mcstfRefList, PicYuv** compensatedPics,
                int numRef, int blockRow, int rowSize)
        {
            X265_CHECK(m_jobTotal < MAX_FILTER_JOBS,
                    "BilateralFilterGroup overflow\n");
            FilterJob& j    = m_jobs[m_jobTotal++];
            j.frame         = frame;
            j.mcstfRefList   = mcstfRefList;
            j.compensatedPics = compensatedPics;
            j.numRef        = numRef;
            j.blockRow      = blockRow;
            j.rowSize       = rowSize;
        }

        void finishBatch()
        {
            if (m_pool)
                tryBondPeers(*m_pool, m_jobTotal);
            processTasks(-1);
            waitForExit();
            m_jobTotal = m_jobAcquired = 0;
        }

        void processTasks(int /*workerThreadID*/)
        {
            m_lock.acquire();
            while (m_jobAcquired < m_jobTotal)
            {
                const int i = m_jobAcquired++;
                m_lock.release();

                const FilterJob& j = m_jobs[i];
                m_filter.bilateralFilterCore(j.frame, j.mcstfRefList, j.compensatedPics, j.numRef,
                                            j.blockRow, j.rowSize);
                m_lock.acquire();
            }
            m_lock.release();
        }
    };
}
#endif
