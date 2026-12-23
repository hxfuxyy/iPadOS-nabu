#include "hakios-metal/device_profile.hpp"
#include "hakios-metal/compiler.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <ctime>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef HAKIOS_METAL_MESA
#include "cache_compile_lock.hpp"
#include "nir.h"
#include "nir_air.h"
#include "ir3/ir3_compiler.h"
#include "ir3/ir3_nir.h"
#include "ir3/ir3_shader.h"
#include "common/freedreno_dev_info.h"
#include "util/ralloc.h"
#include "hakios-metal/a6xx.hpp"
#endif

namespace hakios::metal {

namespace {
thread_local std::vector<LinkedFunction> tLinked;
std::atomic<uint64_t> stageHits{0}, stageMisses{0}, stageMissUs{0}, stageSharedHits{0};
}

uint64_t stageSharedCacheHits() { return stageSharedHits.load(std::memory_order_relaxed); }

void stageMemoryHit() { stageHits.fetch_add(1, std::memory_order_relaxed); }

void stageStats(uint64_t* hits, uint64_t* misses, uint64_t* missUs) {
    *hits = stageHits.load(std::memory_order_relaxed);
    *misses = stageMisses.load(std::memory_order_relaxed);
    *missUs = stageMissUs.load(std::memory_order_relaxed);
}

LinkedScope::LinkedScope(std::vector<LinkedFunction> functions) : saved_(std::move(tLinked)) { tLinked = std::move(functions); }
LinkedScope::~LinkedScope() { tLinked = std::move(saved_); }

#ifndef HAKIOS_METAL_MESA

bool hasCompiler() { return false; }

std::unique_ptr<CompiledKernel> compileAir(const void*, size_t, std::string* why, const FunctionConstants&) {
    *why = "no compiler in this build: it is linked in with MESA_BUILD= (tools/compiler.mk), and was not";
    return nullptr;
}

std::unique_ptr<CompiledStage> compileStage(const void*, size_t, std::string* why, const FunctionConstants&, uint32_t, const KnownBuffer*) {
    *why = "no compiler in this build: it is linked in with MESA_BUILD= (tools/compiler.mk), and was not";
    return nullptr;
}

std::unique_ptr<CompiledProgram> linkProgram(std::shared_ptr<CompiledStage>, std::shared_ptr<CompiledStage>, PixelFormat, std::string* why) {
    *why = "no compiler in this build: it is linked in with MESA_BUILD= (tools/compiler.mk), and was not";
    return nullptr;
}

bool argumentBufferLayout(const void*, size_t, uint32_t, std::vector<std::pair<uint32_t, uint32_t>>*, std::vector<ArgumentBufferData>*, uint32_t*,
                          std::string* why) {
    *why = "no compiler in this build: it is linked in with MESA_BUILD= (tools/compiler.mk), and was not";
    return false;
}

std::vector<StageArgument> stageArguments(const void*, size_t) { return {}; }

bool knownBufferControlBytes(const void*, size_t, const FunctionConstants&, uint32_t, size_t, std::vector<uint8_t>*, std::string* why) {
    *why = "no compiler in this build: it is linked in with MESA_BUILD= (tools/compiler.mk), and was not";
    return false;
}

std::string stageCacheFileName(const void*, size_t, const FunctionConstants&, uint32_t, const KnownBuffer*) { return {}; }

void stageCacheBuildOverride(const char*) {}

std::unique_ptr<CompiledStage> stageCacheLookup(const void*, size_t, const FunctionConstants&, uint32_t, const KnownBuffer*) { return nullptr; }

bool specialisationIndexLoad(const void*, size_t, const FunctionConstants&, uint32_t, uint32_t, size_t, SpecialisationIndex*) { return false; }

bool specialisationIndexSave(const void*, size_t, const FunctionConstants&, uint32_t, uint32_t, size_t, const SpecialisationIndex&) { return false; }

#else

namespace {

struct ThreadCompiler {
    ir3_compiler* compiler = nullptr;
    ThreadCompiler() {
        a6xx::selectProfile(a6xx::deviceProfile().chipId);
        fd_dev_id id{};
        id.gpu_id = 0;
        id.chip_id = a6xx::deviceProfile().chipId;
        ir3_compiler_options options{};
        options.bindless_fb_read_descriptor = -1;
        glsl_type_singleton_init_or_ref();
        compiler = ir3_compiler_create(nullptr, &id, fd_dev_info_raw(&id), &options);
    }
    ~ThreadCompiler() {
        if (compiler != nullptr) ir3_compiler_destroy(compiler);
        glsl_type_singleton_decref();
    }
};

ir3_compiler* theCompiler() {
    thread_local ThreadCompiler mine;
    return mine.compiler;
}

bool refuse(std::string* why, const std::string& text) {
    *why = text;
    return false;
}

bool textureDim(glsl_sampler_dim dim, uint8_t* out, const char** name) {
    switch (dim) {
    case GLSL_SAMPLER_DIM_1D: *out = kTexDim1D; return true;
    case GLSL_SAMPLER_DIM_2D: *out = kTexDim2D; return true;
    case GLSL_SAMPLER_DIM_3D: *out = kTexDim3D; return true;
    case GLSL_SAMPLER_DIM_CUBE: *out = kTexDimCube; return true;
    case GLSL_SAMPLER_DIM_RECT: *name = "a rectangle"; return false;
    case GLSL_SAMPLER_DIM_BUF: *name = "a texture buffer"; return false;
    case GLSL_SAMPLER_DIM_MS: *out = kTexDimMS; return true;
    default: *name = "of a dimension no texture here has"; return false;
    }
}

bool declaredElement(const std::string& typeName, uint8_t* element) {
    size_t lt = typeName.find('<');
    if (lt == std::string::npos) return false;
    size_t b = lt + 1;
    while (b < typeName.size() && typeName[b] == ' ') b++;
    size_t e = b;
    while (e < typeName.size() && typeName[e] != ',' && typeName[e] != '>' && typeName[e] != ' ') e++;
    std::string t = typeName.substr(b, e - b);
    if (t == "half" || t == "float" || t == "bfloat") *element = kElemFloat;
    else if (t == "uint" || t == "ushort" || t == "uchar") *element = kElemUint;
    else if (t == "int" || t == "short" || t == "char") *element = kElemInt;
    else return false;
    return true;
}

uint8_t elementOf(nir_alu_type t) {
    switch (nir_alu_type_get_base_type(t)) {
    case nir_type_uint: return kElemUint;
    case nir_type_int: return kElemInt;
    default: return kElemFloat;
    }
}

bool walkTextures(nir_shader* nir, Kernel& k, uint32_t* highestSampler, std::string* why) {
    const std::string name = nir->info.name ? nir->info.name : "the kernel";
    *highestSampler = 0;
    bool anySampler = false;
    auto slot = [&](uint32_t index, const char* what, KernelTexture** out) -> bool {
        if (index >= kMaxTextureSlots) {
            return refuse(why, name + " addresses " + what + " " + std::to_string(index) + ": the tables hold " + std::to_string(kMaxTextureSlots) +
                                   " (0 to " + std::to_string(kMaxTextureSlots - 1) + ")");
        }
        *out = &k.textures[index];
        return true;
    };
    nir_foreach_function_impl(impl, nir) {
        nir_foreach_block(block, impl) {
            nir_foreach_instr(instr, block) {
                if (instr->type == nir_instr_type_tex) {
                    nir_tex_instr* tex = nir_instr_as_tex(instr);
                    if (nir_tex_instr_src_index(tex, nir_tex_src_texture_offset) >= 0 || nir_tex_instr_src_index(tex, nir_tex_src_sampler_offset) >= 0 ||
                        nir_tex_instr_src_index(tex, nir_tex_src_texture_handle) >= 0 || nir_tex_instr_src_index(tex, nir_tex_src_sampler_handle) >= 0 ||
                        nir_tex_instr_src_index(tex, nir_tex_src_texture_deref) >= 0 || nir_tex_instr_src_index(tex, nir_tex_src_sampler_deref) >= 0) {
                        return refuse(why, name + " samples a texture or sampler chosen at run time: only Metal's own [[texture(n)]] and [[sampler(m)]] indices are served");
                    }
                    KernelTexture* t = nullptr;
                    if (!slot(tex->texture_index, "texture", &t)) return false;
                    const char* dimName = nullptr;
                    uint8_t dim = 0;
                    if (!textureDim(tex->sampler_dim, &dim, &dimName)) {
                        return refuse(why, name + ": texture " + std::to_string(tex->texture_index) + " is " + dimName + ": not served yet");
                    }
                    if (t->kind == kTexImage) {
                        return refuse(why, name + " both samples and stores through texture " + std::to_string(tex->texture_index));
                    }
                    t->kind = kTexSampled;
                    t->dim = dim;
                    t->isArray = tex->is_array ? 1 : 0;
                    if (!nir_tex_instr_is_query(tex)) t->element = elementOf(tex->dest_type);
                    t->bits = 0;
                    t->read = 1;
                    if (nir_tex_instr_need_sampler(tex)) {
                        if (tex->sampler_index >= kMaxSamplerSlots) {
                            return refuse(why, name + " addresses sampler " + std::to_string(tex->sampler_index) + ": the tables hold " +
                                                   std::to_string(kMaxSamplerSlots) + " (0 to " + std::to_string(kMaxSamplerSlots - 1) + ")");
                        }
                        k.samplerMask |= 1u << tex->sampler_index;
                        if (!anySampler || tex->sampler_index > *highestSampler) *highestSampler = tex->sampler_index;
                        anySampler = true;
                    }
                } else if (instr->type == nir_instr_type_intrinsic) {
                    nir_intrinsic_instr* in = nir_instr_as_intrinsic(instr);
                    bool load = in->intrinsic == nir_intrinsic_image_load, store = in->intrinsic == nir_intrinsic_image_store;
                    bool size = in->intrinsic == nir_intrinsic_image_size || in->intrinsic == nir_intrinsic_image_levels || in->intrinsic == nir_intrinsic_image_samples;
                    if (in->intrinsic == nir_intrinsic_image_atomic || in->intrinsic == nir_intrinsic_image_atomic_swap) {
                        return refuse(why, name + " uses an image atomic: not served yet");
                    }
                    if (!load && !store && !size) continue;
                    if (!nir_src_is_const(in->src[0])) {
                        return refuse(why, name + " stores or loads through an image chosen at run time: only Metal's own [[texture(n)]] indices are served");
                    }
                    uint32_t index = uint32_t(nir_src_as_uint(in->src[0]));
                    KernelTexture* t = nullptr;
                    if (!slot(index, "image", &t)) return false;
                    const char* dimName = nullptr;
                    uint8_t dim = 0;
                    if (!textureDim(nir_intrinsic_image_dim(in), &dim, &dimName)) {
                        return refuse(why, name + ": image " + std::to_string(index) + " is " + dimName + ": not served yet");
                    }
                    if (t->kind == kTexSampled) {
                        return refuse(why, name + " both samples and stores through texture " + std::to_string(index));
                    }
                    t->kind = kTexImage;
                    t->dim = dim;
                    t->isArray = nir_intrinsic_image_array(in) ? 1 : 0;
                    if (store) {
                        t->element = elementOf(nir_intrinsic_src_type(in));
                        t->bits = uint8_t(nir_src_bit_size(in->src[3]));
                        t->write = 1;
                    } else if (load) {
                        t->element = elementOf(nir_intrinsic_dest_type(in));
                        t->bits = uint8_t(in->def.bit_size);
                        t->read = 1;
                    }
                }
            }
        }
    }
    k.numTextureSlots = 0;
    for (uint32_t i = 0; i < kMaxTextureSlots; i++) {
        if (k.textures[i].kind == kTexSampled) k.numTextureSlots = i + 1;
    }
    return true;
}

struct Translation {
    void* mem = nullptr;
    nir_shader* nir = nullptr;
    air_shader_info info{};
    ir3_shader* shader = nullptr;
    ir3_shader_variant* v = nullptr;
    uint32_t* bin = nullptr;
    uint8_t fbTargets[kMaxTextureSlots] = {};
    Translation() = default;
    Translation(const Translation&) = delete;
    Translation& operator=(const Translation&) = delete;
    ~Translation() {
        if (shader != nullptr) ralloc_free(shader);
        if (mem != nullptr) ralloc_free(mem);
    }
    const char* name() const { return nir != nullptr && nir->info.name ? nir->info.name : "the function"; }
};

bool foldKnownLoad(nir_builder* b, nir_intrinsic_instr* intr, void* data) {
    const KnownBuffer* known = static_cast<const KnownBuffer*>(data);
    if (intr->intrinsic != nir_intrinsic_load_ubo || !nir_src_is_const(intr->src[0]) || !nir_src_is_const(intr->src[1])) return false;
    if (nir_src_as_uint(intr->src[0]) != known->binding) return false;
    const unsigned bits = intr->def.bit_size, comps = intr->def.num_components;
    const uint64_t at = nir_src_as_uint(intr->src[1]);
    if (bits % 8 != 0 || at + uint64_t(comps) * (bits / 8) > known->bytes.size()) return false;
    if (!known->fold.empty()) {
        if (at + uint64_t(comps) * (bits / 8) > known->fold.size()) return false;
        for (uint64_t i = at; i < at + uint64_t(comps) * (bits / 8); i++) {
            if (known->fold[i] == 0) return false;
        }
    }
    nir_const_value values[NIR_MAX_VEC_COMPONENTS];
    for (unsigned c = 0; c < comps; c++) {
        uint64_t v = 0;
        memcpy(&v, known->bytes.data() + at + c * (bits / 8), bits / 8);
        values[c] = nir_const_value_for_raw_uint(v, bits);
    }
    b->cursor = nir_before_instr(&intr->instr);
    nir_def_replace(&intr->def, nir_build_imm(b, comps, bits, values));
    return true;
}

struct KeptTranslation {
    uint64_t key;
    nir_shader* nir;
    air_shader_info info;
};
std::mutex gKeptLock;
std::condition_variable gKeptChanged;
std::vector<KeptTranslation> gKept;
std::vector<uint64_t> gTranslating;
constexpr size_t kKeptTranslations = 6;

bool translatedAgain(uint64_t key, Translation& t) {
    std::unique_lock<std::mutex> g(gKeptLock);
    for (;;) {
        for (const KeptTranslation& k : gKept) {
            if (k.key != key) continue;
            t.nir = nir_shader_clone(t.mem, k.nir);
            t.nir->options = ir3_get_compiler_options(theCompiler());
            t.info = k.info;
            return true;
        }
        if (std::find(gTranslating.begin(), gTranslating.end(), key) == gTranslating.end()) break;
        gKeptChanged.wait(g);
    }
    gTranslating.push_back(key);
    return false;
}

bool doneTranslating(uint64_t key, Translation* t) {
    std::lock_guard<std::mutex> g(gKeptLock);
    gTranslating.erase(std::remove(gTranslating.begin(), gTranslating.end(), key), gTranslating.end());
    gKeptChanged.notify_all();
    if (t == nullptr || gKept.size() >= kKeptTranslations) return false;
    gKept.push_back(KeptTranslation{key, t->nir, t->info});
    t->nir = nir_shader_clone(t->mem, gKept.back().nir);
    return true;
}

bool dropUnreadScratch(nir_shader* nir) {
    bool reads = false;
    nir_foreach_function_impl(impl, nir) {
        nir_foreach_block(block, impl) {
            nir_foreach_instr(instr, block) {
                if (instr->type == nir_instr_type_intrinsic && nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_load_scratch) reads = true;
            }
        }
    }
    if (reads || nir->scratch_size == 0) return false;
    nir_foreach_function_impl(impl, nir) {
        nir_foreach_block(block, impl) {
            nir_foreach_instr_safe(instr, block) {
                if (instr->type == nir_instr_type_intrinsic && nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_store_scratch) {
                    nir_instr_remove(instr);
                }
            }
        }
        nir_metadata_preserve(impl, nir_metadata_control_flow);
    }
    nir->scratch_size = 0;
    nir_opt_dce(nir);
    return true;
}

void phase(const char* what) {
    static const bool on = getenv("HAKIOS_METAL_PHASES") != nullptr;
    if (!on) return;
    static thread_local std::chrono::steady_clock::time_point last;
    const auto now = std::chrono::steady_clock::now();
    if (what != nullptr) std::fprintf(stderr, "phase: %-28s %8.1f ms\n", what, std::chrono::duration<double, std::milli>(now - last).count());
    last = now;
}

bool translate(const void* bitcode, size_t size, Translation& t, std::string* why, const FunctionConstants& supplied, const KnownBuffer* known = nullptr) {
    phase(nullptr);
    t.mem = ralloc_context(nullptr);
    uint64_t key = 0;
    if (known != nullptr) {
        key = 0xcbf29ce484222325ull;
        for (size_t i = 0; i < size; i++) key = (key ^ static_cast<const uint8_t*>(bitcode)[i]) * 0x100000001b3ull;
        for (const FunctionConstant& f : supplied) key = (key ^ (uint64_t(f.index) * 0x9e3779b97f4a7c15ull ^ f.bits)) * 0x100000001b3ull;
        for (const LinkedFunction& l : tLinked) {
            for (uint8_t b : l.bitcode) key = (key ^ b) * 0x100000001b3ull;
            for (char ch : l.name) key = (key ^ uint8_t(ch)) * 0x100000001b3ull;
        }
        key ^= size;
        if (translatedAgain(key, t)) {
            phase("air_to_nir (a copy)");
        }
    }
    if (t.nir == nullptr) {
        void* mem = known != nullptr ? ralloc_context(nullptr) : t.mem;
        air_constant_value* constants = nullptr;
        unsigned numConstants = air_module_function_constants(mem, bitcode, size, &constants);
        for (const FunctionConstant& f : supplied) {
            for (unsigned i = 0; i < numConstants; i++) {
                if (constants[i].index == f.index) {
                    constants[i].bits = f.bits;
                    constants[i].supplied = true;
                }
            }
        }
        air_to_nir_options options{};
        options.constants = constants;
        options.num_constants = numConstants;
        std::vector<air_stitch_function> linked;
        for (const LinkedFunction& l : tLinked) linked.push_back(air_stitch_function{l.name.c_str(), l.bitcode.data(), l.bitcode.size()});
        options.linked = linked.empty() ? nullptr : linked.data();
        options.num_linked = unsigned(linked.size());
        const char* error = nullptr;
        t.nir = air_to_nir(mem, bitcode, size, nullptr, &options, ir3_get_compiler_options(theCompiler()), &t.info, &error);
        if (t.nir == nullptr) {
            if (mem != t.mem) {
                doneTranslating(key, nullptr);
                ralloc_free(mem);
            }
            return refuse(why, std::string("the front end refused it: ") + (error ? error : "no reason given"));
        }
        phase("air_to_nir");
        if (mem != t.mem) {
            for (bool progress = true; progress;) {
                progress = nir_opt_dead_cf(t.nir);
                progress = nir_opt_dce(t.nir) || progress;
                progress = nir_copy_prop(t.nir) || progress;
                progress = nir_opt_constant_folding(t.nir) || progress;
            }
            phase("the kept translation cleaned");
        }
        if (mem != t.mem && !doneTranslating(key, &t)) {
            ralloc_steal(t.mem, mem);
        }
    }
    for (bool progress = known != nullptr; progress;) {
        nir_copy_prop(t.nir);
        progress = nir_opt_constant_folding(t.nir);
        progress = nir_shader_intrinsics_pass(t.nir, foldKnownLoad, nir_metadata_control_flow, const_cast<KnownBuffer*>(known)) || progress;
    }
    if (known != nullptr && getenv("HAKIOS_METAL_NO_EARLY_DCE") == nullptr) {
        for (bool progress = true; progress;) {
            progress = nir_opt_dead_cf(t.nir);
            progress = nir_opt_dce(t.nir) || progress;
            progress = nir_copy_prop(t.nir) || progress;
            progress = nir_opt_constant_folding(t.nir) || progress;
        }
        dropUnreadScratch(t.nir);
    }
    phase("the known buffer folded");
    return true;
}

float floatOfHalf(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000u) << 16, exp = (h >> 10) & 0x1f, mant = h & 0x3ffu;
    uint32_t bits;
    if (exp == 0) {
        float v = float(mant) / 16777216.0f;
        return (h & 0x8000u) ? -v : v;
    }
    bits = exp == 31 ? sign | 0x7f800000u | (mant << 13) : sign | ((exp + 112) << 23) | (mant << 13);
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

bool inlineSamplersOf(const Translation& t, std::vector<std::pair<uint32_t, Sampler>>* out, std::string* why) {
    static const uint32_t kAddress[5] = {4, 0, 2, 3, 5};
    for (unsigned i = 0; i < t.info.num_resources; i++) {
        const air_resource& r = t.info.resources[i];
        if (r.kind != AIR_RESOURCE_SAMPLER || !r.inline_sampler) continue;
        const air_sampler_state& st = r.sampler;
        const std::string what = std::string(t.name()) + "'s constexpr sampler at index " + std::to_string(r.index);
        SamplerDesc d;
        for (int a = 0; a < 3; a++) {
            if (unsigned(st.address[a]) > 4) return refuse(why, what + " has address mode " + std::to_string(unsigned(st.address[a])) + ", which AIR does not have");
        }
        d.sAddress = kAddress[st.address[0]];
        d.tAddress = kAddress[st.address[1]];
        d.rAddress = kAddress[st.address[2]];
        d.minFilter = st.min_filter == AIR_SAMPLER_BICUBIC ? 2 : st.min_filter == AIR_SAMPLER_LINEAR ? 1 : 0;
        d.magFilter = st.mag_filter == AIR_SAMPLER_BICUBIC ? 2 : st.mag_filter == AIR_SAMPLER_LINEAR ? 1 : 0;
        d.mipFilter = unsigned(st.mip_filter);
        d.normalizedCoordinates = !st.pixel_coord;
        if (st.compare_func != 0 && st.compare_func != 8) {
            return refuse(why, what + " compares (compare_func " + std::to_string(st.compare_func) + " in MSL's numbering): comparison samplers are not served yet");
        }
        d.compareFunction = 0;
        d.maxAnisotropy = st.max_anisotropy == 0 ? 1 : st.max_anisotropy;
        d.lodMinClamp = floatOfHalf(st.lod_min);
        d.lodMaxClamp = floatOfHalf(st.lod_max);
        d.borderColor = st.border_color;
        Sampler s;
        std::string swhy;
        if (!makeSampler(d, &s, &swhy)) {
            return refuse(why, what + ": " + swhy);
        }
        out->push_back({r.index, s});
    }
    return true;
}

bool nullTextures(const Translation& t, Kernel& k, bool served, std::string* why) {
    for (unsigned i = 0; i < t.info.num_resources; i++) {
        const air_resource& r = t.info.resources[i];
        if (r.kind != AIR_RESOURCE_TEXTURE || !r.null_texture) continue;
        if (!served) {
            return refuse(why, std::string(t.name()) + " asks for Metal's null texture at index " + std::to_string(r.index) + ": not served in a dispatch yet");
        }
        if (r.index < kMaxTextureSlots && k.textures[r.index].kind == kTexSampled) k.textures[r.index].isNull = 1;
    }
    return true;
}

enum class PassOrder { kCompute, kGraphics };

namespace {
struct FbReadCounts {
    unsigned layer = 0, sample = 0;
};
bool countLayerSample(nir_builder*, nir_intrinsic_instr* in, void* data) {
    auto* c = static_cast<FbReadCounts*>(data);
    c->layer += in->intrinsic == nir_intrinsic_load_layer_id;
    c->sample += in->intrinsic == nir_intrinsic_load_sample_id;
    return false;
}
bool zeroLayerSample(nir_builder* b, nir_intrinsic_instr* in, void* data) {
    const auto* own = static_cast<const FbReadCounts*>(data);
    if (!((in->intrinsic == nir_intrinsic_load_layer_id && own->layer == 0) || (in->intrinsic == nir_intrinsic_load_sample_id && own->sample == 0))) {
        return false;
    }
    b->cursor = nir_before_instr(&in->instr);
    nir_def_rewrite_uses(&in->def, nir_imm_intN_t(b, 0, in->def.bit_size));
    nir_instr_remove(&in->instr);
    return true;
}
}

bool widenHalfVarying(nir_builder* b, nir_intrinsic_instr* intr, void*) {
    const bool store = intr->intrinsic == nir_intrinsic_store_output && b->shader->info.stage == MESA_SHADER_VERTEX;
    const bool load = (intr->intrinsic == nir_intrinsic_load_interpolated_input || intr->intrinsic == nir_intrinsic_load_input) &&
                      b->shader->info.stage == MESA_SHADER_FRAGMENT;
    if (store) {
        if (nir_src_bit_size(intr->src[0]) != 16) return false;
        const nir_alu_type t = nir_intrinsic_src_type(intr);
        const nir_alu_type base = nir_alu_type_get_base_type(t);
        b->cursor = nir_before_instr(&intr->instr);
        nir_def* w = base == nir_type_float ? nir_f2f32(b, intr->src[0].ssa) : base == nir_type_int ? nir_i2i32(b, intr->src[0].ssa) : nir_u2u32(b, intr->src[0].ssa);
        nir_src_rewrite(&intr->src[0], w);
        nir_intrinsic_set_src_type(intr, nir_alu_type(base | 32));
        return true;
    }
    if (load) {
        if (intr->def.bit_size != 16) return false;
        const nir_alu_type base = nir_alu_type_get_base_type(nir_intrinsic_dest_type(intr));
        nir_intrinsic_instr* wide = nir_instr_as_intrinsic(nir_instr_clone(b->shader, &intr->instr));
        wide->def.bit_size = 32;
        nir_intrinsic_set_dest_type(wide, nir_alu_type(base | 32));
        b->cursor = nir_before_instr(&intr->instr);
        nir_builder_instr_insert(b, &wide->instr);
        nir_def* n = base == nir_type_float ? nir_f2f16(b, &wide->def) : nir_u2u16(b, &wide->def);
        nir_def_rewrite_uses(&intr->def, n);
        nir_instr_remove(&intr->instr);
        return true;
    }
    return false;
}

void prefetchSamplersOf(nir_shader* nir, uint8_t samplerOf[32]) {
    memset(samplerOf, 0xfe, 32);
    nir_foreach_function_impl(impl, nir) {
        nir_foreach_block(block, impl) {
            nir_foreach_instr(instr, block) {
                if (instr->type != nir_instr_type_tex) continue;
                nir_tex_instr* tex = nir_instr_as_tex(instr);
                if (!nir_tex_instr_need_sampler(tex) || tex->texture_index >= 32) continue;
                uint8_t& s = samplerOf[tex->texture_index];
                s = s == 0xfe ? uint8_t(tex->sampler_index) : s == tex->sampler_index ? s : 0xff;
            }
        }
    }
}

bool samplesThroughManySamplers(nir_shader* nir) {
    uint8_t samplerOf[32];
    prefetchSamplersOf(nir, samplerOf);
    for (uint8_t s : samplerOf) {
        if (s == 0xff) return true;
    }
    return false;
}

bool fixPrefetchSamplers(nir_shader* nir, ir3_shader_variant* v, std::string* name, std::string* why) {
    uint8_t samplerOf[32];
    prefetchSamplersOf(nir, samplerOf);
    for (unsigned i = 0; i < v->num_sampler_prefetch; i++) {
        ir3_sampler_prefetch& p = v->sampler_prefetch[i];
        if (p.bindless || p.tex_id >= 32 || samplerOf[p.tex_id] == 0xfe) continue;
        if (samplerOf[p.tex_id] == 0xff) {
            return refuse(why, *name + " prefetches texture " + std::to_string(p.tex_id) + ", which it samples through more than one sampler");
        }
        p.samp_id = samplerOf[p.tex_id];
    }
    return true;
}

bool shiftSsbo(nir_builder* b, nir_intrinsic_instr* intr, void* data) {
    int src;
    switch (intr->intrinsic) {
    case nir_intrinsic_load_ssbo:
    case nir_intrinsic_ssbo_atomic:
    case nir_intrinsic_ssbo_atomic_swap:
    case nir_intrinsic_get_ssbo_size: src = 0; break;
    case nir_intrinsic_store_ssbo: src = 1; break;
    default: return false;
    }
    b->cursor = nir_before_instr(&intr->instr);
    nir_src_rewrite(&intr->src[src], nir_iadd_imm(b, intr->src[src].ssa, *static_cast<const uint32_t*>(data)));
    return true;
}

bool lowerPointCoord(nir_builder* b, nir_intrinsic_instr* intr, void*) {
    if (intr->intrinsic != nir_intrinsic_load_point_coord) return false;
    nir_variable* pc = nir_find_variable_with_location(b->shader, nir_var_shader_in, VARYING_SLOT_PNTC);
    if (pc == nullptr) {
        pc = nir_create_variable_with_location(b->shader, nir_var_shader_in, VARYING_SLOT_PNTC, glsl_vec_type(2));
    }
    b->cursor = nir_before_instr(&intr->instr);
    nir_def_rewrite_uses(&intr->def, nir_load_var(b, pc));
    nir_instr_remove(&intr->instr);
    return true;
}

bool lowerUclz(nir_builder* b, nir_instr* instr, void*) {
    if (instr->type != nir_instr_type_alu) return false;
    nir_alu_instr* alu = nir_instr_as_alu(instr);
    if (alu->op != nir_op_uclz) return false;
    b->cursor = nir_before_instr(instr);
    nir_def* x = nir_ssa_for_alu_src(b, alu, 0);
    auto clz32 = [&](nir_def* v) { return nir_isub(b, nir_imm_int(b, 31), nir_ufind_msb(b, v)); };
    nir_def* r;
    if (x->bit_size == 64) {
        nir_def* hi = nir_unpack_64_2x32_split_y(b, x);
        nir_def* lo = nir_unpack_64_2x32_split_x(b, x);
        r = nir_bcsel(b, nir_ieq_imm(b, hi, 0), nir_iadd_imm(b, clz32(lo), 32), clz32(hi));
    } else if (x->bit_size < 32) {
        r = nir_iadd_imm(b, clz32(nir_u2u32(b, x)), -int64_t(32 - x->bit_size));
    } else {
        r = clz32(x);
    }
    nir_def_replace(&alu->def, r);
    return true;
}

bool lowerHalfDerivative(nir_builder* b, nir_intrinsic_instr* intr, void*) {
    switch (intr->intrinsic) {
    case nir_intrinsic_ddx: case nir_intrinsic_ddx_fine: case nir_intrinsic_ddx_coarse:
    case nir_intrinsic_ddy: case nir_intrinsic_ddy_fine: case nir_intrinsic_ddy_coarse:
        break;
    default:
        return false;
    }
    if (intr->def.bit_size != 16) return false;
    b->cursor = nir_before_instr(&intr->instr);
    nir_def* wide = nir_f2f32(b, intr->src[0].ssa);
    nir_intrinsic_instr* d = nir_intrinsic_instr_create(b->shader, intr->intrinsic);
    d->num_components = intr->num_components;
    d->src[0] = nir_src_for_ssa(wide);
    nir_def_init(&d->instr, &d->def, intr->num_components, 32);
    nir_builder_instr_insert(b, &d->instr);
    nir_def_rewrite_uses(&intr->def, nir_f2f16(b, &d->def));
    nir_instr_remove(&intr->instr);
    return true;
}

bool lowerFbRead(nir_shader* nir, uint8_t fbTargets[kMaxTextureSlots], std::string* why) {
    if (nir->info.stage != MESA_SHADER_FRAGMENT || !nir->info.fs.uses_fbfetch_output) return true;
    FbReadCounts own;
    nir_shader_intrinsics_pass(nir, countLayerSample, nir_metadata_all, &own);
    nir_lower_fb_read(nir);
    nir_shader_intrinsics_pass(nir, zeroLayerSample, nir_metadata_control_flow, &own);
    int slotOf[kMaxTextureSlots];
    for (int& x : slotOf) x = -1;
    unsigned nextFree = 0;
    bool ok = true;
    nir_foreach_function_impl(impl, nir) {
        nir_builder b = nir_builder_create(impl);
        nir_foreach_block(block, impl) {
            nir_foreach_instr_safe(instr, block) {
                if (instr->type != nir_instr_type_tex) continue;
                nir_tex_instr* fb = nir_instr_as_tex(instr);
                if (fb->op != nir_texop_txf_ms_fb) continue;
                const int h = nir_tex_instr_src_index(fb, nir_tex_src_texture_handle), c = nir_tex_instr_src_index(fb, nir_tex_src_coord);
                const unsigned target = h >= 0 && nir_src_is_const(fb->src[h].src) ? unsigned(nir_src_as_uint(fb->src[h].src)) : 0;
                if (target >= kMaxTextureSlots || c < 0) {
                    ok = false;
                    continue;
                }
                if (slotOf[target] < 0) {
                    while (nextFree < kMaxTextureSlots && BITSET_TEST(nir->info.textures_used, nextFree)) nextFree++;
                    if (nextFree >= kMaxTextureSlots) {
                        ok = false;
                        continue;
                    }
                    slotOf[target] = int(nextFree++);
                }
                const unsigned slot = unsigned(slotOf[target]);
                b.cursor = nir_before_instr(instr);
                nir_def* coord = fb->src[c].src.ssa;
                nir_tex_instr* tx = nir_tex_instr_create(nir, 2);
                tx->op = nir_texop_txf;
                tx->sampler_dim = GLSL_SAMPLER_DIM_2D;
                tx->coord_components = 2;
                tx->dest_type = nir_type_float32;
                tx->texture_index = slot;
                tx->sampler_index = 0;
                tx->src[0] = nir_tex_src_for_ssa(nir_tex_src_coord, nir_trim_vector(&b, coord, 2));
                tx->src[1] = nir_tex_src_for_ssa(nir_tex_src_lod, nir_imm_int(&b, 0));
                nir_def_init(&tx->instr, &tx->def, 4, 32);
                nir_builder_instr_insert(&b, &tx->instr);
                nir_def_rewrite_uses(&fb->def, &tx->def);
                nir_instr_remove(instr);
                BITSET_SET(nir->info.textures_used, slot);
                fbTargets[slot] = uint8_t(target + 1);
            }
        }
        nir_metadata_preserve(impl, nir_metadata_control_flow);
    }
    if (!ok) return refuse(why, std::string(nir->info.name ? nir->info.name : "the function") + " reads its render targets through slots past the 16 the table holds");
    return true;
}

bool needsQuadHelpers(nir_shader* nir) {
    nir_foreach_function_impl(impl, nir) {
        nir_foreach_block(block, impl) {
            nir_foreach_instr(instr, block) {
                if (instr->type == nir_instr_type_tex && nir_tex_instr_has_implicit_derivative(nir_instr_as_tex(instr))) return true;
                if (instr->type != nir_instr_type_intrinsic) continue;
                switch (nir_instr_as_intrinsic(instr)->intrinsic) {
                case nir_intrinsic_ddx: case nir_intrinsic_ddx_fine: case nir_intrinsic_ddx_coarse:
                case nir_intrinsic_ddy: case nir_intrinsic_ddy_fine: case nir_intrinsic_ddy_coarse:
                    return true;
                default:
                    break;
                }
            }
        }
    }
    return false;
}

bool usesSubgroup(nir_shader* nir) {
    nir_foreach_function_impl(impl, nir) {
        nir_foreach_block(block, impl) {
            nir_foreach_instr(instr, block) {
                if (instr->type != nir_instr_type_intrinsic) continue;
                const char* name = nir_intrinsic_infos[nir_instr_as_intrinsic(instr)->intrinsic].name;
                if (strncmp(name, "quad_", 5) == 0) continue;
                for (const char* word : {"subgroup", "ballot", "vote", "shuffle", "reduce", "scan", "read_invocation", "read_first_invocation", "elect", "rotate"}) {
                    if (strstr(name, word) != nullptr) return true;
                }
            }
        }
    }
    return false;
}

bool usesGlassPrecision(const Translation& t) {
    if (t.nir->info.stage != MESA_SHADER_FRAGMENT || a6xx::deviceProfile().chipId != a6xx::kA640Profile.chipId) return false;
    for (const char* name : {"glass_background_all_lph", "glass_background_cr_lph",
                             "glass_background_sdf_all_lph", "glass_background_sdf_cr_lph",
                             "glass_foreground_sdf_lph"}) {
        if (strcmp(t.name(), name) == 0) return true;
    }
    return false;
}

constexpr unsigned kGlassMergedRegLimit = 8;
constexpr int kGlassMinWaves = 12;

bool compileVariant(Translation& t, PassOrder order, std::string* why, unsigned mergedRegLimit = 0) {
    ir3_compiler* compiler = theCompiler();
    nir_shader* nir = t.nir;
    nir_lower_system_values(nir);
    nir_lower_compute_system_values(nir, nullptr);
    if (nir->info.stage == MESA_SHADER_FRAGMENT) {
        nir_shader_intrinsics_pass(nir, lowerPointCoord, nir_metadata_control_flow, nullptr);
    }
    if (order == PassOrder::kCompute) {
        nir_lower_io(nir, nir_variable_mode(nir_var_shader_in | nir_var_shader_out), ir3_glsl_type_size,
                     nir_lower_io_use_interpolated_input_intrinsics);
    }
    ir3_shader_nir_options nirOptions{};
    if (usesGlassPrecision(t)) {
        nir_lower_mediump_vars(nir, nir_var_function_temp);
        nirOptions.preserve_tex_src_precision = true;
    }
    nir_shader_intrinsics_pass(nir, lowerHalfDerivative, nir_metadata_control_flow, nullptr);
    nir_shader_instructions_pass(nir, lowerUclz, nir_metadata_control_flow, nullptr);
    ir3_nir_lower_io_to_temporaries(nir);
    ir3_finalize_nir(compiler, &nirOptions, nir);
    phase("ir3_finalize_nir");
    if (!lowerFbRead(nir, t.fbTargets, why)) return false;

    t.shader = static_cast<ir3_shader*>(rzalloc_size(nullptr, sizeof(ir3_shader)));
    t.shader->compiler = compiler;
    t.shader->type = nir->info.stage;
    t.shader->nir = nir;
    t.shader->options.nir_options = nirOptions;
    ir3_nir_post_finalize(t.shader);
    phase("ir3_nir_post_finalize");
    bool progress = nir_shader_intrinsics_pass(nir, widenHalfVarying, nir_metadata_control_flow, nullptr);
    if (nir->info.stage == MESA_SHADER_FRAGMENT && a6xx::deviceProfile().chipId == a6xx::kA640Profile.chipId) {
        progress |= nir_opt_gcm(nir, false);
    }
    if (progress) {
        ir3_optimize_loop(compiler, &t.shader->options.nir_options, nir);
    }
    ir3_shader_variant* v = static_cast<ir3_shader_variant*>(rzalloc_size(t.shader, sizeof(ir3_shader_variant)));
    t.v = v;
    v->type = t.shader->type;
    v->compiler = compiler;
    v->shader_options.merged_reg_limit = mergedRegLimit;
    v->const_state = static_cast<struct ir3_const_state*>(rzalloc_size(v, sizeof(struct ir3_const_state)));
    v->const_state->consts_ubo.idx = -1;
    v->const_state->driver_params_ubo.idx = -1;
    v->const_state->primitive_map_ubo.idx = -1;
    v->const_state->primitive_param_ubo.idx = -1;
    v->mergedregs = compiler->gen >= 6;
    v->num_ssbos = nir->info.num_ssbos;
    v->num_ibos = nir->info.num_ssbos + nir->info.num_images;
    v->name = ralloc_strdup(v, nir->info.name);
    if (v->type == MESA_SHADER_FRAGMENT) {
        v->fs.early_fragment_tests = nir->info.fs.early_fragment_tests;
        v->fs.color_is_dual_source = nir->info.fs.color_is_dual_source;
        v->fs.uses_fbfetch_output = nir->info.fs.uses_fbfetch_output;
        v->fs.fbfetch_coherent = nir->info.fs.fbfetch_coherent;
    }
    if (v->type == MESA_SHADER_FRAGMENT && !usesSubgroup(nir)) {
        v->shader_options.api_wavesize = v->shader_options.real_wavesize = IR3_SINGLE_OR_DOUBLE;
    }
    t.shader->variants = v;
    t.shader->variant_count = 1;
    if (nir->info.stage == MESA_SHADER_FRAGMENT && needsQuadHelpers(nir)) nir->info.fs.needs_quad_helper_invocations = true;
    const bool prefetch = compiler->has_fs_tex_prefetch;
    if (nir->info.stage == MESA_SHADER_FRAGMENT && samplesThroughManySamplers(nir)) compiler->has_fs_tex_prefetch = false;
    const int compiled = ir3_compile_shader_nir(compiler, t.shader, v);
    compiler->has_fs_tex_prefetch = prefetch;
    if (compiled != 0) return refuse(why, std::string("ir3 refused ") + t.name());
    phase("ir3_compile_shader_nir");
    {
        std::string name = t.name();
        if (!fixPrefetchSamplers(nir, v, &name, why)) return false;
    }
    t.bin = static_cast<uint32_t*>(ir3_shader_assemble(v));
    if (t.bin == nullptr) return refuse(why, std::string("ir3 compiled ") + t.name() + " and could not assemble it");
    return true;
}

struct KernelHome {
    Kernel& k;
    std::vector<uint32_t>& words;
    std::vector<uint32_t>& immediates;
    std::vector<Resource>& resources;
    std::string& name;
    std::string& listing;
};

bool fillKernel(Translation& t, const KernelHome& out, uint32_t highestSampler, std::string* why) {
    ir3_shader_variant* v = t.v;
    Kernel& k = out.k;
    const struct ir3_const_state* cs = ir3_const_state(v);
    if (cs->ubo_state.num_enabled > kMaxUboRanges) {
        return refuse(why, std::to_string(cs->ubo_state.num_enabled) + " pushed constant ranges: the Kernel holds " + std::to_string(kMaxUboRanges));
    }
    uint32_t numSamp = uint32_t(v->num_samp);
    if (k.samplerMask != 0 && highestSampler + 1 > numSamp) numSamp = highestSampler + 1;
    if (numSamp > 31) {
        return refuse(why, std::string(t.name()) + " counts " + std::to_string(numSamp) + " textures and images: NSAMP holds 31");
    }
    out.name = t.nir->info.name ? t.nir->info.name : "kernel";
    for (unsigned i = 0; i < t.info.num_resources; i++) {
        const air_resource& r = t.info.resources[i];
        Resource::Kind kind = r.kind == AIR_RESOURCE_CONSTANT_BUFFER   ? Resource::kConstantBuffer
                              : r.kind == AIR_RESOURCE_DEVICE_BUFFER   ? Resource::kDeviceBuffer
                              : r.kind == AIR_RESOURCE_THREADGROUP_BUFFER ? Resource::kThreadgroupBuffer
                              : r.kind == AIR_RESOURCE_TEXTURE         ? Resource::kTexture
                              : r.kind == AIR_RESOURCE_IMAGE           ? Resource::kImage
                                                                       : Resource::kSampler;
        Resource res{};
        res.kind = kind; res.index = r.index; res.sizeBytes = r.size; res.read = r.read; res.write = r.write; res.irWrite = r.ir_write;
        res.typeName = r.type_name ? r.type_name : "";
        res.nullTexture = r.null_texture;
        res.inlineSampler = r.inline_sampler;
        if (r.argbuf_set != ~0u) {
            res.argbufSet = r.argbuf_set;
            res.argbufOffset = r.argbuf_offset;
        }
        if ((kind == Resource::kTexture || kind == Resource::kImage) && r.index < kMaxTextureSlots) {
            const KernelTexture& tx = k.textures[r.index];
            if ((kind == Resource::kTexture && tx.kind == kTexSampled) || (kind == Resource::kImage && tx.kind == kTexImage)) {
                res.textureDim = tx.dim;
                res.textureArray = tx.isArray;
                res.element = tx.element;
            }
        }
        uint8_t declared = 0;
        if ((kind == Resource::kTexture || kind == Resource::kImage) && res.textureDim != 0 && declaredElement(res.typeName, &declared) &&
            declared != res.element) {
            static const char* const names[] = {"float", "uint", "int"};
            return refuse(why, out.name + " declares texture " + std::to_string(r.index) + " as " + res.typeName + " but its instructions move " +
                                   names[res.element] + " values through it: the front end's typing of the access is off");
        }
        out.resources.push_back(std::move(res));
    }
    out.words.assign(t.bin, t.bin + v->info.size / 4);
    out.immediates.assign(cs->immediates, cs->immediates + cs->immediates_count);
    static const bool listings = [] { const char* e = getenv("HAKIOS_METAL_LISTING"); return e == nullptr || e[0] != '0'; }();
    if (listings) {
        char* text = nullptr;
        size_t length = 0;
        FILE* f = open_memstream(&text, &length);
        if (f != nullptr) {
            ir3_shader_disasm(v, t.bin, f);
            fclose(f);
            out.listing.assign(text, length);
            free(text);
        }
    }
    k.words = out.words.data();
    k.numWords = uint32_t(out.words.size());
    k.instrlen = v->instrlen;
    k.constlen = v->constlen;
    k.maxReg = v->info.max_reg;
    k.maxHalfReg = v->info.max_half_reg;
    k.doubleThreadsize = v->info.double_threadsize;
    k.mergedRegs = v->mergedregs;
    k.earlyPreamble = v->early_preamble;
    k.branchstackHw = ir3_shader_branchstack_hw(v);
    k.sharedSize = v->shared_size;
    k.pvtmemSize = v->pvtmem_size;
    k.pvtmemPerWave = v->pvtmem_per_wave;
    for (int i = 0; i < 3; i++) k.localSize[i] = v->local_size[i];
    k.localSizeVariable = v->local_size_variable;
    k.localIdRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_LOCAL_INVOCATION_ID);
    k.workGroupIdRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_WORKGROUP_ID);
    k.immediates = out.immediates.empty() ? nullptr : out.immediates.data();
    k.numImmediates = uint32_t(out.immediates.size());
    k.immediatesOffsetVec4 = cs->allocs.max_const_offset_vec4;
    k.driverParamsOffsetVec4 = ir3_const_can_upload(&cs->allocs, IR3_CONST_ALLOC_DRIVER_PARAMS, v->constlen)
                                   ? int32_t(cs->allocs.consts[IR3_CONST_ALLOC_DRIVER_PARAMS].offset_vec4)
                                   : -1;
    k.numUbos = cs->num_ubos;
    k.numSsbos = v->num_ssbos;
    k.ssboUndeclared = 0;
    for (uint32_t slot = 0; slot < k.numSsbos && slot < 32; slot++) {
        bool declared = false;
        for (unsigned i = 0; i < t.info.num_resources; i++) {
            declared |= t.info.resources[i].kind == AIR_RESOURCE_DEVICE_BUFFER && t.info.resources[i].index == slot;
        }
        if (!declared) k.ssboUndeclared |= 1u << slot;
    }
    k.numIbos = v->num_ibos;
    k.numSamp = numSamp;
    for (uint32_t i = 0; i < kMaxUboRanges; i++) {
        if (i < cs->ubo_state.num_enabled) {
            const struct ir3_ubo_range& r = cs->ubo_state.range[i];
            k.uboRanges[i] = KernelUboRange{r.ubo.block, r.offset / 16, r.start / 4, (r.end - r.start) / 4};
        } else {
            k.uboRanges[i] = KernelUboRange{0, 0, 0, 0};
        }
    }
    k.numUboRanges = cs->ubo_state.num_enabled;
    k.numBufs = 0;
    for (uint32_t i = 0; i < kMaxBufs; i++) k.bufs[i] = KernelBuf{0, kNoConstRegid};
    k.numwgConstRegid = kNoConstRegid;
    k.constantDataOffset = v->info.constant_data_offset;
    k.constantDataSize = v->constant_data_size;
    k.constantDataUbo = cs->consts_ubo.idx >= 0 ? uint32_t(cs->consts_ubo.idx) + 1 : 0;
    k.name = out.name.c_str();
    k.source = "";
    return true;
}

