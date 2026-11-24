#include <cfloat>
#include <cstring>

#include "hakios-metal/a6xx.hpp"
#include "hakios-metal/pm4.hpp"
#include "test.hpp"

using namespace hakios::metal::a6xx;
namespace pm4 = hakios::metal::pm4;

TEST(a6xx_type7_headers_for_the_dispatch_packets) {
    CHECK_EQ(pm4::type7(CP_LOAD_STATE6_FRAG, 3), 0x70348003u);
    CHECK_EQ(pm4::type7(CP_LOAD_STATE6_FRAG, 7), 0x70340007u);
    CHECK_EQ(pm4::type7(CP_EXEC_CS, 4), 0x70b30004u);
    CHECK_EQ(pm4::type7(CP_EVENT_WRITE, 1), 0x70460001u);
    CHECK_EQ(pm4::type7(CP_EVENT_WRITE, 4), 0x70460004u);
    CHECK_EQ(pm4::type7(CP_SET_MARKER, 1), 0x70e50001u);
    CHECK_EQ(pm4::type7(CP_WAIT_REG_MEM, 6), 0x70bc8006u);
    CHECK_EQ(pm4::type7(CP_WAIT_MEM_GTE, 4), 0x70940004u);
    CHECK_EQ(pm4::type4(REG_A6XX_SP_CS_OBJ_START, 2), 0x48a9b402u);
}

TEST(a6xx_register_offsets_are_mesas) {
    CHECK_EQ(REG_A6XX_SP_CS_CTRL_REG0, 0xa9b0u);
    CHECK_EQ(REG_A6XX_SP_CS_CONFIG, 0xa9bbu);
    CHECK_EQ(REG_A6XX_SP_CS_IBO_COUNT, 0xaa00u);
    CHECK_EQ(REG_A6XX_SP_MODE_CONTROL, 0xab00u);
    CHECK_EQ(REG_A6XX_HLSQ_CS_CNTL, 0xb987u);
    CHECK_EQ(REG_A6XX_HLSQ_CS_NDRANGE_0, 0xb990u);
    CHECK_EQ(REG_A6XX_HLSQ_CS_KERNEL_GROUP_Z, 0xb99bu);
    CHECK_EQ(REG_A6XX_HLSQ_CS_CTRL_REG1, 0xb9d0u);
    CHECK_EQ(REG_A6XX_HLSQ_INVALIDATE_CMD, 0xbb08u);
    CHECK_EQ(uint32_t(SB6_CS_SHADER), 13u);
    CHECK_EQ(uint32_t(FMT6_32_UINT), 75u);
}

TEST(a6xx_sp_cs_ctrl_reg0) {
    CHECK_EQ(spCsCtrlReg0(8, 2, 3, THREAD128), 0x8010c404u);
    CHECK_EQ(spCsCtrlReg0(4, 1, 0, THREAD64, false), 0x00000202u);
    CHECK_EQ(A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT(63), 0x1f80u);
    CHECK_EQ(A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT(64), 0u);
    CHECK_EQ(A6XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT(63), 0x7eu);
    CHECK_EQ(A6XX_SP_CS_CTRL_REG0_BRANCHSTACK(63), 0xfc000u);
    CHECK_EQ(A6XX_SP_CS_CTRL_REG0_THREADMODE(SINGLE), 1u);
}

TEST(a6xx_hlsq_cs_cntl_constlen) {
    CHECK_EQ(A6XX_HLSQ_CS_CNTL_CONSTLEN(8), 2u);
    CHECK_EQ(hlsqCsCntl(8), 0x102u);
    CHECK_EQ(hlsqCsCntl(6), 0x102u);
    CHECK_EQ(hlsqCsCntl(0), 0x100u);
    CHECK_EQ(A6XX_HLSQ_CS_CNTL_CONSTLEN(1020), 0xffu);
}

TEST(a6xx_sp_cs_ctrl_reg1_shared_and_constlen) {
    CHECK_EQ(sharedSizeField(4096), 3u);
    CHECK_EQ(constRamMode(64), CONSTLEN_128);
    CHECK_EQ(spCsCtrlReg1(4096, 64), 0x3u);
    CHECK_EQ(spCsCtrlReg1(4096, 200), 0x43u);
    CHECK_EQ(constRamMode(128), CONSTLEN_128);
    CHECK_EQ(constRamMode(129), CONSTLEN_192);
    CHECK_EQ(constRamMode(192), CONSTLEN_192);
    CHECK_EQ(constRamMode(193), CONSTLEN_256);
    CHECK_EQ(constRamMode(256), CONSTLEN_256);
    CHECK_EQ(constRamMode(257), CONSTLEN_512);
    CHECK_EQ(sharedSizeField(0), 1u);
    CHECK_EQ(sharedSizeField(1024), 1u);
    CHECK_EQ(sharedSizeField(2048), 1u);
    CHECK_EQ(sharedSizeField(2049), 2u);
    CHECK_EQ(sharedSizeField(32768), 31u);
    CHECK_EQ(A6XX_HLSQ_CS_CTRL_REG1_SHARED_SIZE(3) | A6XX_HLSQ_CS_CTRL_REG1_CONSTANTRAMMODE(CONSTLEN_256), 0x43u);
}

TEST(a6xx_load_state6_word_0) {
    CHECK_EQ(loadState6_0(0, ST6_SHADER, SS6_INDIRECT, SB6_CS_SHADER, 2), 0x00b60000u);
    CHECK_EQ(loadState6_0(4, ST6_CONSTANTS, SS6_DIRECT, SB6_CS_SHADER, 3), 0x00f44004u);
    CHECK_EQ(loadState6_0(0, ST6_IBO, SS6_INDIRECT, SB6_CS_SHADER, 1), 0x0076c000u);
    CHECK_EQ(CP_LOAD_STATE6_0_NUM_UNIT(kInstrCacheSize), 127u << 22);
    CHECK_EQ(kInstrCacheSize, 127u);
    CHECK_EQ(CP_LOAD_STATE6_1_EXT_SRC_ADDR(0x1000), 0x1000u);
    CHECK_EQ(CP_LOAD_STATE6_1_EXT_SRC_ADDR(0x1003), 0x1000u);
    CHECK_EQ(CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(0x1), 0x1u);
}

TEST(a6xx_buffer_ibo_descriptor) {
    TexConst d = bufferIbo(0x100000020ull, 1024);
    CHECK_EQ(d.dword[0], 0x12c00000u);
    CHECK_EQ(d.dword[1], 0x00000400u);
    CHECK_EQ(d.dword[2], 0x80080010u);
    CHECK_EQ(d.dword[3], 0u);
    CHECK_EQ(d.dword[4], 0x00000000u);
    CHECK_EQ(d.dword[5], 0x00000001u);
    for (int i = 6; i < 16; i++) {
        CHECK_EQ(d.dword[i], 0u);
    }
    d = bufferIbo(0x100000040ull, 1024);
    CHECK_EQ(d.dword[2], 0x80000010u);
    CHECK_EQ(d.dword[4], 0x00000040u);
    CHECK_EQ(d.dword[5], 0x00000001u);
    d = bufferIbo(0x200000004ull, 0x12345);
    CHECK_EQ(d.dword[1], 0x00012345u);
    CHECK_EQ(d.dword[2], 0x80010010u);
    CHECK_EQ(d.dword[4], 0u);
    CHECK_EQ(d.dword[5], 0x2u);
    CHECK_EQ(A6XX_TEX_CONST_4_BASE_LO(0x1f), 0u);
    CHECK_EQ(A6XX_TEX_CONST_4_BASE_LO(0x20), 0x20u);
    CHECK_EQ(A6XX_TEX_CONST_4_BASE_LO(0xffffffff), 0xffffffe0u);
    CHECK_EQ(A6XX_TEX_CONST_5_BASE_HI(0x3ffff), 0x1ffffu);
    CHECK_EQ(A6XX_TEX_CONST_5_DEPTH(1), 0x20000u);
    CHECK_EQ(A6XX_TEX_CONST_1_HEIGHT(1), 0x8000u);
    CHECK_EQ(A6XX_TEX_CONST_2_TYPE(A6XX_TEX_BUFFER), 0x80000000u);
    CHECK_EQ(A6XX_TEX_CONST_0_SWIZ_W(A6XX_TEX_ONE), 5u << 13);
    CHECK_EQ(A6XX_TEX_CONST_3_ARRAY_PITCH(0x1000), 1u);
    CHECK_EQ(sizeof(TexConst), size_t(64));
}

