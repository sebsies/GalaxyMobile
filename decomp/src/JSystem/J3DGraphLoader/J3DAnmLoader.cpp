#include "JSystem/J3DGraphLoader/J3DAnmLoader.hpp"
#include "JSystem/J3DGraphAnimator/J3DAnimation.hpp"
#include "JSystem/JSupport/JSupport.hpp"

#ifndef __MWERKS__
#include <cstring>

static inline u16 swapU16(u16 v) {
    return (u16)((v << 8) | (v >> 8));
}

static inline u32 swapU32(u32 v) {
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

static inline f32 swapF32(f32 v) {
    u32 bits;
    std::memcpy(&bits, &v, sizeof(bits));
    bits = swapU32(bits);
    f32 out;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

// Legacy cooker bug fix: j3d.py's ank1() previously read scale/rot/trans entry
// counts as signed s16 instead of u16. Any BCK animation with >= 32768 entries
// (such as Bowser's long cutscene animations) overflowed negative, leaving that
// entire keyframe array big-endian. Detect and byte-swap in-place on load so
// existing cooked game data works immediately without re-cooking.
static void fixLegacyBigEndianAnk1(J3DAnmTransformKey* anm, const J3DAnmTransformKeyData* data) {
    const u8* raw = reinterpret_cast<const u8*>(data);
    u32 blkSize = data->mHeader.mSize;
    if (blkSize < 0x24) {
        return;
    }

    u16 jointNum = 0, scaleNum = 0, rotNum = 0, transNum = 0;
    std::memcpy(&jointNum, raw + 0x0C, 2);
    std::memcpy(&scaleNum, raw + 0x0E, 2);
    std::memcpy(&rotNum,   raw + 0x10, 2);
    std::memcpy(&transNum, raw + 0x12, 2);

    if (scaleNum < 0x8000u && rotNum < 0x8000u && transNum < 0x8000u) {
        return;
    }

    u32 tableOff = 0, scaleOff = 0, rotOff = 0, transOff = 0;
    std::memcpy(&tableOff, raw + 0x14, 4);
    std::memcpy(&scaleOff, raw + 0x18, 4);
    std::memcpy(&rotOff,   raw + 0x1C, 4);
    std::memcpy(&transOff, raw + 0x20, 4);

    s32 frameMax = static_cast<s32>(anm->mFrameMax);
    u32 trackCount = static_cast<u32>(jointNum) * 3u;
    if (!tableOff || tableOff + trackCount * sizeof(J3DAnmTransformKeyTable) > blkSize) {
        return;
    }

    if (rotNum >= 0x8000u && rotOff && rotOff + static_cast<u32>(rotNum) * 2u <= blkSize) {
        s16* rotData = anm->mRotData;
        int leValid = 0, beValid = 0, samples = 0;
        for (u32 t = 0; t < trackCount && samples < 64; ++t) {
            const J3DAnmKeyTableBase& info = anm->mAnmTable[t].mRotationInfo;
            if (info.mMaxFrame < 2) {
                continue;
            }
            u32 stride = (info.mType == 0) ? 3u : 4u;
            u32 endIdx = static_cast<u32>(info.mOffset) + static_cast<u32>(info.mMaxFrame - 1) * stride + 1u;
            if (endIdx > rotNum) {
                continue;
            }
            for (u32 k = 0; k + 1 < info.mMaxFrame && samples < 64; ++k) {
                s16 t0 = rotData[info.mOffset + k * stride];
                s16 t1 = rotData[info.mOffset + (k + 1) * stride];
                s16 st0 = static_cast<s16>(swapU16(static_cast<u16>(t0)));
                s16 st1 = static_cast<s16>(swapU16(static_cast<u16>(t1)));
                if (t0 >= 0 && t0 < t1 && t1 <= frameMax + 1) leValid++;
                if (st0 >= 0 && st0 < st1 && st1 <= frameMax + 1) beValid++;
                samples++;
            }
        }
        if (beValid > leValid) {
            for (u32 i = 0; i < rotNum; ++i) {
                rotData[i] = static_cast<s16>(swapU16(static_cast<u16>(rotData[i])));
            }
        }
    }

    auto maybeSwapFloatTable = [&](u16 count, u32 off, f32* fData, bool isScale) {
        if (count < 0x8000u || !off || off + static_cast<u32>(count) * 4u > blkSize) {
            return;
        }
        int leValid = 0, beValid = 0, samples = 0;
        f32 maxF = static_cast<f32>(frameMax) + 1.0f;
        for (u32 t = 0; t < trackCount && samples < 64; ++t) {
            const J3DAnmKeyTableBase& info = isScale ? anm->mAnmTable[t].mScaleInfo : anm->mAnmTable[t].mTranslateInfo;
            if (info.mMaxFrame < 2) {
                continue;
            }
            u32 stride = (info.mType == 0) ? 3u : 4u;
            u32 endIdx = static_cast<u32>(info.mOffset) + static_cast<u32>(info.mMaxFrame - 1) * stride + 1u;
            if (endIdx > count) {
                continue;
            }
            for (u32 k = 0; k + 1 < info.mMaxFrame && samples < 64; ++k) {
                f32 t0 = fData[info.mOffset + k * stride];
                f32 t1 = fData[info.mOffset + (k + 1) * stride];
                f32 st0 = swapF32(t0);
                f32 st1 = swapF32(t1);
                if (t0 >= 0.0f && t1 <= maxF && (t1 - t0) >= 0.5f) leValid++;
                if (st0 >= 0.0f && st1 <= maxF && (st1 - st0) >= 0.5f) beValid++;
                samples++;
            }
        }
        if (beValid > leValid) {
            for (u32 i = 0; i < count; ++i) {
                fData[i] = swapF32(fData[i]);
            }
        }
    };

    maybeSwapFloatTable(scaleNum, scaleOff, anm->mScaleData, true);
    maybeSwapFloatTable(transNum, transOff, anm->mTransData, false);
}
#endif

J3DAnmBase* J3DAnmLoaderDataBase::load(const void* i_data, J3DAnmLoaderDataBaseFlag flag) {
    if (!i_data) {
        return NULL;
    }
    const JUTDataFileHeader* header = (const JUTDataFileHeader*)i_data;
    if (header->mMagic == 'J3D1') {
        switch (header->mType) {
        case 'bck1': {
            J3DAnmKeyLoader_v15 loader;
            loader.mAnm = new J3DAnmTransformKey();
            return loader.load(i_data);
        }
        case 'bpk1': {
            J3DAnmKeyLoader_v15 loader;
            loader.mAnm = new J3DAnmColorKey();
            return loader.load(i_data);
        }
        case 'blk1': {
            J3DAnmKeyLoader_v15 loader;
            loader.mAnm = new J3DAnmClusterKey();
            return loader.load(i_data);
        }
        case 'btk1': {
            J3DAnmKeyLoader_v15 loader;
            loader.mAnm = new J3DAnmTextureSRTKey();
            return loader.load(i_data);
        }
        case 'brk1': {
            J3DAnmKeyLoader_v15 loader;
            loader.mAnm = new J3DAnmTevRegKey();
            return loader.load(i_data);
        }
        case 'bxk1': {
            J3DAnmKeyLoader_v15 loader;
            loader.mAnm = new J3DAnmVtxColorKey();
            return loader.load(i_data);
        }
        case 'bca1': {
            J3DAnmFullLoader_v15 loader;

            if (flag & J3DLOADER_UNK_FLAG1) {
                loader.mAnm = new J3DAnmTransformFullWithLerp();
            } else {
                loader.mAnm = new J3DAnmTransformFull();
            }

            return loader.load(i_data);
        }
        case 'bpa1': {
            J3DAnmFullLoader_v15 loader;
            loader.mAnm = new J3DAnmColorFull();
            return loader.load(i_data);
        }
        case 'btp1': {
            J3DAnmFullLoader_v15 loader;
            loader.mAnm = new J3DAnmTexPattern();
            return loader.load(i_data);
        }
        case 'bva1': {
            J3DAnmFullLoader_v15 loader;
            loader.mAnm = new J3DAnmVisibilityFull();
            return loader.load(i_data);
        }
        case 'bla1': {
            J3DAnmFullLoader_v15 loader;
            loader.mAnm = new J3DAnmClusterFull();
            return loader.load(i_data);
        }
        case 'bxa1': {
            J3DAnmFullLoader_v15 loader;
            loader.mAnm = new J3DAnmVtxColorFull();
            return loader.load(i_data);
        }
        default:
            return NULL;
        }
    }
    return NULL;
}

J3DAnmFullLoader_v15::J3DAnmFullLoader_v15() {
}

J3DAnmFullLoader_v15::~J3DAnmFullLoader_v15() {
}

J3DAnmKeyLoader_v15::J3DAnmKeyLoader_v15() {
}

J3DAnmKeyLoader_v15::~J3DAnmKeyLoader_v15() {
}

J3DAnmBase* J3DAnmFullLoader_v15::load(const void* param_1) {
    const JUTDataFileHeader* header = (const JUTDataFileHeader*)param_1;
    const JUTDataBlockHeader* block = &header->mFirstBlock;
    for (int i = 0; i < header->mBlockNum; i++) {
        switch (block->mType) {
        case 'ANF1':
            setAnmTransform(static_cast< J3DAnmTransformFull* >(mAnm),
                            static_cast< const J3DAnmTransformFullData* >(static_cast< const void* >(block)));
            break;
        case 'PAF1':
            setAnmColor(static_cast< J3DAnmColorFull* >(mAnm), static_cast< const J3DAnmColorFullData* >(static_cast< const void* >(block)));
            break;
        case 'TPT1':
            setAnmTexPattern(static_cast< J3DAnmTexPattern* >(mAnm),
                             static_cast< const J3DAnmTexPatternFullData* >(static_cast< const void* >(block)));
            break;
        case 'CLF1':
            setAnmCluster(static_cast< J3DAnmClusterFull* >(mAnm), static_cast< const J3DAnmClusterFullData* >(static_cast< const void* >(block)));
            break;
        case 'VAF1':
            setAnmVisibility(static_cast< J3DAnmVisibilityFull* >(mAnm),
                             static_cast< const J3DAnmVisibilityFullData* >(static_cast< const void* >(block)));
            break;
        case 'VCF1':
            setAnmVtxColor(static_cast< J3DAnmVtxColorFull* >(mAnm), static_cast< const J3DAnmVtxColorFullData* >(static_cast< const void* >(block)));
            break;
        default:
            break;
        }
        block = block->getNext();
    }
    return mAnm;
}

void J3DAnmFullLoader_v15::setResource(J3DAnmBase* param_1, const void* param_2) {
    const JUTDataFileHeader* header = (const JUTDataFileHeader*)param_2;
    const JUTDataBlockHeader* block = &header->mFirstBlock;
    for (int i = 0; i < header->mBlockNum; i++) {
        switch (block->mType) {
        case 'ANF1':
            setAnmTransform((J3DAnmTransformFull*)param_1, (const J3DAnmTransformFullData*)block);
            break;
        case 'PAF1':
            setAnmColor((J3DAnmColorFull*)param_1, (const J3DAnmColorFullData*)block);
            break;
        case 'TPT1':
            setAnmTexPattern((J3DAnmTexPattern*)param_1, (const J3DAnmTexPatternFullData*)block);
            break;
        case 'CLF1':
            setAnmCluster((J3DAnmClusterFull*)param_1, (const J3DAnmClusterFullData*)block);
            break;
        case 'VAF1':
            setAnmVisibility((J3DAnmVisibilityFull*)param_1, (const J3DAnmVisibilityFullData*)block);
            break;
        case 'VCF1':
            setAnmVtxColor((J3DAnmVtxColorFull*)param_1, (const J3DAnmVtxColorFullData*)block);
            break;
        default:
            break;
        }
        block = block->getNext();
    }
}

void J3DAnmFullLoader_v15::setAnmTransform(J3DAnmTransformFull* param_1, const J3DAnmTransformFullData* param_2) {
    param_1->field_0x1e = param_2->field_0xc;
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmTransformFullTable >(param_2, param_2->mTableOffset);
    param_1->mScaleData = JSUConvertOffsetToPtr< f32 >(param_2, param_2->mScaleValOffset);
    param_1->mRotData = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mRotValOffset);
    param_1->mTransData = JSUConvertOffsetToPtr< f32 >(param_2, param_2->mTransValOffset);
}

void J3DAnmFullLoader_v15::setAnmColor(J3DAnmColorFull* param_1, const J3DAnmColorFullData* param_2) {
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mUpdateMaterialNum = param_2->mUpdateMaterialNum;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmColorFullTable >(param_2, param_2->mTableOffset);
    param_1->mColorR = JSUConvertOffsetToPtr< u8 >(param_2, param_2->mRValuesOffset);
    param_1->mColorG = JSUConvertOffsetToPtr< u8 >(param_2, param_2->mGValuesOffset);
    param_1->mColorB = JSUConvertOffsetToPtr< u8 >(param_2, param_2->mBValuesOffset);
    param_1->mColorA = JSUConvertOffsetToPtr< u8 >(param_2, param_2->mAValuesOffset);
    param_1->mUpdateMaterialID = JSUConvertOffsetToPtr< u16 >(param_2, param_2->mUpdateMaterialIDOffset);
    param_1->mUpdateMaterialName.setResource(JSUConvertOffsetToPtr< ResNTAB >(param_2, param_2->mNameTabOffset));
}

void J3DAnmFullLoader_v15::setAnmTexPattern(J3DAnmTexPattern* param_1, const J3DAnmTexPatternFullData* param_2) {
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mUpdateMaterialNum = param_2->field_0xc;
    param_1->field_0x14 = param_2->field_0xe;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmTexPatternFullTable >(param_2, param_2->mTableOffset);
    param_1->mTextureIndex = JSUConvertOffsetToPtr< u16 >(param_2, param_2->mValuesOffset);
    param_1->mUpdateMaterialID = JSUConvertOffsetToPtr< u16 >(param_2, param_2->mUpdateMaterialIDOffset);
    param_1->mUpdateMaterialName.setResource(JSUConvertOffsetToPtr< ResNTAB >(param_2, param_2->mNameTabOffset));
}

void J3DAnmFullLoader_v15::setAnmVisibility(J3DAnmVisibilityFull* param_1, const J3DAnmVisibilityFullData* param_2) {
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mUpdateMaterialNum = param_2->field_0xc;
    param_1->field_0xe = param_2->field_0xe;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmVisibilityFullTable >(param_2, param_2->mTableOffset);
    param_1->mVisibility = JSUConvertOffsetToPtr< u8 >(param_2, param_2->mValuesOffset);
}

void J3DAnmFullLoader_v15::setAnmCluster(J3DAnmClusterFull* param_1, const J3DAnmClusterFullData* param_2) {
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmClusterFullTable >(param_2, param_2->mTableOffset);
    param_1->mWeight = JSUConvertOffsetToPtr< f32 >(param_2, param_2->mWeightOffset);
}

void J3DAnmFullLoader_v15::setAnmVtxColor(J3DAnmVtxColorFull* dst, const J3DAnmVtxColorFullData* data) {
    dst->mFrameMax = data->mFrameMax;
    dst->mAttribute = data->field_0x8;
    dst->mFrame = 0.0f;
    dst->mAnmTableNum[0] = data->mAnmTableNum[0];
    dst->mAnmTableNum[1] = data->mAnmTableNum[1];
    dst->mpTable[0] = JSUConvertOffsetToPtr< J3DAnmColorFullTable >(data, data->mTableOffsets[0]);
    dst->mpTable[1] = JSUConvertOffsetToPtr< J3DAnmColorFullTable >(data, data->mTableOffsets[1]);
    dst->mAnmVtxColorIndexData[0] = JSUConvertOffsetToPtr< J3DAnmVtxColorIndexData >(data, data->mVtxColorIndexDataOffsets[0]);
    dst->mAnmVtxColorIndexData[1] = JSUConvertOffsetToPtr< J3DAnmVtxColorIndexData >(data, data->mVtxColorIndexDataOffsets[1]);
    void* indexPtr0 = JSUConvertOffsetToPtr< u16 >(data, data->mVtxColorIndexPointerOffsets[0]);
    void* indexPtr1 = JSUConvertOffsetToPtr< u16 >(data, data->mVtxColorIndexPointerOffsets[1]);

    for (s32 i = 0; i < dst->mAnmTableNum[0]; i++)
        dst->mAnmVtxColorIndexData[0][i].mpData =
            indexPtr0 ? (void*)(static_cast< u16* >(indexPtr0) + (u32)(uintptr_t)(void*)dst->mAnmVtxColorIndexData[0][i].mpData) : NULL;
    for (s32 i = 0; i < dst->mAnmTableNum[1]; i++)
        dst->mAnmVtxColorIndexData[1][i].mpData =
            indexPtr1 ? (void*)(static_cast< u16* >(indexPtr1) + (u32)(uintptr_t)(void*)dst->mAnmVtxColorIndexData[1][i].mpData) : NULL;

    dst->mColorR = JSUConvertOffsetToPtr< u8 >(data, data->mRValuesOffset);
    dst->mColorG = JSUConvertOffsetToPtr< u8 >(data, data->mGValuesOffset);
    dst->mColorB = JSUConvertOffsetToPtr< u8 >(data, data->mBValuesOffset);
    dst->mColorA = JSUConvertOffsetToPtr< u8 >(data, data->mAValuesOffset);
}

J3DAnmBase* J3DAnmKeyLoader_v15::load(const void* param_1) {
    const JUTDataFileHeader* header = (const JUTDataFileHeader*)param_1;
    const JUTDataBlockHeader* block = &header->mFirstBlock;
    for (int i = 0; i < header->mBlockNum; i++) {
        switch (block->mType) {
        case 'ANK1':
            setAnmTransform(static_cast< J3DAnmTransformKey* >(mAnm),
                            static_cast< const J3DAnmTransformKeyData* >(static_cast< const void* >(block)));
            break;
        case 'PAK1':
            setAnmColor(static_cast< J3DAnmColorKey* >(mAnm), static_cast< const J3DAnmColorKeyData* >(static_cast< const void* >(block)));
            break;
        case 'CLK1':
            setAnmCluster(static_cast< J3DAnmClusterKey* >(mAnm), static_cast< const J3DAnmClusterKeyData* >(static_cast< const void* >(block)));
            break;
        case 'TTK1':
            setAnmTextureSRT(static_cast< J3DAnmTextureSRTKey* >(mAnm),
                             static_cast< const J3DAnmTextureSRTKeyData* >(static_cast< const void* >(block)));
            break;
        case 'TRK1':
            setAnmTevReg(static_cast< J3DAnmTevRegKey* >(mAnm), static_cast< const J3DAnmTevRegKeyData* >(static_cast< const void* >(block)));
            break;
        case 'VCK1':
            setAnmVtxColor(static_cast< J3DAnmVtxColorKey* >(mAnm), static_cast< const J3DAnmVtxColorKeyData* >(static_cast< const void* >(block)));
            break;
        default:
            break;
        }
        block = block->getNext();
    }
    return mAnm;
}

void J3DAnmKeyLoader_v15::setResource(J3DAnmBase* param_1, const void* param_2) {
    const JUTDataFileHeader* header = (const JUTDataFileHeader*)param_2;
    const JUTDataBlockHeader* block = &header->mFirstBlock;
    for (int i = 0; i < header->mBlockNum; i++) {
        switch (block->mType) {
        case 'ANK1':
            setAnmTransform((J3DAnmTransformKey*)param_1, (const J3DAnmTransformKeyData*)block);
            break;
        case 'PAK1':
            setAnmColor((J3DAnmColorKey*)param_1, (const J3DAnmColorKeyData*)block);
            break;
        case 'CLK1':
            setAnmCluster((J3DAnmClusterKey*)param_1, (const J3DAnmClusterKeyData*)block);
            break;
        case 'TTK1':
            setAnmTextureSRT((J3DAnmTextureSRTKey*)param_1, (const J3DAnmTextureSRTKeyData*)block);
            break;
        case 'TRK1':
            setAnmTevReg((J3DAnmTevRegKey*)param_1, (const J3DAnmTevRegKeyData*)block);
            break;
        case 'VCK1':
            setAnmVtxColor((J3DAnmVtxColorKey*)param_1, (const J3DAnmVtxColorKeyData*)block);
            break;
        default:
            break;
        }
        block = block->getNext();
    }
}

void J3DAnmKeyLoader_v15::setAnmTransform(J3DAnmTransformKey* param_1, const J3DAnmTransformKeyData* param_2) {
    param_1->field_0x1e = param_2->field_0xc;
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mDecShift = param_2->field_0x9;
    param_1->mFrame = 0.0f;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmTransformKeyTable >(param_2, param_2->mTableOffset);
    param_1->mScaleData = JSUConvertOffsetToPtr< f32 >(param_2, param_2->field_0x18);
    param_1->mRotData = JSUConvertOffsetToPtr< s16 >(param_2, param_2->field_0x1c);
    param_1->mTransData = JSUConvertOffsetToPtr< f32 >(param_2, param_2->field_0x20);
#ifndef __MWERKS__
    fixLegacyBigEndianAnk1(param_1, param_2);
#endif
}

void J3DAnmKeyLoader_v15::setAnmTextureSRT(J3DAnmTextureSRTKey* param_1, const J3DAnmTextureSRTKeyData* param_2) {
    param_1->mTrackNum = param_2->field_0xc;
    param_1->mFrameMax = param_2->field_0xa;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mDecShift = param_2->field_0x9;
    param_1->mFrame = 0.0f;
    param_1->mTrackNum = param_2->field_0xc;
    param_1->mScaleNum = param_2->field_0xe;
    param_1->mRotNum = param_2->field_0x10;
    param_1->mTransNum = param_2->field_0x12;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmTransformKeyTable >(param_2, param_2->mTableOffset);
    param_1->mUpdateMaterialID = JSUConvertOffsetToPtr< u16 >(param_2, param_2->mUpdateMatIDOffset);
    param_1->mUpdateMaterialName.setResource(JSUConvertOffsetToPtr< ResNTAB >(param_2, param_2->mNameTab1Offset));
    param_1->mUpdateTexMtxID = JSUConvertOffsetToPtr< u8 >(param_2, param_2->mUpdateTexMtxIDOffset);
    param_1->mSRTCenter = JSUConvertOffsetToPtr< Vec >(param_2, param_2->unkOffset);
    param_1->mScaleData = JSUConvertOffsetToPtr< f32 >(param_2, param_2->mScaleValOffset);
    param_1->mRotData = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mRotValOffset);
    param_1->mTransData = JSUConvertOffsetToPtr< f32 >(param_2, param_2->mTransValOffset);
    if (param_2->mNameTab2Offset) {
        param_1->mPostUpdateMaterialName.setResource(JSUConvertOffsetToPtr< ResNTAB >(param_2, param_2->mNameTab2Offset));
    }
    param_1->field_0x4a = param_2->field_0x34;
    param_1->field_0x44 = param_2->field_0x36;
    param_1->field_0x46 = param_2->field_0x38;
    param_1->field_0x48 = param_2->field_0x3a;
    param_1->field_0x58 = JSUConvertOffsetToPtr< J3DAnmTransformKeyTable >(param_2, param_2->mInfoTable2Offset);
    param_1->mPostUpdateMaterialID = JSUConvertOffsetToPtr< u16 >(param_2, param_2->field_0x40);
    param_1->mPostUpdateTexMtxID = JSUConvertOffsetToPtr< u8 >(param_2, param_2->field_0x48);
    param_1->mPostSRTCenter = JSUConvertOffsetToPtr< Vec >(param_2, param_2->field_0x4c);
    param_1->field_0x4c = JSUConvertOffsetToPtr< f32 >(param_2, param_2->field_0x50);
    param_1->field_0x50 = JSUConvertOffsetToPtr< s16 >(param_2, param_2->field_0x54);
    param_1->field_0x54 = JSUConvertOffsetToPtr< f32 >(param_2, param_2->field_0x58);
    switch (param_2->field_0x5c) {
    case 0:
    case 1:
        param_1->mTexMtxCalcType = param_2->field_0x5c;
        break;
    default:
        param_1->mTexMtxCalcType = 0;
        break;
    }
}