constexpr uint32_t kOutputLocations = 96;
struct OutputClasses {
    uint8_t cls[kOutputLocations] = {};
    bool known[kOutputLocations] = {};
};

bool writesMemoryOf(nir_shader* nir) {
    nir_foreach_function_impl(impl, nir) {
        nir_foreach_block(block, impl) {
            nir_foreach_instr(instr, block) {
                if (instr->type != nir_instr_type_intrinsic) continue;
                switch (nir_instr_as_intrinsic(instr)->intrinsic) {
                case nir_intrinsic_store_ssbo: case nir_intrinsic_ssbo_atomic: case nir_intrinsic_ssbo_atomic_swap: case nir_intrinsic_store_global:
                case nir_intrinsic_global_atomic: case nir_intrinsic_global_atomic_swap: case nir_intrinsic_store_deref: {
                    if (nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_store_deref) {
                        nir_deref_instr* d = nir_src_as_deref(nir_instr_as_intrinsic(instr)->src[0]);
                        if (!nir_deref_mode_may_be(d, nir_var_mem_ssbo | nir_var_mem_global)) break;
                    }
                    return true;
                }
                case nir_intrinsic_deref_atomic: case nir_intrinsic_deref_atomic_swap: {
                    nir_deref_instr* d = nir_src_as_deref(nir_instr_as_intrinsic(instr)->src[0]);
                    if (nir_deref_mode_may_be(d, nir_var_mem_ssbo | nir_var_mem_global)) return true;
                    break;
                }
                default: break;
                }
            }
        }
    }
    return false;
}