TEST(a6xx_texture2d_descriptor) {
    TexConst d = texture2d(0x10000000ull, 64, 64, 256, 2, FMT6_8_8_8_8_UNORM, WZYX, true, false);
    CHECK_EQ(d.dword[0], 0x0c006880u);
    CHECK_EQ(d.dword[1], 0x00200040u);
    CHECK_EQ(d.dword[2], 0x20008002u);
    CHECK_EQ(d.dword[3], 0x4u);
    CHECK_EQ(d.dword[4], 0x10000000u);
    CHECK_EQ(d.dword[5], 0x00020000u);
    for (int i = 6; i < 16; i++) {
        CHECK_EQ(d.dword[i], 0u);
    }
    TexConst s = image2d(0x10000000ull, 64, 64, 256, FMT6_8_8_8_8_UNORM, WZYX, true, false);
    CHECK_EQ(s.dword[0], 0x0c006880u);
    CHECK_EQ(s.dword[1], 0x00200040u);
    CHECK_EQ(s.dword[2], 0x20008000u);
    CHECK_EQ(s.dword[3], 0x4u);
    CHECK_EQ(s.dword[4], 0x10000000u);
    CHECK_EQ(s.dword[5], 0x00020000u);
    CHECK_EQ(texture2d(0, 1, 1, 64, 0, FMT6_8_UNORM, WZYX, false, false).dword[0], 0x00c0a880u);
    CHECK_EQ(texture2d(0, 1, 1, 128, 1, FMT6_8_8_UNORM, WZYX, false, false).dword[0], 0x03c0a880u);
    CHECK_EQ(texture2d(0, 1, 1, 256, 2, FMT6_8_8_8_8_UNORM, WXYZ, true, false).dword[0], 0x4c006880u);
    CHECK_EQ(texture2d(0, 1, 1, 256, 2, FMT6_8_8_8_8_UNORM, WZYX, true, true).dword[0], 0x0c006884u);
    CHECK_EQ(texture2d(0, 1, 1, 256, 2, FMT6_32_UINT, WZYX, false, false).dword[0], 0x12c0a880u);
    CHECK_EQ(texture2d(0, 1, 1, 256, 2, FMT6_32_FLOAT, WZYX, false, false).dword[0], 0x1280a880u);
    CHECK_EQ(texture2d(0, 1, 1, 512, 3, FMT6_16_16_16_16_FLOAT, WZYX, true, false).dword[0], 0x18806880u);
    CHECK_EQ(texture2d(0, 1, 1, 1024, 4, FMT6_32_32_32_32_FLOAT, WZYX, true, false).dword[0], 0x20806880u);
    CHECK_EQ(texture2d(0, 1, 1, 1024, 4, FMT6_32_32_32_32_UINT, WZYX, true, false).dword[0], 0x20c06880u);
    CHECK_EQ(layerBytes2d(7, 512), 4096u);
    CHECK_EQ(layerBytes2d(9, 512), 8192u);
    CHECK_EQ(layerBytes2d(64, 256), 16384u);
    CHECK_EQ(layerBytes2d(32, 256), 8192u);
    TexConst far = texture2d(0x1'2345'6780ull, 1, 1, 64, 0, FMT6_8_UNORM, WZYX, false, false);
    CHECK_EQ(far.dword[4], 0x23456780u);
    CHECK_EQ(far.dword[5], 0x00020001u);
    CHECK_EQ(A6XX_TEX_CONST_0_SWAP(WXYZ), 0x40000000u);
    CHECK_EQ(A6XX_TEX_CONST_0_SAMPLES(MSAA_FOUR), 0x00200000u);
    CHECK_EQ(A6XX_TEX_CONST_2_PITCHALIGN(4), 0x4u);
    CHECK_EQ(A6XX_TEX_CONST_2_PITCHALIGN(16), 0u);
    CHECK_EQ(A6XX_TEX_CONST_6_MIN_LOD_CLAMP(0x1234), 0x234u);
    CHECK_EQ(uint32_t(FMT6_NONE), 255u);
    CHECK_EQ(uint32_t(FUNC_ALWAYS), 7u);
}

TEST(a6xx_sampler_words) {
    SamplerFields f;
    f.wrapS = f.wrapT = f.wrapR = A6XX_TEX_CLAMP_TO_EDGE;
    f.mipLinearFar = true;
    TexSamp s = texSamp(f);
    CHECK_EQ(s.dword[0], 0x920u);
    CHECK_EQ(s.dword[1], 0x000fff40u);
    CHECK_EQ(s.dword[2], 0u);
    CHECK_EQ(s.dword[3], 0u);
    f.mag = f.min = A6XX_TEX_LINEAR;
    f.chromaLinear = true;
    s = texSamp(f);
    CHECK_EQ(s.dword[0], 0x92au);
    CHECK_EQ(s.dword[1], 0x000fff40u);
    CHECK_EQ(s.dword[2], 0x20u);
    f.unnormCoords = true;
    CHECK_EQ(texSamp(f).dword[1], 0x000fff60u);
    CHECK_EQ(texSamp(SamplerFields{}).dword[0], 0u);
    CHECK_EQ(texSamp(SamplerFields{}).dword[1], 0x000fff00u);
    CHECK_EQ(A6XX_TEX_SAMP_0_WRAP_S(A6XX_TEX_CLAMP_TO_BORDER), 0x60u);
    CHECK_EQ(A6XX_TEX_SAMP_0_WRAP_T(A6XX_TEX_MIRROR_REPEAT), 0x200u);
    CHECK_EQ(A6XX_TEX_SAMP_0_WRAP_R(A6XX_TEX_MIRROR_CLAMP), 0x2000u);
    CHECK_EQ(A6XX_TEX_SAMP_0_ANISO(A6XX_TEX_ANISO_16), 0x10000u);
    CHECK_EQ(A6XX_TEX_SAMP_0_LOD_BIAS(-256), 0xf8000000u);
    CHECK_EQ(A6XX_TEX_SAMP_0_LOD_BIAS(256), 0x08000000u);
    CHECK_EQ(A6XX_TEX_SAMP_1_MIN_LOD(0x180), 0x18000000u);
    CHECK_EQ(A6XX_TEX_SAMP_1_MAX_LOD(0x180), 0x18000u);
    CHECK_EQ(A6XX_TEX_SAMP_1_MAX_LOD(0x1000), 0u);
    CHECK_EQ(A6XX_TEX_SAMP_1_COMPARE_FUNC(FUNC_LESS), 0x2u);
    CHECK_EQ(A6XX_TEX_SAMP_2_BCOLOR(1), 0x80u);
    CHECK_EQ(A6XX_TEX_SAMP_2_REDUCTION_MODE(A6XX_REDUCTION_MODE_MAX), 0x2u);
    f = SamplerFields{};
    f.compare = true;
    f.compareFunc = FUNC_LEQUAL;
    CHECK_EQ(texSamp(f).dword[1], 0x000fff06u);
    f.compare = false;
    CHECK_EQ(texSamp(f).dword[1], 0x000fff00u);
    CHECK_EQ(kLodMaxFixed, 4095u);
    CHECK_EQ(kLodFractionBits, 8u);
    CHECK_EQ(sizeof(TexSamp), size_t(16));
}

