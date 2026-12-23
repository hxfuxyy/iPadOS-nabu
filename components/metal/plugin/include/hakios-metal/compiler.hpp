#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "hakios-metal/kernel.hpp"
#include "hakios-metal/render.hpp"
#include "hakios-metal/texture.hpp"

namespace hakios::metal {

struct Resource {
    enum Kind { kConstantBuffer, kDeviceBuffer, kThreadgroupBuffer, kTexture, kImage, kSampler } kind;
    uint32_t index;
    uint32_t sizeBytes;
    bool read, write;
    bool irWrite;
    uint8_t textureDim;
    uint8_t textureArray;
    uint8_t element;
    bool nullTexture;
    bool inlineSampler;
    std::string typeName;
    uint32_t argbufSet = ~0u;
    uint32_t argbufOffset = 0;
};

bool bindArgumentBuffers(const std::vector<Resource>& resources, Bindings* b, std::vector<std::shared_ptr<const void>>* kept, std::string* why);

bool argumentBufferLayout(const void* bitcode, size_t size, uint32_t set, std::vector<std::pair<uint32_t, uint32_t>>* members, std::string* why);

struct ArgumentBufferData {
    uint32_t id;
    uint32_t offset;
    uint32_t size;
    bool operator==(const ArgumentBufferData& o) const { return id == o.id && offset == o.offset && size == o.size; }
};

bool argumentBufferLayout(const void* bitcode, size_t size, uint32_t set, std::vector<std::pair<uint32_t, uint32_t>>* members,
                          std::vector<ArgumentBufferData>* data, uint32_t* length, std::string* why);

struct CompiledKernel {
    Kernel kernel{};
    std::vector<uint32_t> words;
    std::vector<uint32_t> immediates;
    std::vector<Resource> resources;
    std::vector<std::pair<uint32_t, Sampler>> inlineSamplers;
    std::string name;
    std::string listing;
    uint32_t threadgroupBytes = 0;
    bool hasThreadgroupArg = false;
    uint32_t threadgroupArgBase = 0;
};

struct CompiledStage {
    Stage stage{};
    std::vector<uint32_t> words;
    std::vector<uint32_t> immediates;
    std::vector<Resource> resources;
    std::vector<std::string> varyingNames;
    std::vector<std::pair<uint32_t, Sampler>> inlineSamplers;
    uint32_t iboBase = 0;
    bool writesMemory = true;
    std::string name;
    std::string listing;
};

struct CompiledProgram {
    Program program{};
    std::shared_ptr<CompiledStage> vs, fs;
    std::string name;
};

bool hasCompiler();
void stageStats(uint64_t* hits, uint64_t* misses, uint64_t* missUs);
void stageMemoryHit();
uint64_t stageSharedCacheHits();

struct FunctionConstant {
    uint32_t index;
    uint64_t bits;
};
using FunctionConstants = std::vector<FunctionConstant>;

struct KnownBuffer {
    uint32_t binding = 0;
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> fold;
};
std::unique_ptr<CompiledStage> compileStage(const void* bitcode, size_t size, std::string* why, const FunctionConstants& constants = {},
                                           uint32_t iboBase = 0, const KnownBuffer* known = nullptr);
struct StageArgument {
    enum Kind : uint8_t { kBuffer, kThreadgroup, kTexture, kSampler, kMember } kind = kBuffer;
    std::string name, type;
    uint32_t depth = 0, index = 0, count = 0, size = 0, align = 0, offset = 0;
    bool reads = false, writes = false;
};
std::vector<StageArgument> stageArguments(const void* bitcode, size_t size);
bool knownBufferControlBytes(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t binding, size_t length,
                             std::vector<uint8_t>* mask, std::string* why);
std::string stageCacheFileName(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, const KnownBuffer* known);
void stageCacheBuildOverride(const char* build);
std::unique_ptr<CompiledStage> stageCacheLookup(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase,
                                                const KnownBuffer* known);
constexpr size_t kMaxSpecialisations = 1024;
constexpr size_t kMaxSpecialisationBytes = 256;
struct SpecialisationIndex {
    std::vector<uint8_t> fold;
    std::vector<std::vector<uint8_t>> keys;
};
bool specialisationIndexLoad(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, uint32_t binding, size_t length,
                             SpecialisationIndex* out);
bool specialisationIndexSave(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, uint32_t binding, size_t length,
                             const SpecialisationIndex& index);
struct LinkedFunction {
    std::string name;
    std::vector<uint8_t> bitcode;
};
class LinkedScope {
public:
    explicit LinkedScope(std::vector<LinkedFunction> functions);
    ~LinkedScope();
    LinkedScope(const LinkedScope&) = delete;
    LinkedScope& operator=(const LinkedScope&) = delete;

private:
    std::vector<LinkedFunction> saved_;
};
bool preferWithoutPreamble(const Kernel& with, const Kernel& without);

std::unique_ptr<CompiledProgram> linkProgram(std::shared_ptr<CompiledStage> vs, std::shared_ptr<CompiledStage> fs, PixelFormat color0,
                                             std::string* why);

std::unique_ptr<CompiledKernel> compileAir(const void* bitcode, size_t size, std::string* why, const FunctionConstants& constants = {});

}