bool walkOutputClasses(nir_shader* nir, OutputClasses& oc, std::string* why) {
    nir_foreach_shader_out_variable(var, nir) {
        unsigned loc = var->data.location;
        if (loc >= kOutputLocations) {
            return refuse(why, std::string(nir->info.name ? nir->info.name : "the function") + " writes an output at location " + std::to_string(loc) +
                                   ", past the " + std::to_string(kOutputLocations) + " the Stage indexes");
        }
        oc.cls[loc] = glsl_type_is_float_16_32_64(glsl_without_array(var->type)) ? kElemFloat : kElemUint;
        oc.known[loc] = true;
    }
    return true;
}

int writtenOutput(const ir3_shader_variant* v, unsigned slot) {
    for (unsigned i = 0; i < v->outputs_count; i++) {
        if (v->outputs[i].slot == slot && v->outputs[i].regid != a6xx::kRegidNone) return int(i);
    }
    return -1;
}

uint32_t writtenOutputRegid(const ir3_shader_variant* v, unsigned slot) {
    const int k = writtenOutput(v, slot);
    return k < 0 ? a6xx::kRegidNone : ir3_get_output_regid(&v->outputs[k]);
}

bool fillStage(Translation& t, const OutputClasses& oc, Stage& s, std::string* why) {
    const ir3_shader_variant* v = t.v;
    const bool vs = v->type == MESA_SHADER_VERTEX;
    s.kind = vs ? kStageVertex : kStageFragment;
    if (v->inputs_count > kMaxStageInputs) {
        return refuse(why, std::string(t.name()) + " has " + std::to_string(v->inputs_count) + " inputs: the Stage holds " + std::to_string(kMaxStageInputs));
    }
    if (v->outputs_count > kMaxStageOutputs) {
        return refuse(why, std::string(t.name()) + " has " + std::to_string(v->outputs_count) + " outputs: the Stage holds " + std::to_string(kMaxStageOutputs));
    }
    for (unsigned i = 0; i < v->inputs_count; i++) {
        const auto& in = v->inputs[i];
        s.inputs[i] = StageInput{in.slot, in.regid, in.compmask, in.inloc, uint8_t(in.sysval), uint8_t(in.bary), uint8_t(in.flat), uint8_t(in.half)};
    }
    s.numInputs = v->inputs_count;
    s.numOutputs = 0;
    for (unsigned i = 0; i < v->outputs_count; i++) {
        const ir3_shader_output& o = v->outputs[i];
        if (o.regid == a6xx::kRegidNone) continue;
        uint8_t cls = o.slot < kOutputLocations && oc.known[o.slot] ? oc.cls[o.slot] : 0;
        s.outputs[s.numOutputs++] = StageOutput{o.slot, o.regid, uint8_t(o.half), cls};
    }
    s.numAttributes = 0;
    s.positionRegid = a6xx::kRegidNone;
    s.pointSizeRegid = a6xx::kRegidNone;
    s.writesLayer = s.writesViewport = 0;
    if (vs) {
        for (unsigned i = 0; i < v->inputs_count; i++) {
            if (!v->inputs[i].sysval && v->inputs[i].regid != a6xx::kRegidNone) s.numAttributes++;
        }
        s.positionRegid = writtenOutputRegid(v, VARYING_SLOT_POS);
        s.pointSizeRegid = writtenOutputRegid(v, VARYING_SLOT_PSIZ);
        s.writesLayer = writtenOutput(v, VARYING_SLOT_LAYER) >= 0;
        s.writesViewport = writtenOutput(v, VARYING_SLOT_VIEWPORT) >= 0;
    }
    s.vertexIdRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_VERTEX_ID);
    s.instanceIdRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_INSTANCE_ID);
    s.clipMask = v->clip_mask;
    s.cullMask = v->cull_mask;
    s.totalIn = v->total_in;
    s.fragCoordRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_FRAG_COORD);
    s.fragcoordCompmask = v->fragcoord_compmask;
    for (uint32_t i = 0; i < kIjCount; i++) s.ijRegid[i] = ir3_find_sysval_regid(v, SYSTEM_VALUE_BARYCENTRIC_PERSP_PIXEL + i);
    s.faceRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_FRONT_FACE);
    s.sampleIdRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_SAMPLE_ID);
    s.sampleMaskInRegid = ir3_find_sysval_regid(v, SYSTEM_VALUE_SAMPLE_MASK_IN);
    s.numColorOutputs = 0;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        s.colorRegid[i] = a6xx::kRegidNone;
        s.colorHalf[i] = 0;
        if (!vs) {
            int k = writtenOutput(v, gl_varying_slot(FRAG_RESULT_DATA0 + i));
            if (k >= 0) {
                s.colorRegid[i] = v->outputs[k].regid;
                s.colorHalf[i] = v->outputs[k].half;
                s.numColorOutputs = i + 1;
            }
        }
    }
    s.depthRegid = s.sampleMaskRegid = s.stencilRefRegid = a6xx::kRegidNone;
    if (!vs) {
        s.depthRegid = writtenOutputRegid(v, FRAG_RESULT_DEPTH);
        s.sampleMaskRegid = writtenOutputRegid(v, FRAG_RESULT_SAMPLE_MASK);
        s.stencilRefRegid = writtenOutputRegid(v, FRAG_RESULT_STENCIL);
    }
    s.writesPos = v->writes_pos;
    s.writesSmask = v->writes_smask;
    s.writesStencilref = v->writes_stencilref;
    s.dualSrcBlend = v->dual_src_blend;
    s.hasKill = v->has_kill;
    s.perSamp = v->per_samp;
    s.readsPrimid = v->reads_primid;
    s.fbRead = v->fb_read;
    s.needPixlod = v->need_pixlod;
    s.needFullQuad = v->need_full_quad;
    s.numSamplerPrefetch = v->num_sampler_prefetch;
    for (unsigned i = 0; i < v->num_sampler_prefetch && i < kMaxSamplerPrefetch; i++) {
        const ir3_sampler_prefetch& p = v->sampler_prefetch[i];
        s.prefetch[i] = SamplerPrefetch{p.src, p.samp_id, p.tex_id, p.dst, p.wrmask, p.half_precision, uint8_t(p.tex_opc == OPC_SAM ? 1 : 0),
                                        uint8_t(p.bindless ? 1 : 0)};
    }
    s.prefetchEndOfQuad = v->prefetch_end_of_quad;
    return true;
}

