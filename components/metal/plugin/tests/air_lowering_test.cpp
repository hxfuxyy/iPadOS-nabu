#include "test.hpp"

#ifdef HAKIOS_METAL_MESA
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <vector>

#include "hakios-metal/compiler.hpp"
#include "nir.h"
#include "util/ralloc.h"
#include "nir_air.h"

namespace {

struct Context {
    void* allocation = ralloc_context(nullptr);
    Context() { glsl_type_singleton_init_or_ref(); }
    ~Context() {
        ralloc_free(allocation);
        glsl_type_singleton_decref();
    }
};

std::vector<char> bitcode(const char* entry) {
    std::ifstream file(std::string("out/host/kernels/air_") + entry + "_test.bc", std::ios::binary);
    CHECK(file.is_open());
    return {std::istreambuf_iterator<char>(file), {}};
}

nir_shader* translate(void* context, const char* entry, const char** error) {
    const auto bytes = bitcode(entry);
    if (bytes.empty()) return nullptr;
    static const air_to_nir_options airOptions{};
    static const nir_shader_compiler_options nirOptions{};
    return air_to_nir(context, bytes.data(), bytes.size(), entry, &airOptions, &nirOptions, nullptr, error);
}

nir_shader* translate(void* context, const char* entry) {
    const char* error = nullptr;
    nir_shader* shader = translate(context, entry, &error);
    if (error) std::fprintf(stderr, "  %s\n", error);
    CHECK(shader != nullptr);
    if (shader) nir_validate_shader(shader, entry);
    return shader;
}

bool inBranch(const nir_block* block) {
    for (auto* cf = block->cf_node.parent; cf; cf = cf->parent)
        if (cf->type == nir_cf_node_if) return true;
    return false;
}

}

TEST(air_median_and_pixel_pack_values) {
    Context context;
    nir_shader* shader = translate(context.allocation, "numeric");
    if (!shader) return;
    bool progress;
    do {
        progress = nir_copy_prop(shader);
        progress |= nir_opt_constant_folding(shader);
        progress |= nir_opt_dce(shader);
    } while (progress);
    const std::array<uint32_t, 69> expected{
        0x40000000, 0x40a00000, 0x4000, 0x4500,
        0x00ff0080, 0x3f008081, 0, 0x00ff0080, 0x3804, 0,
        0x007f81c0, 0xbf010204, 0, 0x007f81c0, 0xb808, 0,
        0xffff8000, 0x3f000080, 0x3f800000, 0xffff8000, 0x3800, 0x3c00, 0xffff8000, 0xffff8000,
        0x0000c000, 0xbf000100, 0, 0x0000c000, 0xb800, 0, 0x0000c000, 0x0000c000,
        0x800803ff, 0x3f800000, 0x3f2aaaab, 0x800803ff, 0x3c00, 0x3955,
        0xdff40201, 0xbf800000, 0xbf800000, 0xdff40201, 0xbc00, 0xbc00,
        0x702003c0, 0x3f800000, 0x3f000000, 0x702003c0, 0x3c00, 0x3800, 0x702003c0, 0x702003c0,
        0x81010100, 0x3f800000, 0x3e800000, 0x81010100, 0x3c00, 0x3400, 0x81010100, 0x81010100,
        0x80ff00bc, 0x3f00bd2b, 0x3f008081, 0x80ff00bc, 0x3806, 0x3804,
        0x00000bc0, 0x007e07e0, 0x80000300,
    };
    std::array<bool, expected.size()> seen{};
    nir_foreach_block(block, nir_shader_get_entrypoint(shader)) {
        nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_intrinsic) continue;
            auto* store = nir_instr_as_intrinsic(instr);
            if (store->intrinsic != nir_intrinsic_store_ssbo) continue;
            CHECK(nir_src_is_const(store->src[0]));
            CHECK(nir_src_is_const(store->src[2]));
            if (!nir_src_is_const(store->src[0]) || !nir_src_is_const(store->src[2])) continue;
            const auto offset = nir_src_as_uint(store->src[2]);
            CHECK(offset % 4 == 0 && offset / 4 < expected.size());
            if (offset % 4 || offset / 4 >= expected.size()) continue;
            const auto index = offset / 4;
            CHECK(!seen[index]);
            seen[index] = true;
            CHECK_EQ(nir_src_as_uint(store->src[0]), expected[index]);
        }
    }
    for (bool present : seen) CHECK(present);
}