TEST(a6xx_private_memory_fields_are_scaled) {
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM(512), 1u);
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM(0x1000), 8u);
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD(2), 2u << 24);
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(0x1000), 1u);
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(0x3ffff000), 0x3ffffu);
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET(0x800), 1u);
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET(0x10000), 0x20u);
    CHECK_EQ(kFibersPerSp, 4096u);
    CHECK_EQ(kNumSpCores, 2u);
    CHECK_EQ(A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(512 * kFibersPerSp), 512u);
}

TEST(a6xx_dispatch_words) {
    CHECK_EQ(ndrange0(3, 64, 1, 1), 0xffu);
    CHECK_EQ(ndrange0(2, 8, 8, 1), 0x701eu);
    CHECK_EQ(ndrange0(1, 1024, 1, 1), 0xffdu);
    CHECK_EQ(A6XX_SP_MODE_CONTROL_CONSTANT_DEMOTION_ENABLE | A6XX_SP_MODE_CONTROL_ISAMMODE(ISAMMODE_GL), 0x5u);
    CHECK_EQ(A6XX_HLSQ_INVALIDATE_CMD_VS_STATE | A6XX_HLSQ_INVALIDATE_CMD_HS_STATE | A6XX_HLSQ_INVALIDATE_CMD_DS_STATE |
                 A6XX_HLSQ_INVALIDATE_CMD_GS_STATE | A6XX_HLSQ_INVALIDATE_CMD_FS_STATE | A6XX_HLSQ_INVALIDATE_CMD_CS_STATE |
                 A6XX_HLSQ_INVALIDATE_CMD_CS_IBO | A6XX_HLSQ_INVALIDATE_CMD_GFX_IBO,
             0xffu);
    CHECK_EQ(spCsConfig(2, 0, 0), 0x00800100u);
    CHECK_EQ(csCntl0(0x10, 0x4), 0x04fcfc10u);
    CHECK_EQ(csCntl1(THREAD128), 0x2fcu);
    CHECK_EQ(csCntl1(THREAD64), 0xfcu);
    CHECK_EQ(kRegidNone, 0xfcu);
    CHECK_EQ(eventWrite0(RB_DONE_TS, true), 0x40000016u);
    CHECK_EQ(eventWrite0(CACHE_FLUSH_TS, true), 0x40000004u);
    CHECK_EQ(eventWrite0(CACHE_INVALIDATE, false), 0x31u);
    CHECK_EQ(waitRegMem0(WRITE_EQ, POLL_MEMORY), 0x13u);
    CHECK_EQ(setMarker0(RM6_COMPUTE), 0x8u);
    CHECK_EQ(CP_REG_TO_MEM_0_64B | CP_REG_TO_MEM_0_REG(0xae0f), 0x4000ae0fu);
}

TEST(a6xx_batch_start_words) {
    CHECK_EQ(hlsqInvalidateCmdAll(), 0xfffffu);
    CHECK_EQ(spTpModeCntl(), 0xa2u);
    CHECK_EQ(grasScCntl(), 0x2u);
    CHECK_EQ(hlsqControl5Reg(), 0xfcfcu);
    CHECK_EQ(spPerfctrEnableAll(), 0x3fu);
    CHECK_EQ(rbCcuCntlSysmem(), 0x10000000u);
    CHECK_EQ(A6XX_RB_CCU_CNTL_COLOR_OFFSET(0x20000), 0x10000000u);
    CHECK_EQ(A6XX_RB_CCU_CNTL_DEPTH_OFFSET(0x1000), 0x1000u);
    CHECK_EQ(A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI(1), 0x200u);
    CHECK_EQ(A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE(CCU_CACHE_SIZE_QUARTER), 0x800u);
    CHECK_EQ(setDrawState0(0, CP_SET_DRAW_STATE__0_DISABLE_ALL_GROUPS, 0), 0x00040000u);
    CHECK_EQ(setDrawState0(5, 0, 3), 0x03000005u);
    CHECK_EQ(CP_SET_AMBLE_2_DWORDS(0x123) | CP_SET_AMBLE_2_TYPE(BIN_PREAMBLE_AMBLE_TYPE), 0x00100123u);
    CHECK_EQ(vfdFetchSize(0), 0xa012u);
    CHECK_EQ(vfdFetchSize(31), 0xa08eu);
    CHECK_EQ(cpScratchReg(7), 0x88au);
    CHECK_EQ(pm4::type7(CP_SET_MODE, 1), 0x70e30001u);
    CHECK_EQ(pm4::type7(CP_SET_DRAW_STATE, 3), 0x70438003u);
    CHECK_EQ(pm4::type7(CP_SET_AMBLE, 3), 0x70d58003u);
    CHECK_EQ(pm4::type7(CP_INDIRECT_BUFFER, 3), 0x70bf8003u);
    CHECK_EQ(uint32_t(CP_INDIRECT_BUFFER), uint32_t(pm4::kIndirectBuffer));
    constexpr size_t n = sizeof(kStaticState) / sizeof(kStaticState[0]);
    CHECK_EQ(n, size_t(53));
    CHECK_EQ(kStaticState[0].reg, 0x8e04u);
    CHECK_EQ(kStaticState[0].value, 0x04100000u);
    CHECK_EQ(kStaticState[1].reg, REG_A6XX_SP_FLOAT_CNTL);
    CHECK_EQ(kStaticState[1].value, 0x8u);
    CHECK_EQ(kStaticState[5].reg, REG_A6XX_TPL1_DBG_ECO_CNTL);
    CHECK_EQ(kStaticState[5].value, 0x05008000u);
    CHECK_EQ(kStaticState[19].reg, REG_A6XX_SP_MODE_CONTROL);
    CHECK_EQ(kStaticState[19].value, 0x5u);
    CHECK_EQ(kStaticState[23].reg, REG_A6XX_PC_MODE_CNTL);
    CHECK_EQ(kStaticState[23].value, 0x1fu);
    CHECK_EQ(kStaticState[49].reg, REG_A6XX_SP_TP_MODE_CNTL);
    CHECK_EQ(kStaticState[49].value, 0xa2u);
    CHECK_EQ(kStaticState[n - 1].reg, REG_A6XX_VFD_MULTIVIEW_CNTL);
    CHECK_EQ(sizeof(kStaticStateAfterDrawState) / sizeof(kStaticStateAfterDrawState[0]), size_t(7));
    CHECK_EQ(kStaticStateAfterDrawState[0].reg, REG_A6XX_VPC_SO_STREAM_CNTL);
    CHECK_EQ(kStaticStateAfterDrawState[6].reg, REG_A6XX_RB_LRZ_CNTL);
    CHECK_EQ(sizeof(kStaticStateTail) / sizeof(kStaticStateTail[0]), size_t(2));
    CHECK_EQ(kStaticStateTail[0].reg, REG_A6XX_PC_DGEN_SU_CONSERVATIVE_RAS_CNTL);
    CHECK_EQ(kStaticStateTail[1].reg, 0x8864u);
    CHECK_EQ(kStaticStateTail[1].reg, REG_A6XX_RB_ALPHA_CONTROL);
    CHECK_EQ(kStaticStateTail[1].value, 0u);
    for (const RegWrite& w : kStaticState) {
        CHECK(w.reg >= 0x0e12 && w.reg <= 0xbe04);
    }
    CHECK_EQ(kMagicTpl1DbgEcoCntl, 83918848u);
    CHECK_EQ(kMagicRbDbgEcoCntl, 68157440u);
    CHECK_EQ(kMagicVpcDbgEcoCntl, 33554432u);
    CHECK_EQ(kMagicSpChickenBits, 5120u);
    CHECK_EQ(kMagicUcheClientPf, 132u);
    CHECK_EQ(kBorderColorBytes, 32768u);
}