std::string stageName(const CompiledStage& s) {
    return std::string(s.stage.kind == kStageVertex ? "the vertex stage " : "the fragment stage ") + s.name;
}

const char* className(uint8_t element) { return element == kElemFloat ? "floats" : "integers"; }

}

namespace {
std::string kernelCacheName(const void* bitcode, size_t size, const FunctionConstants& constants);
std::unique_ptr<CompiledKernel> kernelCacheFind(const std::string& name);
void kernelCacheSave(const std::string& name, const CompiledKernel& k);
}

bool hasCompiler() { return theCompiler() != nullptr; }

std::unique_ptr<CompiledKernel> compileAir(const void* bitcode, size_t size, std::string* why, const FunctionConstants& constants) {
    if (theCompiler() == nullptr) {
        refuse(why, "ir3 has no compiler for the selected chip");
        return nullptr;
    }
    const std::string cacheName = kernelCacheName(bitcode, size, constants);
    if (std::unique_ptr<CompiledKernel> hit = kernelCacheFind(cacheName)) return hit;
    Translation t;
    if (!translate(bitcode, size, t, why, constants)) return nullptr;
    if (t.nir->info.stage != MESA_SHADER_COMPUTE) {
        refuse(why, std::string(t.info.entry_point ? t.info.entry_point : "the function") +
                        " is not a compute kernel; a vertex or fragment function goes through compileStage");
        return nullptr;
    }
    auto out = std::make_unique<CompiledKernel>();
    uint32_t highestSampler = 0;
    if (!walkTextures(t.nir, out->kernel, &highestSampler, why)) return nullptr;
    if (!nullTextures(t, out->kernel, true, why)) return nullptr;
    if (!inlineSamplersOf(t, &out->inlineSamplers, why)) return nullptr;
    if (!compileVariant(t, PassOrder::kCompute, why)) return nullptr;
    KernelHome home{out->kernel, out->words, out->immediates, out->resources, out->name, out->listing};
    if (!fillKernel(t, home, highestSampler, why)) return nullptr;
    out->threadgroupBytes = t.info.threadgroup_bytes;
    out->hasThreadgroupArg = t.info.has_threadgroup_arg;
    out->threadgroupArgBase = t.info.threadgroup_arg_base;
    if (!cacheName.empty()) kernelCacheSave(cacheName, *out);
    return out;
}