void J3DAnmKeyLoader_v15::setAnmColor(J3DAnmColorKey* param_1, const J3DAnmColorKeyData* param_2) {
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mUpdateMaterialNum = param_2->mUpdateMaterialNum;
    param_1->field_0xc = param_2->field_0x10;
    param_1->field_0xe = param_2->field_0x12;
    param_1->field_0x10 = param_2->field_0x14;
    param_1->field_0x12 = param_2->field_0x16;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmColorKeyTable >(param_2, param_2->mTableOffset);
    param_1->mColorR = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mRValOffset);
    param_1->mColorG = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mGValOffset);
    param_1->mColorB = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mBValOffset);
    param_1->mColorA = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mAValOffset);
    param_1->mUpdateMaterialID = JSUConvertOffsetToPtr< u16 >(param_2, param_2->mUpdateMaterialIDOffset);
    param_1->mUpdateMaterialName.setResource(JSUConvertOffsetToPtr< ResNTAB >(param_2, param_2->mNameTabOffset));
}

void J3DAnmKeyLoader_v15::setAnmCluster(J3DAnmClusterKey* param_1, const J3DAnmClusterKeyData* param_2) {
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mAnmTable = JSUConvertOffsetToPtr< J3DAnmClusterKeyTable >(param_2, param_2->mTableOffset);
    param_1->mWeight = JSUConvertOffsetToPtr< f32 >(param_2, param_2->mWeightOffset);
}