TEST(a6xx_render_opcodes_events_and_enums) {
    CHECK_EQ(uint32_t(CP_DRAW_INDX_OFFSET), 56u);
    CHECK_EQ(uint32_t(CP_SKIP_IB2_ENABLE_GLOBAL), 29u);
    CHECK_EQ(uint32_t(CP_SKIP_IB2_ENABLE_LOCAL), 35u);
    CHECK_EQ(uint32_t(CP_SET_VISIBILITY_OVERRIDE), 100u);
    CHECK_EQ(uint32_t(CP_CONTEXT_REG_BUNCH), 92u);
    CHECK_EQ(uint32_t(CP_WAIT_MEM_WRITES), 18u);
    CHECK_EQ(uint32_t(CP_WAIT_FOR_ME), 19u);
    CHECK_EQ(pm4::type7(CP_DRAW_INDX_OFFSET, 3), 0x70388003u);
    CHECK_EQ(pm4::type7(CP_SKIP_IB2_ENABLE_GLOBAL, 1), 0x709d0001u);
    CHECK_EQ(pm4::type7(CP_SET_VISIBILITY_OVERRIDE, 1), 0x70640001u);
    CHECK_EQ(pm4::type7(CP_SKIP_IB2_ENABLE_LOCAL, 1), 0x70230001u);
    CHECK_EQ(pm4::type7(CP_CONTEXT_REG_BUNCH, 2), 0x70dc0002u);
    CHECK_EQ(uint32_t(PC_CCU_FLUSH_COLOR_TS), 29u);
    CHECK_EQ(uint32_t(PC_CCU_FLUSH_DEPTH_TS), 28u);
    CHECK_EQ(uint32_t(PC_CCU_INVALIDATE_COLOR), 25u);
    CHECK_EQ(uint32_t(PC_CCU_INVALIDATE_DEPTH), 24u);
    CHECK_EQ(uint32_t(LRZ_FLUSH), 38u);
    CHECK_EQ(uint32_t(LRZ_CLEAR), 37u);
    CHECK_EQ(eventWrite0(PC_CCU_FLUSH_COLOR_TS), 0x1du);
    CHECK_EQ(eventWrite0(LRZ_FLUSH), 0x26u);
    CHECK_EQ(uint32_t(RM6_DIRECT_RENDER), 1u);
    CHECK_EQ(setMarker0(RM6_DIRECT_RENDER), 0x1u);
    CHECK_EQ(uint32_t(SB6_VS_SHADER), 8u);
    CHECK_EQ(uint32_t(SB6_FS_SHADER), 12u);
    CHECK_EQ(uint32_t(SB6_VS_TEX), 0u);
    CHECK_EQ(uint32_t(SB6_FS_TEX), 4u);
    CHECK_EQ(uint32_t(SB6_IBO), 14u);
    CHECK_EQ(loadState6_0(0, ST6_SHADER, SS6_INDIRECT, SB6_VS_SHADER, 1), 0x00620000u);
    CHECK_EQ(loadState6_0(0, ST6_SHADER, SS6_INDIRECT, SB6_FS_SHADER, 1), 0x00720000u);
    CHECK_EQ(uint32_t(DI_PT_TRILIST), 4u);
    CHECK_EQ(uint32_t(DI_PT_TRISTRIP), 6u);
    CHECK_EQ(uint32_t(DI_PT_POINTLIST), 9u);
    CHECK_EQ(uint32_t(DI_PT_LINELIST), 2u);
    CHECK_EQ(uint32_t(DI_PT_LINESTRIP), 3u);
    CHECK_EQ(uint32_t(DI_SRC_SEL_AUTO_INDEX), 2u);
    CHECK_EQ(uint32_t(DI_SRC_SEL_DMA), 0u);
    CHECK_EQ(uint32_t(IGNORE_VISIBILITY), 0u);
    CHECK_EQ(uint32_t(USE_VISIBILITY), 1u);
    CHECK_EQ(uint32_t(RENDERING_PASS), 0u);
    CHECK_EQ(uint32_t(BUFFERS_IN_SYSMEM), 3u);
    CHECK_EQ(uint32_t(BUFFERS_IN_GMEM), 0u);
    CHECK_EQ(uint32_t(LRZ_FEEDBACK_EARLY_Z_OR_EARLY_LRZ_LATE_Z), 3u);
    CHECK_EQ(uint32_t(DEPTH6_NONE), 0u);
    CHECK_EQ(uint32_t(DEPTH6_32), 4u);
    CHECK_EQ(uint32_t(POLYMODE6_TRIANGLES), 3u);
    CHECK_EQ(uint32_t(INTERP_SMOOTH), 0u);
    CHECK_EQ(uint32_t(INTERP_FLAT), 1u);
    CHECK_EQ(uint32_t(INTERP_ONE), 3u);
    CHECK_EQ(uint32_t(PS_REPL_NONE), 0u);
    CHECK_EQ(uint32_t(A6XX_EARLY_Z), 0u);
    CHECK_EQ(uint32_t(A6XX_LATE_Z), 1u);
    CHECK_EQ(uint32_t(ROP_CLEAR), 0u);
    CHECK_EQ(uint32_t(ROP_COPY), 12u);
    CHECK_EQ(uint32_t(NO_FLUSH), 0u);
    CHECK_EQ(uint32_t(FRAGCOORD_CENTER), 0u);
    CHECK_EQ(uint32_t(RECTANGULAR), 1u);
    CHECK_EQ(uint32_t(BRESENHAM), 0u);
    CHECK_EQ(uint32_t(FMT6_32_32_FLOAT), 103u);
    CHECK_EQ(uint32_t(FACTOR_ONE_MINUS_SRC_ALPHA), 7u);
    CHECK_EQ(uint32_t(BLEND_MAX_DST_SRC), 4u);
    CHECK_EQ(uint32_t(STENCIL_DECR_WRAP), 7u);
    CHECK_EQ(uint32_t(IJ_LINEAR_CENTROID), 5u);
    CHECK_EQ(uint32_t(IJ_LINEAR_SAMPLE), 6u);
    CHECK_EQ(uint32_t(IJ_COUNT), 7u);
}