namespace {
std::unique_ptr<CompiledStage> compileStageOnce(const void* bitcode, size_t size, std::string* why, const FunctionConstants& constants, uint32_t iboBase,
                                                const KnownBuffer* known, bool* glassOccupancy = nullptr);
}

namespace {
struct CacheWriter {
    std::string out;
    void raw(const void* p, size_t n) { out.append(static_cast<const char*>(p), n); }
    void u32(uint32_t v) { raw(&v, 4); }
    void str(const std::string& v) { u32(uint32_t(v.size())); raw(v.data(), v.size()); }
};
struct CacheReader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    bool raw(void* dst, size_t n) {
        if (!ok || size_t(end - p) < n) return ok = false;
        memcpy(dst, p, n);
        p += n;
        return true;
    }
    uint32_t u32() { uint32_t v = 0; raw(&v, 4); return v; }
    std::string str() {
        uint32_t n = u32();
        if (!ok || size_t(end - p) < n) { ok = false; return {}; }
        std::string v(reinterpret_cast<const char*>(p), n);
        p += n;
        return v;
    }
};
constexpr uint32_t kCacheMagic = 0x32434d48;
constexpr uint32_t kIndexMagic = 0x4b534d48;
constexpr uint32_t kKernelMagic = 0x4b434d48;
constexpr uint64_t kCacheCapBytes = 96ull << 20;
constexpr size_t kCacheFileMost = 16u << 20;
#ifdef HAKIOS_METAL_CACHE_BUILD
const char* const kCacheBuildDefault = HAKIOS_METAL_CACHE_BUILD;
#else
const char* const kCacheBuildDefault = __DATE__ " " __TIME__;
#endif
std::mutex gCacheLock;
std::mutex gIndexSaveLock;
std::string gCacheBuildOverride;
std::map<std::string, uint64_t> gCacheUsed;

std::string cacheBuild() {
    std::lock_guard<std::mutex> hold(gCacheLock);
    return gCacheBuildOverride.empty() ? std::string(kCacheBuildDefault) : gCacheBuildOverride;
}

uint64_t cacheChecksum(const void* p, size_t n) {
    uint64_t h = 0x9e3779b97f4a7c15ull;
    for (size_t i = 0; i < n; i++) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 0x100000001b3ull;
    return h;
}

uint64_t fileBytes(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) ? uint64_t(st.st_size) : 0;
}

bool endsWith(const std::string& s, const char* tail) {
    const size_t n = strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

bool cacheFileStale(const std::string& path, const std::string& build) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (endsWith(path, ".tmp")) return time(nullptr) - st.st_mtime > 600;
    if (!endsWith(path, ".stage") && !endsWith(path, ".keys") && !endsWith(path, ".kernel")) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    uint8_t head[8 + 256];
    const size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    uint32_t magic = 0, length = 0;
    if (n < 4) return true;
    memcpy(&magic, head, 4);
    if (magic == 0x53434d48) return true;
    if (magic != kCacheMagic && magic != kIndexMagic && magic != kKernelMagic) return false;
    if (n < 8) return true;
    memcpy(&length, head + 4, 4);
    return length != build.size() || n < 8 + size_t(length) || memcmp(head + 8, build.data(), length) != 0;
}

bool cacheRoom(const std::string& dir, const std::string& path, size_t bytes) {
    const std::string build = cacheBuild();
    std::lock_guard<std::mutex> hold(gCacheLock);
    auto it = gCacheUsed.find(dir);
    if (it == gCacheUsed.end()) {
        uint64_t used = 0;
        if (DIR* d = opendir(dir.c_str())) {
            while (dirent* e = readdir(d)) {
                if (e->d_name[0] == '.') continue;
                const std::string file = dir + "/" + e->d_name;
                if (cacheFileStale(file, build) && unlink(file.c_str()) == 0) continue;
                used += fileBytes(file);
            }
            closedir(d);
        }
        it = gCacheUsed.emplace(dir, used).first;
    }
    const uint64_t old = std::min(fileBytes(path), it->second);
    const uint64_t used = it->second - old;
    if (used + bytes > kCacheCapBytes) return false;
    it->second = used + bytes;
    return true;
}

void cacheWrite(const std::string& dir, const std::string& name, CacheWriter& w) {
    if (dir.empty() || name.empty()) return;
    const uint64_t sum = cacheChecksum(w.out.data(), w.out.size());
    w.raw(&sum, sizeof(sum));
    const std::string path = dir + name;
    if (w.out.size() > kCacheFileMost || !cacheRoom(dir, path, w.out.size())) return;
    const std::string tmp = path + "." + std::to_string(getpid()) + "." + std::to_string(std::hash<std::thread::id>()(std::this_thread::get_id())) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) return;
    const bool written = fwrite(w.out.data(), 1, w.out.size(), f) == w.out.size();
    const bool closed = fclose(f) == 0;
    if (!written || !closed || rename(tmp.c_str(), path.c_str()) != 0) remove(tmp.c_str());
}

bool cacheRead(const std::string& path, std::string* data) {
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    char chunk[65536];
    data->clear();
    for (size_t n; (n = fread(chunk, 1, sizeof(chunk), f)) > 0;) {
        data->append(chunk, n);
        if (data->size() > kCacheFileMost) break;
    }
    fclose(f);
    if (data->size() > kCacheFileMost || data->size() < sizeof(uint64_t)) return false;
    uint64_t sum = 0;
    memcpy(&sum, data->data() + data->size() - sizeof(sum), sizeof(sum));
    data->resize(data->size() - sizeof(sum));
    return sum == cacheChecksum(data->data(), data->size());
}

std::vector<std::string> cacheSeedDirs() {
    std::vector<std::string> out;
    const char* seed = getenv("HAKIOS_METAL_CACHE_SEED");
    for (const char* p = seed; p != nullptr && *p != 0;) {
        const char* colon = strchr(p, ':');
        std::string dir(p, colon != nullptr ? size_t(colon - p) : strlen(p));
        p = colon != nullptr ? colon + 1 : nullptr;
        if (!dir.empty()) out.push_back(std::move(dir));
    }
    return out;
}

std::string cacheWritableDir() {
    const char* dir = getenv("HAKIOS_METAL_CACHE");
    return dir != nullptr ? std::string(dir) : std::string();
}

struct CacheHash {
    uint64_t h[2] = {0xcbf29ce484222325ull, 0x84222325cbf29ce4ull};
    void mix(const void* p, size_t n) {
        for (size_t i = 0; i < n; i++) {
            const uint8_t b = static_cast<const uint8_t*>(p)[i];
            h[0] = (h[0] ^ b) * 0x100000001b3ull;
            h[1] = (h[1] ^ b) * 0x1000193ull + (h[1] >> 29);
        }
    }
    std::string name(const char* suffix) const {
        char out[80];
        snprintf(out, sizeof(out), "/%016llx%016llx%s", (unsigned long long)h[0], (unsigned long long)h[1], suffix);
        return out;
    }
};

