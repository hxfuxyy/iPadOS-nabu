#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "hakios-metal/kernel.hpp"
#include "hakios-metal/pm4.hpp"

namespace hakios::metal {

class Buffer;
class Texture;
struct Sampler;

struct Binding {
    const Buffer* buffer = nullptr;
    uint64_t offset = 0;
};

struct PrivateMemory {
    uint64_t address = 0;
    uint32_t perFiber = 0;
    uint32_t perSp = 0;
    bool perWave = false;
};

struct Bindings {
    std::vector<Binding> buffers;
    std::vector<const Texture*> textures;
    std::vector<const Sampler*> samplers;
    PrivateMemory privateMemory;
    uint32_t sharedBytes = 0;
    uint32_t nullMask = 0;
    uint32_t absentTextures = 0;
    uint32_t absentSamplers = 0;
};

namespace compute {

constexpr uint32_t kMaxLocalThreads = 1024;
constexpr uint32_t kMaxSharedBytes = 32 * 1024;
constexpr uint32_t kTableBytes = 8192;
constexpr uint32_t kTableIbosAt = 0;
constexpr uint32_t kMaxIbos = 64;
constexpr uint32_t kTableTexConstAt = 4096;
constexpr uint32_t kTableTexSampAt = 6144;
constexpr uint32_t kTableBorderColorAt = 6656;
constexpr uint32_t kTableHoleAt = 6400;
constexpr uint32_t kTableTimestampsAt = 6528;
constexpr uint32_t kTableIndirectAt = 6544;
static_assert(kTableTexConstAt % 64 == 0 && kTableTexSampAt % 16 == 0 && kTableBorderColorAt % 128 == 0, "the tables' alignments");
static_assert(kTableIbosAt + kMaxIbos * 64 <= kTableTexConstAt && kTableTexConstAt + kMaxTextureSlots * 64 <= kTableTexSampAt &&
              kTableTexSampAt + kMaxSamplerSlots * 16 <= kTableHoleAt && kTableIndirectAt + 32 <= kTableBorderColorAt &&
              kTableBorderColorAt + 3 * 128 <= kTableBytes &&
              kTableHoleAt + 64 <= kTableTimestampsAt && kTableTimestampsAt + 16 <= kTableIndirectAt && kTableIndirectAt % 16 == 0 &&
              kTableIndirectAt + 32 <= kTableBytes, "the table's parts fit");

struct Options {
    bool prelude = true;
    bool invalidateCmd = true;
    bool hlsqCopies = true;
    bool pvtmemZero = true;
    bool invalidate = true;
    bool marker = true;
    bool tail = true;
    bool tailRbDone = true;
    bool tailCacheFlush = true;
    bool tailTimestampBit = false;
    bool texState = true;
    bool tpState = true;
    uint32_t preloadCap = 0;
};

bool encode(pm4::Stream& stream, const Kernel& kernel, const uint32_t groups[3], const uint32_t local[3],
            const std::vector<Binding>& buffers, const uint32_t* immediates, uint64_t program, uint64_t table,
            uint8_t* tableCpu, std::string* why, const Options& options = Options{});
bool encode(pm4::Stream& stream, const Kernel& kernel, const uint32_t groups[3], const uint32_t local[3],
            const Bindings& bindings, const uint32_t* immediates, uint64_t program, uint64_t table, uint8_t* tableCpu,
            std::string* why, const Options& options = Options{});
bool encodeIndirect(pm4::Stream& stream, const Kernel& kernel, uint64_t indirect, const uint32_t local[3], const Bindings& bindings,
                    const uint32_t* immediates, uint64_t program, uint64_t table, uint8_t* tableCpu, std::string* why,
                    const Options& options = Options{});

}

}