TEST(a6xx_render_register_offsets_are_mesas) {
    CHECK_EQ(REG_A6XX_GRAS_CL_CNTL, 0x8000u);
    CHECK_EQ(REG_A6XX_GRAS_CL_VPORT_XOFFSET, 0x8010u);
    CHECK_EQ(REG_A6XX_GRAS_CL_VPORT_YSCALE, 0x8013u);
    CHECK_EQ(REG_A6XX_GRAS_SU_CNTL, 0x8090u);
    CHECK_EQ(REG_A6XX_GRAS_BIN_CONTROL, 0x80a1u);
    CHECK_EQ(REG_A6XX_GRAS_SC_WINDOW_SCISSOR_TL, 0x80f0u);
    CHECK_EQ(REG_A6XX_GRAS_SC_WINDOW_SCISSOR_BR, 0x80f1u);
    CHECK_EQ(REG_A6XX_RB_BIN_CONTROL, 0x8800u);
    CHECK_EQ(REG_A6XX_RB_RENDER_CNTL, 0x8801u);
    CHECK_EQ(REG_A6XX_RB_MRT_CONTROL, 0x8820u);
    CHECK_EQ(REG_A6XX_RB_MRT_BUF_INFO, 0x8822u);
    CHECK_EQ(REG_A6XX_RB_MRT_BASE_GMEM, 0x8827u);
    CHECK_EQ(REG_A6XX_RB_MRT_FLAG_BUFFER_ADDR, 0x8903u);
    CHECK_EQ(REG_A6XX_RB_DEPTH_BUFFER_INFO, 0x8872u);
    CHECK_EQ(REG_A6XX_RB_BLEND_CNTL, 0x8865u);
    CHECK_EQ(REG_A6XX_RB_WINDOW_OFFSET, 0x8890u);
    CHECK_EQ(REG_A6XX_RB_WINDOW_OFFSET2, 0x88d4u);
    CHECK_EQ(REG_A6XX_PC_PRIMITIVE_CNTL_0, 0x9b00u);
    CHECK_EQ(REG_A6XX_PC_VS_OUT_CNTL, 0x9b01u);
    CHECK_EQ(REG_A6XX_PC_RESTART_INDEX, 0x9803u);
    CHECK_EQ(REG_A6XX_VFD_CONTROL_0, 0xa000u);
    CHECK_EQ(REG_A6XX_VFD_CONTROL_6, 0xa006u);
    CHECK_EQ(REG_A6XX_VFD_INDEX_OFFSET, 0xa00eu);
    CHECK_EQ(REG_A6XX_VPC_VS_PACK, 0x9301u);
    CHECK_EQ(REG_A6XX_VPC_CNTL_0, 0x9304u);
    CHECK_EQ(REG_A6XX_VPC_VS_CLIP_CNTL_V2, 0x9311u);
    CHECK_EQ(REG_A6XX_VPC_VS_LAYER_CNTL_V2, 0x9314u);
    CHECK_EQ(REG_A6XX_SP_VS_CTRL_REG0, 0xa800u);
    CHECK_EQ(REG_A6XX_SP_VS_OUT_REG, 0xa803u);
    CHECK_EQ(REG_A6XX_SP_VS_VPC_DST_REG, 0xa813u);
    CHECK_EQ(REG_A6XX_SP_VS_OBJ_FIRST_EXEC_OFFSET, 0xa81bu);
    CHECK_EQ(REG_A6XX_SP_VS_OBJ_START, 0xa81cu);
    CHECK_EQ(REG_A6XX_SP_VS_CONFIG, 0xa823u);
    CHECK_EQ(REG_A6XX_SP_FS_OBJ_FIRST_EXEC_OFFSET, 0xa982u);
    CHECK_EQ(REG_A6XX_SP_FS_OUTPUT_REG, 0xa98eu);
    CHECK_EQ(REG_A6XX_SP_FS_MRT_REG, 0xa996u);
    CHECK_EQ(REG_A6XX_SP_FS_PREFETCH_CNTL, 0xa99eu);
    CHECK_EQ(REG_A6XX_SP_FS_CONFIG, 0xab04u);
    CHECK_EQ(REG_A6XX_SP_IBO, 0xab1au);
    CHECK_EQ(REG_A6XX_SP_WINDOW_OFFSET, 0xb4d1u);
    CHECK_EQ(REG_A6XX_SP_TP_WINDOW_OFFSET, 0xb307u);
    CHECK_EQ(REG_A6XX_HLSQ_VS_CNTL, 0xb800u);
    CHECK_EQ(REG_A6XX_HLSQ_FS_CNTL, 0xbb10u);
    CHECK_EQ(REG_A6XX_HLSQ_CONTROL_1_REG, 0xb982u);
    CHECK_EQ(REG_A6XX_HLSQ_CONTROL_4_REG, 0xb985u);
    CHECK_EQ(REG_A6XX_RB_MRT__STRIDE, 8u);
    CHECK_EQ(regRbMrt(REG_A6XX_RB_MRT_PITCH, 1), 0x882bu);
    CHECK_EQ(regRbMrt(REG_A6XX_RB_MRT_BUF_INFO, 7), 0x885au);
    CHECK_EQ(regRbMrtFlagBuffer(REG_A6XX_RB_MRT_FLAG_BUFFER_PITCH, 1), 0x8908u);
    CHECK_EQ(regGrasClVport(REG_A6XX_GRAS_CL_VPORT_YSCALE, 1), 0x8019u);
    CHECK_EQ(regGrasClZClamp(REG_A6XX_GRAS_CL_Z_CLAMP_MAX, 1), 0x8073u);
    CHECK_EQ(regGrasScScreenScissor(REG_A6XX_GRAS_SC_SCREEN_SCISSOR_BR, 1), 0x80b3u);
    CHECK_EQ(regGrasScViewportScissor(REG_A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL, 2), 0x80d4u);
    CHECK_EQ(regSpVsOutReg(3), 0xa806u);
    CHECK_EQ(regSpVsVpcDstReg(1), 0xa814u);
    CHECK_EQ(regSpFsOutputReg(7), 0xa995u);
    CHECK_EQ(regSpFsMrtReg(7), 0xa99du);
    CHECK_EQ(regVpcVaryingInterpMode(7), 0x9207u);
    CHECK_EQ(regVpcVaryingPsReplMode(7), 0x920fu);
    CHECK_EQ(regVpcVarDisable(3), 0x9215u);
    CHECK_EQ(regVfdDecodeInstr(2), 0xa094u);
    CHECK_EQ(regVfdDecodeStepRate(2), 0xa095u);
    CHECK_EQ(regVfdDestCntlInstr(5), 0xa0d5u);
    CHECK_EQ(regVfdFetchBase(1), 0xa014u);
    CHECK_EQ(regVfdFetchStride(1), 0xa017u);
    CHECK_EQ(kMrtCount, 8u);
    CHECK_EQ(kVpcVaryingRegs, 8u);
    CHECK_EQ(kVpcVarDisableRegs, 4u);
    CHECK_EQ(kViewportWords, REG_A6XX_GRAS_CL_VPORT__STRIDE);
    CHECK_EQ(kPrimAllocThreshold, 7u);
    CHECK_EQ(kMaxConstPipeline, 512u);
    CHECK_EQ(kVsConstlenFloor, 8u);
    CHECK_EQ(kProgramAlign, 128u);
    CHECK_EQ(kMrtBaseAlign, 64u);
    CHECK_EQ(kMrtPitchAlign, 64u);
    CHECK_EQ(kLocNone, 0xffu);
}

TEST(a6xx_fui_is_the_floats_bits) {
    const float values[] = {0.0f, 1.0f, -1.0f, 32.0f, -32.0f, 0.5f, 3.14159f, 1e-40f, FLT_MIN, FLT_MAX, 65535.0f, 1.0e-38f, 2.0f, 1.5f,
                            -0.75f, 1023.99f, 16777217.0f, 1.17549435e-38f, 7.0e-45f};
    for (float f : values) {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, 4);
        CHECK_EQ(fui(f), bits);
    }
    uint32_t bits = 0;
    const float negZero = -0.0f;
    std::memcpy(&bits, &negZero, 4);
    CHECK_EQ(fui(negZero), bits);
    CHECK_EQ(fui(negZero), 0x80000000u);
    CHECK_EQ(fui(__builtin_nanf("")), 0x7fc00000u);
    CHECK_EQ(fui(__builtin_inff()), 0x7f800000u);
    CHECK_EQ(fui(-__builtin_inff()), 0xff800000u);
    static_assert(fui(32.0f) == 0x42000000u, "32.0 is 0x42000000");
    static_assert(fui(-32.0f) == 0xc2000000u, "-32.0 is 0xc2000000");
    static_assert(fui(1.0f) == 0x3f800000u, "1.0 is 0x3f800000");
    CHECK(fui(32.0f) != fui(-32.0f));
    CHECK_EQ(fui(32.0f) ^ fui(-32.0f), 0x80000000u);
}