bool cacheConfigured() {
    const char* dir = getenv("HAKIOS_METAL_CACHE");
    const char* seed = getenv("HAKIOS_METAL_CACHE_SEED");
    return (dir != nullptr && dir[0] != 0) || (seed != nullptr && seed[0] != 0);
}

CacheHash cacheHashOf(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, bool canonical = false) {
    CacheHash c;
    const std::string build = cacheBuild();
    const uint32_t layout[3] = {uint32_t(sizeof(Stage)), uint32_t(sizeof(Kernel)), iboBase};
    c.mix(build.data(), build.size());
    c.mix(layout, sizeof(layout));
    const uint32_t chip = a6xx::deviceProfile().chipId;
    if (chip != a6xx::kChipId) c.mix(&chip, sizeof(chip));
    c.mix(bitcode, size);
    for (const LinkedFunction& l : tLinked) {
        c.mix(l.name.data(), l.name.size() + 1);
        c.mix(l.bitcode.data(), l.bitcode.size());
    }
    FunctionConstants ordered = constants;
    if (canonical) std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.index < b.index; });
    for (const FunctionConstant& k : ordered) {
        c.mix(&k.index, sizeof(k.index));
        c.mix(&k.bits, sizeof(k.bits));
    }
    return c;
}

std::string stageCacheName(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, const KnownBuffer* known, bool canonical = true) {
    if (!cacheConfigured()) return {};
    CacheHash c = cacheHashOf(bitcode, size, constants, iboBase, canonical);
    if (known != nullptr) {
        c.mix(&known->binding, sizeof(known->binding));
        if (known->fold.empty()) {
            c.mix(known->bytes.data(), known->bytes.size());
        } else {
            static const char tag[] = "fold";
            c.mix(tag, sizeof(tag));
            c.mix(known->fold.data(), known->fold.size());
            for (size_t i = 0; i < known->bytes.size(); i++) {
                const uint8_t b = i < known->fold.size() && known->fold[i] != 0 ? known->bytes[i] : 0;
                c.mix(&b, 1);
            }
        }
    }
    return c.name(".stage");
}

std::string specialisationIndexName(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, uint32_t binding, size_t length, bool canonical = true) {
    if (!cacheConfigured()) return {};
    CacheHash c = cacheHashOf(bitcode, size, constants, iboBase, canonical);
    static const char tag[] = "keys";
    const uint32_t shape[2] = {binding, uint32_t(length)};
    c.mix(tag, sizeof(tag));
    c.mix(shape, sizeof(shape));
    return c.name(".keys");
}

void stageCacheSave(const std::string& name, const CompiledStage& s) {
    CacheWriter w;
    w.u32(kCacheMagic);
    w.str(cacheBuild());
    w.raw(&s.stage, sizeof(s.stage));
    w.u32(uint32_t(s.words.size()));
    w.raw(s.words.data(), s.words.size() * 4);
    w.u32(uint32_t(s.immediates.size()));
    w.raw(s.immediates.data(), s.immediates.size() * 4);
    w.u32(uint32_t(s.resources.size()));
    for (const Resource& r : s.resources) {
        w.u32(uint32_t(r.kind));
        w.u32(r.index);
        w.u32(r.sizeBytes);
        const uint8_t flags[8] = {r.read, r.write, r.irWrite, r.textureDim, r.textureArray, r.element, r.nullTexture, r.inlineSampler};
        w.raw(flags, sizeof(flags));
        w.str(r.typeName);
        w.u32(r.argbufSet);
        w.u32(r.argbufOffset);
    }
    w.u32(uint32_t(s.varyingNames.size()));
    for (const std::string& v : s.varyingNames) w.str(v);
    w.u32(uint32_t(s.inlineSamplers.size()));
    for (const auto& is : s.inlineSamplers) {
        w.u32(is.first);
        w.raw(&is.second, sizeof(is.second));
    }
    w.u32(s.iboBase);
    w.u32(s.writesMemory ? 1 : 0);
    w.str(s.name);
    w.str(s.listing);
    cacheWrite(cacheWritableDir(), name, w);
}

std::unique_ptr<CompiledStage> stageCacheLoad(const std::string& path) {
    std::string data;
    if (!cacheRead(path, &data)) return nullptr;
    CacheReader r{reinterpret_cast<const uint8_t*>(data.data()), reinterpret_cast<const uint8_t*>(data.data()) + data.size()};
    auto s = std::make_unique<CompiledStage>();
    if (r.u32() != kCacheMagic || r.str() != cacheBuild() || !r.raw(&s->stage, sizeof(s->stage))) return nullptr;
    const size_t left = data.size();
    const uint32_t words = r.u32();
    if (!r.ok || words > left / 4) return nullptr;
    s->words.resize(words);
    r.raw(s->words.data(), s->words.size() * 4);
    const uint32_t immediates = r.u32();
    if (!r.ok || immediates > left / 4) return nullptr;
    s->immediates.resize(immediates);
    r.raw(s->immediates.data(), s->immediates.size() * 4);
    const uint32_t resources = r.u32();
    if (!r.ok || resources > left / 16) return nullptr;
    s->resources.resize(resources);
    for (Resource& res : s->resources) {
        res.kind = Resource::Kind(r.u32());
        res.index = r.u32();
        res.sizeBytes = r.u32();
        uint8_t flags[8] = {};
        r.raw(flags, sizeof(flags));
        res.read = flags[0], res.write = flags[1], res.irWrite = flags[2], res.textureDim = flags[3];
        res.textureArray = flags[4], res.element = flags[5], res.nullTexture = flags[6], res.inlineSampler = flags[7];
        res.typeName = r.str();
        res.argbufSet = r.u32();
        res.argbufOffset = r.u32();
    }
    const uint32_t varyings = r.u32();
    if (!r.ok || varyings > left / 4) return nullptr;
    s->varyingNames.resize(varyings);
    for (std::string& v : s->varyingNames) v = r.str();
    const uint32_t samplers = r.u32();
    if (!r.ok || samplers > left / 4) return nullptr;
    s->inlineSamplers.resize(samplers);
    for (auto& is : s->inlineSamplers) {
        is.first = r.u32();
        r.raw(&is.second, sizeof(is.second));
    }
    s->iboBase = r.u32();
    s->writesMemory = r.u32() != 0;
    s->name = r.str();
    s->listing = r.str();
    if (!r.ok || r.p != r.end) return nullptr;
    s->stage.k.words = s->words.data();
    s->stage.k.numWords = uint32_t(s->words.size());
    s->stage.k.immediates = s->immediates.empty() ? nullptr : s->immediates.data();
    s->stage.k.numImmediates = uint32_t(s->immediates.size());
    s->stage.k.name = s->name.c_str();
    s->stage.k.source = "";
    return s;
}

std::unique_ptr<CompiledStage> stageCacheFind(const std::string& name) {
    if (name.empty()) return nullptr;
    const std::string dir = cacheWritableDir();
    if (!dir.empty()) {
        if (std::unique_ptr<CompiledStage> s = stageCacheLoad(dir + name)) return s;
    }
    for (const std::string& seed : cacheSeedDirs()) {
        if (std::unique_ptr<CompiledStage> s = stageCacheLoad(seed + name)) return s;
    }
    return nullptr;
}

std::string kernelCacheName(const void* bitcode, size_t size, const FunctionConstants& constants) {
    if (!cacheConfigured()) return {};
    CacheHash c = cacheHashOf(bitcode, size, constants, 0);
    const char tag[] = "kernel";
    c.mix(tag, sizeof(tag));
    return c.name(".kernel");
}

void kernelCacheSave(const std::string& name, const CompiledKernel& k) {
    CacheWriter w;
    w.u32(kKernelMagic);
    w.str(cacheBuild());
    Kernel copy = k.kernel;
    copy.words = nullptr, copy.immediates = nullptr, copy.name = nullptr, copy.source = nullptr;
    w.raw(&copy, sizeof(copy));
    w.u32(uint32_t(k.words.size()));
    w.raw(k.words.data(), k.words.size() * 4);
    w.u32(uint32_t(k.immediates.size()));
    w.raw(k.immediates.data(), k.immediates.size() * 4);
    w.u32(uint32_t(k.resources.size()));
    for (const Resource& res : k.resources) {
        w.u32(uint32_t(res.kind));
        w.u32(res.index);
        w.u32(res.sizeBytes);
        const uint8_t flags[8] = {res.read, res.write, res.irWrite, res.textureDim, res.textureArray, res.element, res.nullTexture, res.inlineSampler};
        w.raw(flags, sizeof(flags));
        w.str(res.typeName);
        w.u32(res.argbufSet);
        w.u32(res.argbufOffset);
    }
    w.u32(uint32_t(k.inlineSamplers.size()));
    for (const auto& is : k.inlineSamplers) {
        w.u32(is.first);
        w.raw(&is.second, sizeof(is.second));
    }
    w.u32(k.threadgroupBytes);
    w.u32(k.hasThreadgroupArg ? 1 : 0);
    w.u32(k.threadgroupArgBase);
    w.str(k.name);
    w.str(k.listing);
    cacheWrite(cacheWritableDir(), name, w);
}

std::unique_ptr<CompiledKernel> kernelCacheLoad(const std::string& path) {
    std::string data;
    if (!cacheRead(path, &data)) return nullptr;
    CacheReader r{reinterpret_cast<const uint8_t*>(data.data()), reinterpret_cast<const uint8_t*>(data.data()) + data.size()};
    auto k = std::make_unique<CompiledKernel>();
    if (r.u32() != kKernelMagic || r.str() != cacheBuild() || !r.raw(&k->kernel, sizeof(k->kernel))) return nullptr;
    const size_t left = data.size();
    const uint32_t words = r.u32();
    if (!r.ok || words > left / 4) return nullptr;
    k->words.resize(words);
    r.raw(k->words.data(), k->words.size() * 4);
    const uint32_t immediates = r.u32();
    if (!r.ok || immediates > left / 4) return nullptr;
    k->immediates.resize(immediates);
    r.raw(k->immediates.data(), k->immediates.size() * 4);
    const uint32_t resources = r.u32();
    if (!r.ok || resources > left / 16) return nullptr;
    k->resources.resize(resources);
    for (Resource& res : k->resources) {
        res.kind = Resource::Kind(r.u32());
        res.index = r.u32();
        res.sizeBytes = r.u32();
        uint8_t flags[8] = {};
        r.raw(flags, sizeof(flags));
        res.read = flags[0], res.write = flags[1], res.irWrite = flags[2], res.textureDim = flags[3];
        res.textureArray = flags[4], res.element = flags[5], res.nullTexture = flags[6], res.inlineSampler = flags[7];
        res.typeName = r.str();
        res.argbufSet = r.u32();
        res.argbufOffset = r.u32();
    }
    const uint32_t samplers = r.u32();
    if (!r.ok || samplers > left / 4) return nullptr;
    k->inlineSamplers.resize(samplers);
    for (auto& is : k->inlineSamplers) {
        is.first = r.u32();
        r.raw(&is.second, sizeof(is.second));
    }
    k->threadgroupBytes = r.u32();
    k->hasThreadgroupArg = r.u32() != 0;
    k->threadgroupArgBase = r.u32();
    k->name = r.str();
    k->listing = r.str();
    if (!r.ok || r.p != r.end) return nullptr;
    k->kernel.words = k->words.data();
    k->kernel.numWords = uint32_t(k->words.size());
    k->kernel.immediates = k->immediates.empty() ? nullptr : k->immediates.data();
    k->kernel.numImmediates = uint32_t(k->immediates.size());
    k->kernel.name = k->name.c_str();
    k->kernel.source = "";
    return k;
}

std::unique_ptr<CompiledKernel> kernelCacheFind(const std::string& name) {
    if (name.empty()) return nullptr;
    const std::string dir = cacheWritableDir();
    if (!dir.empty()) {
        if (std::unique_ptr<CompiledKernel> k = kernelCacheLoad(dir + name)) return k;
    }
    for (const std::string& seed : cacheSeedDirs()) {
        if (std::unique_ptr<CompiledKernel> k = kernelCacheLoad(seed + name)) return k;
    }
    return nullptr;
}

bool specialisationIndexRead(const std::string& path, uint32_t binding, size_t length, SpecialisationIndex* out) {
    std::string data;
    if (!cacheRead(path, &data)) return false;
    CacheReader r{reinterpret_cast<const uint8_t*>(data.data()), reinterpret_cast<const uint8_t*>(data.data()) + data.size()};
    if (r.u32() != kIndexMagic || r.str() != cacheBuild() || r.u32() != binding || r.u32() != length || !r.ok) return false;
    SpecialisationIndex in;
    in.fold.resize(length);
    r.raw(in.fold.data(), length);
    const uint32_t count = r.u32();
    if (!r.ok || count > kMaxSpecialisations) return false;
    in.keys.resize(count);
    for (std::vector<uint8_t>& k : in.keys) {
        k.resize(length);
        r.raw(k.data(), length);
    }
    if (!r.ok || r.p != r.end) return false;
    *out = std::move(in);
    return true;
}
}

std::string stageCacheFileName(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, const KnownBuffer* known) {
    return stageCacheName(bitcode, size, constants, iboBase, known);
}