void J3DAnmKeyLoader_v15::setAnmTevReg(J3DAnmTevRegKey* param_1, const J3DAnmTevRegKeyData* param_2) {
    param_1->mFrameMax = param_2->mFrameMax;
    param_1->mAttribute = param_2->field_0x8;
    param_1->mFrame = 0.0f;
    param_1->mCRegUpdateMaterialNum = param_2->mCRegUpdateMaterialNum;
    param_1->mAnmCRegKeyTable = JSUConvertOffsetToPtr< J3DAnmCRegKeyTable >(param_2, param_2->mCRegTableOffset);
    param_1->mCRegUpdateMaterialID = JSUConvertOffsetToPtr< u16 >(param_2, param_2->mCRegUpdateMaterialIDOffset);
    param_1->mCRegUpdateMaterialName.setResource(JSUConvertOffsetToPtr< ResNTAB >(param_2, param_2->mCRegNameTabOffset));
    param_1->mKRegUpdateMaterialNum = param_2->mKRegUpdateMaterialNum;
    param_1->mAnmKRegKeyTable = JSUConvertOffsetToPtr< J3DAnmKRegKeyTable >(param_2, param_2->mKRegTableOffset);
    param_1->mKRegUpdateMaterialID = JSUConvertOffsetToPtr< u16 >(param_2, param_2->mKRegUpdateMaterialIDOffset);
    param_1->mKRegUpdateMaterialName.setResource(JSUConvertOffsetToPtr< ResNTAB >(param_2, param_2->mKRegNameTabOffset));
    param_1->mCRegDataCountR = param_2->field_0x10;
    param_1->mCRegDataCountG = param_2->field_0x12;
    param_1->mCRegDataCountB = param_2->field_0x14;
    param_1->mCRegDataCountA = param_2->field_0x16;
    param_1->mAnmCRegDataR = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mCRValuesOffset);
    param_1->mAnmCRegDataG = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mCGValuesOffset);
    param_1->mAnmCRegDataB = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mCBValuesOffset);
    param_1->mAnmCRegDataA = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mCAValuesOffset);
    param_1->mKRegDataCountR = param_2->field_0x18;
    param_1->mKRegDataCountG = param_2->field_0x1a;
    param_1->mKRegDataCountB = param_2->field_0x1c;
    param_1->mKRegDataCountA = param_2->field_0x1e;
    param_1->mAnmKRegDataR = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mKRValuesOffset);
    param_1->mAnmKRegDataG = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mKGValuesOffset);
    param_1->mAnmKRegDataB = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mKBValuesOffset);
    param_1->mAnmKRegDataA = JSUConvertOffsetToPtr< s16 >(param_2, param_2->mKAValuesOffset);
}