TEST(a6xx_first_draw_target_words) {
    CHECK_EQ(rbMrtBufInfo(FMT6_8_8_8_8_UNORM, TILE6_LINEAR, WZYX), 0x30u);
    CHECK_EQ(rbMrtPitch(256), 4u);
    CHECK_EQ(rbMrtArrayPitch(16384), 0x100u);
    CHECK_EQ(spFsMrtReg(FMT6_8_8_8_8_UNORM, false, false), 0x30u);
    CHECK_EQ(A6XX_GRAS_LRZ_MRT_BUF_INFO_0_COLOR_FORMAT(FMT6_8_8_8_8_UNORM), 0x30u);
    CHECK(rbMrtPitch(256) != 256u);
    CHECK_EQ(A6XX_RB_MRT_PITCH__SCALE, 6u);
    CHECK_EQ(rbMrtBufInfo(FMT6_8_8_8_8_UNORM, TILE6_LINEAR, WXYZ), 0x2030u);
    CHECK_EQ(spFsMrtReg(FMT6_32_UINT, false, true), 0x24bu);
    CHECK_EQ(spFsMrtReg(FMT6_32_UINT, true, false), 0x14bu);
    CHECK(rbMrtPitchValid(256));
    CHECK(rbMrtPitchValid(64));
    CHECK(rbMrtPitchValid(0xffffu << 6));
    CHECK(!rbMrtPitchValid(0));
    CHECK(!rbMrtPitchValid(200));
    CHECK(!rbMrtPitchValid(0x10000u << 6));
    CHECK_EQ(kMrtPitchMax, 0x3fffc0u);
    CHECK_EQ(A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT(DEPTH6_NONE), 0u);
    CHECK_EQ(A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT(DEPTH6_32), 4u);
    CHECK_EQ(A6XX_RB_DEPTH_BUFFER_PITCH(256), 4u);
    CHECK_EQ(A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH(64), 1u);
    CHECK_EQ(A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH(128), 1u << 11);
    CHECK_EQ(renderComponents(1), 0xfu);
    CHECK_EQ(renderComponents(2), 0xffu);
    CHECK_EQ(renderComponents(8), 0xffffffffu);
    CHECK_EQ(renderComponents(0), 0u);
    CHECK_EQ(A6XX_SP_FS_RENDER_COMPONENTS_RT0(0xf), 0xfu);
    CHECK_EQ(A6XX_RB_RENDER_COMPONENTS_RT1(0xf), 0xf0u);
    CHECK_EQ(A6XX_SP_FS_OUTPUT_CNTL1_MRT(1), 1u);
    CHECK_EQ(A6XX_RB_FS_OUTPUT_CNTL1_MRT(1), 1u);
    CHECK_EQ(rbRenderCntlSysmem(), 0x10u);
    CHECK_EQ(grasScCntlSysmem(), 0x2u);
    CHECK_EQ(A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE(FLUSH_PER_OVERLAP), 0x18u);
    CHECK_EQ(A6XX_GRAS_DEST_MSAA_CNTL_MSAA_DISABLE, 0x4u);
    CHECK_EQ(A6XX_RB_DEST_MSAA_CNTL_MSAA_DISABLE, 0x4u);
    CHECK_EQ(A6XX_SP_TP_DEST_MSAA_CNTL_MSAA_DISABLE, 0x4u);
    CHECK_EQ(A6XX_RB_RAS_MSAA_CNTL_SAMPLES(MSAA_FOUR), 0x2u);
    CHECK_EQ(A6XX_RB_BLIT_GMEM_MSAA_CNTL_SAMPLES(MSAA_FOUR), 0x10u);
}

TEST(a6xx_first_draw_pass_and_viewport_words) {
    CHECK_EQ(regXY(63, 63), 0x003f003fu);
    CHECK_EQ(scissorXY(63, 63), 0x003f003fu);
    CHECK_EQ(regXY(0, 0), 0u);
    CHECK_EQ(regXY(0x4000, 0), 0u);
    CHECK_EQ(scissorXY(0x4000, 0), 0x4000u);
    CHECK_EQ(regXY(0, 1), 0x10000u);
    CHECK_EQ(scissorXY(0xffff, 0xffff), 0xffffffffu);
    CHECK_EQ(regXY(0x3fff, 0x3fff), 0x3fff3fffu);
    CHECK_EQ(binControlSysmem(false), 0x00c00000u);
    CHECK_EQ(binControlSysmem(true), 0x03c00000u);
    CHECK_EQ(binControlSysmem(false), A6XX_RB_BIN_CONTROL_BUFFERS_LOCATION(BUFFERS_IN_SYSMEM));
    CHECK_EQ(binControl(BINNING_PASS, BUFFERS_IN_GMEM, LRZ_FEEDBACK_NONE, 32, 16), 0x00040101u);
    CHECK_EQ(A6XX_GRAS_BIN_CONTROL_BINW__SCALE, 5u);
    CHECK_EQ(A6XX_GRAS_BIN_CONTROL_BINH__SCALE, 4u);
    CHECK_EQ(A6XX_RB_BIN_CONTROL2_BINW(64), 2u);
    ViewportWords vp = viewportWords(0, 0, 64, 64, 0, 1);
    CHECK_EQ(vp.xoffset, 0x42000000u);
    CHECK_EQ(vp.xscale, 0x42000000u);
    CHECK_EQ(vp.yoffset, 0x42000000u);
    CHECK_EQ(vp.yscale, 0xc2000000u);
    CHECK_EQ(vp.zoffset, 0u);
    CHECK_EQ(vp.zscale, 0x3f800000u);
    CHECK(vp.yscale != 0x42000000u);
    CHECK_EQ(vp.yscale, fui(-32.0f));
    ViewportWords half = viewportWords(32, 0, 32, 64, 0.25, 0.75);
    CHECK_EQ(half.xoffset, 0x42400000u);
    CHECK_EQ(half.xscale, 0x41800000u);
    CHECK_EQ(half.yscale, 0xc2000000u);
    CHECK_EQ(half.zoffset, 0x3e800000u);
    CHECK_EQ(half.zscale, 0x3f000000u);
    CHECK_EQ(calcGuardband(32, 32), 0x1ffu);
    CHECK_EQ(guardbandClipAdj(32, 32, 32, 32), 0x0007fdffu);
    CHECK_EQ(guardbandClipAdj(32, 32, 32, -32), 0x0007fdffu);
    CHECK_EQ(calcGuardband(4096, 4096), 0xafu);
    CHECK_EQ(calcGuardband(256, 256), 0x1beu);
    CHECK_EQ(calcGuardband(512, 512), 0x17du);
    CHECK_EQ(calcGuardband(1024, 1024), 0x13bu);
    CHECK_EQ(calcGuardband(16384, 16384), 0x1ffu);
    CHECK_EQ(calcGuardband(0, 0), 0x1ffu);
    CHECK_EQ(guardbandClipAdj(4096, 4096, 256, 256), 0x0006f8afu);
    CHECK_EQ(kMaxGuardband, 0x1ffu);
    CHECK_EQ(fui(0.0f), 0u);
    CHECK_EQ(fui(1.0f), 0x3f800000u);
}