void stageCacheBuildOverride(const char* build) {
    std::lock_guard<std::mutex> hold(gCacheLock);
    gCacheBuildOverride = build != nullptr ? build : "";
}

std::unique_ptr<CompiledStage> stageCacheLookup(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase,
                                                const KnownBuffer* known) {
    const std::string name = stageCacheName(bitcode, size, constants, iboBase, known);
    if (auto hit = stageCacheFind(name)) return hit;
    if (std::is_sorted(constants.begin(), constants.end(), [](const auto& a, const auto& b) { return a.index < b.index; })) return nullptr;
    return stageCacheFind(stageCacheName(bitcode, size, constants, iboBase, known, false));
}

bool specialisationIndexLoad(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, uint32_t binding, size_t length,
                             SpecialisationIndex* out) {
    if (out == nullptr || length == 0 || length > kMaxSpecialisationBytes) return false;
    const std::string name = specialisationIndexName(bitcode, size, constants, iboBase, binding, length);
    if (name.empty()) return false;
    const std::string legacy = std::is_sorted(constants.begin(), constants.end(), [](const auto& a, const auto& b) { return a.index < b.index; })
                                   ? name : specialisationIndexName(bitcode, size, constants, iboBase, binding, length, false);
    const std::string dir = cacheWritableDir();
    for (const auto& key : {name, legacy}) {
        if (!dir.empty() && specialisationIndexRead(dir + key, binding, length, out)) return true;
        for (const std::string& seed : cacheSeedDirs()) {
            if (specialisationIndexRead(seed + key, binding, length, out)) return true;
        }
        if (legacy == name) break;
    }
    return false;
}

bool specialisationIndexSave(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t iboBase, uint32_t binding, size_t length,
                             const SpecialisationIndex& index) {
    if (length == 0 || length > kMaxSpecialisationBytes || index.fold.size() != length) return false;
    const std::string dir = cacheWritableDir();
    const std::string name = specialisationIndexName(bitcode, size, constants, iboBase, binding, length);
    if (dir.empty() || name.empty()) return false;
    std::lock_guard<std::mutex> hold(gIndexSaveLock);
    CacheWriter w;
    w.u32(kIndexMagic);
    w.str(cacheBuild());
    w.u32(binding);
    w.u32(uint32_t(length));
    w.raw(index.fold.data(), length);
    std::vector<const std::vector<uint8_t>*> keys;
    std::set<std::vector<uint8_t>> seen;
    auto add = [&](const std::vector<uint8_t>& k) {
        if (k.size() == length && keys.size() < kMaxSpecialisations && seen.insert(k).second) keys.push_back(&k);
    };
    for (const std::vector<uint8_t>& k : index.keys) add(k);
    SpecialisationIndex before;
    if (specialisationIndexLoad(bitcode, size, constants, iboBase, binding, length, &before) && before.fold == index.fold) {
        for (const std::vector<uint8_t>& k : before.keys) add(k);
    }
    w.u32(uint32_t(keys.size()));
    for (const std::vector<uint8_t>* k : keys) w.raw(k->data(), length);
    cacheWrite(dir, name, w);
    return true;
}

std::vector<StageArgument> stageArguments(const void* bitcode, size_t size) {
    std::vector<StageArgument> list;
    void* mem = ralloc_context(nullptr);
    air_argument* found = nullptr;
    const unsigned count = air_module_arguments(mem, bitcode, size, &found);
    for (unsigned i = 0; i < count; i++) {
        const air_argument& a = found[i];
        list.push_back(StageArgument{StageArgument::Kind(a.kind), a.name, a.type, a.depth, a.index, a.count, a.size, a.align, a.offset, a.reads, a.writes});
    }
    ralloc_free(mem);
    return list;
}

bool knownBufferControlBytes(const void* bitcode, size_t size, const FunctionConstants& constants, uint32_t binding, size_t length,
                             std::vector<uint8_t>* mask, std::string* why) {
    if (theCompiler() == nullptr) return refuse(why, "ir3 has no compiler for the selected chip");
    KnownBuffer none;
    none.binding = binding;
    none.bytes.assign(length, 0);
    none.fold.assign(length, 0);
    Translation t;
    if (!translate(bitcode, size, t, why, constants, &none)) return false;
    mask->assign(length, 0);
    std::vector<nir_def*> work;
    std::set<nir_def*> seen;
    auto want = [&](nir_src& src) {
        if (seen.insert(src.ssa).second) work.push_back(src.ssa);
    };
    nir_foreach_function_impl(impl, t.nir) {
        nir_foreach_block(block, impl) {
            if (nir_if* branch = nir_block_get_following_if(block)) want(branch->condition);
            nir_foreach_instr(instr, block) {
                if (instr->type != nir_instr_type_intrinsic) continue;
                nir_intrinsic_instr* in = nir_instr_as_intrinsic(instr);
                switch (in->intrinsic) {
                case nir_intrinsic_load_ubo:
                case nir_intrinsic_load_ssbo:
                    want(in->src[0]);
                    want(in->src[1]);
                    break;
                case nir_intrinsic_store_ssbo:
                    want(in->src[1]);
                    want(in->src[2]);
                    break;
                case nir_intrinsic_load_global:
                case nir_intrinsic_load_scratch:
                    want(in->src[0]);
                    break;
                case nir_intrinsic_store_global:
                case nir_intrinsic_store_scratch:
                    want(in->src[1]);
                    break;
                default:
                    break;
                }
            }
        }
    }
    while (!work.empty()) {
        nir_def* def = work.back();
        work.pop_back();
        nir_instr* parent = def->parent_instr;
        if (parent->type == nir_instr_type_alu) {
            nir_alu_instr* alu = nir_instr_as_alu(parent);
            for (unsigned i = 0; i < nir_op_infos[alu->op].num_inputs; i++) want(alu->src[i].src);
        } else if (parent->type == nir_instr_type_phi) {
            nir_foreach_phi_src(ps, nir_instr_as_phi(parent)) want(ps->src);
        } else if (parent->type == nir_instr_type_intrinsic) {
            nir_intrinsic_instr* in = nir_instr_as_intrinsic(parent);
            if (in->intrinsic != nir_intrinsic_load_ubo || !nir_src_is_const(in->src[0]) || nir_src_as_uint(in->src[0]) != binding) continue;
            if (!nir_src_is_const(in->src[1])) continue;
            const uint64_t at = nir_src_as_uint(in->src[1]), n = uint64_t(in->def.num_components) * (in->def.bit_size / 8);
            for (uint64_t i = at; i < at + n && i < length; i++) (*mask)[i] = 1;
        }
    }
    return true;
}

std::unique_ptr<CompiledStage> compileStage(const void* bitcode, size_t size, std::string* why, const FunctionConstants& constants, uint32_t iboBase,
                                           const KnownBuffer* known) {
    if (theCompiler() == nullptr) {
        refuse(why, "ir3 has no compiler for the selected chip");
        return nullptr;
    }
    const std::string name = stageCacheName(bitcode, size, constants, iboBase, known);
    if (std::unique_ptr<CompiledStage> s = stageCacheFind(name)) {
        stageHits.fetch_add(1, std::memory_order_relaxed);
        return s;
    }
    if (!std::is_sorted(constants.begin(), constants.end(), [](const auto& a, const auto& b) { return a.index < b.index; })) {
        if (auto hit = stageCacheFind(stageCacheName(bitcode, size, constants, iboBase, known, false))) {
            stageCacheSave(name, *hit);
            stageHits.fetch_add(1, std::memory_order_relaxed);
            return hit;
        }
    }
    CacheCompileLock lock(cacheWritableDir(), name);
    if (std::unique_ptr<CompiledStage> s = stageCacheFind(name)) {
        stageSharedHits.fetch_add(1, std::memory_order_relaxed);
        stageHits.fetch_add(1, std::memory_order_relaxed);
        return s;
    }
    const auto start = std::chrono::steady_clock::now();
    bool glassOccupancy = false;
    std::unique_ptr<CompiledStage> with = compileStageOnce(bitcode, size, why, constants, iboBase, known, &glassOccupancy);
    std::unique_ptr<CompiledStage> chosen;
    if (with == nullptr || glassOccupancy || with->stage.k.pvtmemSize == 0 || !theCompiler()->has_preamble) {
        chosen = std::move(with);
    } else {
        theCompiler()->has_preamble = false;
        std::string whyNot;
        std::unique_ptr<CompiledStage> without = compileStageOnce(bitcode, size, &whyNot, constants, iboBase, known);
        theCompiler()->has_preamble = true;
        chosen = without != nullptr && preferWithoutPreamble(with->stage.k, without->stage.k) ? std::move(without) : std::move(with);
    }
    if (chosen != nullptr && !name.empty()) stageCacheSave(name, *chosen);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    stageMissUs.fetch_add(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count(), std::memory_order_relaxed);
    stageMisses.fetch_add(1, std::memory_order_relaxed);
    return chosen;
}

namespace {
std::unique_ptr<CompiledStage> compileStageOnce(const void* bitcode, size_t size, std::string* why, const FunctionConstants& constants, uint32_t iboBase,
                                                const KnownBuffer* known, bool* glassOccupancy) {
    Translation t;
    if (!translate(bitcode, size, t, why, constants, known)) return nullptr;
    const std::string name = t.info.entry_point ? t.info.entry_point : "the function";
    switch (t.nir->info.stage) {
    case MESA_SHADER_VERTEX:
    case MESA_SHADER_FRAGMENT:
        break;
    case MESA_SHADER_COMPUTE:
    case MESA_SHADER_KERNEL:
        refuse(why, name + " is a kernel: use compileAir");
        return nullptr;
    case MESA_SHADER_NONE:
        refuse(why, name + " is an air.visible function, not a vertex or fragment stage");
        return nullptr;
    default:
        refuse(why, name + " is a " + gl_shader_stage_name(t.nir->info.stage) + " shader: only vertex and fragment stages are compiled here");
        return nullptr;
    }
    auto out = std::make_unique<CompiledStage>();
    uint32_t highestSampler = 0;
    if (!walkTextures(t.nir, out->stage.k, &highestSampler, why)) return nullptr;
    OutputClasses classes;
    if (!walkOutputClasses(t.nir, classes, why)) return nullptr;
    out->writesMemory = writesMemoryOf(t.nir);
    if (!nullTextures(t, out->stage.k, true, why)) return nullptr;
    if (!inlineSamplersOf(t, &out->inlineSamplers, why)) return nullptr;
    if (iboBase != 0 && t.nir->info.stage == MESA_SHADER_FRAGMENT && t.nir->info.num_ssbos != 0) {
        nir_shader_intrinsics_pass(t.nir, shiftSsbo, nir_metadata_control_flow, &iboBase);
        t.nir->info.num_ssbos += iboBase;
        out->iboBase = iboBase;
    }
    phase("walks before lowering");
    Translation bounded;
    Translation* compiled = &t;
    if (glassOccupancy != nullptr && usesGlassPrecision(t)) {
        bounded.mem = ralloc_context(nullptr);
        bounded.nir = nir_shader_clone(bounded.mem, t.nir);
        bounded.info = t.info;
        std::string boundedError;
        if (compileVariant(bounded, PassOrder::kGraphics, &boundedError, kGlassMergedRegLimit) &&
            bounded.v->info.max_waves >= kGlassMinWaves && bounded.v->pvtmem_size <= 512) {
            compiled = &bounded;
            *glassOccupancy = true;
        }
    }
    if (compiled == &t && !compileVariant(t, PassOrder::kGraphics, why)) {
        return nullptr;
    }
    phase("compileVariant (NIR, ir3)");
    KernelHome home{out->stage.k, out->words, out->immediates, out->resources, out->name, out->listing};
    if (!fillKernel(*compiled, home, highestSampler, why)) return nullptr;
    if (!fillStage(*compiled, classes, out->stage, why)) return nullptr;
    phase("fillKernel, fillStage");
    for (uint32_t i = 0; i < kMaxTextureSlots; i++) {
        if (compiled->fbTargets[i] == 0) continue;
        KernelTexture& kt = out->stage.k.textures[i];
        kt = KernelTexture{};
        kt.kind = kTexSampled;
        kt.dim = kTexDim2D;
        kt.element = kElemFloat;
        kt.read = 1;
        kt.fbTarget = compiled->fbTargets[i];
        out->stage.k.numTextureSlots = std::max(out->stage.k.numTextureSlots, i + 1);
        out->stage.fbRead = 1;
    }
    if (out->stage.kind == kStageVertex) {
        for (unsigned i = 0; i < t.info.num_varyings; i++) {
            const air_varying& var = t.info.varyings[i];
            if (var.slot < VARYING_SLOT_VAR0 || var.slot >= VARYING_SLOT_VAR0 + 32) continue;
            size_t n = var.slot - VARYING_SLOT_VAR0;
            if (out->varyingNames.size() <= n) out->varyingNames.resize(n + 1);
            out->varyingNames[n] = var.name ? var.name : "";
        }
    }
    return out;
}
}