void J3DAnmKeyLoader_v15::setAnmVtxColor(J3DAnmVtxColorKey* dst, const J3DAnmVtxColorKeyData* data) {
    dst->mFrameMax = data->mFrameMax;
    dst->mAttribute = data->field_0x8;
    dst->mFrame = 0.0f;
    dst->mAnmTableNum[0] = data->mAnmTableNum[0];
    dst->mAnmTableNum[1] = data->mAnmTableNum[1];
    dst->mpTable[0] = JSUConvertOffsetToPtr< J3DAnmColorKeyTable >(data, data->mTableOffsets[0]);
    dst->mpTable[1] = JSUConvertOffsetToPtr< J3DAnmColorKeyTable >(data, data->mTableOffsets[1]);
    dst->mAnmVtxColorIndexData[0] = JSUConvertOffsetToPtr< J3DAnmVtxColorIndexData >(data, data->mVtxColoIndexDataOffset[0]);
    dst->mAnmVtxColorIndexData[1] = JSUConvertOffsetToPtr< J3DAnmVtxColorIndexData >(data, data->mVtxColoIndexDataOffset[1]);
    void* indexPtr0 = JSUConvertOffsetToPtr< u16 >(data, data->mVtxColoIndexPointerOffset[0]);
    void* indexPtr1 = JSUConvertOffsetToPtr< u16 >(data, data->mVtxColoIndexPointerOffset[1]);

    for (s32 i = 0; i < dst->mAnmTableNum[0]; i++)
        dst->mAnmVtxColorIndexData[0][i].mpData =
            indexPtr0 ? (void*)(static_cast< u16* >(indexPtr0) + (u32)(uintptr_t)(void*)dst->mAnmVtxColorIndexData[0][i].mpData) : NULL;
    for (s32 i = 0; i < dst->mAnmTableNum[1]; i++)
        dst->mAnmVtxColorIndexData[1][i].mpData =
            indexPtr1 ? (void*)(static_cast< u16* >(indexPtr1) + (u32)(uintptr_t)(void*)dst->mAnmVtxColorIndexData[1][i].mpData) : NULL;

    dst->mColorR = JSUConvertOffsetToPtr< s16 >(data, data->mRValOffset);
    dst->mColorG = JSUConvertOffsetToPtr< s16 >(data, data->mGValOffset);
    dst->mColorB = JSUConvertOffsetToPtr< s16 >(data, data->mBValOffset);
    dst->mColorA = JSUConvertOffsetToPtr< s16 >(data, data->mAValOffset);
}