TEST(air_pointer_phi_guards_each_memory_access) {
    Context context;
    nir_shader* shader = translate(context.allocation, "guarded");
    if (!shader) return;
    unsigned loads = 0, stores = 0;
    nir_foreach_block(block, nir_shader_get_entrypoint(shader)) {
        nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_intrinsic) continue;
            auto* memory = nir_instr_as_intrinsic(instr);
            if (memory->intrinsic == nir_intrinsic_load_ssbo) {
                CHECK(inBranch(block));
                loads |= 1u << nir_src_as_uint(memory->src[0]);
            }
            if (memory->intrinsic == nir_intrinsic_store_ssbo && inBranch(block))
                stores |= 1u << nir_src_as_uint(memory->src[1]);
        }
    }
    CHECK_EQ(loads, 3u);
    CHECK_EQ(stores, 3u);
}

TEST(air_pointer_phi_combines_local_array_offsets_and_refuses_volatile) {
    Context context;
    nir_shader* shader = translate(context.allocation, "scratch");
    if (shader) {
        CHECK_EQ(shader->scratch_size, 16u);
        unsigned loads = 0, stores = 0;
        nir_foreach_block(block, nir_shader_get_entrypoint(shader)) {
            nir_foreach_instr(instr, block) {
                if (instr->type != nir_instr_type_intrinsic) continue;
                auto* memory = nir_instr_as_intrinsic(instr);
                loads += memory->intrinsic == nir_intrinsic_load_scratch;
                stores += memory->intrinsic == nir_intrinsic_store_scratch;
            }
        }
        CHECK_EQ(loads, 1u);
        CHECK_EQ(stores, 1u);
    }

    const char* error = nullptr;
    CHECK(translate(context.allocation, "refused", &error) == nullptr);
    CHECK(std::string(error ? error : "") ==
          "instruction: a phi between pointers that name different "
          "places, which would have to be chosen at run time");
}

TEST(air_texture_phi_guards_each_texel_fetch) {
    Context context;
    nir_shader* shader = translate(context.allocation, "texture_phi");
    if (!shader) return;
    unsigned textures = 0, fetches = 0;
    nir_foreach_block(block, nir_shader_get_entrypoint(shader)) {
        nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_tex) continue;
            auto* fetch = nir_instr_as_tex(instr);
            CHECK(inBranch(block));
            CHECK_EQ(fetch->op, nir_texop_txf);
            if (fetch->texture_index < 4) textures |= 1u << fetch->texture_index;
            fetches++;
        }
    }
    CHECK_EQ(textures, 15u);
    CHECK_EQ(fetches, 4u);
}

TEST(air_argument_buffer_with_inline_data_reads_the_set_as_a_constant_buffer) {
    Context context;
    const auto bytes = bitcode("argdata");
    if (bytes.empty()) return;
    static const air_to_nir_options airOptions{};
    static const nir_shader_compiler_options nirOptions{};
    air_shader_info info{};
    const char* error = nullptr;
    nir_shader* shader = air_to_nir(context.allocation, bytes.data(), bytes.size(), "argdata", &airOptions, &nirOptions, &info, &error);
    if (error) std::fprintf(stderr, "  %s\n", error);
    CHECK(shader != nullptr);
    if (!shader) return;
    unsigned offsets = 0, textures = 0;
    nir_foreach_block(block, nir_shader_get_entrypoint(shader)) {
        nir_foreach_instr(instr, block) {
            if (instr->type == nir_instr_type_tex) textures |= 1u << nir_instr_as_tex(instr)->texture_index;
            if (instr->type != nir_instr_type_intrinsic) continue;
            auto* load = nir_instr_as_intrinsic(instr);
            if (load->intrinsic != nir_intrinsic_load_ubo) continue;
            CHECK_EQ(nir_src_as_uint(load->src[0]), 1u);
            offsets |= 1u << (nir_src_as_uint(load->src[1]) / 16);
        }
    }
    CHECK_EQ(offsets, 6u);
    CHECK_EQ(textures, 2u);
    CHECK_EQ(info.num_argbuf_data, 2u);
    if (info.num_argbuf_data == 2) {
        CHECK_EQ(info.argbuf_data[0].id, 3u);
        CHECK_EQ(info.argbuf_data[0].offset, 16u);
        CHECK_EQ(info.argbuf_data[0].size, 4u);
        CHECK_EQ(info.argbuf_data[1].id, 4u);
        CHECK_EQ(info.argbuf_data[1].offset, 32u);
        CHECK_EQ(info.argbuf_data[1].size, 16u);
    }
    CHECK_EQ(info.num_argbuf_sets, 1u);
    if (info.num_argbuf_sets == 1) CHECK_EQ(info.argbuf_sets[0].size, 48u);

    std::vector<std::pair<uint32_t, uint32_t>> members;
    std::vector<hakios::metal::ArgumentBufferData> data;
    uint32_t length = 0;
    std::string why;
    CHECK(hakios::metal::argumentBufferLayout(bytes.data(), bytes.size(), 1, &members, &data, &length, &why));
    CHECK((members == std::vector<std::pair<uint32_t, uint32_t>>{{1, 0}, {2, 8}}));
    CHECK((data == std::vector<hakios::metal::ArgumentBufferData>{{3, 16, 4}, {4, 32, 16}}));
    CHECK_EQ(length, 48u);
    auto kernel = hakios::metal::compileAir(bytes.data(), bytes.size(), &why);
    if (!kernel) std::fprintf(stderr, "  argdata: %s\n", why.c_str());
    CHECK(kernel != nullptr);
}