std::unique_ptr<CompiledProgram> linkProgram(std::shared_ptr<CompiledStage> vs, std::shared_ptr<CompiledStage> fs, PixelFormat color0,
                                             std::string* why) {
    if (vs == nullptr || fs == nullptr) {
        refuse(why, "linkProgram needs a vertex and a fragment stage; one is missing");
        return nullptr;
    }
    const Stage& V = vs->stage;
    const Stage& F = fs->stage;
    if (V.kind != kStageVertex) {
        refuse(why, vs->name + " is not a vertex stage");
        return nullptr;
    }
    if (F.kind != kStageFragment) {
        refuse(why, fs->name + " is not a fragment stage");
        return nullptr;
    }
    (void)V;
    for (const CompiledStage* s : {vs.get(), fs.get()}) {
        const Kernel& k = s->stage.k;
        for (uint32_t i = 0; i < kMaxTextureSlots; i++) {
            if (k.textures[i].kind == kTexImage) {
                refuse(why, stageName(*s) + " stores through texture " + std::to_string(i) + " as an image: images in a draw (the 3D IBO table) are not served");
                return nullptr;
            }
        }
    }
    if (F.numColorOutputs > kMaxColorOutputs) {
        refuse(why, stageName(*fs) + " writes " + std::to_string(F.numColorOutputs) + " colour output(s): 8 at most are served (the draw's rule)");
        return nullptr;
    }
    if (F.stencilRefRegid != a6xx::kRegidNone || F.writesStencilref) {
        refuse(why, stageName(*fs) + " writes a stencil reference: no stencil attachment is served");
        return nullptr;
    }
    if (F.sampleMaskRegid != a6xx::kRegidNone || F.writesSmask) {
        refuse(why, stageName(*fs) + " writes a sample mask: no multisampling is served");
        return nullptr;
    }
    if (F.perSamp) {
        refuse(why, stageName(*fs) + " runs per sample: no multisampling is served");
        return nullptr;
    }
    if (F.readsPrimid) {
        refuse(why, stageName(*fs) + " reads the primitive id: not served");
        return nullptr;
    }
    const FormatInfo* format = formatInfo(color0);
    if (format == nullptr && uint32_t(color0) != 0) {
        refuse(why, "pixel format " + std::to_string(uint32_t(color0)) + " is not served");
        return nullptr;
    }
    uint8_t fsClass = kElemFloat;
    for (uint32_t i = 0; i < F.numOutputs; i++) {
        if (F.outputs[i].slot == FRAG_RESULT_DATA0) fsClass = F.outputs[i].pad;
    }
    const uint8_t formatClass = format == nullptr || format->element == kElemFloat ? kElemFloat : kElemUint;
    if (format != nullptr && fsClass != formatClass) {
        refuse(why, stageName(*fs) + " returns " + (fsClass == kElemFloat ? "floats" : "integers") + " into " + format->name + ", which holds " +
                        className(formatClass));
        return nullptr;
    }
    constexpr uint32_t kMaxConstPipeline = 512;
    if (V.k.constlen + F.k.constlen > kMaxConstPipeline) {
        refuse(why, "the two stages need " + std::to_string(V.k.constlen + F.k.constlen) + " vec4 of constants together (" + std::to_string(V.k.constlen) +
                        " + " + std::to_string(F.k.constlen) + "): the pipeline has " + std::to_string(kMaxConstPipeline) + " (ir3_compiler.c max_const_pipeline)");
        return nullptr;
    }
    auto out = std::make_unique<CompiledProgram>();
    if (!render::link(V, F, &out->program.link, why)) return nullptr;
    {
        auto fill = [](const Stage& s, ir3_shader_variant& v) {
            v.type = s.kind == kStageVertex ? MESA_SHADER_VERTEX : MESA_SHADER_FRAGMENT;
            v.inputs_count = s.numInputs;
            for (uint32_t i = 0; i < s.numInputs; i++) {
                v.inputs[i].slot = s.inputs[i].slot;
                v.inputs[i].regid = s.inputs[i].regid;
                v.inputs[i].compmask = s.inputs[i].compmask;
                v.inputs[i].inloc = s.inputs[i].inloc;
                v.inputs[i].sysval = s.inputs[i].sysval;
                v.inputs[i].bary = s.inputs[i].bary;
                v.inputs[i].flat = s.inputs[i].flat;
                v.inputs[i].half = s.inputs[i].half;
            }
            v.outputs_count = s.numOutputs;
            for (uint32_t i = 0; i < s.numOutputs; i++) {
                v.outputs[i].slot = s.outputs[i].slot;
                v.outputs[i].regid = s.outputs[i].regid;
                v.outputs[i].half = s.outputs[i].half;
            }
            v.total_in = s.totalIn;
        };
        static_assert(sizeof(ir3_shader_variant) < 65536, "two variants fit on the stack");
        ir3_shader_variant mv{}, mf{};
        fill(V, mv);
        fill(F, mf);
        ir3_shader_linkage ml{};
        ir3_link_shaders(&ml, &mv, &mf, true);
        uint32_t varmask[4] = {ml.varmask[0], ml.varmask[1], ml.varmask[2], ml.varmask[3]};
        uint32_t positionLoc = ml.max_loc;
        ir3_link_add(&ml, VARYING_SLOT_POS, uint8_t(V.positionRegid), 0xf, uint8_t(ml.max_loc));
        if (V.pointSizeRegid != a6xx::kRegidNone) {
            ir3_link_add(&ml, VARYING_SLOT_PSIZ, uint8_t(V.pointSizeRegid), 0x1, uint8_t(ml.max_loc));
        }
        const Linkage& l = out->program.link;
        std::string differs;
        if (ml.cnt != l.cnt) differs = "cnt " + std::to_string(l.cnt) + " vs Mesa's " + std::to_string(ml.cnt);
        else if (ml.max_loc != l.maxLoc) differs = "maxLoc " + std::to_string(l.maxLoc) + " vs Mesa's " + std::to_string(ml.max_loc);
        else if (positionLoc != l.positionLoc) differs = "positionLoc " + std::to_string(l.positionLoc) + " vs Mesa's " + std::to_string(positionLoc);
        for (uint32_t i = 0; differs.empty() && i < 4; i++) {
            if (varmask[i] != l.varmask[i]) differs = "varmask[" + std::to_string(i) + "]";
        }
        for (uint32_t i = 0; differs.empty() && i < l.cnt; i++) {
            if (ml.var[i].slot != l.var[i].slot || ml.var[i].regid != l.var[i].regid || ml.var[i].compmask != l.var[i].compmask ||
                ml.var[i].loc != l.var[i].loc) {
                differs = "var[" + std::to_string(i) + "]";
            }
        }
        if (!differs.empty()) {
            refuse(why, "render::link disagrees with ir3_link_shaders on " + differs + " for " + vs->name + "+" + fs->name);
            return nullptr;
        }
    }
    out->vs = vs;
    out->fs = fs;
    out->name = vs->name + "+" + fs->name;
    out->program.vs = V;
    out->program.fs = F;
    out->program.fsIboBase = fs->iboBase;
    out->program.ssboWrites = uint8_t((vs->writesMemory ? 1 : 0) | (fs->writesMemory ? 2 : 0));
    out->program.name = out->name.c_str();
    return out;
}

bool argumentBufferLayout(const void* bitcode, size_t size, uint32_t set, std::vector<std::pair<uint32_t, uint32_t>>* members,
                          std::vector<ArgumentBufferData>* data, uint32_t* length, std::string* why) {
    Translation t;
    t.mem = ralloc_context(nullptr);
    air_to_nir_options options{};
    options.interface_only = true;
    const char* error = nullptr;
    t.nir = air_to_nir(t.mem, bitcode, size, nullptr, &options, ir3_get_compiler_options(theCompiler()), &t.info, &error);
    if (t.nir == nullptr) return refuse(why, std::string("the front end refused its interface: ") + (error ? error : "no reason given"));
    members->clear();
    for (unsigned i = 0; i < t.info.num_resources; i++) {
        const air_resource& r = t.info.resources[i];
        if (r.argbuf_set == set) members->emplace_back(r.argbuf_id, r.argbuf_offset);
    }
    std::vector<ArgumentBufferData> own;
    for (unsigned i = 0; i < t.info.num_argbuf_data; i++) {
        const air_argbuf_data& d = t.info.argbuf_data[i];
        if (d.set == set) own.push_back(ArgumentBufferData{d.id, d.offset, d.size});
    }
    uint32_t whole = 0;
    for (unsigned i = 0; i < t.info.num_argbuf_sets; i++) {
        if (t.info.argbuf_sets[i].set == set) whole = t.info.argbuf_sets[i].size;
    }
    if (members->empty() && !own.empty()) {
        std::sort(own.begin(), own.end(), [](const ArgumentBufferData& a, const ArgumentBufferData& b) { return a.id < b.id; });
        if (data != nullptr) *data = std::move(own);
        if (length != nullptr) *length = whole;
        return true;
    }
    if (members->empty()) {
        std::string sets;
        for (unsigned i = 0; i < t.info.num_resources; i++) {
            const unsigned at = t.info.resources[i].argbuf_set;
            if (at != ~0u && sets.find("[" + std::to_string(at) + "]") == std::string::npos) sets += "[" + std::to_string(at) + "]";
        }
        return refuse(why, std::string(t.name()) + " has no argument buffer at buffer index " + std::to_string(set) + " (its sets: " +
                               (sets.empty() ? "none" : sets) + "; " + std::to_string(t.info.num_resources) + " resources read)");
    }
    std::sort(members->begin(), members->end());
    std::sort(own.begin(), own.end(), [](const ArgumentBufferData& a, const ArgumentBufferData& b) { return a.id < b.id; });
    if (data != nullptr) *data = std::move(own);
    if (length != nullptr) *length = whole;
    return true;
}

#endif

bool argumentBufferLayout(const void* bitcode, size_t size, uint32_t set, std::vector<std::pair<uint32_t, uint32_t>>* members, std::string* why) {
    return argumentBufferLayout(bitcode, size, set, members, nullptr, nullptr, why);
}

bool bindArgumentBuffers(const std::vector<Resource>& resources, Bindings* b, std::vector<std::shared_ptr<const void>>* kept, std::string* why) {
    const std::vector<Binding> sets = b->buffers;
    for (const Resource& r : resources) {
        if (r.argbufSet == ~0u) continue;
        switch (r.kind) {
        case Resource::kConstantBuffer:
        case Resource::kDeviceBuffer:
            if (r.index < b->buffers.size()) b->buffers[r.index] = Binding{};
            break;
        case Resource::kTexture:
        case Resource::kImage:
            if (r.index < b->textures.size()) b->textures[r.index] = nullptr;
            break;
        case Resource::kSampler:
            if (r.index < b->samplers.size()) b->samplers[r.index] = nullptr;
            break;
        default:
            break;
        }
        if (r.argbufSet >= sets.size() || sets[r.argbufSet].buffer == nullptr) {
            *why = "argument buffer " + std::to_string(r.argbufSet) + " (" + r.typeName + "'s set) is not bound";
            return false;
        }
        const Binding& set = sets[r.argbufSet];
        if (set.offset + r.argbufOffset + 8 > set.buffer->length() || set.buffer->contents() == nullptr) {
            *why = "argument buffer " + std::to_string(r.argbufSet) + ": its member at byte " + std::to_string(r.argbufOffset) + " lies past the " +
                   std::to_string(set.buffer->length() - set.offset) + " bytes bound";
            return false;
        }
        uint64_t word = 0;
        memcpy(&word, static_cast<const uint8_t*>(set.buffer->contents()) + set.offset + r.argbufOffset, 8);
        if ((r.kind == Resource::kTexture || r.kind == Resource::kImage) && r.index < 32) b->absentTextures |= 1u << r.index;
        if (r.kind == Resource::kSampler && r.index < 32) b->absentSamplers |= 1u << r.index;
        if (word == 0) continue;
        switch (r.kind) {
        case Resource::kConstantBuffer:
        case Resource::kDeviceBuffer: {
            uint64_t offset = 0;
            std::shared_ptr<Buffer> buffer = bufferAt(word, &offset);
            if (buffer == nullptr) continue;
            if (b->buffers.size() <= r.index) b->buffers.resize(r.index + 1);
            b->buffers[r.index] = Binding{buffer.get(), offset};
            kept->push_back(buffer);
            break;
        }
        case Resource::kTexture:
        case Resource::kImage: {
            std::shared_ptr<Texture> t = Texture::byResourceId(word);
            if (t == nullptr) continue;
            if (b->textures.size() <= r.index) b->textures.resize(r.index + 1, nullptr);
            b->textures[r.index] = t.get();
            if (r.index < 32) b->absentTextures &= ~(1u << r.index);
            kept->push_back(t);
            break;
        }
        case Resource::kSampler: {
            const Sampler* s = samplerById(word);
            if (s == nullptr) continue;
            if (b->samplers.size() <= r.index) b->samplers.resize(r.index + 1, nullptr);
            b->samplers[r.index] = s;
            if (r.index < 32) b->absentSamplers &= ~(1u << r.index);
            break;
        }
        default:
            break;
        }
    }
    return true;
}

bool preferWithoutPreamble(const Kernel& with, const Kernel& without) {
    return without.pvtmemSize < with.pvtmemSize || (without.pvtmemSize == with.pvtmemSize && without.maxReg < with.maxReg);
}

}