TEST(a6xx_first_draw_program_words) {
    CHECK_EQ(hlsqVsCntl(8), 0x102u);
    CHECK_EQ(hlsqFsCntl(0), 0x100u);
    CHECK_EQ(hlsqFsCntl(4), 0x101u);
    CHECK_EQ(hlsqVsCntl(6), 0x102u);
    CHECK_EQ(hlsqFsCntl(5), 0x102u);
    CHECK(hlsqVsCntl(8) != 0x108u);
    CHECK_EQ(A6XX_HLSQ_VS_CNTL_CONSTLEN__SCALE, 2u);
    CHECK_EQ(A6XX_HLSQ_FS_CNTL_CONSTLEN__SCALE, 2u);
    CHECK_EQ(spXsConfig(0, 0, 0), 0x100u);
    CHECK_EQ(spXsConfig(1, 1, 0), 0x00020300u);
    CHECK_EQ(spXsConfig(0, 0, 2), 0x00800100u);
    CHECK_EQ(spXsConfig(0, 0, 2), spCsConfig(2, 0, 0));
    CHECK_EQ(spVsCtrlReg0(2, 0, 0), 0x00100100u);
    CHECK_EQ(spVsCtrlReg0(2, 0, 0, false), 0x100u);
    CHECK_EQ(spVsCtrlReg0(2, 1, 3), 0x0010c102u);
    CHECK_EQ(A6XX_SP_VS_CTRL_REG0_MERGEDREGS, 0x00100000u);
    CHECK_EQ(A6XX_SP_FS_CTRL_REG0_MERGEDREGS, 0x80000000u);
    CHECK(spVsCtrlReg0(2, 0, 0) != (0x100u | 0x80000000u));
    CHECK_EQ(spFsCtrlReg0(1, 0, 0, THREAD128, false, false, false), 0x81100080u);
    CHECK_EQ(spFsCtrlReg0(1, 0, 0, THREAD128, true, false, false), 0x81500080u);
    CHECK_EQ(spFsCtrlReg0(1, 0, 0, THREAD64, false, true, true), 0x85800080u);
    CHECK_EQ(A6XX_SP_FS_CTRL_REG0_UNK24, 0x01000000u);
    CHECK_EQ(branchstackHw(0), 0u);
    CHECK_EQ(branchstackHw(1), 1u);
    CHECK_EQ(branchstackHw(3), 2u);
    CHECK_EQ(branchstackHw(64), 32u);
    CHECK_EQ(branchstackHw(100), 32u);
    CHECK_EQ(hlsqFsCntl0(THREAD128, false), 0x1u);
    CHECK_EQ(hlsqFsCntl0(THREAD128, true), 0x3u);
    CHECK_EQ(hlsqFsCntl0(THREAD64, false), 0u);
    CHECK_EQ(CP_LOAD_STATE6_0_NUM_UNIT(kInstrCacheSize), 127u << 22);
    CHECK_EQ(A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM(512), 1u);
    CHECK_EQ(A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(0x1000), 1u);
    CHECK_EQ(A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET(0x800), 1u);
}

TEST(a6xx_first_draw_link_and_vfd_words) {
    CHECK_EQ(A6XX_VFD_CONTROL_0_FETCH_CNT(0) | A6XX_VFD_CONTROL_0_DECODE_CNT(0), 0u);
    CHECK_EQ(A6XX_VFD_CONTROL_0_FETCH_CNT(1) | A6XX_VFD_CONTROL_0_DECODE_CNT(1), 0x101u);
    CHECK_EQ(vfdControl1(0, kRegidNone, kRegidNone, kRegidNone), 0xfcfcfc00u);
    CHECK_EQ(vfdControl1(4, 8, kRegidNone, kRegidNone), 0xfcfc0804u);
    CHECK_EQ(vfdControl2None(), 0xfcfcu);
    CHECK_EQ(vfdControl3None(), 0xfcfcfcfcu);
    CHECK_EQ(vfdControl4None(), 0xfcu);
    CHECK_EQ(vfdControl5None(), 0xfcfcu);
    CHECK(vfdControl1(0, kRegidNone, kRegidNone, kRegidNone) != 0xfcfc00fcu);
    CHECK_EQ(vfdDecodeInstr(0, 0, false, FMT6_32_32_FLOAT, WZYX, true), 0xc6700000u);
    CHECK_EQ(vfdDecodeInstr(1, 8, true, FMT6_32_UINT, WZYX, false), 0x44b20101u);
    CHECK_EQ(vfdDestCntlInstr(0x3, 4), 0x43u);
    CHECK_EQ(spVsOutReg(0, 0xf, 0, 0), 0xf00u);
    CHECK_EQ(spVsVpcDstReg(0, 0, 0, 0), 0u);
    CHECK_EQ(vpcVsPack(4, 0), 0x00ff0004u);
    CHECK_EQ(pcVsOutCntl(4), 0x4u);
    CHECK_EQ(spVsPrimitiveCntl(1), 0x1u);
    CHECK_EQ(vpcVsClipCntl(0), 0x00ffff00u);
    CHECK_EQ(vpcVsLayerCntl(), 0x00ffffffu);
    CHECK_EQ(grasVsClCntl(0, 0), 0u);
    CHECK_EQ(vpcCntl0(0, kLocNone, false, kLocNone), 0xff00ff00u);
    CHECK_EQ(vpcVarDisable(0), 0xffffffffu);
    CHECK_EQ(spVsOutReg(4, 0xf, 0, 0xf), 0x0f000f04u);
    CHECK_EQ(spVsVpcDstReg(0, 4, 0, 0), 0x400u);
    CHECK_EQ(vpcVsPack(8, 4), 0x00ff0408u);
    CHECK_EQ(pcVsOutCntl(8), 0x8u);
    CHECK_EQ(spVsPrimitiveCntl(2), 0x2u);
    CHECK_EQ(vpcCntl0(4, kLocNone, true, kLocNone), 0xff01ff04u);
    CHECK_EQ(vpcVarDisable(0xf), 0xfffffff0u);
    CHECK(vpcVsPack(4, 0) != 0x00ff0400u);
    CHECK(vpcCntl0(4, kLocNone, true, kLocNone) != 0xff00ff04u);
    CHECK_EQ(pcVsOutCntl(4, true, true, true, true, 0xff), 0x00ff0f04u);
    CHECK_EQ(vpcVsClipCntl(0x3, 0, 0xff), 0x00ff0003u);
    CHECK_EQ(vpcVaryingInterpModeReg(17), 1u);
    CHECK_EQ(vpcVaryingInterpModeBits(17, INTERP_FLAT), 0x4u);
    CHECK_EQ(vpcVaryingInterpModeBits(0, INTERP_FLAT), 0x1u);
    CHECK_EQ(vpcVaryingInterpModeBits(15, INTERP_ONE), 0xc0000000u);
    CHECK_EQ(vpcVaryingInterpModeBits(3, INTERP_SMOOTH), 0u);
}

