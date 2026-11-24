/* SPDX-License-Identifier: MIT */
#pragma once

#include "hakios-metal/kernel.hpp"

namespace hakios::metal::kernels {

constexpr uint32_t end_only_words[] = {
    0x00000000, 0x03000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
};

constexpr Kernel end_only = {
    /* .words = */ end_only_words,
    /* .numWords = */ 32,
    /* .instrlen = */ 1,
    /* .constlen = */ 0,
    /* .maxReg = */ -1,
    /* .maxHalfReg = */ -1,
    /* .doubleThreadsize = */ false,
    /* .mergedRegs = */ true,
    /* .earlyPreamble = */ false,
    /* .branchstackHw = */ 0,
    /* .sharedSize = */ 0,
    /* .pvtmemSize = */ 0,
    /* .pvtmemPerWave = */ true,
    /* .localSize = */ {1, 1, 1},
    /* .localSizeVariable = */ false,
    /* .localIdRegid = */ 0xfc,
    /* .workGroupIdRegid = */ 0xfc,
    /* .immediates = */ nullptr,
    /* .numImmediates = */ 0,
    /* .immediatesOffsetVec4 = */ 0,
    /* .driverParamsOffsetVec4 = */ -1,
    /* .numUbos = */ 0,
    /* .numSsbos = */ 0,
    /* .numIbos = */ 0,
    /* .numSamp = */ 0,
    /* .uboRanges = */ {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}},
    /* .numUboRanges = */ 0,
    /* .numBufs = */ 0,
    /* .bufs = */ {{0, 0xff}, {0, 0xff}, {0, 0xff}, {0, 0xff}},
    /* .numwgConstRegid = */ 0xff,
    /* .constantDataOffset = */ 0,
    /* .constantDataSize = */ 0,
    /* .name = */ "end_only",
    /* .source = */ R"ir3(; end_only: the smallest kernel the hardware will run. One invocation, no
; buffers, no constants, no inputs: it starts and ends. A dispatch of it that
; completes (the fence signals) says the compute pipeline is programmed well
; enough to reach a shader at all, before fill_id asks it to compute anything.
;
; SPDX-License-Identifier: MIT

@localsize 1, 1, 1
end
)ir3",
    /* .textures = */ {},
    /* .numTextureSlots = */ 0,
    /* .samplerMask = */ 0,
    /* .constantDataUbo = */ 0,
};

}
