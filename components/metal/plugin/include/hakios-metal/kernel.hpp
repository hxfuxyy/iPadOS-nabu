/* SPDX-License-Identifier: MIT */

#pragma once

#include <cstdint>

namespace hakios::metal {

struct KernelUboRange {
    uint32_t block;
    uint32_t offsetVec4;
    uint32_t startDword;
    uint32_t sizeDwords;
};

struct KernelBuf {
    uint32_t sizeBytes;
    uint32_t constRegid;
};

constexpr uint32_t kNoRegid = 0xfc;
constexpr uint32_t kNoConstRegid = 0xff;
constexpr uint32_t kMaxUboRanges = 32;
constexpr uint32_t kMaxBufs = 4;
constexpr uint32_t kMaxTextureSlots = 32;
constexpr uint32_t kMaxSamplerSlots = 16;

enum KernelTextureKind : uint8_t {
    kTexNone = 0,
    kTexSampled = 1,
    kTexImage = 2,
};
enum KernelTextureDim : uint8_t { kTexDimNone = 0, kTexDim1D = 1, kTexDim2D = 2, kTexDim3D = 3, kTexDimCube = 4, kTexDimMS = 5 };
enum KernelElement : uint8_t { kElemFloat = 0, kElemUint = 1, kElemInt = 2 };
struct KernelTexture {
    uint8_t kind;
    uint8_t dim;
    uint8_t isArray;
    uint8_t element;
    uint8_t bits;
    uint8_t read;
    uint8_t write;
    uint8_t isNull;
    uint8_t fbTarget;
};

struct Kernel {
    const uint32_t* words;
    uint32_t numWords;

    uint32_t instrlen;
    uint32_t constlen;

    int32_t maxReg;
    int32_t maxHalfReg;

    bool doubleThreadsize;
    bool mergedRegs;
    bool earlyPreamble;

    uint32_t branchstackHw;

    uint32_t sharedSize;
    uint32_t pvtmemSize;
    bool pvtmemPerWave;

    uint32_t localSize[3];
    bool localSizeVariable;

    uint32_t localIdRegid;
    uint32_t workGroupIdRegid;

    const uint32_t* immediates;
    uint32_t numImmediates;
    uint32_t immediatesOffsetVec4;

    int32_t driverParamsOffsetVec4;

    uint32_t numUbos;
    uint32_t numSsbos;
    uint32_t numIbos;
    uint32_t numSamp;

    KernelUboRange uboRanges[kMaxUboRanges];
    uint32_t numUboRanges;

    uint32_t numBufs;
    KernelBuf bufs[kMaxBufs];

    uint32_t numwgConstRegid;

    uint32_t constantDataOffset;
    uint32_t constantDataSize;

    const char* name;
    const char* source;

    KernelTexture textures[kMaxTextureSlots];
    uint32_t numTextureSlots;
    uint32_t samplerMask;
    uint32_t constantDataUbo;
    uint32_t ssboUndeclared = 0;
};

}