TEST(air_texture_array_indexed_at_run_time_picks_each_texture_in_a_branch) {
    Context context;
    nir_shader* shader = translate(context.allocation, "texarray");
    if (!shader) return;
    unsigned textures = 0, fetches = 0, images = 0;
    nir_foreach_block(block, nir_shader_get_entrypoint(shader)) {
        nir_foreach_instr(instr, block) {
            if (instr->type == nir_instr_type_tex) {
                auto* fetch = nir_instr_as_tex(instr);
                CHECK(inBranch(block));
                CHECK_EQ(nir_tex_instr_src_index(fetch, nir_tex_src_texture_offset), -1);
                if (fetch->texture_index < 8) textures |= 1u << fetch->texture_index;
                fetches++;
            }
            if (instr->type == nir_instr_type_intrinsic && nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_image_store) {
                CHECK(nir_src_is_const(nir_instr_as_intrinsic(instr)->src[0]));
                if (nir_src_is_const(nir_instr_as_intrinsic(instr)->src[0])) images |= 1u << nir_src_as_uint(nir_instr_as_intrinsic(instr)->src[0]);
            }
        }
    }
    CHECK_EQ(textures, 15u);
    CHECK_EQ(fetches, 4u);
    CHECK_EQ(images, 32u);
    const auto bytes = bitcode("texarray");
    std::string why;
    auto kernel = hakios::metal::compileAir(bytes.data(), bytes.size(), &why);
    if (!kernel) std::fprintf(stderr, "  texarray: %s\n", why.c_str());
    CHECK(kernel != nullptr);
    if (kernel) {
        for (unsigned i = 0; i < 4; i++) CHECK_EQ(kernel->kernel.textures[i].kind, uint8_t(hakios::metal::kTexSampled));
        CHECK_EQ(kernel->kernel.textures[5].kind, uint8_t(hakios::metal::kTexImage));
    }
}

TEST(air_null_texture_in_a_kernel_compiles_and_marks_its_slot) {
    const auto bytes = bitcode("texture_phi");
    if (bytes.empty()) return;
    std::string why;
    auto kernel = hakios::metal::compileAir(bytes.data(), bytes.size(), &why);
    if (!kernel) std::fprintf(stderr, "  texture_phi: %s\n", why.c_str());
    CHECK(kernel != nullptr);
    if (kernel) CHECK_EQ(kernel->kernel.textures[3].isNull, 1u);
}

TEST(air_guarded_phi_and_srgb_compile_for_adreno) {
    for (const char* entry : {"guarded", "color"}) {
        const auto bytes = bitcode(entry);
        if (bytes.empty()) continue;
        std::string error;
        auto kernel = hakios::metal::compileAir(bytes.data(), bytes.size(), &error);
        if (!kernel) std::fprintf(stderr, "  %s: %s\n", entry, error.c_str());
        CHECK(kernel != nullptr);
        if (kernel) CHECK(kernel->kernel.numWords > 0);
    }
}
#endif