TEST(a6xx_first_draw_fs_input_output_and_raster_words) {
    CHECK_EQ(hlsqControl1Reg(), 0x7u);
    CHECK_EQ(hlsqControl2Reg(kRegidNone, kRegidNone, kRegidNone, kRegidNone), 0xfcfcfcfcu);
    CHECK_EQ(hlsqControl3Reg(kRegidNone, kRegidNone, kRegidNone, kRegidNone), 0xfcfcfcfcu);
    CHECK_EQ(hlsqControl3Reg(0, kRegidNone, kRegidNone, kRegidNone), 0xfcfcfc00u);
    CHECK_EQ(hlsqControl4Reg(kRegidNone, kRegidNone, kRegidNone, kRegidNone), 0xfcfcfcfcu);
    CHECK_EQ(hlsqControl4Reg(kRegidNone, kRegidNone, 4, 6), 0x0604fcfcu);
    CHECK_EQ(hlsqControl5Reg(), 0xfcfcu);
    uint32_t none[IJ_COUNT] = {kRegidNone, kRegidNone, kRegidNone, kRegidNone, kRegidNone, kRegidNone, kRegidNone};
    uint32_t persp[IJ_COUNT] = {0, kRegidNone, kRegidNone, kRegidNone, kRegidNone, kRegidNone, kRegidNone};
    CHECK_EQ(ijBits(none), 0u);
    CHECK_EQ(ijBits(persp), 0x1u);
    CHECK_EQ(grasCntl(ijBits(none), 0), 0u);
    CHECK_EQ(grasCntl(ijBits(persp), 0), 0x1u);
    CHECK_EQ(rbRenderControl0(ijBits(none), 0, false), 0u);
    CHECK_EQ(rbRenderControl0(ijBits(persp), 0, true), 0x401u);
    CHECK_EQ(rbRenderControl1(false, false, false, false), 0u);
    CHECK_EQ(rbRenderControl1(true, false, false, false), 0x4u);
    CHECK_EQ(rbRenderControl1(false, true, true, true, FRAGCOORD_SAMPLE), 0x79u);
    uint32_t linc[IJ_COUNT] = {kRegidNone, kRegidNone, kRegidNone, kRegidNone, kRegidNone, 2, kRegidNone};
    CHECK_EQ(ijBits(linc), 0x10u);
    CHECK_EQ(ijBits(none, true), 0x8u);
    CHECK_EQ(ijBits(none, false, true), 0x20u);
    CHECK_EQ(grasCntl(0, 0xf), 0x3c0u);
    CHECK_EQ(rbRenderControl0(0, 0x3, false), 0xc0u);
    CHECK_EQ(spFsPrefetchCntl(0, true), 0x8u);
    CHECK_EQ(spFsPrefetchCntl(0, false), 0u);
    CHECK_EQ(spFsPrefetchCntl(2, false, true), 0x12u);
    CHECK_EQ(spFsOutputCntl0(kRegidNone, kRegidNone, kRegidNone), 0xfcfcfc00u);
    CHECK_EQ(spFsOutputCntl0(kRegidNone, kRegidNone, kRegidNone, true), 0xfcfcfc01u);
    CHECK_EQ(spFsOutputReg(0, false), 0u);
    CHECK_EQ(spFsOutputReg(4, true), 0x104u);
    CHECK_EQ(spFsOutputReg(0x3c, false), 0x3cu);
    CHECK_EQ(A6XX_RB_FS_OUTPUT_CNTL0_FRAG_WRITES_Z, 0x2u);
    CHECK_EQ(grasSuCntl(false, false, false), 0x2010u);
    CHECK_EQ(grasSuCntl(false, true, true), 0x2016u);
    CHECK_EQ(grasSuCntl(true, false, false, 2, BRESENHAM), 0x11u);
    CHECK_EQ(A6XX_GRAS_SU_CNTL_LINEHALFWIDTH__MUL, 4u);
    CHECK_EQ(grasClCntl(), 0xc0u);
    CHECK_EQ(grasClCntl(false, true, true, true, true), 0xa6u);
    CHECK_EQ(A6XX_GRAS_CL_CNTL_VP_XFORM_DISABLE | A6XX_GRAS_CL_CNTL_PERSP_DIVISION_DISABLE | A6XX_GRAS_CL_CNTL_CLIP_DISABLE |
                 A6XX_GRAS_CL_CNTL_VP_CLIP_CODE_IGNORE,
             0x381u);
    CHECK_EQ(grasSuPointMinmax(1, 0xffc0), 0xffc00001u);
    CHECK_EQ(grasSuPointSize(16), 0x10u);
    CHECK_EQ(A6XX_GRAS_SU_POINT_SIZE__MUL, 16u);
    CHECK_EQ(A6XX_GRAS_SU_POINT_MINMAX_MAX__MUL, 16u);
    CHECK(grasSuCntl(false, false, false, 1) != 0x2010u);
    CHECK_EQ(grasSuCntl(false, false, false, 1), 0x2008u);
    CHECK_EQ(A6XX_VPC_POLYGON_MODE_MODE(POLYMODE6_TRIANGLES), 0x3u);
    CHECK_EQ(A6XX_PC_POLYGON_MODE_MODE(POLYMODE6_TRIANGLES), 0x3u);
    CHECK_EQ(A6XX_RB_DEPTH_PLANE_CNTL_Z_MODE(A6XX_LATE_Z), 0x1u);
    CHECK_EQ(A6XX_GRAS_SU_DEPTH_PLANE_CNTL_Z_MODE(A6XX_EARLY_Z), 0u);
    CHECK_EQ(A6XX_PC_PRIMITIVE_CNTL_0_PROVOKING_VTX_LAST, 0x2u);
    CHECK_EQ(rbMrtControl(0xf), 0x780u);
    CHECK_EQ(rbMrtControl(0x1), 0x80u);
    CHECK_EQ(rbBlendCntl(true), 0xffff0100u);
    CHECK_EQ(rbBlendCntl(false), 0xffff0000u);
    CHECK_EQ(A6XX_SP_BLEND_CNTL_UNK8, 0x100u);
    CHECK_EQ(rbMrtControl(0xf) | A6XX_RB_MRT_CONTROL_ROP_CODE(ROP_COPY), 0x7e0u);
    CHECK_EQ(A6XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR(FACTOR_SRC_ALPHA) | A6XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR(FACTOR_ONE_MINUS_SRC_ALPHA) |
                 A6XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE(BLEND_DST_PLUS_SRC),
             0x00000706u);
    CHECK_EQ(A6XX_RB_STENCIL_CONTROL_ZPASS_BF(STENCIL_DECR_WRAP), 0x1c000000u);
    CHECK_EQ(A6XX_RB_ALPHA_CONTROL_ALPHA_TEST_FUNC(FUNC_ALWAYS), 0xe00u);
    CHECK_EQ(drawIndxOffset0(DI_PT_TRILIST, DI_SRC_SEL_AUTO_INDEX, IGNORE_VISIBILITY), 0x84u);
    CHECK_EQ(drawIndxOffset0(DI_PT_TRILIST, DI_SRC_SEL_AUTO_INDEX, USE_VISIBILITY), 0x184u);
    CHECK_EQ(drawIndxOffset0(DI_PT_TRISTRIP, DI_SRC_SEL_AUTO_INDEX, IGNORE_VISIBILITY), 0x86u);
    CHECK_EQ(drawIndxOffset0(DI_PT_TRILIST, DI_SRC_SEL_DMA, IGNORE_VISIBILITY) | CP_DRAW_INDX_OFFSET_0_INDEX_SIZE(INDEX4_SIZE_16_BIT), 0x404u);
    CHECK_EQ(CP_DRAW_INDX_OFFSET_1_NUM_INSTANCES(1), 1u);
    CHECK_EQ(CP_DRAW_INDX_OFFSET_2_NUM_INDICES(3), 3u);
    CHECK_EQ(CP_DRAW_INDX_OFFSET_0_GS_ENABLE, 0x10000u);
}
