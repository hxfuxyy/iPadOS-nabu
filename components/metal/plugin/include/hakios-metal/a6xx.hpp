#pragma once

#include <cstdint>

namespace hakios::metal::a6xx {

inline constexpr uint32_t kChipId = 0x06030500;
inline constexpr bool kHasLpac = true;
inline constexpr bool kSupportsDoubleThreadsize = true;
inline constexpr uint32_t kInstrCacheSize = 127;
inline constexpr uint32_t kFibersPerSp = 128 * 2 * 16;
inline constexpr uint32_t kNumSpCores = 2;
inline constexpr uint32_t kCsSharedMemSize = 32 * 1024;
inline constexpr uint32_t kThreadsizeBase = 64;
inline constexpr uint32_t kMaxWaves = 16;
inline constexpr uint32_t kWaveGranularity = 2;
inline constexpr uint32_t kRegidNone = 0xfc;
inline constexpr uint32_t kSpCsObjStartAlign = 32;
inline constexpr uint32_t kSpCsPvtMemAddrAlign = 32;
inline constexpr uint32_t kSpCsIboAlign = 16;
inline constexpr uint32_t kSpCsTexConstAlign = 64;
inline constexpr uint32_t kSpCsTexSampAlign = 16;
inline constexpr uint32_t kDelayLoopCycles = 16;

enum a3xx_threadmode : uint32_t {
    MULTI = 0,
    SINGLE = 1,
};

enum a6xx_threadsize : uint32_t {
    THREAD64 = 0,
    THREAD128 = 1,
};

enum a6xx_const_ram_mode : uint32_t {
    CONSTLEN_128 = 0,
    CONSTLEN_192 = 1,
    CONSTLEN_256 = 2,
    CONSTLEN_512 = 3,
};

enum a6xx_isam_mode : uint32_t {
    ISAMMODE_CL = 1,
    ISAMMODE_GL = 2,
};

enum a6xx_tile_mode : uint32_t {
    TILE6_LINEAR = 0,
    TILE6_2 = 2,
    TILE6_3 = 3,
};

enum a6xx_format : uint32_t {
    FMT6_A8_UNORM = 2,
    FMT6_8_UNORM = 3,
    FMT6_5_5_5_1_UNORM = 10,
    FMT6_5_6_5_UNORM = 14,
    FMT6_8_UINT = 5,
    FMT6_16_UNORM = 21,
    FMT6_16_UINT = 24,
    FMT6_16_SINT = 25,
    FMT6_16_FLOAT = 23,
    FMT6_8_8_UNORM = 15,
    FMT6_8_8_8_8_UNORM = 48,
    FMT6_32_FLOAT = 74,
    FMT6_32_UINT = 75,
    FMT6_10_10_10_2_UNORM = 54,
    FMT6_10_10_10_2_UNORM_DEST = 55,
    FMT6_11_11_10_FLOAT = 66,
    FMT6_16_16_FLOAT = 69,
    FMT6_16_16_16_16_FLOAT = 98,
    FMT6_32_32_FLOAT = 103,
    FMT6_32_32_UINT = 104,
    FMT6_32_32_32_FLOAT = 116,
    FMT6_32_32_32_32_FLOAT = 130,
    FMT6_R8_G8B8_2PLANE_420_UNORM = 142,
    FMT6_32_32_32_32_UINT = 131,
    FMT6_8_SNORM = 4,
    FMT6_8_SINT = 6,
    FMT6_8_8_SNORM = 16,
    FMT6_8_8_UINT = 17,
    FMT6_8_8_SINT = 18,
    FMT6_8_8_8_UNORM = 33,
    FMT6_8_8_8_SNORM = 34,
    FMT6_8_8_8_UINT = 35,
    FMT6_8_8_8_SINT = 36,
    FMT6_8_8_8_8_SNORM = 50,
    FMT6_8_8_8_8_UINT = 51,
    FMT6_8_8_8_8_SINT = 52,
    FMT6_16_SNORM = 22,
    FMT6_16_16_UNORM = 67,
    FMT6_16_16_SNORM = 68,
    FMT6_16_16_UINT = 70,
    FMT6_16_16_SINT = 71,
    FMT6_16_16_16_UNORM = 88,
    FMT6_16_16_16_SNORM = 89,
    FMT6_16_16_16_FLOAT = 90,
    FMT6_16_16_16_UINT = 91,
    FMT6_16_16_16_SINT = 92,
    FMT6_16_16_16_16_UNORM = 96,
    FMT6_16_16_16_16_SNORM = 97,
    FMT6_16_16_16_16_UINT = 99,
    FMT6_16_16_16_16_SINT = 100,
    FMT6_32_SINT = 76,
    FMT6_32_32_SINT = 105,
    FMT6_32_32_32_UINT = 114,
    FMT6_32_32_32_SINT = 115,
    FMT6_32_32_32_32_SINT = 132,
    FMT6_ETC2_RG11_UNORM = 171,
    FMT6_ETC2_RG11_SNORM = 172,
    FMT6_ETC2_R11_UNORM = 173,
    FMT6_ETC2_R11_SNORM = 174,
    FMT6_ETC2_RGB8 = 176,
    FMT6_ETC2_RGBA8 = 177,
    FMT6_ETC2_RGB8A1 = 178,
    FMT6_ASTC_4x4 = 193,
    FMT6_ASTC_5x4 = 194,
    FMT6_ASTC_5x5 = 195,
    FMT6_ASTC_6x5 = 196,
    FMT6_ASTC_6x6 = 197,
    FMT6_ASTC_8x5 = 198,
    FMT6_ASTC_8x6 = 199,
    FMT6_ASTC_8x8 = 200,
    FMT6_ASTC_10x5 = 201,
    FMT6_ASTC_10x6 = 202,
    FMT6_ASTC_10x8 = 203,
    FMT6_ASTC_10x10 = 204,
    FMT6_ASTC_12x10 = 205,
    FMT6_ASTC_12x12 = 206,
    FMT6_NONE = 255,
};

enum a3xx_color_swap : uint32_t {
    WZYX = 0,
    WXYZ = 1,
    ZYXW = 2,
    XYZW = 3,
};

enum a3xx_msaa_samples : uint32_t {
    MSAA_ONE = 0,
    MSAA_TWO = 1,
    MSAA_FOUR = 2,
    MSAA_EIGHT = 3,
};

enum adreno_compare_func : uint32_t {
    FUNC_NEVER = 0,
    FUNC_LESS = 1,
    FUNC_EQUAL = 2,
    FUNC_LEQUAL = 3,
    FUNC_GREATER = 4,
    FUNC_NOTEQUAL = 5,
    FUNC_GEQUAL = 6,
    FUNC_ALWAYS = 7,
};

enum a6xx_tex_type : uint32_t {
    A6XX_TEX_1D = 0,
    A6XX_TEX_2D = 1,
    A6XX_TEX_CUBE = 2,
    A6XX_TEX_3D = 3,
    A6XX_TEX_BUFFER = 4,
    A6XX_TEX_IMG_BUFFER = 5,
};

enum a6xx_tex_swiz : uint32_t {
    A6XX_TEX_X = 0,
    A6XX_TEX_Y = 1,
    A6XX_TEX_Z = 2,
    A6XX_TEX_W = 3,
    A6XX_TEX_ZERO = 4,
    A6XX_TEX_ONE = 5,
};

enum a6xx_tex_filter : uint32_t {
    A6XX_TEX_NEAREST = 0,
    A6XX_TEX_LINEAR = 1,
    A6XX_TEX_ANISO = 2,
    A6XX_TEX_CUBIC = 3,
};

enum a6xx_tex_clamp : uint32_t {
    A6XX_TEX_REPEAT = 0,
    A6XX_TEX_CLAMP_TO_EDGE = 1,
    A6XX_TEX_MIRROR_REPEAT = 2,
    A6XX_TEX_CLAMP_TO_BORDER = 3,
    A6XX_TEX_MIRROR_CLAMP = 4,
};

enum a6xx_tex_aniso : uint32_t {
    A6XX_TEX_ANISO_1 = 0,
    A6XX_TEX_ANISO_2 = 1,
    A6XX_TEX_ANISO_4 = 2,
    A6XX_TEX_ANISO_8 = 3,
    A6XX_TEX_ANISO_16 = 4,
};

enum a6xx_reduction_mode : uint32_t {
    A6XX_REDUCTION_MODE_AVERAGE = 0,
    A6XX_REDUCTION_MODE_MIN = 1,
    A6XX_REDUCTION_MODE_MAX = 2,
};

enum a6xx_state_block : uint32_t {
    SB6_VS_TEX = 0,
    SB6_FS_TEX = 4,
    SB6_CS_TEX = 5,
    SB6_VS_SHADER = 8,
    SB6_FS_SHADER = 12,
    SB6_CS_SHADER = 13,
    SB6_IBO = 14,
    SB6_CS_IBO = 15,
};

enum a6xx_state_type : uint32_t {
    ST6_SHADER = 0,
    ST6_CONSTANTS = 1,
    ST6_UBO = 2,
    ST6_IBO = 3,
};

enum a6xx_state_src : uint32_t {
    SS6_DIRECT = 0,
    SS6_BINDLESS = 1,
    SS6_INDIRECT = 2,
    SS6_UBO = 3,
};

enum vgt_event_type : uint32_t {
    CACHE_FLUSH_TS = 4,
    CACHE_FLUSH = 6,
    START_COMPUTE_CTRS = 15,
    STOP_COMPUTE_CTRS = 16,
    ZPASS_DONE = 21,
    CACHE_FLUSH_AND_INV_EVENT = 22,
    RB_DONE_TS = 22,
    PC_CCU_INVALIDATE_DEPTH = 24,
    PC_CCU_INVALIDATE_COLOR = 25,
    PC_CCU_RESOLVE_TS = 26,
    PC_CCU_FLUSH_DEPTH_TS = 28,
    PC_CCU_FLUSH_COLOR_TS = 29,
    BLIT = 30,
    LRZ_CLEAR = 37,
    UNK_2C = 44,
    UNK_2D = 45,
    LRZ_FLUSH = 38,
    CACHE_INVALIDATE = 49,
    LABEL = 63,
};

enum a6xx_marker : uint32_t {
    RM6_DIRECT_RENDER = 1,
    RM6_BIN_VISIBILITY = 2,
    RM6_BIN_RENDER_START = 4,
    RM6_BIN_END_OF_DRAWS = 5,
    RM6_BIN_RESOLVE = 6,
    RM6_BIN_RENDER_END = 7,
    RM6_COMPUTE = 8,
};

enum cp_cond_function : uint32_t {
    WRITE_ALWAYS = 0,
    WRITE_LT = 1,
    WRITE_LE = 2,
    WRITE_EQ = 3,
    WRITE_NE = 4,
    WRITE_GE = 5,
    WRITE_GT = 6,
};

enum poll_memory_type : uint32_t {
    POLL_REGISTER = 0,
    POLL_MEMORY = 1,
    POLL_SCRATCH = 2,
    POLL_ON_CHIP = 3,
};

enum Opcode : uint32_t {
    CP_WAIT_MEM_WRITES = 0x12,
    CP_WAIT_FOR_ME = 0x13,
    CP_SET_BIN_DATA5 = 0x2f,
    CP_SET_BIN_DATA5_OFFSET = 0x2e,
    CP_COND_WRITE5 = 0x45,
    CP_WAIT_MEM_GTE = 0x14,
    CP_SKIP_IB2_ENABLE_GLOBAL = 0x1d,
    CP_SKIP_IB2_ENABLE_LOCAL = 0x23,
    CP_WAIT_FOR_IDLE = 0x26,
    CP_BLIT = 0x2c,
    CP_LOAD_STATE6_GEOM = 0x32,
    CP_EXEC_CS = 0x33,
    CP_LOAD_STATE6_FRAG = 0x34,
    CP_LOAD_STATE6 = 0x36,
    CP_DRAW_INDX_OFFSET = 0x38,
    CP_DRAW_INDIRECT_MULTI = 0x2a,
    CP_WAIT_REG_MEM = 0x3c,
    CP_REG_TO_MEM = 0x3e,
    CP_INDIRECT_BUFFER = 0x3f,
    CP_EXEC_CS_INDIRECT = 0x41,
    CP_MEM_TO_REG = 0x42,
    CP_SET_DRAW_STATE = 0x43,
    CP_EVENT_WRITE = 0x46,
    CP_SET_AMBLE = 0x55,
    CP_CONTEXT_REG_BUNCH = 0x5c,
    CP_SET_MODE = 0x63,
    CP_SET_VISIBILITY_OVERRIDE = 0x64,
    CP_SET_MARKER = 0x65,
    CP_MEM_TO_MEM = 0x73,
};

enum pc_di_primtype : uint32_t {
    DI_PT_NONE = 0,
    DI_PT_POINTLIST_PSIZE = 1,
    DI_PT_LINELIST = 2,
    DI_PT_LINESTRIP = 3,
    DI_PT_TRILIST = 4,
    DI_PT_TRIFAN = 5,
    DI_PT_TRISTRIP = 6,
    DI_PT_RECTLIST = 8,
    DI_PT_POINTLIST = 9,
};

enum pc_di_src_sel : uint32_t {
    DI_SRC_SEL_DMA = 0,
    DI_SRC_SEL_IMMEDIATE = 1,
    DI_SRC_SEL_AUTO_INDEX = 2,
    DI_SRC_SEL_AUTO_XFB = 3,
};

enum pc_di_vis_cull_mode : uint32_t {
    IGNORE_VISIBILITY = 0,
    USE_VISIBILITY = 1,
};

enum a4xx_index_size : uint32_t {
    INDEX4_SIZE_8_BIT = 0,
    INDEX4_SIZE_16_BIT = 1,
    INDEX4_SIZE_32_BIT = 2,
};

enum a6xx_patch_type : uint32_t {
    TESS_QUADS = 0,
    TESS_TRIANGLES = 1,
    TESS_ISOLINES = 2,
};

enum a6xx_buffers_location : uint32_t {
    BUFFERS_IN_GMEM = 0,
    BUFFERS_IN_SYSMEM = 3,
};

enum a6xx_lrz_feedback_mask : uint32_t {
    LRZ_FEEDBACK_NONE = 0,
    LRZ_FEEDBACK_EARLY_Z = 1,
    LRZ_FEEDBACK_EARLY_LRZ_LATE_Z = 2,
    LRZ_FEEDBACK_EARLY_Z_OR_EARLY_LRZ_LATE_Z = 3,
    LRZ_FEEDBACK_LATE_Z = 4,
};

enum a6xx_depth_format : uint32_t {
    DEPTH6_NONE = 0,
    DEPTH6_16 = 1,
    DEPTH6_24_8 = 2,
    DEPTH6_32 = 4,
};

enum a6xx_polygon_mode : uint32_t {
    POLYMODE6_POINTS = 1,
    POLYMODE6_LINES = 2,
    POLYMODE6_TRIANGLES = 3,
};

enum a6xx_varying_interp_mode : uint32_t {
    INTERP_SMOOTH = 0,
    INTERP_FLAT = 1,
    INTERP_ZERO = 2,
    INTERP_ONE = 3,
};

enum a6xx_varying_ps_repl_mode : uint32_t {
    PS_REPL_NONE = 0,
    PS_REPL_S = 1,
    PS_REPL_T = 2,
    PS_REPL_ONE_MINUS_T = 3,
};

enum a6xx_ztest_mode : uint32_t {
    A6XX_EARLY_Z = 0,
    A6XX_LATE_Z = 1,
    A6XX_EARLY_LRZ_LATE_Z = 2,
    A6XX_INVALID_ZTEST = 3,
};

enum a6xx_single_prim_mode : uint32_t {
    NO_FLUSH = 0,
    FLUSH_PER_OVERLAP_AND_OVERWRITE = 1,
    FLUSH_PER_OVERLAP = 3,
};

enum a6xx_fragcoord_sample_mode : uint32_t {
    FRAGCOORD_CENTER = 0,
    FRAGCOORD_SAMPLE = 3,
};

enum a3xx_rop_code : uint32_t {
    ROP_CLEAR = 0,
    ROP_NOR = 1,
    ROP_AND_INVERTED = 2,
    ROP_COPY_INVERTED = 3,
    ROP_AND_REVERSE = 4,
    ROP_INVERT = 5,
    ROP_XOR = 6,
    ROP_NAND = 7,
    ROP_AND = 8,
    ROP_EQUIV = 9,
    ROP_NOOP = 10,
    ROP_OR_INVERTED = 11,
    ROP_COPY = 12,
    ROP_OR_REVERSE = 13,
    ROP_OR = 14,
    ROP_SET = 15,
};

enum a5xx_line_mode : uint32_t {
    BRESENHAM = 0,
    RECTANGULAR = 1,
};

enum a3xx_rb_blend_opcode : uint32_t {
    BLEND_DST_PLUS_SRC = 0,
    BLEND_SRC_MINUS_DST = 1,
    BLEND_DST_MINUS_SRC = 2,
    BLEND_MIN_DST_SRC = 3,
    BLEND_MAX_DST_SRC = 4,
};

enum adreno_rb_blend_factor : uint32_t {
    FACTOR_ZERO = 0,
    FACTOR_ONE = 1,
    FACTOR_SRC_COLOR = 4,
    FACTOR_ONE_MINUS_SRC_COLOR = 5,
    FACTOR_SRC_ALPHA = 6,
    FACTOR_ONE_MINUS_SRC_ALPHA = 7,
    FACTOR_DST_COLOR = 8,
    FACTOR_ONE_MINUS_DST_COLOR = 9,
    FACTOR_DST_ALPHA = 10,
    FACTOR_ONE_MINUS_DST_ALPHA = 11,
    FACTOR_CONSTANT_COLOR = 12,
    FACTOR_ONE_MINUS_CONSTANT_COLOR = 13,
    FACTOR_CONSTANT_ALPHA = 14,
    FACTOR_ONE_MINUS_CONSTANT_ALPHA = 15,
    FACTOR_SRC_ALPHA_SATURATE = 16,
    FACTOR_SRC1_COLOR = 20,
    FACTOR_ONE_MINUS_SRC1_COLOR = 21,
    FACTOR_SRC1_ALPHA = 22,
    FACTOR_ONE_MINUS_SRC1_ALPHA = 23,
};

enum adreno_rb_dither_mode : uint32_t {
    DITHER_DISABLE = 0,
    DITHER_ALWAYS = 1,
    DITHER_IF_ALPHA_OFF = 2,
};

enum adreno_stencil_op : uint32_t {
    STENCIL_KEEP = 0,
    STENCIL_ZERO = 1,
    STENCIL_REPLACE = 2,
    STENCIL_INCR_CLAMP = 3,
    STENCIL_DECR_CLAMP = 4,
    STENCIL_INVERT = 5,
    STENCIL_INCR_WRAP = 6,
    STENCIL_DECR_WRAP = 7,
};

constexpr uint32_t field(uint32_t value, uint32_t shift, uint32_t mask) { return (value << shift) & mask; }

inline constexpr uint32_t REG_A6XX_SP_MODE_CONTROL = 0xab00;
inline constexpr uint32_t A6XX_SP_MODE_CONTROL_CONSTANT_DEMOTION_ENABLE = 0x00000001;
inline constexpr uint32_t A6XX_SP_MODE_CONTROL_ISAMMODE__MASK = 0x00000006;
inline constexpr uint32_t A6XX_SP_MODE_CONTROL_ISAMMODE__SHIFT = 1;
inline constexpr uint32_t A6XX_SP_MODE_CONTROL_SHARED_CONSTS_ENABLE = 0x00000008;
constexpr uint32_t A6XX_SP_MODE_CONTROL_ISAMMODE(a6xx_isam_mode v) {
    return field(v, A6XX_SP_MODE_CONTROL_ISAMMODE__SHIFT, A6XX_SP_MODE_CONTROL_ISAMMODE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_PERFCTR_ENABLE = 0xae0f;
inline constexpr uint32_t A6XX_SP_PERFCTR_ENABLE_VS = 0x00000001;
inline constexpr uint32_t A6XX_SP_PERFCTR_ENABLE_HS = 0x00000002;
inline constexpr uint32_t A6XX_SP_PERFCTR_ENABLE_DS = 0x00000004;
inline constexpr uint32_t A6XX_SP_PERFCTR_ENABLE_GS = 0x00000008;
inline constexpr uint32_t A6XX_SP_PERFCTR_ENABLE_FS = 0x00000010;
inline constexpr uint32_t A6XX_SP_PERFCTR_ENABLE_CS = 0x00000020;

inline constexpr uint32_t REG_A6XX_SP_FLOAT_CNTL = 0xae04;
inline constexpr uint32_t A6XX_SP_FLOAT_CNTL_F16_NO_INF = 0x00000008;

inline constexpr uint32_t REG_A6XX_SP_FS_INSTRLEN = 0xab05;

inline constexpr uint32_t REG_A6XX_SP_CS_CTRL_REG0 = 0xa9b0;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_THREADMODE__MASK = 0x00000001;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_THREADMODE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT__MASK = 0x0000007e;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT__SHIFT = 1;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT__MASK = 0x00001f80;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT__SHIFT = 7;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_UNK13 = 0x00002000;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_BRANCHSTACK__MASK = 0x000fc000;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_BRANCHSTACK__SHIFT = 14;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_THREADSIZE__MASK = 0x00100000;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_THREADSIZE__SHIFT = 20;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_UNK21 = 0x00200000;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_UNK22 = 0x00400000;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_EARLYPREAMBLE = 0x00800000;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG0_MERGEDREGS = 0x80000000;
constexpr uint32_t A6XX_SP_CS_CTRL_REG0_THREADMODE(a3xx_threadmode v) {
    return field(v, A6XX_SP_CS_CTRL_REG0_THREADMODE__SHIFT, A6XX_SP_CS_CTRL_REG0_THREADMODE__MASK);
}
constexpr uint32_t A6XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT(uint32_t regs) {
    return field(regs, A6XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT__SHIFT, A6XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT__MASK);
}
constexpr uint32_t A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT(uint32_t regs) {
    return field(regs, A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT__SHIFT, A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT__MASK);
}
constexpr uint32_t A6XX_SP_CS_CTRL_REG0_BRANCHSTACK(uint32_t depth) {
    return field(depth, A6XX_SP_CS_CTRL_REG0_BRANCHSTACK__SHIFT, A6XX_SP_CS_CTRL_REG0_BRANCHSTACK__MASK);
}
constexpr uint32_t A6XX_SP_CS_CTRL_REG0_THREADSIZE(a6xx_threadsize v) {
    return field(v, A6XX_SP_CS_CTRL_REG0_THREADSIZE__SHIFT, A6XX_SP_CS_CTRL_REG0_THREADSIZE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_CS_CTRL_REG1 = 0xa9b1;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG1_SHARED_SIZE__MASK = 0x0000001f;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG1_SHARED_SIZE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG1_CONSTANTRAMMODE__MASK = 0x00000060;
inline constexpr uint32_t A6XX_SP_CS_CTRL_REG1_CONSTANTRAMMODE__SHIFT = 5;
constexpr uint32_t A6XX_SP_CS_CTRL_REG1_SHARED_SIZE(uint32_t n) {
    return field(n, A6XX_SP_CS_CTRL_REG1_SHARED_SIZE__SHIFT, A6XX_SP_CS_CTRL_REG1_SHARED_SIZE__MASK);
}
constexpr uint32_t A6XX_SP_CS_CTRL_REG1_CONSTANTRAMMODE(a6xx_const_ram_mode v) {
    return field(v, A6XX_SP_CS_CTRL_REG1_CONSTANTRAMMODE__SHIFT, A6XX_SP_CS_CTRL_REG1_CONSTANTRAMMODE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_CS_OBJ_FIRST_EXEC_OFFSET = 0xa9b3;
inline constexpr uint32_t REG_A6XX_SP_CS_OBJ_START = 0xa9b4;

inline constexpr uint32_t REG_A6XX_SP_CS_PVT_MEM_PARAM = 0xa9b6;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM__SCALE = 9;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__MASK = 0xff000000;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__SHIFT = 24;
constexpr uint32_t A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM(uint32_t bytes) {
    return field(bytes >> A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM__SCALE, A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM__SHIFT,
                 A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM__MASK);
}
constexpr uint32_t A6XX_SP_CS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD(uint32_t calls4) {
    return field(calls4, A6XX_SP_CS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__SHIFT, A6XX_SP_CS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_CS_PVT_MEM_ADDR = 0xa9b7;

inline constexpr uint32_t REG_A6XX_SP_CS_PVT_MEM_SIZE = 0xa9b9;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__MASK = 0x0003ffff;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SCALE = 12;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_SIZE_PERWAVEMEMLAYOUT = 0x80000000;
constexpr uint32_t A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(uint32_t bytes) {
    return field(bytes >> A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SCALE, A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SHIFT,
                 A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_CS_TEX_COUNT = 0xa9ba;
inline constexpr uint32_t REG_A6XX_SP_CS_CONFIG = 0xa9bb;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_BINDLESS_TEX = 0x00000001;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_BINDLESS_SAMP = 0x00000002;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_BINDLESS_IBO = 0x00000004;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_BINDLESS_UBO = 0x00000008;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_NTEX__MASK = 0x0001fe00;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_NTEX__SHIFT = 9;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_NSAMP__MASK = 0x003e0000;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_NSAMP__SHIFT = 17;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_NIBO__MASK = 0x1fc00000;
inline constexpr uint32_t A6XX_SP_CS_CONFIG_NIBO__SHIFT = 22;
constexpr uint32_t A6XX_SP_CS_CONFIG_NTEX(uint32_t n) { return field(n, A6XX_SP_CS_CONFIG_NTEX__SHIFT, A6XX_SP_CS_CONFIG_NTEX__MASK); }
constexpr uint32_t A6XX_SP_CS_CONFIG_NSAMP(uint32_t n) { return field(n, A6XX_SP_CS_CONFIG_NSAMP__SHIFT, A6XX_SP_CS_CONFIG_NSAMP__MASK); }
constexpr uint32_t A6XX_SP_CS_CONFIG_NIBO(uint32_t n) { return field(n, A6XX_SP_CS_CONFIG_NIBO__SHIFT, A6XX_SP_CS_CONFIG_NIBO__MASK); }

inline constexpr uint32_t REG_A6XX_SP_CS_INSTRLEN = 0xa9bc;

inline constexpr uint32_t REG_A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET = 0xa9bd;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET__MASK = 0x0007ffff;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SCALE = 11;
constexpr uint32_t A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET(uint32_t bytes) {
    return field(bytes >> A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SCALE, A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SHIFT,
                 A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_CS_CNTL_0 = 0xa9c2;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_WGIDCONSTID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_WGIDCONSTID__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_WGSIZECONSTID__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_WGSIZECONSTID__SHIFT = 8;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_WGOFFSETCONSTID__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_WGOFFSETCONSTID__SHIFT = 16;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_LOCALIDREGID__MASK = 0xff000000;
inline constexpr uint32_t A6XX_SP_CS_CNTL_0_LOCALIDREGID__SHIFT = 24;
constexpr uint32_t A6XX_SP_CS_CNTL_0_WGIDCONSTID(uint32_t regid) {
    return field(regid, A6XX_SP_CS_CNTL_0_WGIDCONSTID__SHIFT, A6XX_SP_CS_CNTL_0_WGIDCONSTID__MASK);
}
constexpr uint32_t A6XX_SP_CS_CNTL_0_WGSIZECONSTID(uint32_t regid) {
    return field(regid, A6XX_SP_CS_CNTL_0_WGSIZECONSTID__SHIFT, A6XX_SP_CS_CNTL_0_WGSIZECONSTID__MASK);
}
constexpr uint32_t A6XX_SP_CS_CNTL_0_WGOFFSETCONSTID(uint32_t regid) {
    return field(regid, A6XX_SP_CS_CNTL_0_WGOFFSETCONSTID__SHIFT, A6XX_SP_CS_CNTL_0_WGOFFSETCONSTID__MASK);
}
constexpr uint32_t A6XX_SP_CS_CNTL_0_LOCALIDREGID(uint32_t regid) {
    return field(regid, A6XX_SP_CS_CNTL_0_LOCALIDREGID__SHIFT, A6XX_SP_CS_CNTL_0_LOCALIDREGID__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_CS_CNTL_1 = 0xa9c3;
inline constexpr uint32_t A6XX_SP_CS_CNTL_1_LINEARLOCALIDREGID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_CS_CNTL_1_LINEARLOCALIDREGID__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_CS_CNTL_1_SINGLE_SP_CORE = 0x00000100;
inline constexpr uint32_t A6XX_SP_CS_CNTL_1_THREADSIZE__MASK = 0x00000200;
inline constexpr uint32_t A6XX_SP_CS_CNTL_1_THREADSIZE__SHIFT = 9;
inline constexpr uint32_t A6XX_SP_CS_CNTL_1_THREADSIZE_SCALAR = 0x00000400;
constexpr uint32_t A6XX_SP_CS_CNTL_1_LINEARLOCALIDREGID(uint32_t regid) {
    return field(regid, A6XX_SP_CS_CNTL_1_LINEARLOCALIDREGID__SHIFT, A6XX_SP_CS_CNTL_1_LINEARLOCALIDREGID__MASK);
}
constexpr uint32_t A6XX_SP_CS_CNTL_1_THREADSIZE(a6xx_threadsize v) {
    return field(v, A6XX_SP_CS_CNTL_1_THREADSIZE__SHIFT, A6XX_SP_CS_CNTL_1_THREADSIZE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_CS_TEX_SAMP = 0xa9e2;
inline constexpr uint32_t REG_A6XX_SP_CS_TEX_CONST = 0xa9e6;
inline constexpr uint32_t REG_A6XX_SP_CS_IBO = 0xa9f2;
inline constexpr uint32_t REG_A6XX_SP_CS_IBO_COUNT = 0xaa00;

inline constexpr uint32_t REG_A6XX_HLSQ_FS_CNTL_0 = 0xb980;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_0_THREADSIZE__MASK = 0x00000001;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_0_THREADSIZE__SHIFT = 0;
constexpr uint32_t A6XX_HLSQ_FS_CNTL_0_THREADSIZE(a6xx_threadsize v) {
    return field(v, A6XX_HLSQ_FS_CNTL_0_THREADSIZE__SHIFT, A6XX_HLSQ_FS_CNTL_0_THREADSIZE__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_CS_CNTL = 0xb987;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_CONSTLEN__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_CONSTLEN__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_CONSTLEN__SCALE = 2;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_READ_IMM_SHARED_CONSTS = 0x00000200;
constexpr uint32_t A6XX_HLSQ_CS_CNTL_CONSTLEN(uint32_t vec4s) {
    return field(vec4s >> A6XX_HLSQ_CS_CNTL_CONSTLEN__SCALE, A6XX_HLSQ_CS_CNTL_CONSTLEN__SHIFT, A6XX_HLSQ_CS_CNTL_CONSTLEN__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_CS_NDRANGE_0 = 0xb990;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_KERNELDIM__MASK = 0x00000003;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_KERNELDIM__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEX__MASK = 0x00000ffc;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEX__SHIFT = 2;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEY__MASK = 0x003ff000;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEY__SHIFT = 12;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEZ__MASK = 0xffc00000;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEZ__SHIFT = 22;
constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_KERNELDIM(uint32_t dim) {
    return field(dim, A6XX_HLSQ_CS_NDRANGE_0_KERNELDIM__SHIFT, A6XX_HLSQ_CS_NDRANGE_0_KERNELDIM__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEX(uint32_t minusOne) {
    return field(minusOne, A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEX__SHIFT, A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEX__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEY(uint32_t minusOne) {
    return field(minusOne, A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEY__SHIFT, A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEY__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEZ(uint32_t minusOne) {
    return field(minusOne, A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEZ__SHIFT, A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEZ__MASK);
}
inline constexpr uint32_t REG_A6XX_HLSQ_CS_NDRANGE_1 = 0xb991;
inline constexpr uint32_t REG_A6XX_HLSQ_CS_NDRANGE_2 = 0xb992;
inline constexpr uint32_t REG_A6XX_HLSQ_CS_NDRANGE_3 = 0xb993;
inline constexpr uint32_t REG_A6XX_HLSQ_CS_NDRANGE_4 = 0xb994;
inline constexpr uint32_t REG_A6XX_HLSQ_CS_NDRANGE_5 = 0xb995;
inline constexpr uint32_t REG_A6XX_HLSQ_CS_NDRANGE_6 = 0xb996;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_1_GLOBALSIZE_X__MASK = 0xffffffff;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_2_GLOBALOFF_X__MASK = 0xffffffff;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_3_GLOBALSIZE_Y__MASK = 0xffffffff;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_4_GLOBALOFF_Y__MASK = 0xffffffff;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_5_GLOBALSIZE_Z__MASK = 0xffffffff;
inline constexpr uint32_t A6XX_HLSQ_CS_NDRANGE_6_GLOBALOFF_Z__MASK = 0xffffffff;

inline constexpr uint32_t REG_A6XX_HLSQ_CS_CNTL_0 = 0xb997;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGIDCONSTID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGIDCONSTID__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGSIZECONSTID__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGSIZECONSTID__SHIFT = 8;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGOFFSETCONSTID__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGOFFSETCONSTID__SHIFT = 16;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_LOCALIDREGID__MASK = 0xff000000;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_LOCALIDREGID__SHIFT = 24;
constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGIDCONSTID(uint32_t regid) {
    return field(regid, A6XX_HLSQ_CS_CNTL_0_WGIDCONSTID__SHIFT, A6XX_HLSQ_CS_CNTL_0_WGIDCONSTID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGSIZECONSTID(uint32_t regid) {
    return field(regid, A6XX_HLSQ_CS_CNTL_0_WGSIZECONSTID__SHIFT, A6XX_HLSQ_CS_CNTL_0_WGSIZECONSTID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_WGOFFSETCONSTID(uint32_t regid) {
    return field(regid, A6XX_HLSQ_CS_CNTL_0_WGOFFSETCONSTID__SHIFT, A6XX_HLSQ_CS_CNTL_0_WGOFFSETCONSTID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_CNTL_0_LOCALIDREGID(uint32_t regid) {
    return field(regid, A6XX_HLSQ_CS_CNTL_0_LOCALIDREGID__SHIFT, A6XX_HLSQ_CS_CNTL_0_LOCALIDREGID__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_CS_CNTL_1 = 0xb998;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_LINEARLOCALIDREGID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_LINEARLOCALIDREGID__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_SINGLE_SP_CORE = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_THREADSIZE__MASK = 0x00000200;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_THREADSIZE__SHIFT = 9;
inline constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_THREADSIZE_SCALAR = 0x00000400;
constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_LINEARLOCALIDREGID(uint32_t regid) {
    return field(regid, A6XX_HLSQ_CS_CNTL_1_LINEARLOCALIDREGID__SHIFT, A6XX_HLSQ_CS_CNTL_1_LINEARLOCALIDREGID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_CNTL_1_THREADSIZE(a6xx_threadsize v) {
    return field(v, A6XX_HLSQ_CS_CNTL_1_THREADSIZE__SHIFT, A6XX_HLSQ_CS_CNTL_1_THREADSIZE__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_CS_KERNEL_GROUP_X = 0xb999;
inline constexpr uint32_t REG_A6XX_HLSQ_CS_KERNEL_GROUP_Y = 0xb99a;
inline constexpr uint32_t REG_A6XX_HLSQ_CS_KERNEL_GROUP_Z = 0xb99b;

inline constexpr uint32_t REG_A6XX_HLSQ_CS_CTRL_REG1 = 0xb9d0;
inline constexpr uint32_t A6XX_HLSQ_CS_CTRL_REG1_SHARED_SIZE__MASK = 0x0000001f;
inline constexpr uint32_t A6XX_HLSQ_CS_CTRL_REG1_SHARED_SIZE__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CS_CTRL_REG1_CONSTANTRAMMODE__MASK = 0x00000060;
inline constexpr uint32_t A6XX_HLSQ_CS_CTRL_REG1_CONSTANTRAMMODE__SHIFT = 5;
constexpr uint32_t A6XX_HLSQ_CS_CTRL_REG1_SHARED_SIZE(uint32_t n) {
    return field(n, A6XX_HLSQ_CS_CTRL_REG1_SHARED_SIZE__SHIFT, A6XX_HLSQ_CS_CTRL_REG1_SHARED_SIZE__MASK);
}
constexpr uint32_t A6XX_HLSQ_CS_CTRL_REG1_CONSTANTRAMMODE(a6xx_const_ram_mode v) {
    return field(v, A6XX_HLSQ_CS_CTRL_REG1_CONSTANTRAMMODE__SHIFT, A6XX_HLSQ_CS_CTRL_REG1_CONSTANTRAMMODE__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_INVALIDATE_CMD = 0xbb08;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_VS_STATE = 0x00000001;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_HS_STATE = 0x00000002;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_DS_STATE = 0x00000004;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_GS_STATE = 0x00000008;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_FS_STATE = 0x00000010;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_CS_STATE = 0x00000020;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_CS_IBO = 0x00000040;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_GFX_IBO = 0x00000080;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_CS_SHARED_CONST = 0x00080000;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_GFX_SHARED_CONST = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_CS_BINDLESS__MASK = 0x00003e00;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_CS_BINDLESS__SHIFT = 9;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_GFX_BINDLESS__MASK = 0x0007c000;
inline constexpr uint32_t A6XX_HLSQ_INVALIDATE_CMD_GFX_BINDLESS__SHIFT = 14;

inline constexpr uint32_t CP_LOAD_STATE6_0_DST_OFF__MASK = 0x00003fff;
inline constexpr uint32_t CP_LOAD_STATE6_0_DST_OFF__SHIFT = 0;
inline constexpr uint32_t CP_LOAD_STATE6_0_STATE_TYPE__MASK = 0x0000c000;
inline constexpr uint32_t CP_LOAD_STATE6_0_STATE_TYPE__SHIFT = 14;
inline constexpr uint32_t CP_LOAD_STATE6_0_STATE_SRC__MASK = 0x00030000;
inline constexpr uint32_t CP_LOAD_STATE6_0_STATE_SRC__SHIFT = 16;
inline constexpr uint32_t CP_LOAD_STATE6_0_STATE_BLOCK__MASK = 0x003c0000;
inline constexpr uint32_t CP_LOAD_STATE6_0_STATE_BLOCK__SHIFT = 18;
inline constexpr uint32_t CP_LOAD_STATE6_0_NUM_UNIT__MASK = 0xffc00000;
inline constexpr uint32_t CP_LOAD_STATE6_0_NUM_UNIT__SHIFT = 22;
constexpr uint32_t CP_LOAD_STATE6_0_DST_OFF(uint32_t v) { return field(v, CP_LOAD_STATE6_0_DST_OFF__SHIFT, CP_LOAD_STATE6_0_DST_OFF__MASK); }
constexpr uint32_t CP_LOAD_STATE6_0_STATE_TYPE(a6xx_state_type v) {
    return field(v, CP_LOAD_STATE6_0_STATE_TYPE__SHIFT, CP_LOAD_STATE6_0_STATE_TYPE__MASK);
}
constexpr uint32_t CP_LOAD_STATE6_0_STATE_SRC(a6xx_state_src v) {
    return field(v, CP_LOAD_STATE6_0_STATE_SRC__SHIFT, CP_LOAD_STATE6_0_STATE_SRC__MASK);
}
constexpr uint32_t CP_LOAD_STATE6_0_STATE_BLOCK(a6xx_state_block v) {
    return field(v, CP_LOAD_STATE6_0_STATE_BLOCK__SHIFT, CP_LOAD_STATE6_0_STATE_BLOCK__MASK);
}
constexpr uint32_t CP_LOAD_STATE6_0_NUM_UNIT(uint32_t v) { return field(v, CP_LOAD_STATE6_0_NUM_UNIT__SHIFT, CP_LOAD_STATE6_0_NUM_UNIT__MASK); }
inline constexpr uint32_t CP_LOAD_STATE6_1_EXT_SRC_ADDR__MASK = 0xfffffffc;
inline constexpr uint32_t CP_LOAD_STATE6_1_EXT_SRC_ADDR__SHIFT = 2;
inline constexpr uint32_t CP_LOAD_STATE6_1_EXT_SRC_ADDR__SCALE = 2;
inline constexpr uint32_t CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI__MASK = 0xffffffff;
constexpr uint32_t CP_LOAD_STATE6_1_EXT_SRC_ADDR(uint32_t lo) {
    return field(lo >> CP_LOAD_STATE6_1_EXT_SRC_ADDR__SCALE, CP_LOAD_STATE6_1_EXT_SRC_ADDR__SHIFT, CP_LOAD_STATE6_1_EXT_SRC_ADDR__MASK);
}
constexpr uint32_t CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(uint32_t hi) { return hi; }

inline constexpr uint32_t CP_EXEC_CS_1_NGROUPS_X__MASK = 0xffffffff;
inline constexpr uint32_t CP_EXEC_CS_2_NGROUPS_Y__MASK = 0xffffffff;
inline constexpr uint32_t CP_EXEC_CS_3_NGROUPS_Z__MASK = 0xffffffff;

inline constexpr uint32_t CP_EVENT_WRITE_0_EVENT__MASK = 0x000000ff;
inline constexpr uint32_t CP_EVENT_WRITE_0_EVENT__SHIFT = 0;
inline constexpr uint32_t CP_EVENT_WRITE_0_TIMESTAMP = 0x40000000;
inline constexpr uint32_t CP_EVENT_WRITE_0_IRQ = 0x80000000;
inline constexpr uint32_t CP_EVENT_WRITE_1_ADDR_0_LO__MASK = 0xffffffff;
inline constexpr uint32_t CP_EVENT_WRITE_2_ADDR_0_HI__MASK = 0xffffffff;
constexpr uint32_t CP_EVENT_WRITE_0_EVENT(vgt_event_type v) { return field(v, CP_EVENT_WRITE_0_EVENT__SHIFT, CP_EVENT_WRITE_0_EVENT__MASK); }

inline constexpr uint32_t A6XX_CP_SET_MARKER_0_MODE__MASK = 0x0000000f;
inline constexpr uint32_t A6XX_CP_SET_MARKER_0_MODE__SHIFT = 0;
inline constexpr uint32_t A6XX_CP_SET_MARKER_0_USES_GMEM = 0x00000010;
inline constexpr uint32_t A6XX_CP_SET_MARKER_0_MARKER_MODE__MASK = 0x00000100;
inline constexpr uint32_t A6XX_CP_SET_MARKER_0_MARKER_MODE__SHIFT = 8;
constexpr uint32_t A6XX_CP_SET_MARKER_0_MODE(a6xx_marker v) { return field(v, A6XX_CP_SET_MARKER_0_MODE__SHIFT, A6XX_CP_SET_MARKER_0_MODE__MASK); }

inline constexpr uint32_t CP_WAIT_REG_MEM_0_FUNCTION__MASK = 0x00000007;
inline constexpr uint32_t CP_WAIT_REG_MEM_0_FUNCTION__SHIFT = 0;
inline constexpr uint32_t CP_WAIT_REG_MEM_0_SIGNED_COMPARE = 0x00000008;
inline constexpr uint32_t CP_WAIT_REG_MEM_0_POLL__MASK = 0x00000030;
inline constexpr uint32_t CP_WAIT_REG_MEM_0_POLL__SHIFT = 4;
inline constexpr uint32_t CP_WAIT_REG_MEM_0_WRITE_MEMORY = 0x00000100;
inline constexpr uint32_t CP_WAIT_REG_MEM_1_POLL_ADDR_LO__MASK = 0xffffffff;
inline constexpr uint32_t CP_WAIT_REG_MEM_2_POLL_ADDR_HI__MASK = 0xffffffff;
inline constexpr uint32_t CP_WAIT_REG_MEM_3_REF__MASK = 0xffffffff;
inline constexpr uint32_t CP_WAIT_REG_MEM_4_MASK__MASK = 0xffffffff;
inline constexpr uint32_t CP_WAIT_REG_MEM_5_DELAY_LOOP_CYCLES__MASK = 0xffffffff;
constexpr uint32_t CP_WAIT_REG_MEM_0_FUNCTION(cp_cond_function v) {
    return field(v, CP_WAIT_REG_MEM_0_FUNCTION__SHIFT, CP_WAIT_REG_MEM_0_FUNCTION__MASK);
}
constexpr uint32_t CP_WAIT_REG_MEM_0_POLL(poll_memory_type v) { return field(v, CP_WAIT_REG_MEM_0_POLL__SHIFT, CP_WAIT_REG_MEM_0_POLL__MASK); }

inline constexpr uint32_t CP_WAIT_MEM_GTE_0_RESERVED__MASK = 0xffffffff;
inline constexpr uint32_t CP_WAIT_MEM_GTE_1_POLL_ADDR_LO__MASK = 0xffffffff;
inline constexpr uint32_t CP_WAIT_MEM_GTE_2_POLL_ADDR_HI__MASK = 0xffffffff;
inline constexpr uint32_t CP_WAIT_MEM_GTE_3_REF__MASK = 0xffffffff;

inline constexpr uint32_t CP_REG_TO_MEM_0_REG__MASK = 0x0003ffff;
inline constexpr uint32_t CP_REG_TO_MEM_0_REG__SHIFT = 0;
inline constexpr uint32_t CP_REG_TO_MEM_0_CNT__MASK = 0x3ffc0000;
inline constexpr uint32_t CP_REG_TO_MEM_0_CNT__SHIFT = 18;
inline constexpr uint32_t CP_REG_TO_MEM_0_64B = 0x40000000;
inline constexpr uint32_t CP_REG_TO_MEM_0_ACCUMULATE = 0x80000000;
inline constexpr uint32_t CP_REG_TO_MEM_1_DEST__MASK = 0xffffffff;
inline constexpr uint32_t CP_REG_TO_MEM_2_DEST_HI__MASK = 0xffffffff;
constexpr uint32_t CP_REG_TO_MEM_0_REG(uint32_t reg) { return field(reg, CP_REG_TO_MEM_0_REG__SHIFT, CP_REG_TO_MEM_0_REG__MASK); }
constexpr uint32_t CP_REG_TO_MEM_0_CNT(uint32_t n) { return field(n, CP_REG_TO_MEM_0_CNT__SHIFT, CP_REG_TO_MEM_0_CNT__MASK); }

inline constexpr uint32_t REG_A6XX_TEX_CONST_0 = 0x0;
inline constexpr uint32_t REG_A6XX_TEX_CONST_1 = 0x1;
inline constexpr uint32_t REG_A6XX_TEX_CONST_2 = 0x2;
inline constexpr uint32_t REG_A6XX_TEX_CONST_3 = 0x3;
inline constexpr uint32_t REG_A6XX_TEX_CONST_4 = 0x4;
inline constexpr uint32_t REG_A6XX_TEX_CONST_5 = 0x5;
inline constexpr uint32_t REG_A6XX_TEX_CONST_6 = 0x6;
inline constexpr uint32_t REG_A6XX_TEX_CONST_15 = 0xf;
inline constexpr uint32_t kTexConstDwords = 16;

inline constexpr uint32_t A6XX_TEX_CONST_0_TILE_MODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_TEX_CONST_0_TILE_MODE__SHIFT = 0;
inline constexpr uint32_t A6XX_TEX_CONST_0_SRGB = 0x00000004;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_X__MASK = 0x00000070;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_X__SHIFT = 4;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_Y__MASK = 0x00000380;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_Y__SHIFT = 7;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_Z__MASK = 0x00001c00;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_Z__SHIFT = 10;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_W__MASK = 0x0000e000;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_W__SHIFT = 13;
inline constexpr uint32_t A6XX_TEX_CONST_0_MIPLVLS__MASK = 0x000f0000;
inline constexpr uint32_t A6XX_TEX_CONST_0_MIPLVLS__SHIFT = 16;
inline constexpr uint32_t A6XX_TEX_CONST_0_CHROMA_MIDPOINT_X = 0x00010000;
inline constexpr uint32_t A6XX_TEX_CONST_0_CHROMA_MIDPOINT_Y = 0x00040000;
inline constexpr uint32_t A6XX_TEX_CONST_0_SAMPLES__MASK = 0x00300000;
inline constexpr uint32_t A6XX_TEX_CONST_0_SAMPLES__SHIFT = 20;
inline constexpr uint32_t A6XX_TEX_CONST_0_FMT__MASK = 0x3fc00000;
inline constexpr uint32_t A6XX_TEX_CONST_0_FMT__SHIFT = 22;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWAP__MASK = 0xc0000000;
inline constexpr uint32_t A6XX_TEX_CONST_0_SWAP__SHIFT = 30;
constexpr uint32_t A6XX_TEX_CONST_0_TILE_MODE(a6xx_tile_mode v) { return field(v, A6XX_TEX_CONST_0_TILE_MODE__SHIFT, A6XX_TEX_CONST_0_TILE_MODE__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_X(a6xx_tex_swiz v) { return field(v, A6XX_TEX_CONST_0_SWIZ_X__SHIFT, A6XX_TEX_CONST_0_SWIZ_X__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_Y(a6xx_tex_swiz v) { return field(v, A6XX_TEX_CONST_0_SWIZ_Y__SHIFT, A6XX_TEX_CONST_0_SWIZ_Y__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_Z(a6xx_tex_swiz v) { return field(v, A6XX_TEX_CONST_0_SWIZ_Z__SHIFT, A6XX_TEX_CONST_0_SWIZ_Z__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_SWIZ_W(a6xx_tex_swiz v) { return field(v, A6XX_TEX_CONST_0_SWIZ_W__SHIFT, A6XX_TEX_CONST_0_SWIZ_W__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_MIPLVLS(uint32_t v) { return field(v, A6XX_TEX_CONST_0_MIPLVLS__SHIFT, A6XX_TEX_CONST_0_MIPLVLS__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_SAMPLES(a3xx_msaa_samples v) { return field(v, A6XX_TEX_CONST_0_SAMPLES__SHIFT, A6XX_TEX_CONST_0_SAMPLES__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_FMT(a6xx_format v) { return field(v, A6XX_TEX_CONST_0_FMT__SHIFT, A6XX_TEX_CONST_0_FMT__MASK); }
constexpr uint32_t A6XX_TEX_CONST_0_SWAP(a3xx_color_swap v) { return field(v, A6XX_TEX_CONST_0_SWAP__SHIFT, A6XX_TEX_CONST_0_SWAP__MASK); }

inline constexpr uint32_t A6XX_TEX_CONST_1_WIDTH__MASK = 0x00007fff;
inline constexpr uint32_t A6XX_TEX_CONST_1_WIDTH__SHIFT = 0;
inline constexpr uint32_t A6XX_TEX_CONST_1_HEIGHT__MASK = 0x3fff8000;
inline constexpr uint32_t A6XX_TEX_CONST_1_HEIGHT__SHIFT = 15;
constexpr uint32_t A6XX_TEX_CONST_1_WIDTH(uint32_t v) { return field(v, A6XX_TEX_CONST_1_WIDTH__SHIFT, A6XX_TEX_CONST_1_WIDTH__MASK); }
constexpr uint32_t A6XX_TEX_CONST_1_HEIGHT(uint32_t v) { return field(v, A6XX_TEX_CONST_1_HEIGHT__SHIFT, A6XX_TEX_CONST_1_HEIGHT__MASK); }

inline constexpr uint32_t A6XX_TEX_CONST_2_PITCHALIGN__MASK = 0x0000000f;
inline constexpr uint32_t A6XX_TEX_CONST_2_PITCHALIGN__SHIFT = 0;
inline constexpr uint32_t A6XX_TEX_CONST_2_STRUCTSIZETEXELS__MASK = 0x0000fff0;
inline constexpr uint32_t A6XX_TEX_CONST_2_STRUCTSIZETEXELS__SHIFT = 4;
inline constexpr uint32_t A6XX_TEX_CONST_2_STARTOFFSETTEXELS__MASK = 0x003f0000;
inline constexpr uint32_t A6XX_TEX_CONST_2_STARTOFFSETTEXELS__SHIFT = 16;
inline constexpr uint32_t A6XX_TEX_CONST_2_PITCH__MASK = 0x1fffff80;
inline constexpr uint32_t A6XX_TEX_CONST_2_PITCH__SHIFT = 7;
inline constexpr uint32_t A6XX_TEX_CONST_2_TYPE__MASK = 0xe0000000;
inline constexpr uint32_t A6XX_TEX_CONST_2_TYPE__SHIFT = 29;
constexpr uint32_t A6XX_TEX_CONST_2_PITCHALIGN(uint32_t log2Of64s) {
    return field(log2Of64s, A6XX_TEX_CONST_2_PITCHALIGN__SHIFT, A6XX_TEX_CONST_2_PITCHALIGN__MASK);
}
constexpr uint32_t A6XX_TEX_CONST_2_STRUCTSIZETEXELS(uint32_t v) {
    return field(v, A6XX_TEX_CONST_2_STRUCTSIZETEXELS__SHIFT, A6XX_TEX_CONST_2_STRUCTSIZETEXELS__MASK);
}
constexpr uint32_t A6XX_TEX_CONST_2_STARTOFFSETTEXELS(uint32_t v) {
    return field(v, A6XX_TEX_CONST_2_STARTOFFSETTEXELS__SHIFT, A6XX_TEX_CONST_2_STARTOFFSETTEXELS__MASK);
}
constexpr uint32_t A6XX_TEX_CONST_2_PITCH(uint32_t bytes) { return field(bytes, A6XX_TEX_CONST_2_PITCH__SHIFT, A6XX_TEX_CONST_2_PITCH__MASK); }
constexpr uint32_t A6XX_TEX_CONST_2_TYPE(a6xx_tex_type v) { return field(v, A6XX_TEX_CONST_2_TYPE__SHIFT, A6XX_TEX_CONST_2_TYPE__MASK); }

inline constexpr uint32_t A6XX_TEX_CONST_3_ARRAY_PITCH__MASK = 0x007fffff;
inline constexpr uint32_t A6XX_TEX_CONST_3_ARRAY_PITCH__SHIFT = 0;
inline constexpr uint32_t A6XX_TEX_CONST_3_ARRAY_PITCH__SCALE = 12;
inline constexpr uint32_t A6XX_TEX_CONST_3_MIN_LAYERSZ__MASK = 0x07800000;
inline constexpr uint32_t A6XX_TEX_CONST_3_MIN_LAYERSZ__SHIFT = 23;
inline constexpr uint32_t A6XX_TEX_CONST_3_MIN_LAYERSZ__SCALE = 12;
inline constexpr uint32_t A6XX_TEX_CONST_3_TILE_ALL = 0x08000000;
inline constexpr uint32_t A6XX_TEX_CONST_3_FLAG = 0x10000000;
constexpr uint32_t A6XX_TEX_CONST_9_FLAG_BUFFER_ARRAY_PITCH(uint32_t v) { return (v >> 4) & 0x0001ffffu; }
constexpr uint32_t A6XX_TEX_CONST_10_FLAG_BUFFER_PITCH(uint32_t v) { return (v >> 6) & 0x7fu; }
constexpr uint32_t A6XX_TEX_CONST_10_FLAG_BUFFER_LOGW(uint32_t v) { return (v << 8) & 0xf00u; }
constexpr uint32_t A6XX_TEX_CONST_10_FLAG_BUFFER_LOGH(uint32_t v) { return (v << 12) & 0xf000u; }
constexpr uint32_t A6XX_TEX_CONST_3_MIN_LAYERSZ(uint32_t bytes) {
    return field(bytes >> A6XX_TEX_CONST_3_MIN_LAYERSZ__SCALE, A6XX_TEX_CONST_3_MIN_LAYERSZ__SHIFT, A6XX_TEX_CONST_3_MIN_LAYERSZ__MASK);
}
constexpr uint32_t A6XX_TEX_CONST_3_ARRAY_PITCH(uint32_t bytes) {
    return field(bytes >> A6XX_TEX_CONST_3_ARRAY_PITCH__SCALE, A6XX_TEX_CONST_3_ARRAY_PITCH__SHIFT, A6XX_TEX_CONST_3_ARRAY_PITCH__MASK);
}

inline constexpr uint32_t A6XX_TEX_CONST_4_BASE_LO__MASK = 0xffffffe0;
inline constexpr uint32_t A6XX_TEX_CONST_4_BASE_LO__SHIFT = 5;
inline constexpr uint32_t A6XX_TEX_CONST_4_BASE_LO__SCALE = 5;
inline constexpr uint32_t A6XX_TEX_CONST_5_BASE_HI__MASK = 0x0001ffff;
inline constexpr uint32_t A6XX_TEX_CONST_5_BASE_HI__SHIFT = 0;
inline constexpr uint32_t A6XX_TEX_CONST_5_DEPTH__MASK = 0x3ffe0000;
inline constexpr uint32_t A6XX_TEX_CONST_5_DEPTH__SHIFT = 17;
constexpr uint32_t A6XX_TEX_CONST_4_BASE_LO(uint32_t lo) {
    return field(lo >> A6XX_TEX_CONST_4_BASE_LO__SCALE, A6XX_TEX_CONST_4_BASE_LO__SHIFT, A6XX_TEX_CONST_4_BASE_LO__MASK);
}
constexpr uint32_t A6XX_TEX_CONST_5_BASE_HI(uint32_t hi) { return field(hi, A6XX_TEX_CONST_5_BASE_HI__SHIFT, A6XX_TEX_CONST_5_BASE_HI__MASK); }
constexpr uint32_t A6XX_TEX_CONST_5_DEPTH(uint32_t v) { return field(v, A6XX_TEX_CONST_5_DEPTH__SHIFT, A6XX_TEX_CONST_5_DEPTH__MASK); }

inline constexpr uint32_t A6XX_TEX_CONST_6_MIN_LOD_CLAMP__MASK = 0x00000fff;
inline constexpr uint32_t A6XX_TEX_CONST_6_MIN_LOD_CLAMP__SHIFT = 0;
constexpr uint32_t A6XX_TEX_CONST_6_MIN_LOD_CLAMP(uint32_t fixed88) {
    return field(fixed88, A6XX_TEX_CONST_6_MIN_LOD_CLAMP__SHIFT, A6XX_TEX_CONST_6_MIN_LOD_CLAMP__MASK);
}

inline constexpr uint32_t A6XX_TEX_CONST_6_PLANE_PITCH__MASK = 0xffffff00;
inline constexpr uint32_t A6XX_TEX_CONST_6_PLANE_PITCH__SHIFT = 8;
constexpr uint32_t A6XX_TEX_CONST_6_PLANE_PITCH(uint32_t bytes) {
    return field(bytes, A6XX_TEX_CONST_6_PLANE_PITCH__SHIFT, A6XX_TEX_CONST_6_PLANE_PITCH__MASK);
}

struct TexConst {
    uint32_t dword[kTexConstDwords] = {};
};

constexpr TexConst bufferIbo(uint64_t iova, uint32_t elements, a6xx_format format = FMT6_32_UINT, uint32_t elementBytes = 4) {
    TexConst d{};
    uint64_t base = iova & ~uint64_t(0x3f);
    uint32_t startTexels = uint32_t(iova & 0x3f) / elementBytes;
    d.dword[0] = A6XX_TEX_CONST_0_TILE_MODE(TILE6_LINEAR) | A6XX_TEX_CONST_0_FMT(format);
    d.dword[1] = A6XX_TEX_CONST_1_WIDTH(elements & 0x7fff) | A6XX_TEX_CONST_1_HEIGHT(elements >> 15);
    d.dword[2] = A6XX_TEX_CONST_2_STRUCTSIZETEXELS(1) | A6XX_TEX_CONST_2_STARTOFFSETTEXELS(startTexels) |
                 A6XX_TEX_CONST_2_TYPE(A6XX_TEX_BUFFER);
    d.dword[4] = A6XX_TEX_CONST_4_BASE_LO(uint32_t(base));
    d.dword[5] = A6XX_TEX_CONST_5_BASE_HI(uint32_t(base >> 32));
    return d;
}

constexpr uint64_t layerBytes2d(uint32_t height, uint64_t pitchBytes) {
    uint64_t rows = (uint64_t(height) + 3) & ~uint64_t(3);
    return (rows * pitchBytes + 4095) & ~uint64_t(4095);
}

constexpr uint32_t texSwizzle(bool hasAlpha) {
    return A6XX_TEX_CONST_0_SWIZ_X(A6XX_TEX_X) | A6XX_TEX_CONST_0_SWIZ_Y(A6XX_TEX_Y) | A6XX_TEX_CONST_0_SWIZ_Z(A6XX_TEX_Z) |
           A6XX_TEX_CONST_0_SWIZ_W(hasAlpha ? A6XX_TEX_W : A6XX_TEX_ONE);
}

constexpr TexConst texture2d(uint64_t iova, uint32_t width, uint32_t height, uint32_t pitchBytes, uint32_t pitchalignLog2Cpp,
                             a6xx_format fmt, a3xx_color_swap swap, bool hasAlpha, bool srgb, uint32_t levels = 1, uint64_t layerBytes = 0) {
    TexConst d{};
    d.dword[0] = A6XX_TEX_CONST_0_TILE_MODE(TILE6_LINEAR) | (srgb ? A6XX_TEX_CONST_0_SRGB : 0u) | A6XX_TEX_CONST_0_FMT(fmt) |
                 A6XX_TEX_CONST_0_SAMPLES(MSAA_ONE) | A6XX_TEX_CONST_0_SWAP(swap) | texSwizzle(hasAlpha) | A6XX_TEX_CONST_0_MIPLVLS(levels - 1);
    d.dword[1] = A6XX_TEX_CONST_1_WIDTH(width) | A6XX_TEX_CONST_1_HEIGHT(height);
    d.dword[2] = A6XX_TEX_CONST_2_PITCHALIGN(pitchalignLog2Cpp) | A6XX_TEX_CONST_2_PITCH(pitchBytes) | A6XX_TEX_CONST_2_TYPE(A6XX_TEX_2D);
    d.dword[3] = A6XX_TEX_CONST_3_ARRAY_PITCH(uint32_t(layerBytes != 0 ? layerBytes : layerBytes2d(height, pitchBytes)));
    d.dword[4] = uint32_t(iova);
    d.dword[5] = A6XX_TEX_CONST_5_BASE_HI(uint32_t(iova >> 32)) | A6XX_TEX_CONST_5_DEPTH(1);
    d.dword[6] = A6XX_TEX_CONST_6_MIN_LOD_CLAMP(0);
    return d;
}

constexpr TexConst image2d(uint64_t iova, uint32_t width, uint32_t height, uint32_t pitchBytes, a6xx_format fmt, a3xx_color_swap swap,
                           bool hasAlpha, bool srgb) {
    TexConst d{};
    d.dword[0] = A6XX_TEX_CONST_0_FMT(fmt) | (srgb ? A6XX_TEX_CONST_0_SRGB : 0u) | texSwizzle(hasAlpha) |
                 A6XX_TEX_CONST_0_TILE_MODE(TILE6_LINEAR) | A6XX_TEX_CONST_0_SWAP(swap);
    d.dword[1] = A6XX_TEX_CONST_1_WIDTH(width) | A6XX_TEX_CONST_1_HEIGHT(height);
    d.dword[2] = A6XX_TEX_CONST_2_PITCH(pitchBytes) | A6XX_TEX_CONST_2_TYPE(A6XX_TEX_2D);
    d.dword[3] = A6XX_TEX_CONST_3_ARRAY_PITCH(uint32_t(layerBytes2d(height, pitchBytes)));
    d.dword[4] = uint32_t(iova);
    d.dword[5] = A6XX_TEX_CONST_5_BASE_HI(uint32_t(iova >> 32)) | A6XX_TEX_CONST_5_DEPTH(1);
    return d;
}

inline constexpr uint32_t REG_A6XX_TEX_SAMP_0 = 0x0;
inline constexpr uint32_t A6XX_TEX_SAMP_0_MIPFILTER_LINEAR_NEAR = 0x00000001;
inline constexpr uint32_t A6XX_TEX_SAMP_0_XY_MAG__MASK = 0x00000006;
inline constexpr uint32_t A6XX_TEX_SAMP_0_XY_MAG__SHIFT = 1;
inline constexpr uint32_t A6XX_TEX_SAMP_0_XY_MIN__MASK = 0x00000018;
inline constexpr uint32_t A6XX_TEX_SAMP_0_XY_MIN__SHIFT = 3;
inline constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_S__MASK = 0x000000e0;
inline constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_S__SHIFT = 5;
inline constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_T__MASK = 0x00000700;
inline constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_T__SHIFT = 8;
inline constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_R__MASK = 0x00003800;
inline constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_R__SHIFT = 11;
inline constexpr uint32_t A6XX_TEX_SAMP_0_ANISO__MASK = 0x0001c000;
inline constexpr uint32_t A6XX_TEX_SAMP_0_ANISO__SHIFT = 14;
inline constexpr uint32_t A6XX_TEX_SAMP_0_LOD_BIAS__MASK = 0xfff80000;
inline constexpr uint32_t A6XX_TEX_SAMP_0_LOD_BIAS__SHIFT = 19;
inline constexpr uint32_t REG_A6XX_TEX_SAMP_1 = 0x1;
inline constexpr uint32_t A6XX_TEX_SAMP_1_CLAMPENABLE = 0x00000001;
inline constexpr uint32_t A6XX_TEX_SAMP_1_COMPARE_FUNC__MASK = 0x0000000e;
inline constexpr uint32_t A6XX_TEX_SAMP_1_COMPARE_FUNC__SHIFT = 1;
inline constexpr uint32_t A6XX_TEX_SAMP_1_CUBEMAPSEAMLESSFILTOFF = 0x00000010;
inline constexpr uint32_t A6XX_TEX_SAMP_1_UNNORM_COORDS = 0x00000020;
inline constexpr uint32_t A6XX_TEX_SAMP_1_MIPFILTER_LINEAR_FAR = 0x00000040;
inline constexpr uint32_t A6XX_TEX_SAMP_1_MAX_LOD__MASK = 0x000fff00;
inline constexpr uint32_t A6XX_TEX_SAMP_1_MAX_LOD__SHIFT = 8;
inline constexpr uint32_t A6XX_TEX_SAMP_1_MIN_LOD__MASK = 0xfff00000;
inline constexpr uint32_t A6XX_TEX_SAMP_1_MIN_LOD__SHIFT = 20;
inline constexpr uint32_t REG_A6XX_TEX_SAMP_2 = 0x2;
inline constexpr uint32_t A6XX_TEX_SAMP_2_REDUCTION_MODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_TEX_SAMP_2_REDUCTION_MODE__SHIFT = 0;
inline constexpr uint32_t A6XX_TEX_SAMP_2_CHROMA_LINEAR = 0x00000020;
inline constexpr uint32_t A6XX_TEX_SAMP_2_BCOLOR__MASK = 0xffffff80;
inline constexpr uint32_t A6XX_TEX_SAMP_2_BCOLOR__SHIFT = 7;
inline constexpr uint32_t REG_A6XX_TEX_SAMP_3 = 0x3;
inline constexpr uint32_t kTexSampDwords = 4;
inline constexpr uint32_t kLodFractionBits = 8;
inline constexpr uint32_t kLodMaxFixed = 0xfff;
constexpr uint32_t A6XX_TEX_SAMP_0_XY_MAG(a6xx_tex_filter v) { return field(v, A6XX_TEX_SAMP_0_XY_MAG__SHIFT, A6XX_TEX_SAMP_0_XY_MAG__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_0_XY_MIN(a6xx_tex_filter v) { return field(v, A6XX_TEX_SAMP_0_XY_MIN__SHIFT, A6XX_TEX_SAMP_0_XY_MIN__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_S(a6xx_tex_clamp v) { return field(v, A6XX_TEX_SAMP_0_WRAP_S__SHIFT, A6XX_TEX_SAMP_0_WRAP_S__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_T(a6xx_tex_clamp v) { return field(v, A6XX_TEX_SAMP_0_WRAP_T__SHIFT, A6XX_TEX_SAMP_0_WRAP_T__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_0_WRAP_R(a6xx_tex_clamp v) { return field(v, A6XX_TEX_SAMP_0_WRAP_R__SHIFT, A6XX_TEX_SAMP_0_WRAP_R__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_0_ANISO(a6xx_tex_aniso v) { return field(v, A6XX_TEX_SAMP_0_ANISO__SHIFT, A6XX_TEX_SAMP_0_ANISO__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_0_LOD_BIAS(int32_t fixed88) { return field(uint32_t(fixed88), A6XX_TEX_SAMP_0_LOD_BIAS__SHIFT, A6XX_TEX_SAMP_0_LOD_BIAS__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_1_COMPARE_FUNC(adreno_compare_func v) {
    return field(v, A6XX_TEX_SAMP_1_COMPARE_FUNC__SHIFT, A6XX_TEX_SAMP_1_COMPARE_FUNC__MASK);
}
constexpr uint32_t A6XX_TEX_SAMP_1_MAX_LOD(uint32_t fixed88) { return field(fixed88, A6XX_TEX_SAMP_1_MAX_LOD__SHIFT, A6XX_TEX_SAMP_1_MAX_LOD__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_1_MIN_LOD(uint32_t fixed88) { return field(fixed88, A6XX_TEX_SAMP_1_MIN_LOD__SHIFT, A6XX_TEX_SAMP_1_MIN_LOD__MASK); }
constexpr uint32_t A6XX_TEX_SAMP_2_REDUCTION_MODE(a6xx_reduction_mode v) {
    return field(v, A6XX_TEX_SAMP_2_REDUCTION_MODE__SHIFT, A6XX_TEX_SAMP_2_REDUCTION_MODE__MASK);
}
constexpr uint32_t A6XX_TEX_SAMP_2_BCOLOR(uint32_t entry) { return field(entry, A6XX_TEX_SAMP_2_BCOLOR__SHIFT, A6XX_TEX_SAMP_2_BCOLOR__MASK); }

struct TexSamp {
    uint32_t dword[kTexSampDwords] = {};
};

struct SamplerFields {
    a6xx_tex_filter mag = A6XX_TEX_NEAREST;
    a6xx_tex_filter min = A6XX_TEX_NEAREST;
    bool mipLinearNear = false;
    bool mipLinearFar = false;
    a6xx_tex_clamp wrapS = A6XX_TEX_REPEAT;
    a6xx_tex_clamp wrapT = A6XX_TEX_REPEAT;
    a6xx_tex_clamp wrapR = A6XX_TEX_REPEAT;
    a6xx_tex_aniso aniso = A6XX_TEX_ANISO_1;
    int32_t lodBias88 = 0;
    bool unnormCoords = false;
    bool compare = false;
    adreno_compare_func compareFunc = FUNC_NEVER;
    uint32_t minLod88 = 0;
    uint32_t maxLod88 = kLodMaxFixed;
    bool chromaLinear = false;
    a6xx_reduction_mode reduction = A6XX_REDUCTION_MODE_AVERAGE;
    uint32_t bcolor = 0;
};

constexpr TexSamp texSamp(const SamplerFields& f) {
    TexSamp s{};
    s.dword[0] = (f.mipLinearNear ? A6XX_TEX_SAMP_0_MIPFILTER_LINEAR_NEAR : 0u) | A6XX_TEX_SAMP_0_XY_MAG(f.mag) | A6XX_TEX_SAMP_0_XY_MIN(f.min) |
                 A6XX_TEX_SAMP_0_ANISO(f.aniso) | A6XX_TEX_SAMP_0_WRAP_S(f.wrapS) | A6XX_TEX_SAMP_0_WRAP_T(f.wrapT) |
                 A6XX_TEX_SAMP_0_WRAP_R(f.wrapR) | A6XX_TEX_SAMP_0_LOD_BIAS(f.lodBias88);
    s.dword[1] = (f.mipLinearFar ? A6XX_TEX_SAMP_1_MIPFILTER_LINEAR_FAR : 0u) | (f.unnormCoords ? A6XX_TEX_SAMP_1_UNNORM_COORDS : 0u) |
                 A6XX_TEX_SAMP_1_MIN_LOD(f.minLod88) | A6XX_TEX_SAMP_1_MAX_LOD(f.maxLod88) |
                 (f.compare ? A6XX_TEX_SAMP_1_COMPARE_FUNC(f.compareFunc) : 0u);
    s.dword[2] = A6XX_TEX_SAMP_2_BCOLOR(f.bcolor) | (f.chromaLinear ? A6XX_TEX_SAMP_2_CHROMA_LINEAR : 0u) |
                 A6XX_TEX_SAMP_2_REDUCTION_MODE(f.reduction);
    s.dword[3] = 0;
    return s;
}

constexpr a6xx_const_ram_mode constRamMode(uint32_t constlenVec4) {
    return constlenVec4 > 256 ? CONSTLEN_512 : constlenVec4 > 192 ? CONSTLEN_256 : constlenVec4 > 128 ? CONSTLEN_192 : CONSTLEN_128;
}

constexpr uint32_t sharedSizeField(uint32_t bytes) {
    uint32_t n = bytes == 0 ? 0 : (bytes - 1) / 1024;
    return n < 1 ? 1 : n;
}

constexpr uint32_t spCsCtrlReg0(uint32_t fullRegs, uint32_t halfRegs, uint32_t branchstack, a6xx_threadsize threadsize,
                                bool mergedregs = true, bool earlyPreamble = false) {
    return A6XX_SP_CS_CTRL_REG0_THREADSIZE(threadsize) | A6XX_SP_CS_CTRL_REG0_FULLREGFOOTPRINT(fullRegs) |
           A6XX_SP_CS_CTRL_REG0_HALFREGFOOTPRINT(halfRegs) | (mergedregs ? A6XX_SP_CS_CTRL_REG0_MERGEDREGS : 0u) |
           (earlyPreamble ? A6XX_SP_CS_CTRL_REG0_EARLYPREAMBLE : 0u) | A6XX_SP_CS_CTRL_REG0_BRANCHSTACK(branchstack);
}

constexpr uint32_t spCsCtrlReg1(uint32_t sharedBytes, uint32_t constlenVec4) {
    return A6XX_SP_CS_CTRL_REG1_SHARED_SIZE(sharedSizeField(sharedBytes)) |
           A6XX_SP_CS_CTRL_REG1_CONSTANTRAMMODE(constRamMode(constlenVec4));
}

constexpr uint32_t hlsqCsCntl(uint32_t constlenVec4) {
    return A6XX_HLSQ_CS_CNTL_CONSTLEN((constlenVec4 + 3) & ~3u) | A6XX_HLSQ_CS_CNTL_ENABLED;
}

constexpr uint32_t spCsConfig(uint32_t ibos, uint32_t textures, uint32_t samplers) {
    return A6XX_SP_CS_CONFIG_ENABLED | A6XX_SP_CS_CONFIG_NIBO(ibos) | A6XX_SP_CS_CONFIG_NTEX(textures) | A6XX_SP_CS_CONFIG_NSAMP(samplers);
}

constexpr uint32_t csCntl0(uint32_t workGroupIdConst, uint32_t localIdReg) {
    return A6XX_HLSQ_CS_CNTL_0_WGIDCONSTID(workGroupIdConst) | A6XX_HLSQ_CS_CNTL_0_WGSIZECONSTID(kRegidNone) |
           A6XX_HLSQ_CS_CNTL_0_WGOFFSETCONSTID(kRegidNone) | A6XX_HLSQ_CS_CNTL_0_LOCALIDREGID(localIdReg);
}

constexpr uint32_t csCntl1(a6xx_threadsize threadsize) {
    return A6XX_HLSQ_CS_CNTL_1_LINEARLOCALIDREGID(kRegidNone) | A6XX_HLSQ_CS_CNTL_1_THREADSIZE(threadsize);
}

constexpr uint32_t loadState6_0(uint32_t dstOff, a6xx_state_type type, a6xx_state_src src, a6xx_state_block block, uint32_t numUnit) {
    return CP_LOAD_STATE6_0_DST_OFF(dstOff) | CP_LOAD_STATE6_0_STATE_TYPE(type) | CP_LOAD_STATE6_0_STATE_SRC(src) |
           CP_LOAD_STATE6_0_STATE_BLOCK(block) | CP_LOAD_STATE6_0_NUM_UNIT(numUnit);
}

inline constexpr uint32_t A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEX__MASK = 0x00000ffc;
inline constexpr uint32_t A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEX__SHIFT = 2;
inline constexpr uint32_t A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEY__MASK = 0x003ff000;
inline constexpr uint32_t A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEY__SHIFT = 12;
inline constexpr uint32_t A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEZ__MASK = 0xffc00000;
inline constexpr uint32_t A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEZ__SHIFT = 22;
constexpr uint32_t execCsIndirect3(uint32_t localX, uint32_t localY, uint32_t localZ) {
    return field(localX - 1, A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEX__SHIFT, A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEX__MASK) |
           field(localY - 1, A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEY__SHIFT, A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEY__MASK) |
           field(localZ - 1, A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEZ__SHIFT, A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEZ__MASK);
}

enum a6xx_indirect_op : uint32_t { INDIRECT_OP_NORMAL = 2, INDIRECT_OP_INDEXED = 4 };
constexpr uint32_t drawIndirectMulti1(a6xx_indirect_op op, uint32_t dstOffVec4) {
    return field(op, 0, 0x0000000fu) | field(dstOffVec4, 8, 0x003fff00u);
}

constexpr uint32_t ndrange0(uint32_t dimensions, uint32_t localX, uint32_t localY, uint32_t localZ) {
    return A6XX_HLSQ_CS_NDRANGE_0_KERNELDIM(dimensions) | A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEX(localX - 1) |
           A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEY(localY - 1) | A6XX_HLSQ_CS_NDRANGE_0_LOCALSIZEZ(localZ - 1);
}

constexpr uint32_t eventWrite0(vgt_event_type event, bool timestamp = false) {
    return CP_EVENT_WRITE_0_EVENT(event) | (timestamp ? CP_EVENT_WRITE_0_TIMESTAMP : 0u);
}

constexpr uint32_t setMarker0(a6xx_marker mode) { return A6XX_CP_SET_MARKER_0_MODE(mode); }

constexpr uint32_t waitRegMem0(cp_cond_function function, poll_memory_type poll) {
    return CP_WAIT_REG_MEM_0_FUNCTION(function) | CP_WAIT_REG_MEM_0_POLL(poll);
}

struct RegWrite {
    uint32_t reg;
    uint32_t value;
};

inline constexpr uint32_t kMagicPcPowerCntl = 1;
inline constexpr uint32_t kMagicTpl1DbgEcoCntl = 0x05008000;
inline constexpr uint32_t kMagicGrasDbgEcoCntl = 0;
inline constexpr uint32_t kMagicSpChickenBits = 0x00001400;
inline constexpr uint32_t kMagicUcheClientPf = 0x00000084;
inline constexpr uint32_t kMagicPcModeCntl = 0x1f;
inline constexpr uint32_t kMagicSpDbgEcoCntl = 0x00000006;
inline constexpr uint32_t kMagicRbDbgEcoCntl = 0x04100000;
inline constexpr uint32_t kMagicHlsqDbgEcoCntl = 0;
inline constexpr uint32_t kMagicRbUnknown8E01 = 0;
inline constexpr uint32_t kMagicVpcDbgEcoCntl = 0x02000000;
inline constexpr uint32_t kMagicUcheUnknown0E12 = 1;
inline constexpr bool kHasGmemFastClear = true;
inline constexpr bool kConcurrentResolve = false;
inline constexpr bool kHasEarlyPreamble = false;
inline constexpr uint32_t kNumCcu = 2;
inline constexpr uint32_t kSysmemPerCcuDepthCacheSize = 0x10000;
inline constexpr uint32_t kSysmemPerCcuColorCacheSize = 0x10000;
inline constexpr uint32_t kGmemBytes = 512 * 1024;
inline constexpr uint32_t kGmemCcuColorCacheFraction = 4;
inline constexpr uint32_t kTileAlignW = 32, kTileAlignH = 16;
inline constexpr uint32_t kGmemAlignW = 16, kGmemAlignH = 4;
inline constexpr uint32_t kTileMaxW = 1024, kTileMaxH = 1008;
inline constexpr uint32_t kBorderColorBytes = 256 * 128;
inline constexpr uint32_t kBorderColorAlign = 128;

inline constexpr uint32_t REG_A6XX_RB_DBG_ECO_CNTL = 0x8e04;
inline constexpr uint32_t REG_A6XX_SP_DBG_ECO_CNTL = 0xae00;
inline constexpr uint32_t REG_A6XX_TPL1_UNKNOWN_B605 = 0xb605;
inline constexpr uint32_t REG_A6XX_TPL1_DBG_ECO_CNTL = 0xb600;
inline constexpr uint32_t REG_A6XX_HLSQ_UNKNOWN_BE00 = 0xbe00;
inline constexpr uint32_t REG_A6XX_HLSQ_UNKNOWN_BE01 = 0xbe01;
inline constexpr uint32_t REG_A6XX_VPC_DBG_ECO_CNTL = 0x9600;
inline constexpr uint32_t REG_A6XX_GRAS_DBG_ECO_CNTL = 0x8600;
inline constexpr uint32_t REG_A6XX_HLSQ_DBG_ECO_CNTL = 0xbe04;
inline constexpr uint32_t REG_A6XX_SP_CHICKEN_BITS = 0xae03;
inline constexpr uint32_t REG_A6XX_SP_IBO_COUNT = 0xab20;
inline constexpr uint32_t REG_A6XX_SP_UNKNOWN_B182 = 0xb182;
inline constexpr uint32_t REG_A6XX_HLSQ_SHARED_CONSTS = 0xbb11;
inline constexpr uint32_t A6XX_HLSQ_SHARED_CONSTS_ENABLE = 0x00000001;
inline constexpr uint32_t REG_A6XX_UCHE_UNKNOWN_0E12 = 0x0e12;
inline constexpr uint32_t REG_A6XX_UCHE_CLIENT_PF = 0x0e19;
inline constexpr uint32_t A6XX_UCHE_CLIENT_PF_PERFSEL__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_UCHE_CLIENT_PF_PERFSEL__SHIFT = 0;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8E01 = 0x8e01;
inline constexpr uint32_t REG_A6XX_SP_UNKNOWN_A9A8 = 0xa9a8;
inline constexpr uint32_t REG_A6XX_VFD_ADD_OFFSET = 0xa009;
inline constexpr uint32_t A6XX_VFD_ADD_OFFSET_VERTEX = 0x00000001;
inline constexpr uint32_t A6XX_VFD_ADD_OFFSET_INSTANCE = 0x00000002;
inline constexpr uint32_t REG_A6XX_VPC_UNKNOWN_9107 = 0x9107;
inline constexpr uint32_t A6XX_VPC_UNKNOWN_9107_RASTER_DISCARD = 0x00000001;
inline constexpr uint32_t A6XX_VPC_UNKNOWN_9107_UNK2 = 0x00000004;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8811 = 0x8811;
inline constexpr uint32_t REG_A6XX_PC_MODE_CNTL = 0x9804;
inline constexpr uint32_t REG_A6XX_GRAS_LRZ_PS_INPUT_CNTL = 0x8101;
inline constexpr uint32_t A6XX_GRAS_LRZ_PS_INPUT_CNTL_SAMPLEID = 0x00000001;
inline constexpr uint32_t REG_A6XX_GRAS_SAMPLE_CNTL = 0x8109;
inline constexpr uint32_t A6XX_GRAS_SAMPLE_CNTL_PER_SAMP_MODE = 0x00000001;
inline constexpr uint32_t REG_A6XX_GRAS_UNKNOWN_8110 = 0x8110;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8818 = 0x8818;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8819 = 0x8819;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_881A = 0x881a;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_881B = 0x881b;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_881C = 0x881c;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_881D = 0x881d;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_881E = 0x881e;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_88F0 = 0x88f0;
inline constexpr uint32_t REG_A6XX_VPC_POINT_COORD_INVERT = 0x9236;
inline constexpr uint32_t A6XX_VPC_POINT_COORD_INVERT_INVERT = 0x00000001;
inline constexpr uint32_t REG_A6XX_VPC_UNKNOWN_9300 = 0x9300;
inline constexpr uint32_t REG_A6XX_VPC_SO_DISABLE = 0x9306;
inline constexpr uint32_t A6XX_VPC_SO_DISABLE_DISABLE = 0x00000001;
inline constexpr uint32_t REG_A6XX_PC_RASTER_CNTL = 0x9980;
inline constexpr uint32_t A6XX_PC_RASTER_CNTL_STREAM__MASK = 0x00000003;
inline constexpr uint32_t A6XX_PC_RASTER_CNTL_STREAM__SHIFT = 0;
inline constexpr uint32_t A6XX_PC_RASTER_CNTL_DISCARD = 0x00000004;
inline constexpr uint32_t REG_A6XX_PC_MULTIVIEW_CNTL = 0x9b07;
inline constexpr uint32_t A6XX_PC_MULTIVIEW_CNTL_ENABLE = 0x00000001;
inline constexpr uint32_t A6XX_PC_MULTIVIEW_CNTL_DISABLEMULTIPOS = 0x00000002;
inline constexpr uint32_t A6XX_PC_MULTIVIEW_CNTL_VIEWS__MASK = 0x0000007c;
inline constexpr uint32_t A6XX_PC_MULTIVIEW_CNTL_VIEWS__SHIFT = 2;
inline constexpr uint32_t REG_A6XX_SP_UNKNOWN_B183 = 0xb183;
inline constexpr uint32_t REG_A6XX_GRAS_SU_CONSERVATIVE_RAS_CNTL = 0x8099;
inline constexpr uint32_t A6XX_GRAS_SU_CONSERVATIVE_RAS_CNTL_CONSERVATIVERASEN = 0x00000001;
inline constexpr uint32_t REG_A6XX_GRAS_VS_LAYER_CNTL = 0x809b;
inline constexpr uint32_t A6XX_GRAS_VS_LAYER_CNTL_WRITES_LAYER = 0x00000001;
inline constexpr uint32_t A6XX_GRAS_VS_LAYER_CNTL_WRITES_VIEW = 0x00000002;
inline constexpr uint32_t REG_A6XX_GRAS_SC_CNTL = 0x80a0;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE__MASK = 0x00000007;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_UNK9 = 0x00000200;
inline constexpr uint32_t REG_A6XX_GRAS_UNKNOWN_80AF = 0x80af;
inline constexpr uint32_t REG_A6XX_VPC_UNKNOWN_9210 = 0x9210;
inline constexpr uint32_t REG_A6XX_VPC_UNKNOWN_9211 = 0x9211;
inline constexpr uint32_t REG_A6XX_VPC_UNKNOWN_9602 = 0x9602;
inline constexpr uint32_t REG_A6XX_PC_UNKNOWN_9E72 = 0x9e72;
inline constexpr uint32_t REG_A6XX_SP_TP_MODE_CNTL = 0xb309;
inline constexpr uint32_t A6XX_SP_TP_MODE_CNTL_ISAMMODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_SP_TP_MODE_CNTL_ISAMMODE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_TP_MODE_CNTL_UNK3__MASK = 0x000000fc;
inline constexpr uint32_t A6XX_SP_TP_MODE_CNTL_UNK3__SHIFT = 2;
inline constexpr uint32_t REG_A6XX_HLSQ_CONTROL_5_REG = 0xb986;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_5_REG_LINELENGTHREGID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_5_REG_LINELENGTHREGID__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_5_REG_FOVEATIONQUALITYREGID__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_5_REG_FOVEATIONQUALITYREGID__SHIFT = 8;
inline constexpr uint32_t REG_A6XX_VFD_MODE_CNTL = 0xa007;
inline constexpr uint32_t A6XX_VFD_MODE_CNTL_RENDER_MODE__MASK = 0x00000007;
inline constexpr uint32_t A6XX_VFD_MODE_CNTL_RENDER_MODE__SHIFT = 0;
inline constexpr uint32_t REG_A6XX_VFD_MULTIVIEW_CNTL = 0xa008;
inline constexpr uint32_t A6XX_VFD_MULTIVIEW_CNTL_ENABLE = 0x00000001;
inline constexpr uint32_t REG_A6XX_VPC_SO_STREAM_CNTL = 0x9305;
inline constexpr uint32_t REG_A6XX_GRAS_LRZ_CNTL = 0x8100;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_ENABLE = 0x00000001;
inline constexpr uint32_t REG_A6XX_RB_LRZ_CNTL = 0x8898;
inline constexpr uint32_t A6XX_RB_LRZ_CNTL_ENABLE = 0x00000001;
inline constexpr uint32_t REG_A6XX_RB_DEPTH_PLANE_CNTL = 0x8870;
inline constexpr uint32_t REG_A6XX_GRAS_SU_DEPTH_PLANE_CNTL = 0x8094;
inline constexpr uint32_t REG_A6XX_VFD_FETCH = 0xa010;
inline constexpr uint32_t REG_A6XX_VFD_FETCH__STRIDE = 4;
inline constexpr uint32_t REG_A6XX_VFD_FETCH_SIZE = 0xa012;
inline constexpr uint32_t kVfdFetchCount = 32;
inline constexpr uint32_t REG_A6XX_SP_TP_BORDER_COLOR_BASE_ADDR = 0xb302;
inline constexpr uint32_t REG_A6XX_SP_PS_TP_BORDER_COLOR_BASE_ADDR = 0xb180;
inline constexpr uint32_t REG_A6XX_PC_DGEN_SU_CONSERVATIVE_RAS_CNTL = 0x980a;
inline constexpr uint32_t A6XX_PC_DGEN_SU_CONSERVATIVE_RAS_CNTL_CONSERVATIVERASEN = 0x00000001;
inline constexpr uint32_t REG_A6XX_RB_ALPHA_CONTROL = 0x8864;
inline constexpr uint32_t A6XX_RB_ALPHA_CONTROL_ALPHA_REF__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_RB_ALPHA_CONTROL_ALPHA_REF__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_ALPHA_CONTROL_ALPHA_TEST = 0x00000100;
inline constexpr uint32_t A6XX_RB_ALPHA_CONTROL_ALPHA_TEST_FUNC__MASK = 0x00000e00;
inline constexpr uint32_t A6XX_RB_ALPHA_CONTROL_ALPHA_TEST_FUNC__SHIFT = 9;
constexpr uint32_t A6XX_RB_ALPHA_CONTROL_ALPHA_REF(uint32_t v) {
    return field(v, A6XX_RB_ALPHA_CONTROL_ALPHA_REF__SHIFT, A6XX_RB_ALPHA_CONTROL_ALPHA_REF__MASK);
}
constexpr uint32_t A6XX_RB_ALPHA_CONTROL_ALPHA_TEST_FUNC(adreno_compare_func v) {
    return field(v, A6XX_RB_ALPHA_CONTROL_ALPHA_TEST_FUNC__SHIFT, A6XX_RB_ALPHA_CONTROL_ALPHA_TEST_FUNC__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_FS_CTRL_REG0 = 0xa980;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_EARLYPREAMBLE = 0x10000000;
inline constexpr uint32_t REG_A6XX_PC_POWER_CNTL = 0x9805;
inline constexpr uint32_t REG_A6XX_VFD_POWER_CNTL = 0xa0f8;
inline constexpr uint32_t REG_A6XX_CP_SCRATCH_REG = 0x0883;
inline constexpr uint32_t REG_A6XX_CP_SCRATCH_REG__STRIDE = 1;

enum a6xx_render_mode : uint32_t {
    RENDERING_PASS = 0,
    BINNING_PASS = 1,
};

inline constexpr uint32_t REG_A6XX_RB_CCU_CNTL = 0x8e07;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_GMEM_FAST_CLEAR_DISABLE = 0x00000001;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_CONCURRENT_RESOLVE = 0x00000004;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_OFFSET_HI__MASK = 0x00000080;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_OFFSET_HI__SHIFT = 7;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI__MASK = 0x00000200;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI__SHIFT = 9;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE__MASK = 0x00000c00;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE__SHIFT = 10;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_OFFSET__MASK = 0x001ff000;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_OFFSET__SHIFT = 12;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_OFFSET__SCALE = 12;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE__MASK = 0x00600000;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE__SHIFT = 21;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_OFFSET__MASK = 0xff800000;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_OFFSET__SHIFT = 23;
inline constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_OFFSET__SCALE = 12;

enum a6xx_ccu_cache_size : uint32_t {
    CCU_CACHE_SIZE_FULL = 0,
    CCU_CACHE_SIZE_HALF = 1,
    CCU_CACHE_SIZE_QUARTER = 2,
    CCU_CACHE_SIZE_EIGHTH = 3,
};

constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_OFFSET(uint32_t bytes) {
    return field(bytes >> A6XX_RB_CCU_CNTL_DEPTH_OFFSET__SCALE, A6XX_RB_CCU_CNTL_DEPTH_OFFSET__SHIFT, A6XX_RB_CCU_CNTL_DEPTH_OFFSET__MASK);
}
constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_OFFSET(uint32_t bytes) {
    return field(bytes >> A6XX_RB_CCU_CNTL_COLOR_OFFSET__SCALE, A6XX_RB_CCU_CNTL_COLOR_OFFSET__SHIFT, A6XX_RB_CCU_CNTL_COLOR_OFFSET__MASK);
}
constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_OFFSET_HI(uint32_t v) {
    return field(v, A6XX_RB_CCU_CNTL_DEPTH_OFFSET_HI__SHIFT, A6XX_RB_CCU_CNTL_DEPTH_OFFSET_HI__MASK);
}
constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI(uint32_t v) {
    return field(v, A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI__SHIFT, A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI__MASK);
}
constexpr uint32_t A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE(a6xx_ccu_cache_size v) {
    return field(v, A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE__SHIFT, A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE__MASK);
}
constexpr uint32_t A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE(a6xx_ccu_cache_size v) {
    return field(v, A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE__SHIFT, A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE__MASK);
}
constexpr uint32_t A6XX_SP_TP_MODE_CNTL_ISAMMODE(a6xx_isam_mode v) { return field(v, A6XX_SP_TP_MODE_CNTL_ISAMMODE__SHIFT, A6XX_SP_TP_MODE_CNTL_ISAMMODE__MASK); }
constexpr uint32_t A6XX_SP_TP_MODE_CNTL_UNK3(uint32_t v) { return field(v, A6XX_SP_TP_MODE_CNTL_UNK3__SHIFT, A6XX_SP_TP_MODE_CNTL_UNK3__MASK); }
constexpr uint32_t A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE(uint32_t v) {
    return field(v, A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE__SHIFT, A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_5_REG_LINELENGTHREGID(uint32_t regid) {
    return field(regid, A6XX_HLSQ_CONTROL_5_REG_LINELENGTHREGID__SHIFT, A6XX_HLSQ_CONTROL_5_REG_LINELENGTHREGID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_5_REG_FOVEATIONQUALITYREGID(uint32_t regid) {
    return field(regid, A6XX_HLSQ_CONTROL_5_REG_FOVEATIONQUALITYREGID__SHIFT, A6XX_HLSQ_CONTROL_5_REG_FOVEATIONQUALITYREGID__MASK);
}
constexpr uint32_t A6XX_VFD_MODE_CNTL_RENDER_MODE(a6xx_render_mode v) {
    return field(v, A6XX_VFD_MODE_CNTL_RENDER_MODE__SHIFT, A6XX_VFD_MODE_CNTL_RENDER_MODE__MASK);
}
constexpr uint32_t A6XX_PC_RASTER_CNTL_STREAM(uint32_t v) { return field(v, A6XX_PC_RASTER_CNTL_STREAM__SHIFT, A6XX_PC_RASTER_CNTL_STREAM__MASK); }
constexpr uint32_t A6XX_UCHE_CLIENT_PF_PERFSEL(uint32_t v) { return field(v, A6XX_UCHE_CLIENT_PF_PERFSEL__SHIFT, A6XX_UCHE_CLIENT_PF_PERFSEL__MASK); }

constexpr uint32_t vfdFetchSize(uint32_t i) { return REG_A6XX_VFD_FETCH_SIZE + REG_A6XX_VFD_FETCH__STRIDE * i; }
constexpr uint32_t cpScratchReg(uint32_t i) { return REG_A6XX_CP_SCRATCH_REG + REG_A6XX_CP_SCRATCH_REG__STRIDE * i; }

constexpr uint32_t spTpModeCntl() { return A6XX_SP_TP_MODE_CNTL_UNK3(0x28) | A6XX_SP_TP_MODE_CNTL_ISAMMODE(ISAMMODE_GL); }
constexpr uint32_t grasScCntl() { return A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE(2); }
constexpr uint32_t hlsqControl5Reg() {
    return A6XX_HLSQ_CONTROL_5_REG_LINELENGTHREGID(kRegidNone) | A6XX_HLSQ_CONTROL_5_REG_FOVEATIONQUALITYREGID(kRegidNone);
}
constexpr uint32_t spPerfctrEnableAll() {
    return A6XX_SP_PERFCTR_ENABLE_VS | A6XX_SP_PERFCTR_ENABLE_HS | A6XX_SP_PERFCTR_ENABLE_DS | A6XX_SP_PERFCTR_ENABLE_GS |
           A6XX_SP_PERFCTR_ENABLE_FS | A6XX_SP_PERFCTR_ENABLE_CS;
}
constexpr uint32_t hlsqInvalidateCmdAll() {
    return A6XX_HLSQ_INVALIDATE_CMD_VS_STATE | A6XX_HLSQ_INVALIDATE_CMD_HS_STATE | A6XX_HLSQ_INVALIDATE_CMD_DS_STATE |
           A6XX_HLSQ_INVALIDATE_CMD_GS_STATE | A6XX_HLSQ_INVALIDATE_CMD_FS_STATE | A6XX_HLSQ_INVALIDATE_CMD_CS_STATE |
           A6XX_HLSQ_INVALIDATE_CMD_CS_IBO | A6XX_HLSQ_INVALIDATE_CMD_GFX_IBO | A6XX_HLSQ_INVALIDATE_CMD_CS_SHARED_CONST |
           A6XX_HLSQ_INVALIDATE_CMD_GFX_SHARED_CONST |
           field(0x1f, A6XX_HLSQ_INVALIDATE_CMD_CS_BINDLESS__SHIFT, A6XX_HLSQ_INVALIDATE_CMD_CS_BINDLESS__MASK) |
           field(0x1f, A6XX_HLSQ_INVALIDATE_CMD_GFX_BINDLESS__SHIFT, A6XX_HLSQ_INVALIDATE_CMD_GFX_BINDLESS__MASK);
}
constexpr uint32_t rbCcuCntlSysmem(uint32_t colorOffset = kNumCcu * kSysmemPerCcuDepthCacheSize) {
    return (kHasGmemFastClear ? 0u : A6XX_RB_CCU_CNTL_GMEM_FAST_CLEAR_DISABLE) |
           (kConcurrentResolve ? A6XX_RB_CCU_CNTL_CONCURRENT_RESOLVE : 0u) | A6XX_RB_CCU_CNTL_DEPTH_OFFSET_HI(0) |
           A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI(colorOffset >> 21) | A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE(CCU_CACHE_SIZE_FULL) |
           A6XX_RB_CCU_CNTL_DEPTH_OFFSET(0) | A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE(CCU_CACHE_SIZE_FULL) |
           A6XX_RB_CCU_CNTL_COLOR_OFFSET(colorOffset & 0x1fffff);
}

inline constexpr RegWrite kStaticState[] = {
    {REG_A6XX_RB_DBG_ECO_CNTL, kMagicRbDbgEcoCntl},
    {REG_A6XX_SP_FLOAT_CNTL, A6XX_SP_FLOAT_CNTL_F16_NO_INF},
    {REG_A6XX_SP_DBG_ECO_CNTL, kMagicSpDbgEcoCntl},
    {REG_A6XX_SP_PERFCTR_ENABLE, spPerfctrEnableAll()},
    {REG_A6XX_TPL1_UNKNOWN_B605, 0x44},
    {REG_A6XX_TPL1_DBG_ECO_CNTL, kMagicTpl1DbgEcoCntl},
    {REG_A6XX_HLSQ_UNKNOWN_BE00, 0x80},
    {REG_A6XX_HLSQ_UNKNOWN_BE01, 0},
    {REG_A6XX_VPC_DBG_ECO_CNTL, kMagicVpcDbgEcoCntl},
    {REG_A6XX_GRAS_DBG_ECO_CNTL, kMagicGrasDbgEcoCntl},
    {REG_A6XX_HLSQ_DBG_ECO_CNTL, kMagicHlsqDbgEcoCntl},
    {REG_A6XX_SP_CHICKEN_BITS, kMagicSpChickenBits},
    {REG_A6XX_SP_IBO_COUNT, 0},
    {REG_A6XX_SP_UNKNOWN_B182, 0},
    {REG_A6XX_HLSQ_SHARED_CONSTS, 0},
    {REG_A6XX_UCHE_UNKNOWN_0E12, kMagicUcheUnknown0E12},
    {REG_A6XX_UCHE_CLIENT_PF, kMagicUcheClientPf},
    {REG_A6XX_RB_UNKNOWN_8E01, kMagicRbUnknown8E01},
    {REG_A6XX_SP_UNKNOWN_A9A8, 0},
    {REG_A6XX_SP_MODE_CONTROL, A6XX_SP_MODE_CONTROL_CONSTANT_DEMOTION_ENABLE | A6XX_SP_MODE_CONTROL_ISAMMODE(ISAMMODE_GL)},
    {REG_A6XX_VFD_ADD_OFFSET, A6XX_VFD_ADD_OFFSET_VERTEX},
    {REG_A6XX_VPC_UNKNOWN_9107, 0},
    {REG_A6XX_RB_UNKNOWN_8811, 0x10},
    {REG_A6XX_PC_MODE_CNTL, kMagicPcModeCntl},
    {REG_A6XX_GRAS_LRZ_PS_INPUT_CNTL, 0},
    {REG_A6XX_GRAS_SAMPLE_CNTL, 0},
    {REG_A6XX_GRAS_UNKNOWN_8110, 0x2},
    {REG_A6XX_RB_UNKNOWN_8818, 0},
    {REG_A6XX_RB_UNKNOWN_8819, 0},
    {REG_A6XX_RB_UNKNOWN_881A, 0},
    {REG_A6XX_RB_UNKNOWN_881B, 0},
    {REG_A6XX_RB_UNKNOWN_881C, 0},
    {REG_A6XX_RB_UNKNOWN_881D, 0},
    {REG_A6XX_RB_UNKNOWN_881E, 0},
    {REG_A6XX_RB_UNKNOWN_88F0, 0},
    {REG_A6XX_VPC_POINT_COORD_INVERT, 0},
    {REG_A6XX_VPC_UNKNOWN_9300, 0},
    {REG_A6XX_VPC_SO_DISABLE, A6XX_VPC_SO_DISABLE_DISABLE},
    {REG_A6XX_PC_RASTER_CNTL, 0},
    {REG_A6XX_PC_MULTIVIEW_CNTL, 0},
    {REG_A6XX_SP_UNKNOWN_B183, 0},
    {REG_A6XX_GRAS_SU_CONSERVATIVE_RAS_CNTL, 0},
    {REG_A6XX_GRAS_VS_LAYER_CNTL, 0},
    {REG_A6XX_GRAS_SC_CNTL, grasScCntl()},
    {REG_A6XX_GRAS_UNKNOWN_80AF, 0},
    {REG_A6XX_VPC_UNKNOWN_9210, 0},
    {REG_A6XX_VPC_UNKNOWN_9211, 0},
    {REG_A6XX_VPC_UNKNOWN_9602, 0},
    {REG_A6XX_PC_UNKNOWN_9E72, 0},
    {REG_A6XX_SP_TP_MODE_CNTL, spTpModeCntl()},
    {REG_A6XX_HLSQ_CONTROL_5_REG, hlsqControl5Reg()},
    {REG_A6XX_VFD_MODE_CNTL, A6XX_VFD_MODE_CNTL_RENDER_MODE(RENDERING_PASS)},
    {REG_A6XX_VFD_MULTIVIEW_CNTL, 0},
};
inline constexpr RegWrite kStaticStateAfterDrawState[] = {
    {REG_A6XX_VPC_SO_STREAM_CNTL, 0},
    {REG_A6XX_GRAS_LRZ_CNTL, 0},
    {REG_A6XX_RB_LRZ_CNTL, 0},
    {REG_A6XX_RB_DEPTH_PLANE_CNTL, 0},
    {REG_A6XX_GRAS_SU_DEPTH_PLANE_CNTL, 0},
    {REG_A6XX_GRAS_LRZ_CNTL, 0},
    {REG_A6XX_RB_LRZ_CNTL, 0},
};
inline constexpr RegWrite kStaticStateTail[] = {
    {REG_A6XX_PC_DGEN_SU_CONSERVATIVE_RAS_CNTL, 0},
    {REG_A6XX_RB_ALPHA_CONTROL, 0},
};

inline constexpr uint32_t CP_SET_DRAW_STATE__0_COUNT__MASK = 0x0000ffff;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_COUNT__SHIFT = 0;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_DIRTY = 0x00010000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_DISABLE = 0x00020000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_DISABLE_ALL_GROUPS = 0x00040000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_LOAD_IMMED = 0x00080000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_BINNING = 0x00100000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_GMEM = 0x00200000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_SYSMEM = 0x00400000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_GROUP_ID__MASK = 0x1f000000;
inline constexpr uint32_t CP_SET_DRAW_STATE__0_GROUP_ID__SHIFT = 24;
inline constexpr uint32_t CP_SET_DRAW_STATE__1_ADDR_LO__MASK = 0xffffffff;
inline constexpr uint32_t CP_SET_DRAW_STATE__2_ADDR_HI__MASK = 0xffffffff;
constexpr uint32_t CP_SET_DRAW_STATE__0_COUNT(uint32_t v) { return field(v, CP_SET_DRAW_STATE__0_COUNT__SHIFT, CP_SET_DRAW_STATE__0_COUNT__MASK); }
constexpr uint32_t CP_SET_DRAW_STATE__0_GROUP_ID(uint32_t v) {
    return field(v, CP_SET_DRAW_STATE__0_GROUP_ID__SHIFT, CP_SET_DRAW_STATE__0_GROUP_ID__MASK);
}
constexpr uint32_t setDrawState0(uint32_t count, uint32_t flags, uint32_t groupId) {
    return CP_SET_DRAW_STATE__0_COUNT(count) | flags | CP_SET_DRAW_STATE__0_GROUP_ID(groupId);
}

inline constexpr uint32_t CP_SET_AMBLE_0_ADDR_LO__MASK = 0xffffffff;
inline constexpr uint32_t CP_SET_AMBLE_1_ADDR_HI__MASK = 0xffffffff;
inline constexpr uint32_t CP_SET_AMBLE_2_DWORDS__MASK = 0x000fffff;
inline constexpr uint32_t CP_SET_AMBLE_2_DWORDS__SHIFT = 0;
inline constexpr uint32_t CP_SET_AMBLE_2_TYPE__MASK = 0x00300000;
inline constexpr uint32_t CP_SET_AMBLE_2_TYPE__SHIFT = 20;

enum amble_type : uint32_t {
    PREAMBLE_AMBLE_TYPE = 0,
    BIN_PREAMBLE_AMBLE_TYPE = 1,
    POSTAMBLE_AMBLE_TYPE = 2,
    KMD_AMBLE_TYPE = 3,
};

constexpr uint32_t CP_SET_AMBLE_2_DWORDS(uint32_t v) { return field(v, CP_SET_AMBLE_2_DWORDS__SHIFT, CP_SET_AMBLE_2_DWORDS__MASK); }
constexpr uint32_t CP_SET_AMBLE_2_TYPE(amble_type v) { return field(v, CP_SET_AMBLE_2_TYPE__SHIFT, CP_SET_AMBLE_2_TYPE__MASK); }

inline constexpr uint32_t CP_MEM_TO_REG_0_REG__MASK = 0x0003ffff;
inline constexpr uint32_t CP_MEM_TO_REG_0_REG__SHIFT = 0;
inline constexpr uint32_t CP_MEM_TO_REG_0_CNT__MASK = 0x3ff80000;
inline constexpr uint32_t CP_MEM_TO_REG_0_CNT__SHIFT = 19;
inline constexpr uint32_t CP_MEM_TO_REG_0_SHIFT_BY_2 = 0x40000000;

inline constexpr uint32_t REG_A6XX_GRAS_CL_CNTL = 0x8000;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_CLIP_DISABLE = 0x00000001;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_ZNEAR_CLIP_DISABLE = 0x00000002;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_ZFAR_CLIP_DISABLE = 0x00000004;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_Z_CLAMP_ENABLE = 0x00000020;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_ZERO_GB_SCALE_Z = 0x00000040;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_VP_CLIP_CODE_IGNORE = 0x00000080;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_VP_XFORM_DISABLE = 0x00000100;
inline constexpr uint32_t A6XX_GRAS_CL_CNTL_PERSP_DIVISION_DISABLE = 0x00000200;

inline constexpr uint32_t REG_A6XX_GRAS_VS_CL_CNTL = 0x8001;
inline constexpr uint32_t A6XX_GRAS_VS_CL_CNTL_CLIP_MASK__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_GRAS_VS_CL_CNTL_CLIP_MASK__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_VS_CL_CNTL_CULL_MASK__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_GRAS_VS_CL_CNTL_CULL_MASK__SHIFT = 8;
constexpr uint32_t A6XX_GRAS_VS_CL_CNTL_CLIP_MASK(uint32_t v) {
    return field(v, A6XX_GRAS_VS_CL_CNTL_CLIP_MASK__SHIFT, A6XX_GRAS_VS_CL_CNTL_CLIP_MASK__MASK);
}
constexpr uint32_t A6XX_GRAS_VS_CL_CNTL_CULL_MASK(uint32_t v) {
    return field(v, A6XX_GRAS_VS_CL_CNTL_CULL_MASK__SHIFT, A6XX_GRAS_VS_CL_CNTL_CULL_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_MAX_LAYER_INDEX = 0x8004;

inline constexpr uint32_t REG_A6XX_GRAS_CNTL = 0x8005;
inline constexpr uint32_t A6XX_GRAS_CNTL_IJ_PERSP_PIXEL = 0x00000001;
inline constexpr uint32_t A6XX_GRAS_CNTL_IJ_PERSP_CENTROID = 0x00000002;
inline constexpr uint32_t A6XX_GRAS_CNTL_IJ_PERSP_SAMPLE = 0x00000004;
inline constexpr uint32_t A6XX_GRAS_CNTL_IJ_LINEAR_PIXEL = 0x00000008;
inline constexpr uint32_t A6XX_GRAS_CNTL_IJ_LINEAR_CENTROID = 0x00000010;
inline constexpr uint32_t A6XX_GRAS_CNTL_IJ_LINEAR_SAMPLE = 0x00000020;
inline constexpr uint32_t A6XX_GRAS_CNTL_COORD_MASK__MASK = 0x000003c0;
inline constexpr uint32_t A6XX_GRAS_CNTL_COORD_MASK__SHIFT = 6;
inline constexpr uint32_t A6XX_GRAS_CNTL_UNK10 = 0x00000400;
inline constexpr uint32_t A6XX_GRAS_CNTL_UNK11 = 0x00000800;
constexpr uint32_t A6XX_GRAS_CNTL_COORD_MASK(uint32_t v) {
    return field(v, A6XX_GRAS_CNTL_COORD_MASK__SHIFT, A6XX_GRAS_CNTL_COORD_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ = 0x8006;
inline constexpr uint32_t A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_HORZ__MASK = 0x000001ff;
inline constexpr uint32_t A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_HORZ__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_VERT__MASK = 0x0007fc00;
inline constexpr uint32_t A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_VERT__SHIFT = 10;
constexpr uint32_t A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_HORZ(uint32_t v) {
    return field(v, A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_HORZ__SHIFT, A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_HORZ__MASK);
}
constexpr uint32_t A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_VERT(uint32_t v) {
    return field(v, A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_VERT__SHIFT, A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_VERT__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT = 0x8010;
inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT__STRIDE = 6;
inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT_XOFFSET = 0x8010;
inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT_XSCALE = 0x8011;
inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT_YOFFSET = 0x8012;
inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT_YSCALE = 0x8013;
inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT_ZOFFSET = 0x8014;
inline constexpr uint32_t REG_A6XX_GRAS_CL_VPORT_ZSCALE = 0x8015;

inline constexpr uint32_t REG_A6XX_GRAS_CL_Z_CLAMP = 0x8070;
inline constexpr uint32_t REG_A6XX_GRAS_CL_Z_CLAMP__STRIDE = 2;
inline constexpr uint32_t REG_A6XX_GRAS_CL_Z_CLAMP_MIN = 0x8070;
inline constexpr uint32_t REG_A6XX_GRAS_CL_Z_CLAMP_MAX = 0x8071;

inline constexpr uint32_t REG_A6XX_GRAS_SU_CNTL = 0x8090;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_CULL_FRONT = 0x00000001;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_CULL_BACK = 0x00000002;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_FRONT_CW = 0x00000004;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_LINEHALFWIDTH__MASK = 0x000007f8;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_LINEHALFWIDTH__SHIFT = 3;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_LINEHALFWIDTH__MUL = 4;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_POLY_OFFSET = 0x00000800;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_UNK12 = 0x00001000;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_LINE_MODE__MASK = 0x00002000;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_LINE_MODE__SHIFT = 13;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_UNK15__MASK = 0x00018000;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_UNK15__SHIFT = 15;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_MULTIVIEW_ENABLE = 0x00020000;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_RENDERTARGETINDEXINCR = 0x00040000;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_VIEWPORTINDEXINCR = 0x00080000;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_UNK20__MASK = 0x00700000;
inline constexpr uint32_t A6XX_GRAS_SU_CNTL_UNK20__SHIFT = 20;
constexpr uint32_t A6XX_GRAS_SU_CNTL_LINEHALFWIDTH(uint32_t v) {
    return field(v, A6XX_GRAS_SU_CNTL_LINEHALFWIDTH__SHIFT, A6XX_GRAS_SU_CNTL_LINEHALFWIDTH__MASK);
}
constexpr uint32_t A6XX_GRAS_SU_CNTL_LINE_MODE(a5xx_line_mode v) {
    return field(v, A6XX_GRAS_SU_CNTL_LINE_MODE__SHIFT, A6XX_GRAS_SU_CNTL_LINE_MODE__MASK);
}
constexpr uint32_t A6XX_GRAS_SU_CNTL_UNK15(uint32_t v) {
    return field(v, A6XX_GRAS_SU_CNTL_UNK15__SHIFT, A6XX_GRAS_SU_CNTL_UNK15__MASK);
}
constexpr uint32_t A6XX_GRAS_SU_CNTL_UNK20(uint32_t v) {
    return field(v, A6XX_GRAS_SU_CNTL_UNK20__SHIFT, A6XX_GRAS_SU_CNTL_UNK20__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_SU_POINT_MINMAX = 0x8091;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MIN__MASK = 0x0000ffff;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MIN__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MIN__MUL = 16;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MAX__MASK = 0xffff0000;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MAX__SHIFT = 16;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MAX__MUL = 16;
constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MIN(uint32_t v) {
    return field(v, A6XX_GRAS_SU_POINT_MINMAX_MIN__SHIFT, A6XX_GRAS_SU_POINT_MINMAX_MIN__MASK);
}
constexpr uint32_t A6XX_GRAS_SU_POINT_MINMAX_MAX(uint32_t v) {
    return field(v, A6XX_GRAS_SU_POINT_MINMAX_MAX__SHIFT, A6XX_GRAS_SU_POINT_MINMAX_MAX__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_SU_POINT_SIZE = 0x8092;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_SIZE__MASK = 0x0000ffff;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_SIZE__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SU_POINT_SIZE__MUL = 16;
constexpr uint32_t A6XX_GRAS_SU_POINT_SIZE(uint32_t v) {
    return field(v, A6XX_GRAS_SU_POINT_SIZE__SHIFT, A6XX_GRAS_SU_POINT_SIZE__MASK);
}

inline constexpr uint32_t A6XX_GRAS_SU_DEPTH_PLANE_CNTL_Z_MODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_GRAS_SU_DEPTH_PLANE_CNTL_Z_MODE__SHIFT = 0;
constexpr uint32_t A6XX_GRAS_SU_DEPTH_PLANE_CNTL_Z_MODE(a6xx_ztest_mode v) {
    return field(v, A6XX_GRAS_SU_DEPTH_PLANE_CNTL_Z_MODE__SHIFT, A6XX_GRAS_SU_DEPTH_PLANE_CNTL_Z_MODE__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_SU_POLY_OFFSET_SCALE = 0x8095;
inline constexpr uint32_t REG_A6XX_GRAS_SU_POLY_OFFSET_OFFSET = 0x8096;
inline constexpr uint32_t REG_A6XX_GRAS_SU_POLY_OFFSET_OFFSET_CLAMP = 0x8097;

inline constexpr uint32_t REG_A6XX_GRAS_SU_DEPTH_BUFFER_INFO = 0x8098;
inline constexpr uint32_t A6XX_GRAS_SU_DEPTH_BUFFER_INFO_DEPTH_FORMAT__MASK = 0x00000007;
inline constexpr uint32_t A6XX_GRAS_SU_DEPTH_BUFFER_INFO_DEPTH_FORMAT__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SU_DEPTH_BUFFER_INFO_UNK3 = 0x00000008;
constexpr uint32_t A6XX_GRAS_SU_DEPTH_BUFFER_INFO_DEPTH_FORMAT(a6xx_depth_format v) {
    return field(v, A6XX_GRAS_SU_DEPTH_BUFFER_INFO_DEPTH_FORMAT__SHIFT, A6XX_GRAS_SU_DEPTH_BUFFER_INFO_DEPTH_FORMAT__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_SU_DEPTH_CNTL = 0x8114;
inline constexpr uint32_t A6XX_GRAS_SU_DEPTH_CNTL_Z_TEST_ENABLE = 0x00000001;

inline constexpr uint32_t REG_A6XX_GRAS_SU_STENCIL_CNTL = 0x8115;
inline constexpr uint32_t A6XX_GRAS_SU_STENCIL_CNTL_STENCIL_ENABLE = 0x00000001;

inline constexpr uint32_t A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE__MASK = 0x00000018;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE__SHIFT = 3;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_RASTER_MODE__MASK = 0x00000020;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_RASTER_MODE__SHIFT = 5;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_RASTER_DIRECTION__MASK = 0x000000c0;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_RASTER_DIRECTION__SHIFT = 6;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_SEQUENCED_THREAD_DISTRIBUTION__MASK = 0x00000100;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_SEQUENCED_THREAD_DISTRIBUTION__SHIFT = 8;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_ROTATION__MASK = 0x00000c00;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_ROTATION__SHIFT = 10;
inline constexpr uint32_t A6XX_GRAS_SC_CNTL_EARLYVIZOUTEN = 0x00001000;
constexpr uint32_t A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE(a6xx_single_prim_mode v) {
    return field(v, A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE__SHIFT, A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_CNTL_RASTER_MODE(uint32_t v) {
    return field(v, A6XX_GRAS_SC_CNTL_RASTER_MODE__SHIFT, A6XX_GRAS_SC_CNTL_RASTER_MODE__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_CNTL_RASTER_DIRECTION(uint32_t v) {
    return field(v, A6XX_GRAS_SC_CNTL_RASTER_DIRECTION__SHIFT, A6XX_GRAS_SC_CNTL_RASTER_DIRECTION__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_CNTL_SEQUENCED_THREAD_DISTRIBUTION(uint32_t v) {
    return field(v, A6XX_GRAS_SC_CNTL_SEQUENCED_THREAD_DISTRIBUTION__SHIFT, A6XX_GRAS_SC_CNTL_SEQUENCED_THREAD_DISTRIBUTION__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_CNTL_ROTATION(uint32_t v) {
    return field(v, A6XX_GRAS_SC_CNTL_ROTATION__SHIFT, A6XX_GRAS_SC_CNTL_ROTATION__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_BIN_CONTROL = 0x80a1;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINW__MASK = 0x0000003f;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINW__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINW__SCALE = 5;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINH__MASK = 0x00007f00;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINH__SHIFT = 8;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINH__SCALE = 4;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_RENDER_MODE__MASK = 0x001c0000;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_RENDER_MODE__SHIFT = 18;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_FORCE_LRZ_WRITE_DIS = 0x00200000;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BUFFERS_LOCATION__MASK = 0x00c00000;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BUFFERS_LOCATION__SHIFT = 22;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__MASK = 0x07000000;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__SHIFT = 24;
inline constexpr uint32_t A6XX_GRAS_BIN_CONTROL_UNK27 = 0x08000000;
constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINW(uint32_t v) {
    return field(v >> A6XX_GRAS_BIN_CONTROL_BINW__SCALE, A6XX_GRAS_BIN_CONTROL_BINW__SHIFT, A6XX_GRAS_BIN_CONTROL_BINW__MASK);
}
constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BINH(uint32_t v) {
    return field(v >> A6XX_GRAS_BIN_CONTROL_BINH__SCALE, A6XX_GRAS_BIN_CONTROL_BINH__SHIFT, A6XX_GRAS_BIN_CONTROL_BINH__MASK);
}
constexpr uint32_t A6XX_GRAS_BIN_CONTROL_RENDER_MODE(a6xx_render_mode v) {
    return field(v, A6XX_GRAS_BIN_CONTROL_RENDER_MODE__SHIFT, A6XX_GRAS_BIN_CONTROL_RENDER_MODE__MASK);
}
constexpr uint32_t A6XX_GRAS_BIN_CONTROL_BUFFERS_LOCATION(a6xx_buffers_location v) {
    return field(v, A6XX_GRAS_BIN_CONTROL_BUFFERS_LOCATION__SHIFT, A6XX_GRAS_BIN_CONTROL_BUFFERS_LOCATION__MASK);
}
constexpr uint32_t A6XX_GRAS_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK(a6xx_lrz_feedback_mask v) {
    return field(v, A6XX_GRAS_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__SHIFT, A6XX_GRAS_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_RAS_MSAA_CNTL = 0x80a2;
inline constexpr uint32_t A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES__MASK = 0x00000003;
inline constexpr uint32_t A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_RAS_MSAA_CNTL_UNK2 = 0x00000004;
inline constexpr uint32_t A6XX_GRAS_RAS_MSAA_CNTL_UNK3 = 0x00000008;
constexpr uint32_t A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES(a3xx_msaa_samples v) {
    return field(v, A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES__SHIFT, A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_DEST_MSAA_CNTL = 0x80a3;
inline constexpr uint32_t A6XX_GRAS_DEST_MSAA_CNTL_SAMPLES__MASK = 0x00000003;
inline constexpr uint32_t A6XX_GRAS_DEST_MSAA_CNTL_SAMPLES__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_DEST_MSAA_CNTL_MSAA_DISABLE = 0x00000004;
constexpr uint32_t A6XX_GRAS_DEST_MSAA_CNTL_SAMPLES(a3xx_msaa_samples v) {
    return field(v, A6XX_GRAS_DEST_MSAA_CNTL_SAMPLES__SHIFT, A6XX_GRAS_DEST_MSAA_CNTL_SAMPLES__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_SAMPLE_CONFIG = 0x80a4;
inline constexpr uint32_t A6XX_GRAS_SAMPLE_CONFIG_UNK0 = 0x00000001;
inline constexpr uint32_t A6XX_GRAS_SAMPLE_CONFIG_LOCATION_ENABLE = 0x00000002;

inline constexpr uint32_t REG_A6XX_GRAS_SC_SCREEN_SCISSOR = 0x80b0;
inline constexpr uint32_t REG_A6XX_GRAS_SC_SCREEN_SCISSOR__STRIDE = 2;
inline constexpr uint32_t REG_A6XX_GRAS_SC_SCREEN_SCISSOR_TL = 0x80b0;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_TL_X__MASK = 0x0000ffff;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_TL_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y__MASK = 0xffff0000;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_TL_X(uint32_t v) {
    return field(v, A6XX_GRAS_SC_SCREEN_SCISSOR_TL_X__SHIFT, A6XX_GRAS_SC_SCREEN_SCISSOR_TL_X__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y(uint32_t v) {
    return field(v, A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y__SHIFT, A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y__MASK);
}
inline constexpr uint32_t REG_A6XX_GRAS_SC_SCREEN_SCISSOR_BR = 0x80b1;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_BR_X__MASK = 0x0000ffff;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_BR_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_BR_Y__MASK = 0xffff0000;
inline constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_BR_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_BR_X(uint32_t v) {
    return field(v, A6XX_GRAS_SC_SCREEN_SCISSOR_BR_X__SHIFT, A6XX_GRAS_SC_SCREEN_SCISSOR_BR_X__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_SCREEN_SCISSOR_BR_Y(uint32_t v) {
    return field(v, A6XX_GRAS_SC_SCREEN_SCISSOR_BR_Y__SHIFT, A6XX_GRAS_SC_SCREEN_SCISSOR_BR_Y__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_SC_VIEWPORT_SCISSOR = 0x80d0;
inline constexpr uint32_t REG_A6XX_GRAS_SC_VIEWPORT_SCISSOR__STRIDE = 2;
inline constexpr uint32_t REG_A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL = 0x80d0;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_X__MASK = 0x0000ffff;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_Y__MASK = 0xffff0000;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_X(uint32_t v) {
    return field(v, A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_X__SHIFT, A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_X__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_Y(uint32_t v) {
    return field(v, A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_Y__SHIFT, A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_Y__MASK);
}
inline constexpr uint32_t REG_A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR = 0x80d1;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_X__MASK = 0x0000ffff;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_Y__MASK = 0xffff0000;
inline constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_X(uint32_t v) {
    return field(v, A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_X__SHIFT, A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_X__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_Y(uint32_t v) {
    return field(v, A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_Y__SHIFT, A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_Y__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_SC_WINDOW_SCISSOR_TL = 0x80f0;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X(uint32_t v) {
    return field(v, A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X__SHIFT, A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y(uint32_t v) {
    return field(v, A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__SHIFT, A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK);
}
inline constexpr uint32_t REG_A6XX_GRAS_SC_WINDOW_SCISSOR_BR = 0x80f1;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_BR_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_BR_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_BR_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_BR_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_BR_X(uint32_t v) {
    return field(v, A6XX_GRAS_SC_WINDOW_SCISSOR_BR_X__SHIFT, A6XX_GRAS_SC_WINDOW_SCISSOR_BR_X__MASK);
}
constexpr uint32_t A6XX_GRAS_SC_WINDOW_SCISSOR_BR_Y(uint32_t v) {
    return field(v, A6XX_GRAS_SC_WINDOW_SCISSOR_BR_Y__SHIFT, A6XX_GRAS_SC_WINDOW_SCISSOR_BR_Y__MASK);
}

inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_LRZ_WRITE = 0x00000002;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_GREATER = 0x00000004;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_FC_ENABLE = 0x00000008;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_Z_TEST_ENABLE = 0x00000010;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_Z_BOUNDS_ENABLE = 0x00000020;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_DIR__MASK = 0x000000c0;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_DIR__SHIFT = 6;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_DIR_WRITE = 0x00000100;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_DISABLE_ON_WRONG_DIR = 0x00000200;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_Z_FUNC__MASK = 0x00003800;
inline constexpr uint32_t A6XX_GRAS_LRZ_CNTL_Z_FUNC__SHIFT = 11;
constexpr uint32_t A6XX_GRAS_LRZ_CNTL_DIR(uint32_t v) {
    return field(v, A6XX_GRAS_LRZ_CNTL_DIR__SHIFT, A6XX_GRAS_LRZ_CNTL_DIR__MASK);
}
constexpr uint32_t A6XX_GRAS_LRZ_CNTL_Z_FUNC(adreno_compare_func v) {
    return field(v, A6XX_GRAS_LRZ_CNTL_Z_FUNC__SHIFT, A6XX_GRAS_LRZ_CNTL_Z_FUNC__MASK);
}

inline constexpr uint32_t A6XX_GRAS_LRZ_PS_INPUT_CNTL_FRAGCOORDSAMPLEMODE__MASK = 0x00000006;
inline constexpr uint32_t A6XX_GRAS_LRZ_PS_INPUT_CNTL_FRAGCOORDSAMPLEMODE__SHIFT = 1;
constexpr uint32_t A6XX_GRAS_LRZ_PS_INPUT_CNTL_FRAGCOORDSAMPLEMODE(a6xx_fragcoord_sample_mode v) {
    return field(v, A6XX_GRAS_LRZ_PS_INPUT_CNTL_FRAGCOORDSAMPLEMODE__SHIFT, A6XX_GRAS_LRZ_PS_INPUT_CNTL_FRAGCOORDSAMPLEMODE__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_LRZ_MRT_BUF_INFO_0 = 0x8102;
inline constexpr uint32_t A6XX_GRAS_LRZ_MRT_BUF_INFO_0_COLOR_FORMAT__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_GRAS_LRZ_MRT_BUF_INFO_0_COLOR_FORMAT__SHIFT = 0;
constexpr uint32_t A6XX_GRAS_LRZ_MRT_BUF_INFO_0_COLOR_FORMAT(a6xx_format v) {
    return field(v, A6XX_GRAS_LRZ_MRT_BUF_INFO_0_COLOR_FORMAT__SHIFT, A6XX_GRAS_LRZ_MRT_BUF_INFO_0_COLOR_FORMAT__MASK);
}

inline constexpr uint32_t REG_A6XX_GRAS_LRZ_BUFFER_BASE = 0x8103;
inline constexpr uint32_t REG_A6XX_GRAS_LRZ_BUFFER_PITCH = 0x8105;
inline constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_PITCH__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_PITCH__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_PITCH__SCALE = 5;
inline constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_ARRAY_PITCH__MASK = 0x1ffffc00;
inline constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_ARRAY_PITCH__SHIFT = 10;
inline constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_ARRAY_PITCH__SCALE = 8;
constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_PITCH(uint32_t v) {
    return field(v >> A6XX_GRAS_LRZ_BUFFER_PITCH_PITCH__SCALE, A6XX_GRAS_LRZ_BUFFER_PITCH_PITCH__SHIFT, A6XX_GRAS_LRZ_BUFFER_PITCH_PITCH__MASK);
}
constexpr uint32_t A6XX_GRAS_LRZ_BUFFER_PITCH_ARRAY_PITCH(uint32_t v) {
    return field(v >> A6XX_GRAS_LRZ_BUFFER_PITCH_ARRAY_PITCH__SCALE, A6XX_GRAS_LRZ_BUFFER_PITCH_ARRAY_PITCH__SHIFT, A6XX_GRAS_LRZ_BUFFER_PITCH_ARRAY_PITCH__MASK);
}
inline constexpr uint32_t REG_A6XX_GRAS_LRZ_FAST_CLEAR_BUFFER_BASE = 0x8106;

inline constexpr uint32_t REG_A6XX_GRAS_2D_RESOLVE_CNTL_1 = 0x840a;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_1_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_1_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_1_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_1_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_1_X(uint32_t v) {
    return field(v, A6XX_GRAS_2D_RESOLVE_CNTL_1_X__SHIFT, A6XX_GRAS_2D_RESOLVE_CNTL_1_X__MASK);
}
constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_1_Y(uint32_t v) {
    return field(v, A6XX_GRAS_2D_RESOLVE_CNTL_1_Y__SHIFT, A6XX_GRAS_2D_RESOLVE_CNTL_1_Y__MASK);
}
inline constexpr uint32_t REG_A6XX_GRAS_2D_RESOLVE_CNTL_2 = 0x840b;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_2_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_2_X__SHIFT = 0;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_2_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_2_Y__SHIFT = 16;
constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_2_X(uint32_t v) {
    return field(v, A6XX_GRAS_2D_RESOLVE_CNTL_2_X__SHIFT, A6XX_GRAS_2D_RESOLVE_CNTL_2_X__MASK);
}
constexpr uint32_t A6XX_GRAS_2D_RESOLVE_CNTL_2_Y(uint32_t v) {
    return field(v, A6XX_GRAS_2D_RESOLVE_CNTL_2_Y__SHIFT, A6XX_GRAS_2D_RESOLVE_CNTL_2_Y__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_BIN_CONTROL = 0x8800;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BINW__MASK = 0x0000003f;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BINW__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BINW__SCALE = 5;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BINH__MASK = 0x00007f00;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BINH__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BINH__SCALE = 4;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_RENDER_MODE__MASK = 0x001c0000;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_RENDER_MODE__SHIFT = 18;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_FORCE_LRZ_WRITE_DIS = 0x00200000;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BUFFERS_LOCATION__MASK = 0x00c00000;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_BUFFERS_LOCATION__SHIFT = 22;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__MASK = 0x07000000;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__SHIFT = 24;
constexpr uint32_t A6XX_RB_BIN_CONTROL_BINW(uint32_t v) {
    return field(v >> A6XX_RB_BIN_CONTROL_BINW__SCALE, A6XX_RB_BIN_CONTROL_BINW__SHIFT, A6XX_RB_BIN_CONTROL_BINW__MASK);
}
constexpr uint32_t A6XX_RB_BIN_CONTROL_BINH(uint32_t v) {
    return field(v >> A6XX_RB_BIN_CONTROL_BINH__SCALE, A6XX_RB_BIN_CONTROL_BINH__SHIFT, A6XX_RB_BIN_CONTROL_BINH__MASK);
}
constexpr uint32_t A6XX_RB_BIN_CONTROL_RENDER_MODE(a6xx_render_mode v) {
    return field(v, A6XX_RB_BIN_CONTROL_RENDER_MODE__SHIFT, A6XX_RB_BIN_CONTROL_RENDER_MODE__MASK);
}
constexpr uint32_t A6XX_RB_BIN_CONTROL_BUFFERS_LOCATION(a6xx_buffers_location v) {
    return field(v, A6XX_RB_BIN_CONTROL_BUFFERS_LOCATION__SHIFT, A6XX_RB_BIN_CONTROL_BUFFERS_LOCATION__MASK);
}
constexpr uint32_t A6XX_RB_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK(a6xx_lrz_feedback_mask v) {
    return field(v, A6XX_RB_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__SHIFT, A6XX_RB_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_BIN_CONTROL2 = 0x88d3;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINW__MASK = 0x0000003f;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINW__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINW__SCALE = 5;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINH__MASK = 0x00007f00;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINH__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINH__SCALE = 4;
constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINW(uint32_t v) {
    return field(v >> A6XX_RB_BIN_CONTROL2_BINW__SCALE, A6XX_RB_BIN_CONTROL2_BINW__SHIFT, A6XX_RB_BIN_CONTROL2_BINW__MASK);
}
constexpr uint32_t A6XX_RB_BIN_CONTROL2_BINH(uint32_t v) {
    return field(v >> A6XX_RB_BIN_CONTROL2_BINH__SCALE, A6XX_RB_BIN_CONTROL2_BINH__SHIFT, A6XX_RB_BIN_CONTROL2_BINH__MASK);
}

enum a6xx_blit_event_type : uint32_t {
    BLIT_EVENT_STORE = 0,
    BLIT_EVENT_STORE_AND_CLEAR = 1,
    BLIT_EVENT_CLEAR = 2,
    BLIT_EVENT_LOAD = 3,
};
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_88D0 = 0x88d0;
inline constexpr uint32_t REG_A6XX_RB_BLIT_SCISSOR_TL = 0x88d1;
inline constexpr uint32_t REG_A6XX_RB_BLIT_SCISSOR_BR = 0x88d2;
inline constexpr uint32_t REG_A6XX_RB_BLIT_BASE_GMEM = 0x88d6;
inline constexpr uint32_t REG_A6XX_RB_BLIT_DST_INFO = 0x88d7;
inline constexpr uint32_t A6XX_RB_BLIT_DST_INFO_TILE_MODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_RB_BLIT_DST_INFO_TILE_MODE__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_BLIT_DST_INFO_COLOR_SWAP__MASK = 0x00000060;
inline constexpr uint32_t A6XX_RB_BLIT_DST_INFO_COLOR_SWAP__SHIFT = 5;
inline constexpr uint32_t A6XX_RB_BLIT_DST_INFO_COLOR_FORMAT__MASK = 0x00007f80;
inline constexpr uint32_t A6XX_RB_BLIT_DST_INFO_COLOR_FORMAT__SHIFT = 7;
inline constexpr uint32_t REG_A6XX_RB_BLIT_DST = 0x88d8;
inline constexpr uint32_t REG_A6XX_RB_BLIT_DST_PITCH = 0x88da;
inline constexpr uint32_t REG_A6XX_RB_BLIT_FLAG_DST = 0x88dc;
inline constexpr uint32_t REG_A6XX_RB_BLIT_FLAG_DST_PITCH = 0x88de;
inline constexpr uint32_t A6XX_RB_BLIT_DST_INFO_FLAGS = 0x00000004;
constexpr uint32_t A6XX_RB_BLIT_FLAG_DST_PITCH_PITCH(uint32_t v) { return (v >> 6) & 0x7ffu; }
constexpr uint32_t A6XX_RB_BLIT_FLAG_DST_PITCH_ARRAY_PITCH(uint32_t v) { return ((v >> 7) << 11) & 0x0ffff800u; }
inline constexpr uint32_t REG_A6XX_RB_BLIT_INFO = 0x88e3;
inline constexpr uint32_t A6XX_RB_BLIT_INFO_TYPE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_RB_BLIT_INFO_TYPE__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_BLIT_INFO_SAMPLE_0 = 0x00000004;
constexpr uint32_t rbBlitDstInfo(a6xx_format fmt, a6xx_tile_mode tile, a3xx_color_swap swap) {
    return field(tile, A6XX_RB_BLIT_DST_INFO_TILE_MODE__SHIFT, A6XX_RB_BLIT_DST_INFO_TILE_MODE__MASK) |
           field(swap, A6XX_RB_BLIT_DST_INFO_COLOR_SWAP__SHIFT, A6XX_RB_BLIT_DST_INFO_COLOR_SWAP__MASK) |
           field(fmt, A6XX_RB_BLIT_DST_INFO_COLOR_FORMAT__SHIFT, A6XX_RB_BLIT_DST_INFO_COLOR_FORMAT__MASK);
}
inline constexpr uint32_t A6XX_RB_BLIT_INFO_CLEAR_MASK__MASK = 0x000000f0;
inline constexpr uint32_t A6XX_RB_BLIT_INFO_CLEAR_MASK__SHIFT = 4;
inline constexpr uint32_t REG_A6XX_RB_BLIT_CLEAR_COLOR_DW0 = 0x88df;
constexpr uint32_t rbBlitInfo(a6xx_blit_event_type type, bool sample0, uint32_t clearMask = 0) {
    return field(type, A6XX_RB_BLIT_INFO_TYPE__SHIFT, A6XX_RB_BLIT_INFO_TYPE__MASK) | (sample0 ? A6XX_RB_BLIT_INFO_SAMPLE_0 : 0u) |
           field(clearMask, A6XX_RB_BLIT_INFO_CLEAR_MASK__SHIFT, A6XX_RB_BLIT_INFO_CLEAR_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_RENDER_CNTL = 0x8801;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_CCUSINGLECACHELINESIZE__MASK = 0x00000038;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_CCUSINGLECACHELINESIZE__SHIFT = 3;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_EARLYVIZOUTEN = 0x00000040;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_BINNING = 0x00000080;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_UNK8__MASK = 0x00000700;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_UNK8__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_RASTER_MODE__MASK = 0x00000100;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_RASTER_MODE__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_RASTER_DIRECTION__MASK = 0x00000600;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_RASTER_DIRECTION__SHIFT = 9;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_CONSERVATIVERASEN = 0x00000800;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_INNERCONSERVATIVERASEN = 0x00001000;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_FLAG_DEPTH = 0x00004000;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_FLAG_MRTS__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_RB_RENDER_CNTL_FLAG_MRTS__SHIFT = 16;
constexpr uint32_t A6XX_RB_RENDER_CNTL_CCUSINGLECACHELINESIZE(uint32_t v) {
    return field(v, A6XX_RB_RENDER_CNTL_CCUSINGLECACHELINESIZE__SHIFT, A6XX_RB_RENDER_CNTL_CCUSINGLECACHELINESIZE__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_CNTL_UNK8(uint32_t v) {
    return field(v, A6XX_RB_RENDER_CNTL_UNK8__SHIFT, A6XX_RB_RENDER_CNTL_UNK8__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_CNTL_RASTER_MODE(uint32_t v) {
    return field(v, A6XX_RB_RENDER_CNTL_RASTER_MODE__SHIFT, A6XX_RB_RENDER_CNTL_RASTER_MODE__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_CNTL_RASTER_DIRECTION(uint32_t v) {
    return field(v, A6XX_RB_RENDER_CNTL_RASTER_DIRECTION__SHIFT, A6XX_RB_RENDER_CNTL_RASTER_DIRECTION__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_CNTL_FLAG_MRTS(uint32_t v) {
    return field(v, A6XX_RB_RENDER_CNTL_FLAG_MRTS__SHIFT, A6XX_RB_RENDER_CNTL_FLAG_MRTS__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_RAS_MSAA_CNTL = 0x8802;
inline constexpr uint32_t A6XX_RB_RAS_MSAA_CNTL_SAMPLES__MASK = 0x00000003;
inline constexpr uint32_t A6XX_RB_RAS_MSAA_CNTL_SAMPLES__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_RAS_MSAA_CNTL_UNK2 = 0x00000004;
inline constexpr uint32_t A6XX_RB_RAS_MSAA_CNTL_UNK3 = 0x00000008;
constexpr uint32_t A6XX_RB_RAS_MSAA_CNTL_SAMPLES(a3xx_msaa_samples v) {
    return field(v, A6XX_RB_RAS_MSAA_CNTL_SAMPLES__SHIFT, A6XX_RB_RAS_MSAA_CNTL_SAMPLES__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_DEST_MSAA_CNTL = 0x8803;
inline constexpr uint32_t A6XX_RB_DEST_MSAA_CNTL_SAMPLES__MASK = 0x00000003;
inline constexpr uint32_t A6XX_RB_DEST_MSAA_CNTL_SAMPLES__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_DEST_MSAA_CNTL_MSAA_DISABLE = 0x00000004;
constexpr uint32_t A6XX_RB_DEST_MSAA_CNTL_SAMPLES(a3xx_msaa_samples v) {
    return field(v, A6XX_RB_DEST_MSAA_CNTL_SAMPLES__SHIFT, A6XX_RB_DEST_MSAA_CNTL_SAMPLES__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_SAMPLE_CONFIG = 0x8804;
inline constexpr uint32_t A6XX_RB_SAMPLE_CONFIG_UNK0 = 0x00000001;
inline constexpr uint32_t A6XX_RB_SAMPLE_CONFIG_LOCATION_ENABLE = 0x00000002;
inline constexpr uint32_t REG_A6XX_RB_BLIT_GMEM_MSAA_CNTL = 0x88d5;
inline constexpr uint32_t A6XX_RB_BLIT_GMEM_MSAA_CNTL_SAMPLES__MASK = 0x00000018;
inline constexpr uint32_t A6XX_RB_BLIT_GMEM_MSAA_CNTL_SAMPLES__SHIFT = 3;
constexpr uint32_t A6XX_RB_BLIT_GMEM_MSAA_CNTL_SAMPLES(a3xx_msaa_samples v) {
    return field(v, A6XX_RB_BLIT_GMEM_MSAA_CNTL_SAMPLES__SHIFT, A6XX_RB_BLIT_GMEM_MSAA_CNTL_SAMPLES__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_RENDER_CONTROL0 = 0x8809;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_IJ_PERSP_PIXEL = 0x00000001;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_IJ_PERSP_CENTROID = 0x00000002;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_IJ_PERSP_SAMPLE = 0x00000004;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_IJ_LINEAR_PIXEL = 0x00000008;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_IJ_LINEAR_CENTROID = 0x00000010;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_IJ_LINEAR_SAMPLE = 0x00000020;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_COORD_MASK__MASK = 0x000003c0;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_COORD_MASK__SHIFT = 6;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL0_UNK10 = 0x00000400;
constexpr uint32_t A6XX_RB_RENDER_CONTROL0_COORD_MASK(uint32_t v) {
    return field(v, A6XX_RB_RENDER_CONTROL0_COORD_MASK__SHIFT, A6XX_RB_RENDER_CONTROL0_COORD_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_RENDER_CONTROL1 = 0x880a;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_SAMPLEMASK = 0x00000001;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_POSTDEPTHCOVERAGE = 0x00000002;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_FACENESS = 0x00000004;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_SAMPLEID = 0x00000008;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_FRAGCOORDSAMPLEMODE__MASK = 0x00000030;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_FRAGCOORDSAMPLEMODE__SHIFT = 4;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_CENTERRHW = 0x00000040;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_LINELENGTHEN = 0x00000080;
inline constexpr uint32_t A6XX_RB_RENDER_CONTROL1_FOVEATION = 0x00000100;
constexpr uint32_t A6XX_RB_RENDER_CONTROL1_FRAGCOORDSAMPLEMODE(a6xx_fragcoord_sample_mode v) {
    return field(v, A6XX_RB_RENDER_CONTROL1_FRAGCOORDSAMPLEMODE__SHIFT, A6XX_RB_RENDER_CONTROL1_FRAGCOORDSAMPLEMODE__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_FS_OUTPUT_CNTL0 = 0x880b;
inline constexpr uint32_t A6XX_RB_FS_OUTPUT_CNTL0_DUAL_COLOR_IN_ENABLE = 0x00000001;
inline constexpr uint32_t A6XX_RB_FS_OUTPUT_CNTL0_FRAG_WRITES_Z = 0x00000002;
inline constexpr uint32_t A6XX_RB_FS_OUTPUT_CNTL0_FRAG_WRITES_SAMPMASK = 0x00000004;
inline constexpr uint32_t A6XX_RB_FS_OUTPUT_CNTL0_FRAG_WRITES_STENCILREF = 0x00000008;

inline constexpr uint32_t REG_A6XX_RB_FS_OUTPUT_CNTL1 = 0x880c;
inline constexpr uint32_t A6XX_RB_FS_OUTPUT_CNTL1_MRT__MASK = 0x0000000f;
inline constexpr uint32_t A6XX_RB_FS_OUTPUT_CNTL1_MRT__SHIFT = 0;
constexpr uint32_t A6XX_RB_FS_OUTPUT_CNTL1_MRT(uint32_t v) {
    return field(v, A6XX_RB_FS_OUTPUT_CNTL1_MRT__SHIFT, A6XX_RB_FS_OUTPUT_CNTL1_MRT__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_RENDER_COMPONENTS = 0x880d;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT0__MASK = 0x0000000f;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT0__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT1__MASK = 0x000000f0;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT1__SHIFT = 4;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT2__MASK = 0x00000f00;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT2__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT3__MASK = 0x0000f000;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT3__SHIFT = 12;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT4__MASK = 0x000f0000;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT4__SHIFT = 16;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT5__MASK = 0x00f00000;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT5__SHIFT = 20;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT6__MASK = 0x0f000000;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT6__SHIFT = 24;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT7__MASK = 0xf0000000;
inline constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT7__SHIFT = 28;
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT0(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT0__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT0__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT1(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT1__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT1__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT2(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT2__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT2__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT3(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT3__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT3__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT4(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT4__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT4__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT5(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT5__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT5__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT6(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT6__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT6__MASK);
}
constexpr uint32_t A6XX_RB_RENDER_COMPONENTS_RT7(uint32_t v) {
    return field(v, A6XX_RB_RENDER_COMPONENTS_RT7__SHIFT, A6XX_RB_RENDER_COMPONENTS_RT7__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_DITHER_CNTL = 0x880e;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT0__MASK = 0x00000003;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT0__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT1__MASK = 0x0000000c;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT1__SHIFT = 2;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT2__MASK = 0x00000030;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT2__SHIFT = 4;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT3__MASK = 0x000000c0;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT3__SHIFT = 6;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT4__MASK = 0x00000300;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT4__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT5__MASK = 0x00000c00;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT5__SHIFT = 10;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT6__MASK = 0x00003000;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT6__SHIFT = 12;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT7__MASK = 0x0000c000;
inline constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT7__SHIFT = 14;
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT0(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT0__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT0__MASK);
}
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT1(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT1__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT1__MASK);
}
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT2(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT2__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT2__MASK);
}
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT3(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT3__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT3__MASK);
}
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT4(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT4__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT4__MASK);
}
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT5(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT5__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT5__MASK);
}
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT6(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT6__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT6__MASK);
}
constexpr uint32_t A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT7(adreno_rb_dither_mode v) {
    return field(v, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT7__SHIFT, A6XX_RB_DITHER_CNTL_DITHER_MODE_MRT7__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_SRGB_CNTL = 0x880f;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT0 = 0x00000001;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT1 = 0x00000002;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT2 = 0x00000004;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT3 = 0x00000008;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT4 = 0x00000010;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT5 = 0x00000020;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT6 = 0x00000040;
inline constexpr uint32_t A6XX_RB_SRGB_CNTL_SRGB_MRT7 = 0x00000080;

inline constexpr uint32_t REG_A6XX_RB_SAMPLE_CNTL = 0x8810;
inline constexpr uint32_t A6XX_RB_SAMPLE_CNTL_PER_SAMP_MODE = 0x00000001;

inline constexpr uint32_t REG_A6XX_RB_SAMPLE_COUNT_CONTROL = 0x8891;
inline constexpr uint32_t A6XX_RB_SAMPLE_COUNT_CONTROL_DISABLE = 0x00000001;
inline constexpr uint32_t A6XX_RB_SAMPLE_COUNT_CONTROL_COPY = 0x00000002;
inline constexpr uint32_t REG_A6XX_RB_SAMPLE_COUNT_ADDR = 0x8927;
inline constexpr uint32_t CP_MEM_TO_MEM_0_NEG_C = 0x00000004;
inline constexpr uint32_t CP_MEM_TO_MEM_0_DOUBLE = 0x20000000;

inline constexpr uint32_t A6XX_RB_DEPTH_PLANE_CNTL_Z_MODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_RB_DEPTH_PLANE_CNTL_Z_MODE__SHIFT = 0;
constexpr uint32_t A6XX_RB_DEPTH_PLANE_CNTL_Z_MODE(a6xx_ztest_mode v) {
    return field(v, A6XX_RB_DEPTH_PLANE_CNTL_Z_MODE__SHIFT, A6XX_RB_DEPTH_PLANE_CNTL_Z_MODE__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_DEPTH_CNTL = 0x8871;
inline constexpr uint32_t A6XX_RB_DEPTH_CNTL_Z_TEST_ENABLE = 0x00000001;
inline constexpr uint32_t A6XX_RB_DEPTH_CNTL_Z_WRITE_ENABLE = 0x00000002;
inline constexpr uint32_t A6XX_RB_DEPTH_CNTL_ZFUNC__MASK = 0x0000001c;
inline constexpr uint32_t A6XX_RB_DEPTH_CNTL_ZFUNC__SHIFT = 2;
inline constexpr uint32_t A6XX_RB_DEPTH_CNTL_Z_CLAMP_ENABLE = 0x00000020;
inline constexpr uint32_t A6XX_RB_DEPTH_CNTL_Z_READ_ENABLE = 0x00000040;
inline constexpr uint32_t A6XX_RB_DEPTH_CNTL_Z_BOUNDS_ENABLE = 0x00000080;
constexpr uint32_t A6XX_RB_DEPTH_CNTL_ZFUNC(adreno_compare_func v) {
    return field(v, A6XX_RB_DEPTH_CNTL_ZFUNC__SHIFT, A6XX_RB_DEPTH_CNTL_ZFUNC__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_DEPTH_BUFFER_INFO = 0x8872;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT__MASK = 0x00000007;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_INFO_UNK3__MASK = 0x00000018;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_INFO_UNK3__SHIFT = 3;
constexpr uint32_t A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT(a6xx_depth_format v) {
    return field(v, A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT__SHIFT, A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT__MASK);
}
constexpr uint32_t A6XX_RB_DEPTH_BUFFER_INFO_UNK3(uint32_t v) {
    return field(v, A6XX_RB_DEPTH_BUFFER_INFO_UNK3__SHIFT, A6XX_RB_DEPTH_BUFFER_INFO_UNK3__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_DEPTH_BUFFER_PITCH = 0x8873;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_PITCH__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_PITCH__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_PITCH__SCALE = 6;
constexpr uint32_t A6XX_RB_DEPTH_BUFFER_PITCH(uint32_t v) {
    return field(v >> A6XX_RB_DEPTH_BUFFER_PITCH__SCALE, A6XX_RB_DEPTH_BUFFER_PITCH__SHIFT, A6XX_RB_DEPTH_BUFFER_PITCH__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH = 0x8874;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH__MASK = 0x0fffffff;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH__SCALE = 6;
constexpr uint32_t A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH(uint32_t v) {
    return field(v >> A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH__SCALE, A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH__SHIFT, A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_DEPTH_FLAG_BUFFER_BASE = 0x8900;
inline constexpr uint32_t REG_A6XX_RB_DEPTH_BUFFER_BASE = 0x8875;
inline constexpr uint32_t REG_A6XX_RB_DEPTH_BUFFER_BASE_GMEM = 0x8877;

inline constexpr uint32_t REG_A6XX_RB_Z_BOUNDS_MIN = 0x8878;
inline constexpr uint32_t REG_A6XX_RB_Z_BOUNDS_MAX = 0x8879;

inline constexpr uint32_t REG_A6XX_RB_STENCIL_CONTROL = 0x8880;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_STENCIL_ENABLE = 0x00000001;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_STENCIL_ENABLE_BF = 0x00000002;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_STENCIL_READ = 0x00000004;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FUNC__MASK = 0x00000700;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FUNC__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FAIL__MASK = 0x00003800;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FAIL__SHIFT = 11;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZPASS__MASK = 0x0001c000;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZPASS__SHIFT = 14;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZFAIL__MASK = 0x000e0000;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZFAIL__SHIFT = 17;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FUNC_BF__MASK = 0x00700000;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FUNC_BF__SHIFT = 20;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FAIL_BF__MASK = 0x03800000;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FAIL_BF__SHIFT = 23;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZPASS_BF__MASK = 0x1c000000;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZPASS_BF__SHIFT = 26;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZFAIL_BF__MASK = 0xe0000000;
inline constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZFAIL_BF__SHIFT = 29;
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FUNC(adreno_compare_func v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_FUNC__SHIFT, A6XX_RB_STENCIL_CONTROL_FUNC__MASK);
}
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FAIL(adreno_stencil_op v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_FAIL__SHIFT, A6XX_RB_STENCIL_CONTROL_FAIL__MASK);
}
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZPASS(adreno_stencil_op v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_ZPASS__SHIFT, A6XX_RB_STENCIL_CONTROL_ZPASS__MASK);
}
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZFAIL(adreno_stencil_op v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_ZFAIL__SHIFT, A6XX_RB_STENCIL_CONTROL_ZFAIL__MASK);
}
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FUNC_BF(adreno_compare_func v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_FUNC_BF__SHIFT, A6XX_RB_STENCIL_CONTROL_FUNC_BF__MASK);
}
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_FAIL_BF(adreno_stencil_op v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_FAIL_BF__SHIFT, A6XX_RB_STENCIL_CONTROL_FAIL_BF__MASK);
}
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZPASS_BF(adreno_stencil_op v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_ZPASS_BF__SHIFT, A6XX_RB_STENCIL_CONTROL_ZPASS_BF__MASK);
}
constexpr uint32_t A6XX_RB_STENCIL_CONTROL_ZFAIL_BF(adreno_stencil_op v) {
    return field(v, A6XX_RB_STENCIL_CONTROL_ZFAIL_BF__SHIFT, A6XX_RB_STENCIL_CONTROL_ZFAIL_BF__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_STENCIL_INFO = 0x8881;
inline constexpr uint32_t A6XX_RB_STENCIL_INFO_SEPARATE_STENCIL = 0x00000001;
inline constexpr uint32_t A6XX_RB_STENCIL_INFO_UNK1 = 0x00000002;

inline constexpr uint32_t REG_A6XX_RB_STENCILREF = 0x8887;
inline constexpr uint32_t A6XX_RB_STENCILREF_REF__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_RB_STENCILREF_REF__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_STENCILREF_BFREF__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_RB_STENCILREF_BFREF__SHIFT = 8;
constexpr uint32_t A6XX_RB_STENCILREF_REF(uint32_t v) {
    return field(v, A6XX_RB_STENCILREF_REF__SHIFT, A6XX_RB_STENCILREF_REF__MASK);
}
constexpr uint32_t A6XX_RB_STENCILREF_BFREF(uint32_t v) {
    return field(v, A6XX_RB_STENCILREF_BFREF__SHIFT, A6XX_RB_STENCILREF_BFREF__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_STENCILMASK = 0x8888;
inline constexpr uint32_t A6XX_RB_STENCILMASK_MASK__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_RB_STENCILMASK_MASK__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_STENCILMASK_BFMASK__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_RB_STENCILMASK_BFMASK__SHIFT = 8;
constexpr uint32_t A6XX_RB_STENCILMASK_MASK(uint32_t v) {
    return field(v, A6XX_RB_STENCILMASK_MASK__SHIFT, A6XX_RB_STENCILMASK_MASK__MASK);
}
constexpr uint32_t A6XX_RB_STENCILMASK_BFMASK(uint32_t v) {
    return field(v, A6XX_RB_STENCILMASK_BFMASK__SHIFT, A6XX_RB_STENCILMASK_BFMASK__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_STENCILWRMASK = 0x8889;
inline constexpr uint32_t A6XX_RB_STENCILWRMASK_WRMASK__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_RB_STENCILWRMASK_WRMASK__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_STENCILWRMASK_BFWRMASK__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_RB_STENCILWRMASK_BFWRMASK__SHIFT = 8;
constexpr uint32_t A6XX_RB_STENCILWRMASK_WRMASK(uint32_t v) {
    return field(v, A6XX_RB_STENCILWRMASK_WRMASK__SHIFT, A6XX_RB_STENCILWRMASK_WRMASK__MASK);
}
constexpr uint32_t A6XX_RB_STENCILWRMASK_BFWRMASK(uint32_t v) {
    return field(v, A6XX_RB_STENCILWRMASK_BFWRMASK__SHIFT, A6XX_RB_STENCILWRMASK_BFWRMASK__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_WINDOW_OFFSET = 0x8890;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET_X__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET_Y__SHIFT = 16;
constexpr uint32_t A6XX_RB_WINDOW_OFFSET_X(uint32_t v) {
    return field(v, A6XX_RB_WINDOW_OFFSET_X__SHIFT, A6XX_RB_WINDOW_OFFSET_X__MASK);
}
constexpr uint32_t A6XX_RB_WINDOW_OFFSET_Y(uint32_t v) {
    return field(v, A6XX_RB_WINDOW_OFFSET_Y__SHIFT, A6XX_RB_WINDOW_OFFSET_Y__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_WINDOW_OFFSET2 = 0x88d4;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET2_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET2_X__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET2_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_RB_WINDOW_OFFSET2_Y__SHIFT = 16;
constexpr uint32_t A6XX_RB_WINDOW_OFFSET2_X(uint32_t v) {
    return field(v, A6XX_RB_WINDOW_OFFSET2_X__SHIFT, A6XX_RB_WINDOW_OFFSET2_X__MASK);
}
constexpr uint32_t A6XX_RB_WINDOW_OFFSET2_Y(uint32_t v) {
    return field(v, A6XX_RB_WINDOW_OFFSET2_Y__SHIFT, A6XX_RB_WINDOW_OFFSET2_Y__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_Z_CLAMP_MIN = 0x88c0;
inline constexpr uint32_t REG_A6XX_RB_Z_CLAMP_MAX = 0x88c1;

inline constexpr uint32_t REG_A6XX_RB_BLEND_RED_F32 = 0x8860;
inline constexpr uint32_t REG_A6XX_RB_BLEND_GREEN_F32 = 0x8861;
inline constexpr uint32_t REG_A6XX_RB_BLEND_BLUE_F32 = 0x8862;
inline constexpr uint32_t REG_A6XX_RB_BLEND_ALPHA_F32 = 0x8863;

inline constexpr uint32_t REG_A6XX_RB_BLEND_CNTL = 0x8865;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_ENABLE_BLEND__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_ENABLE_BLEND__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_INDEPENDENT_BLEND = 0x00000100;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_DUAL_COLOR_IN_ENABLE = 0x00000200;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_ALPHA_TO_COVERAGE = 0x00000400;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_ALPHA_TO_ONE = 0x00000800;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_SAMPLE_MASK__MASK = 0xffff0000;
inline constexpr uint32_t A6XX_RB_BLEND_CNTL_SAMPLE_MASK__SHIFT = 16;
constexpr uint32_t A6XX_RB_BLEND_CNTL_ENABLE_BLEND(uint32_t v) {
    return field(v, A6XX_RB_BLEND_CNTL_ENABLE_BLEND__SHIFT, A6XX_RB_BLEND_CNTL_ENABLE_BLEND__MASK);
}
constexpr uint32_t A6XX_RB_BLEND_CNTL_SAMPLE_MASK(uint32_t v) {
    return field(v, A6XX_RB_BLEND_CNTL_SAMPLE_MASK__SHIFT, A6XX_RB_BLEND_CNTL_SAMPLE_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_MRT = 0x8820;
inline constexpr uint32_t REG_A6XX_RB_MRT__STRIDE = 8;
inline constexpr uint32_t REG_A6XX_RB_MRT_CONTROL = 0x8820;
inline constexpr uint32_t A6XX_RB_MRT_CONTROL_BLEND = 0x00000001;
inline constexpr uint32_t A6XX_RB_MRT_CONTROL_BLEND2 = 0x00000002;
inline constexpr uint32_t A6XX_RB_MRT_CONTROL_ROP_ENABLE = 0x00000004;
inline constexpr uint32_t A6XX_RB_MRT_CONTROL_ROP_CODE__MASK = 0x00000078;
inline constexpr uint32_t A6XX_RB_MRT_CONTROL_ROP_CODE__SHIFT = 3;
inline constexpr uint32_t A6XX_RB_MRT_CONTROL_COMPONENT_ENABLE__MASK = 0x00000780;
inline constexpr uint32_t A6XX_RB_MRT_CONTROL_COMPONENT_ENABLE__SHIFT = 7;
constexpr uint32_t A6XX_RB_MRT_CONTROL_ROP_CODE(a3xx_rop_code v) {
    return field(v, A6XX_RB_MRT_CONTROL_ROP_CODE__SHIFT, A6XX_RB_MRT_CONTROL_ROP_CODE__MASK);
}
constexpr uint32_t A6XX_RB_MRT_CONTROL_COMPONENT_ENABLE(uint32_t v) {
    return field(v, A6XX_RB_MRT_CONTROL_COMPONENT_ENABLE__SHIFT, A6XX_RB_MRT_CONTROL_COMPONENT_ENABLE__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_MRT_BLEND_CONTROL = 0x8821;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR__MASK = 0x0000001f;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE__MASK = 0x000000e0;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE__SHIFT = 5;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR__MASK = 0x00001f00;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR__MASK = 0x001f0000;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR__SHIFT = 16;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_BLEND_OPCODE__MASK = 0x00e00000;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_BLEND_OPCODE__SHIFT = 21;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR__MASK = 0x1f000000;
inline constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR__SHIFT = 24;
constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR(adreno_rb_blend_factor v) {
    return field(v, A6XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR__SHIFT, A6XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR__MASK);
}
constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE(a3xx_rb_blend_opcode v) {
    return field(v, A6XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE__SHIFT, A6XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE__MASK);
}
constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR(adreno_rb_blend_factor v) {
    return field(v, A6XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR__SHIFT, A6XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR__MASK);
}
constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR(adreno_rb_blend_factor v) {
    return field(v, A6XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR__SHIFT, A6XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR__MASK);
}
constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_BLEND_OPCODE(a3xx_rb_blend_opcode v) {
    return field(v, A6XX_RB_MRT_BLEND_CONTROL_ALPHA_BLEND_OPCODE__SHIFT, A6XX_RB_MRT_BLEND_CONTROL_ALPHA_BLEND_OPCODE__MASK);
}
constexpr uint32_t A6XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR(adreno_rb_blend_factor v) {
    return field(v, A6XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR__SHIFT, A6XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_MRT_BUF_INFO = 0x8822;
inline constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE__MASK = 0x00000300;
inline constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_MRT_BUF_INFO_UNK10 = 0x00000400;
inline constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_SWAP__MASK = 0x00006000;
inline constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_SWAP__SHIFT = 13;
constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT(a6xx_format v) {
    return field(v, A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT__SHIFT, A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT__MASK);
}
constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE(a6xx_tile_mode v) {
    return field(v, A6XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE__SHIFT, A6XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE__MASK);
}
constexpr uint32_t A6XX_RB_MRT_BUF_INFO_COLOR_SWAP(a3xx_color_swap v) {
    return field(v, A6XX_RB_MRT_BUF_INFO_COLOR_SWAP__SHIFT, A6XX_RB_MRT_BUF_INFO_COLOR_SWAP__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_MRT_PITCH = 0x8823;
inline constexpr uint32_t A6XX_RB_MRT_PITCH__MASK = 0xffffffff;
inline constexpr uint32_t A6XX_RB_MRT_PITCH__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_MRT_PITCH__SCALE = 6;
constexpr uint32_t A6XX_RB_MRT_PITCH(uint32_t v) {
    return field(v >> A6XX_RB_MRT_PITCH__SCALE, A6XX_RB_MRT_PITCH__SHIFT, A6XX_RB_MRT_PITCH__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_MRT_ARRAY_PITCH = 0x8824;
inline constexpr uint32_t A6XX_RB_MRT_ARRAY_PITCH__MASK = 0xffffffff;
inline constexpr uint32_t A6XX_RB_MRT_ARRAY_PITCH__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_MRT_ARRAY_PITCH__SCALE = 6;
constexpr uint32_t A6XX_RB_MRT_ARRAY_PITCH(uint32_t v) {
    return field(v >> A6XX_RB_MRT_ARRAY_PITCH__SCALE, A6XX_RB_MRT_ARRAY_PITCH__SHIFT, A6XX_RB_MRT_ARRAY_PITCH__MASK);
}
inline constexpr uint32_t REG_A6XX_RB_MRT_BASE = 0x8825;
inline constexpr uint32_t REG_A6XX_RB_MRT_BASE_GMEM = 0x8827;

inline constexpr uint32_t REG_A6XX_RB_MRT_FLAG_BUFFER = 0x8903;
inline constexpr uint32_t REG_A6XX_RB_MRT_FLAG_BUFFER__STRIDE = 3;
inline constexpr uint32_t REG_A6XX_RB_MRT_FLAG_BUFFER_ADDR = 0x8903;
inline constexpr uint32_t REG_A6XX_RB_MRT_FLAG_BUFFER_PITCH = 0x8905;
inline constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH__MASK = 0x000007ff;
inline constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH__SCALE = 6;
inline constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH__MASK = 0x1ffff800;
inline constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH__SHIFT = 11;
inline constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH__SCALE = 7;
constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH(uint32_t v) {
    return field(v >> A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH__SCALE, A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH__SHIFT, A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH__MASK);
}
constexpr uint32_t A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH(uint32_t v) {
    return field(v >> A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH__SCALE, A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH__SHIFT, A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH__MASK);
}

inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8A00 = 0x8a00;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8A10 = 0x8a10;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8A20 = 0x8a20;
inline constexpr uint32_t REG_A6XX_RB_UNKNOWN_8A30 = 0x8a30;

inline constexpr uint32_t REG_A6XX_PC_PRIMITIVE_CNTL_0 = 0x9b00;
inline constexpr uint32_t A6XX_PC_PRIMITIVE_CNTL_0_PRIMITIVE_RESTART = 0x00000001;
inline constexpr uint32_t A6XX_PC_PRIMITIVE_CNTL_0_PROVOKING_VTX_LAST = 0x00000002;
inline constexpr uint32_t A6XX_PC_PRIMITIVE_CNTL_0_D3D_VERTEX_ORDERING = 0x00000004;
inline constexpr uint32_t A6XX_PC_PRIMITIVE_CNTL_0_UNK3 = 0x00000008;

inline constexpr uint32_t REG_A6XX_PC_VS_OUT_CNTL = 0x9b01;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_STRIDE_IN_VPC__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_STRIDE_IN_VPC__SHIFT = 0;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_PSIZE = 0x00000100;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_LAYER = 0x00000200;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_VIEW = 0x00000400;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_PRIMITIVE_ID = 0x00000800;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_CLIP_MASK__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_CLIP_MASK__SHIFT = 16;
inline constexpr uint32_t A6XX_PC_VS_OUT_CNTL_SHADINGRATE = 0x01000000;
constexpr uint32_t A6XX_PC_VS_OUT_CNTL_STRIDE_IN_VPC(uint32_t v) {
    return field(v, A6XX_PC_VS_OUT_CNTL_STRIDE_IN_VPC__SHIFT, A6XX_PC_VS_OUT_CNTL_STRIDE_IN_VPC__MASK);
}
constexpr uint32_t A6XX_PC_VS_OUT_CNTL_CLIP_MASK(uint32_t v) {
    return field(v, A6XX_PC_VS_OUT_CNTL_CLIP_MASK__SHIFT, A6XX_PC_VS_OUT_CNTL_CLIP_MASK__MASK);
}

inline constexpr uint32_t REG_A6XX_PC_PS_CNTL = 0x9806;
inline constexpr uint32_t A6XX_PC_PS_CNTL_PRIMITIVEIDEN = 0x00000001;

inline constexpr uint32_t REG_A6XX_PC_POLYGON_MODE = 0x9981;
inline constexpr uint32_t A6XX_PC_POLYGON_MODE_MODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_PC_POLYGON_MODE_MODE__SHIFT = 0;
constexpr uint32_t A6XX_PC_POLYGON_MODE_MODE(a6xx_polygon_mode v) {
    return field(v, A6XX_PC_POLYGON_MODE_MODE__SHIFT, A6XX_PC_POLYGON_MODE_MODE__MASK);
}

inline constexpr uint32_t REG_A6XX_PC_RESTART_INDEX = 0x9803;

inline constexpr uint32_t REG_A6XX_PC_SO_STREAM_CNTL = 0x9808;
inline constexpr uint32_t A6XX_PC_SO_STREAM_CNTL_STREAM_ENABLE__MASK = 0x00078000;
inline constexpr uint32_t A6XX_PC_SO_STREAM_CNTL_STREAM_ENABLE__SHIFT = 15;
constexpr uint32_t A6XX_PC_SO_STREAM_CNTL_STREAM_ENABLE(uint32_t v) {
    return field(v, A6XX_PC_SO_STREAM_CNTL_STREAM_ENABLE__SHIFT, A6XX_PC_SO_STREAM_CNTL_STREAM_ENABLE__MASK);
}

inline constexpr uint32_t REG_A6XX_VFD_CONTROL_0 = 0xa000;
inline constexpr uint32_t A6XX_VFD_CONTROL_0_FETCH_CNT__MASK = 0x0000003f;
inline constexpr uint32_t A6XX_VFD_CONTROL_0_FETCH_CNT__SHIFT = 0;
inline constexpr uint32_t A6XX_VFD_CONTROL_0_DECODE_CNT__MASK = 0x00003f00;
inline constexpr uint32_t A6XX_VFD_CONTROL_0_DECODE_CNT__SHIFT = 8;
constexpr uint32_t A6XX_VFD_CONTROL_0_FETCH_CNT(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_0_FETCH_CNT__SHIFT, A6XX_VFD_CONTROL_0_FETCH_CNT__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_0_DECODE_CNT(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_0_DECODE_CNT__SHIFT, A6XX_VFD_CONTROL_0_DECODE_CNT__MASK);
}

inline constexpr uint32_t REG_A6XX_VFD_CONTROL_1 = 0xa001;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4VTX__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4VTX__SHIFT = 0;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4INST__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4INST__SHIFT = 8;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4PRIMID__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4PRIMID__SHIFT = 16;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4VIEWID__MASK = 0xff000000;
inline constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4VIEWID__SHIFT = 24;
constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4VTX(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_1_REGID4VTX__SHIFT, A6XX_VFD_CONTROL_1_REGID4VTX__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4INST(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_1_REGID4INST__SHIFT, A6XX_VFD_CONTROL_1_REGID4INST__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4PRIMID(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_1_REGID4PRIMID__SHIFT, A6XX_VFD_CONTROL_1_REGID4PRIMID__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_1_REGID4VIEWID(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_1_REGID4VIEWID__SHIFT, A6XX_VFD_CONTROL_1_REGID4VIEWID__MASK);
}

inline constexpr uint32_t REG_A6XX_VFD_CONTROL_2 = 0xa002;
inline constexpr uint32_t A6XX_VFD_CONTROL_2_REGID_HSRELPATCHID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VFD_CONTROL_2_REGID_HSRELPATCHID__SHIFT = 0;
inline constexpr uint32_t A6XX_VFD_CONTROL_2_REGID_INVOCATIONID__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VFD_CONTROL_2_REGID_INVOCATIONID__SHIFT = 8;
constexpr uint32_t A6XX_VFD_CONTROL_2_REGID_HSRELPATCHID(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_2_REGID_HSRELPATCHID__SHIFT, A6XX_VFD_CONTROL_2_REGID_HSRELPATCHID__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_2_REGID_INVOCATIONID(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_2_REGID_INVOCATIONID__SHIFT, A6XX_VFD_CONTROL_2_REGID_INVOCATIONID__MASK);
}

inline constexpr uint32_t REG_A6XX_VFD_CONTROL_3 = 0xa003;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_DSPRIMID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_DSPRIMID__SHIFT = 0;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_DSRELPATCHID__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_DSRELPATCHID__SHIFT = 8;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_TESSX__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_TESSX__SHIFT = 16;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_TESSY__MASK = 0xff000000;
inline constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_TESSY__SHIFT = 24;
constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_DSPRIMID(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_3_REGID_DSPRIMID__SHIFT, A6XX_VFD_CONTROL_3_REGID_DSPRIMID__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_DSRELPATCHID(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_3_REGID_DSRELPATCHID__SHIFT, A6XX_VFD_CONTROL_3_REGID_DSRELPATCHID__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_TESSX(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_3_REGID_TESSX__SHIFT, A6XX_VFD_CONTROL_3_REGID_TESSX__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_3_REGID_TESSY(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_3_REGID_TESSY__SHIFT, A6XX_VFD_CONTROL_3_REGID_TESSY__MASK);
}

inline constexpr uint32_t REG_A6XX_VFD_CONTROL_4 = 0xa004;
inline constexpr uint32_t A6XX_VFD_CONTROL_4_UNK0__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VFD_CONTROL_4_UNK0__SHIFT = 0;
constexpr uint32_t A6XX_VFD_CONTROL_4_UNK0(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_4_UNK0__SHIFT, A6XX_VFD_CONTROL_4_UNK0__MASK);
}

inline constexpr uint32_t REG_A6XX_VFD_CONTROL_5 = 0xa005;
inline constexpr uint32_t A6XX_VFD_CONTROL_5_REGID_GSHEADER__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VFD_CONTROL_5_REGID_GSHEADER__SHIFT = 0;
inline constexpr uint32_t A6XX_VFD_CONTROL_5_UNK8__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VFD_CONTROL_5_UNK8__SHIFT = 8;
constexpr uint32_t A6XX_VFD_CONTROL_5_REGID_GSHEADER(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_5_REGID_GSHEADER__SHIFT, A6XX_VFD_CONTROL_5_REGID_GSHEADER__MASK);
}
constexpr uint32_t A6XX_VFD_CONTROL_5_UNK8(uint32_t v) {
    return field(v, A6XX_VFD_CONTROL_5_UNK8__SHIFT, A6XX_VFD_CONTROL_5_UNK8__MASK);
}

inline constexpr uint32_t REG_A6XX_VFD_CONTROL_6 = 0xa006;
inline constexpr uint32_t A6XX_VFD_CONTROL_6_PRIMID4PSEN = 0x00000001;

inline constexpr uint32_t REG_A6XX_VFD_INDEX_OFFSET = 0xa00e;
inline constexpr uint32_t REG_A6XX_VFD_INSTANCE_START_OFFSET = 0xa00f;

inline constexpr uint32_t REG_A6XX_VFD_FETCH_BASE = 0xa010;
inline constexpr uint32_t REG_A6XX_VFD_FETCH_STRIDE = 0xa013;

inline constexpr uint32_t REG_A6XX_VFD_DECODE = 0xa090;
inline constexpr uint32_t REG_A6XX_VFD_DECODE__STRIDE = 2;
inline constexpr uint32_t REG_A6XX_VFD_DECODE_INSTR = 0xa090;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_IDX__MASK = 0x0000001f;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_IDX__SHIFT = 0;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_OFFSET__MASK = 0x0001ffe0;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_OFFSET__SHIFT = 5;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_INSTANCED = 0x00020000;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_FORMAT__MASK = 0x0ff00000;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_FORMAT__SHIFT = 20;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_SWAP__MASK = 0x30000000;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_SWAP__SHIFT = 28;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_UNK30 = 0x40000000;
inline constexpr uint32_t A6XX_VFD_DECODE_INSTR_FLOAT = 0x80000000;
constexpr uint32_t A6XX_VFD_DECODE_INSTR_IDX(uint32_t v) {
    return field(v, A6XX_VFD_DECODE_INSTR_IDX__SHIFT, A6XX_VFD_DECODE_INSTR_IDX__MASK);
}
constexpr uint32_t A6XX_VFD_DECODE_INSTR_OFFSET(uint32_t v) {
    return field(v, A6XX_VFD_DECODE_INSTR_OFFSET__SHIFT, A6XX_VFD_DECODE_INSTR_OFFSET__MASK);
}
constexpr uint32_t A6XX_VFD_DECODE_INSTR_FORMAT(a6xx_format v) {
    return field(v, A6XX_VFD_DECODE_INSTR_FORMAT__SHIFT, A6XX_VFD_DECODE_INSTR_FORMAT__MASK);
}
constexpr uint32_t A6XX_VFD_DECODE_INSTR_SWAP(a3xx_color_swap v) {
    return field(v, A6XX_VFD_DECODE_INSTR_SWAP__SHIFT, A6XX_VFD_DECODE_INSTR_SWAP__MASK);
}
inline constexpr uint32_t REG_A6XX_VFD_DECODE_STEP_RATE = 0xa091;

inline constexpr uint32_t REG_A6XX_VFD_DEST_CNTL = 0xa0d0;
inline constexpr uint32_t REG_A6XX_VFD_DEST_CNTL__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_VFD_DEST_CNTL_INSTR = 0xa0d0;
inline constexpr uint32_t A6XX_VFD_DEST_CNTL_INSTR_WRITEMASK__MASK = 0x0000000f;
inline constexpr uint32_t A6XX_VFD_DEST_CNTL_INSTR_WRITEMASK__SHIFT = 0;
inline constexpr uint32_t A6XX_VFD_DEST_CNTL_INSTR_REGID__MASK = 0x00000ff0;
inline constexpr uint32_t A6XX_VFD_DEST_CNTL_INSTR_REGID__SHIFT = 4;
constexpr uint32_t A6XX_VFD_DEST_CNTL_INSTR_WRITEMASK(uint32_t v) {
    return field(v, A6XX_VFD_DEST_CNTL_INSTR_WRITEMASK__SHIFT, A6XX_VFD_DEST_CNTL_INSTR_WRITEMASK__MASK);
}
constexpr uint32_t A6XX_VFD_DEST_CNTL_INSTR_REGID(uint32_t v) {
    return field(v, A6XX_VFD_DEST_CNTL_INSTR_REGID__SHIFT, A6XX_VFD_DEST_CNTL_INSTR_REGID__MASK);
}

inline constexpr uint32_t REG_A6XX_VPC_VARYING_INTERP = 0x9200;
inline constexpr uint32_t REG_A6XX_VPC_VARYING_INTERP__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_VPC_VARYING_INTERP_MODE = 0x9200;

inline constexpr uint32_t REG_A6XX_VPC_VARYING_PS_REPL = 0x9208;
inline constexpr uint32_t REG_A6XX_VPC_VARYING_PS_REPL__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_VPC_VARYING_PS_REPL_MODE = 0x9208;

inline constexpr uint32_t REG_A6XX_VPC_VAR = 0x9212;
inline constexpr uint32_t REG_A6XX_VPC_VAR__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_VPC_VAR_DISABLE = 0x9212;

inline constexpr uint32_t REG_A6XX_VPC_SO_CNTL = 0x9216;
inline constexpr uint32_t A6XX_VPC_SO_CNTL_ADDR__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VPC_SO_CNTL_ADDR__SHIFT = 0;
inline constexpr uint32_t A6XX_VPC_SO_CNTL_RESET = 0x00010000;
constexpr uint32_t A6XX_VPC_SO_CNTL_ADDR(uint32_t v) {
    return field(v, A6XX_VPC_SO_CNTL_ADDR__SHIFT, A6XX_VPC_SO_CNTL_ADDR__MASK);
}

inline constexpr uint32_t REG_A6XX_VPC_VS_PACK = 0x9301;
inline constexpr uint32_t A6XX_VPC_VS_PACK_STRIDE_IN_VPC__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VPC_VS_PACK_STRIDE_IN_VPC__SHIFT = 0;
inline constexpr uint32_t A6XX_VPC_VS_PACK_POSITIONLOC__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VPC_VS_PACK_POSITIONLOC__SHIFT = 8;
inline constexpr uint32_t A6XX_VPC_VS_PACK_PSIZELOC__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_VPC_VS_PACK_PSIZELOC__SHIFT = 16;
inline constexpr uint32_t A6XX_VPC_VS_PACK_EXTRAPOS__MASK = 0x0f000000;
inline constexpr uint32_t A6XX_VPC_VS_PACK_EXTRAPOS__SHIFT = 24;
constexpr uint32_t A6XX_VPC_VS_PACK_STRIDE_IN_VPC(uint32_t v) {
    return field(v, A6XX_VPC_VS_PACK_STRIDE_IN_VPC__SHIFT, A6XX_VPC_VS_PACK_STRIDE_IN_VPC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_PACK_POSITIONLOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_PACK_POSITIONLOC__SHIFT, A6XX_VPC_VS_PACK_POSITIONLOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_PACK_PSIZELOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_PACK_PSIZELOC__SHIFT, A6XX_VPC_VS_PACK_PSIZELOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_PACK_EXTRAPOS(uint32_t v) {
    return field(v, A6XX_VPC_VS_PACK_EXTRAPOS__SHIFT, A6XX_VPC_VS_PACK_EXTRAPOS__MASK);
}

inline constexpr uint32_t REG_A6XX_VPC_VS_CLIP_CNTL = 0x9101;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_MASK__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_MASK__SHIFT = 0;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_03_LOC__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_03_LOC__SHIFT = 8;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_47_LOC__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_47_LOC__SHIFT = 16;
constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_MASK(uint32_t v) {
    return field(v, A6XX_VPC_VS_CLIP_CNTL_CLIP_MASK__SHIFT, A6XX_VPC_VS_CLIP_CNTL_CLIP_MASK__MASK);
}
constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_03_LOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_03_LOC__SHIFT, A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_03_LOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_47_LOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_47_LOC__SHIFT, A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_47_LOC__MASK);
}
inline constexpr uint32_t REG_A6XX_VPC_VS_CLIP_CNTL_V2 = 0x9311;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_MASK__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_MASK__SHIFT = 0;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_03_LOC__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_03_LOC__SHIFT = 8;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_47_LOC__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_47_LOC__SHIFT = 16;
constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_MASK(uint32_t v) {
    return field(v, A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_MASK__SHIFT, A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_MASK__MASK);
}
constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_03_LOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_03_LOC__SHIFT, A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_03_LOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_47_LOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_47_LOC__SHIFT, A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_47_LOC__MASK);
}

inline constexpr uint32_t REG_A6XX_VPC_VS_LAYER_CNTL = 0x9104;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_LAYERLOC__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_LAYERLOC__SHIFT = 0;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_VIEWLOC__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_VIEWLOC__SHIFT = 8;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_SHADINGRATELOC__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_SHADINGRATELOC__SHIFT = 16;
constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_LAYERLOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_LAYER_CNTL_LAYERLOC__SHIFT, A6XX_VPC_VS_LAYER_CNTL_LAYERLOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_VIEWLOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_LAYER_CNTL_VIEWLOC__SHIFT, A6XX_VPC_VS_LAYER_CNTL_VIEWLOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_SHADINGRATELOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_LAYER_CNTL_SHADINGRATELOC__SHIFT, A6XX_VPC_VS_LAYER_CNTL_SHADINGRATELOC__MASK);
}
inline constexpr uint32_t REG_A6XX_VPC_VS_LAYER_CNTL_V2 = 0x9314;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_LAYERLOC__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_LAYERLOC__SHIFT = 0;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_VIEWLOC__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_VIEWLOC__SHIFT = 8;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_SHADINGRATELOC__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_SHADINGRATELOC__SHIFT = 16;
constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_LAYERLOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_LAYER_CNTL_V2_LAYERLOC__SHIFT, A6XX_VPC_VS_LAYER_CNTL_V2_LAYERLOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_VIEWLOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_LAYER_CNTL_V2_VIEWLOC__SHIFT, A6XX_VPC_VS_LAYER_CNTL_V2_VIEWLOC__MASK);
}
constexpr uint32_t A6XX_VPC_VS_LAYER_CNTL_V2_SHADINGRATELOC(uint32_t v) {
    return field(v, A6XX_VPC_VS_LAYER_CNTL_V2_SHADINGRATELOC__SHIFT, A6XX_VPC_VS_LAYER_CNTL_V2_SHADINGRATELOC__MASK);
}

inline constexpr uint32_t REG_A6XX_VPC_CNTL_0 = 0x9304;
inline constexpr uint32_t A6XX_VPC_CNTL_0_NUMNONPOSVAR__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_VPC_CNTL_0_NUMNONPOSVAR__SHIFT = 0;
inline constexpr uint32_t A6XX_VPC_CNTL_0_PRIMIDLOC__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_VPC_CNTL_0_PRIMIDLOC__SHIFT = 8;
inline constexpr uint32_t A6XX_VPC_CNTL_0_VARYING = 0x00010000;
inline constexpr uint32_t A6XX_VPC_CNTL_0_VIEWIDLOC__MASK = 0xff000000;
inline constexpr uint32_t A6XX_VPC_CNTL_0_VIEWIDLOC__SHIFT = 24;
constexpr uint32_t A6XX_VPC_CNTL_0_NUMNONPOSVAR(uint32_t v) {
    return field(v, A6XX_VPC_CNTL_0_NUMNONPOSVAR__SHIFT, A6XX_VPC_CNTL_0_NUMNONPOSVAR__MASK);
}
constexpr uint32_t A6XX_VPC_CNTL_0_PRIMIDLOC(uint32_t v) {
    return field(v, A6XX_VPC_CNTL_0_PRIMIDLOC__SHIFT, A6XX_VPC_CNTL_0_PRIMIDLOC__MASK);
}
constexpr uint32_t A6XX_VPC_CNTL_0_VIEWIDLOC(uint32_t v) {
    return field(v, A6XX_VPC_CNTL_0_VIEWIDLOC__SHIFT, A6XX_VPC_CNTL_0_VIEWIDLOC__MASK);
}

inline constexpr uint32_t REG_A6XX_VPC_POLYGON_MODE = 0x9108;
inline constexpr uint32_t A6XX_VPC_POLYGON_MODE_MODE__MASK = 0x00000003;
inline constexpr uint32_t A6XX_VPC_POLYGON_MODE_MODE__SHIFT = 0;
constexpr uint32_t A6XX_VPC_POLYGON_MODE_MODE(a6xx_polygon_mode v) {
    return field(v, A6XX_VPC_POLYGON_MODE_MODE__SHIFT, A6XX_VPC_POLYGON_MODE_MODE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_VS_CTRL_REG0 = 0xa800;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_THREADMODE__MASK = 0x00000001;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_THREADMODE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT__MASK = 0x0000007e;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT__SHIFT = 1;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT__MASK = 0x00001f80;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT__SHIFT = 7;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_UNK13 = 0x00002000;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_BRANCHSTACK__MASK = 0x000fc000;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_BRANCHSTACK__SHIFT = 14;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_MERGEDREGS = 0x00100000;
inline constexpr uint32_t A6XX_SP_VS_CTRL_REG0_EARLYPREAMBLE = 0x00200000;
constexpr uint32_t A6XX_SP_VS_CTRL_REG0_THREADMODE(a3xx_threadmode v) {
    return field(v, A6XX_SP_VS_CTRL_REG0_THREADMODE__SHIFT, A6XX_SP_VS_CTRL_REG0_THREADMODE__MASK);
}
constexpr uint32_t A6XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT(uint32_t v) {
    return field(v, A6XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT__SHIFT, A6XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT__MASK);
}
constexpr uint32_t A6XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT(uint32_t v) {
    return field(v, A6XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT__SHIFT, A6XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT__MASK);
}
constexpr uint32_t A6XX_SP_VS_CTRL_REG0_BRANCHSTACK(uint32_t v) {
    return field(v, A6XX_SP_VS_CTRL_REG0_BRANCHSTACK__SHIFT, A6XX_SP_VS_CTRL_REG0_BRANCHSTACK__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_VS_PRIMITIVE_CNTL = 0xa802;
inline constexpr uint32_t A6XX_SP_VS_PRIMITIVE_CNTL_OUT__MASK = 0x0000003f;
inline constexpr uint32_t A6XX_SP_VS_PRIMITIVE_CNTL_OUT__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_VS_PRIMITIVE_CNTL_FLAGS_REGID__MASK = 0x00003fc0;
inline constexpr uint32_t A6XX_SP_VS_PRIMITIVE_CNTL_FLAGS_REGID__SHIFT = 6;
constexpr uint32_t A6XX_SP_VS_PRIMITIVE_CNTL_OUT(uint32_t v) {
    return field(v, A6XX_SP_VS_PRIMITIVE_CNTL_OUT__SHIFT, A6XX_SP_VS_PRIMITIVE_CNTL_OUT__MASK);
}
constexpr uint32_t A6XX_SP_VS_PRIMITIVE_CNTL_FLAGS_REGID(uint32_t v) {
    return field(v, A6XX_SP_VS_PRIMITIVE_CNTL_FLAGS_REGID__SHIFT, A6XX_SP_VS_PRIMITIVE_CNTL_FLAGS_REGID__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_VS_OUT = 0xa803;
inline constexpr uint32_t REG_A6XX_SP_VS_OUT__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_SP_VS_OUT_REG = 0xa803;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_A_REGID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_A_REGID__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_A_COMPMASK__MASK = 0x00000f00;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_A_COMPMASK__SHIFT = 8;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_B_REGID__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_B_REGID__SHIFT = 16;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_B_COMPMASK__MASK = 0x0f000000;
inline constexpr uint32_t A6XX_SP_VS_OUT_REG_B_COMPMASK__SHIFT = 24;
constexpr uint32_t A6XX_SP_VS_OUT_REG_A_REGID(uint32_t v) {
    return field(v, A6XX_SP_VS_OUT_REG_A_REGID__SHIFT, A6XX_SP_VS_OUT_REG_A_REGID__MASK);
}
constexpr uint32_t A6XX_SP_VS_OUT_REG_A_COMPMASK(uint32_t v) {
    return field(v, A6XX_SP_VS_OUT_REG_A_COMPMASK__SHIFT, A6XX_SP_VS_OUT_REG_A_COMPMASK__MASK);
}
constexpr uint32_t A6XX_SP_VS_OUT_REG_B_REGID(uint32_t v) {
    return field(v, A6XX_SP_VS_OUT_REG_B_REGID__SHIFT, A6XX_SP_VS_OUT_REG_B_REGID__MASK);
}
constexpr uint32_t A6XX_SP_VS_OUT_REG_B_COMPMASK(uint32_t v) {
    return field(v, A6XX_SP_VS_OUT_REG_B_COMPMASK__SHIFT, A6XX_SP_VS_OUT_REG_B_COMPMASK__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_VS_VPC_DST = 0xa813;
inline constexpr uint32_t REG_A6XX_SP_VS_VPC_DST__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_SP_VS_VPC_DST_REG = 0xa813;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC0__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC0__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC1__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC1__SHIFT = 8;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC2__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC2__SHIFT = 16;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC3__MASK = 0xff000000;
inline constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC3__SHIFT = 24;
constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC0(uint32_t v) {
    return field(v, A6XX_SP_VS_VPC_DST_REG_OUTLOC0__SHIFT, A6XX_SP_VS_VPC_DST_REG_OUTLOC0__MASK);
}
constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC1(uint32_t v) {
    return field(v, A6XX_SP_VS_VPC_DST_REG_OUTLOC1__SHIFT, A6XX_SP_VS_VPC_DST_REG_OUTLOC1__MASK);
}
constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC2(uint32_t v) {
    return field(v, A6XX_SP_VS_VPC_DST_REG_OUTLOC2__SHIFT, A6XX_SP_VS_VPC_DST_REG_OUTLOC2__MASK);
}
constexpr uint32_t A6XX_SP_VS_VPC_DST_REG_OUTLOC3(uint32_t v) {
    return field(v, A6XX_SP_VS_VPC_DST_REG_OUTLOC3__SHIFT, A6XX_SP_VS_VPC_DST_REG_OUTLOC3__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_VS_OBJ_FIRST_EXEC_OFFSET = 0xa81b;
inline constexpr uint32_t REG_A6XX_SP_VS_OBJ_START = 0xa81c;
inline constexpr uint32_t REG_A6XX_SP_VS_PVT_MEM_PARAM = 0xa81e;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM__SCALE = 9;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__MASK = 0xff000000;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__SHIFT = 24;
constexpr uint32_t A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM(uint32_t v) {
    return field(v >> A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM__SCALE, A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM__SHIFT, A6XX_SP_VS_PVT_MEM_PARAM_MEMSIZEPERITEM__MASK);
}
constexpr uint32_t A6XX_SP_VS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD(uint32_t v) {
    return field(v, A6XX_SP_VS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__SHIFT, A6XX_SP_VS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_VS_PVT_MEM_ADDR = 0xa81f;
inline constexpr uint32_t REG_A6XX_SP_VS_PVT_MEM_SIZE = 0xa821;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__MASK = 0x0003ffff;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SCALE = 12;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_SIZE_PERWAVEMEMLAYOUT = 0x80000000;
constexpr uint32_t A6XX_SP_VS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(uint32_t v) {
    return field(v >> A6XX_SP_VS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SCALE, A6XX_SP_VS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SHIFT, A6XX_SP_VS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_VS_TEX_COUNT = 0xa822;
inline constexpr uint32_t REG_A6XX_SP_VS_CONFIG = 0xa823;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_BINDLESS_TEX = 0x00000001;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_BINDLESS_SAMP = 0x00000002;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_BINDLESS_IBO = 0x00000004;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_BINDLESS_UBO = 0x00000008;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_NTEX__MASK = 0x0001fe00;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_NTEX__SHIFT = 9;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_NSAMP__MASK = 0x003e0000;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_NSAMP__SHIFT = 17;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_NIBO__MASK = 0x1fc00000;
inline constexpr uint32_t A6XX_SP_VS_CONFIG_NIBO__SHIFT = 22;
constexpr uint32_t A6XX_SP_VS_CONFIG_NTEX(uint32_t v) {
    return field(v, A6XX_SP_VS_CONFIG_NTEX__SHIFT, A6XX_SP_VS_CONFIG_NTEX__MASK);
}
constexpr uint32_t A6XX_SP_VS_CONFIG_NSAMP(uint32_t v) {
    return field(v, A6XX_SP_VS_CONFIG_NSAMP__SHIFT, A6XX_SP_VS_CONFIG_NSAMP__MASK);
}
constexpr uint32_t A6XX_SP_VS_CONFIG_NIBO(uint32_t v) {
    return field(v, A6XX_SP_VS_CONFIG_NIBO__SHIFT, A6XX_SP_VS_CONFIG_NIBO__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_VS_INSTRLEN = 0xa824;
inline constexpr uint32_t REG_A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET = 0xa825;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET_OFFSET__MASK = 0x0007ffff;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SCALE = 11;
constexpr uint32_t A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET_OFFSET(uint32_t v) {
    return field(v >> A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SCALE, A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SHIFT, A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET_OFFSET__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_HS_CONFIG = 0xa83b;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_BINDLESS_TEX = 0x00000001;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_BINDLESS_SAMP = 0x00000002;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_BINDLESS_IBO = 0x00000004;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_BINDLESS_UBO = 0x00000008;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_NTEX__MASK = 0x0001fe00;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_NTEX__SHIFT = 9;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_NSAMP__MASK = 0x003e0000;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_NSAMP__SHIFT = 17;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_NIBO__MASK = 0x1fc00000;
inline constexpr uint32_t A6XX_SP_HS_CONFIG_NIBO__SHIFT = 22;
constexpr uint32_t A6XX_SP_HS_CONFIG_NTEX(uint32_t v) {
    return field(v, A6XX_SP_HS_CONFIG_NTEX__SHIFT, A6XX_SP_HS_CONFIG_NTEX__MASK);
}
constexpr uint32_t A6XX_SP_HS_CONFIG_NSAMP(uint32_t v) {
    return field(v, A6XX_SP_HS_CONFIG_NSAMP__SHIFT, A6XX_SP_HS_CONFIG_NSAMP__MASK);
}
constexpr uint32_t A6XX_SP_HS_CONFIG_NIBO(uint32_t v) {
    return field(v, A6XX_SP_HS_CONFIG_NIBO__SHIFT, A6XX_SP_HS_CONFIG_NIBO__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_DS_CONFIG = 0xa863;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_BINDLESS_TEX = 0x00000001;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_BINDLESS_SAMP = 0x00000002;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_BINDLESS_IBO = 0x00000004;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_BINDLESS_UBO = 0x00000008;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_NTEX__MASK = 0x0001fe00;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_NTEX__SHIFT = 9;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_NSAMP__MASK = 0x003e0000;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_NSAMP__SHIFT = 17;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_NIBO__MASK = 0x1fc00000;
inline constexpr uint32_t A6XX_SP_DS_CONFIG_NIBO__SHIFT = 22;
constexpr uint32_t A6XX_SP_DS_CONFIG_NTEX(uint32_t v) {
    return field(v, A6XX_SP_DS_CONFIG_NTEX__SHIFT, A6XX_SP_DS_CONFIG_NTEX__MASK);
}
constexpr uint32_t A6XX_SP_DS_CONFIG_NSAMP(uint32_t v) {
    return field(v, A6XX_SP_DS_CONFIG_NSAMP__SHIFT, A6XX_SP_DS_CONFIG_NSAMP__MASK);
}
constexpr uint32_t A6XX_SP_DS_CONFIG_NIBO(uint32_t v) {
    return field(v, A6XX_SP_DS_CONFIG_NIBO__SHIFT, A6XX_SP_DS_CONFIG_NIBO__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_GS_CONFIG = 0xa894;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_BINDLESS_TEX = 0x00000001;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_BINDLESS_SAMP = 0x00000002;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_BINDLESS_IBO = 0x00000004;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_BINDLESS_UBO = 0x00000008;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_NTEX__MASK = 0x0001fe00;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_NTEX__SHIFT = 9;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_NSAMP__MASK = 0x003e0000;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_NSAMP__SHIFT = 17;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_NIBO__MASK = 0x1fc00000;
inline constexpr uint32_t A6XX_SP_GS_CONFIG_NIBO__SHIFT = 22;
constexpr uint32_t A6XX_SP_GS_CONFIG_NTEX(uint32_t v) {
    return field(v, A6XX_SP_GS_CONFIG_NTEX__SHIFT, A6XX_SP_GS_CONFIG_NTEX__MASK);
}
constexpr uint32_t A6XX_SP_GS_CONFIG_NSAMP(uint32_t v) {
    return field(v, A6XX_SP_GS_CONFIG_NSAMP__SHIFT, A6XX_SP_GS_CONFIG_NSAMP__MASK);
}
constexpr uint32_t A6XX_SP_GS_CONFIG_NIBO(uint32_t v) {
    return field(v, A6XX_SP_GS_CONFIG_NIBO__SHIFT, A6XX_SP_GS_CONFIG_NIBO__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_VS_TEX_SAMP = 0xa8a0;
inline constexpr uint32_t REG_A6XX_SP_VS_TEX_CONST = 0xa8a8;

inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_THREADMODE__MASK = 0x00000001;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_THREADMODE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT__MASK = 0x0000007e;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT__SHIFT = 1;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT__MASK = 0x00001f80;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT__SHIFT = 7;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_UNK13 = 0x00002000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_BRANCHSTACK__MASK = 0x000fc000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_BRANCHSTACK__SHIFT = 14;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_THREADSIZE__MASK = 0x00100000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_THREADSIZE__SHIFT = 20;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_UNK21 = 0x00200000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_VARYING = 0x00400000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_LODPIXMASK = 0x00800000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_UNK24 = 0x01000000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_UNK25 = 0x02000000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_PIXLODENABLE = 0x04000000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_UNK27 = 0x08000000;
inline constexpr uint32_t A6XX_SP_FS_CTRL_REG0_MERGEDREGS = 0x80000000;
constexpr uint32_t A6XX_SP_FS_CTRL_REG0_THREADMODE(a3xx_threadmode v) {
    return field(v, A6XX_SP_FS_CTRL_REG0_THREADMODE__SHIFT, A6XX_SP_FS_CTRL_REG0_THREADMODE__MASK);
}
constexpr uint32_t A6XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT(uint32_t v) {
    return field(v, A6XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT__SHIFT, A6XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT__MASK);
}
constexpr uint32_t A6XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT(uint32_t v) {
    return field(v, A6XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT__SHIFT, A6XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT__MASK);
}
constexpr uint32_t A6XX_SP_FS_CTRL_REG0_BRANCHSTACK(uint32_t v) {
    return field(v, A6XX_SP_FS_CTRL_REG0_BRANCHSTACK__SHIFT, A6XX_SP_FS_CTRL_REG0_BRANCHSTACK__MASK);
}
constexpr uint32_t A6XX_SP_FS_CTRL_REG0_THREADSIZE(a6xx_threadsize v) {
    return field(v, A6XX_SP_FS_CTRL_REG0_THREADSIZE__SHIFT, A6XX_SP_FS_CTRL_REG0_THREADSIZE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_OBJ_FIRST_EXEC_OFFSET = 0xa982;
inline constexpr uint32_t REG_A6XX_SP_FS_OBJ_START = 0xa983;
inline constexpr uint32_t REG_A6XX_SP_FS_PVT_MEM_PARAM = 0xa985;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_PARAM_MEMSIZEPERITEM__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_PARAM_MEMSIZEPERITEM__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_PARAM_MEMSIZEPERITEM__SCALE = 9;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__MASK = 0xff000000;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__SHIFT = 24;
constexpr uint32_t A6XX_SP_FS_PVT_MEM_PARAM_MEMSIZEPERITEM(uint32_t v) {
    return field(v >> A6XX_SP_FS_PVT_MEM_PARAM_MEMSIZEPERITEM__SCALE, A6XX_SP_FS_PVT_MEM_PARAM_MEMSIZEPERITEM__SHIFT, A6XX_SP_FS_PVT_MEM_PARAM_MEMSIZEPERITEM__MASK);
}
constexpr uint32_t A6XX_SP_FS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD(uint32_t v) {
    return field(v, A6XX_SP_FS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__SHIFT, A6XX_SP_FS_PVT_MEM_PARAM_HWSTACKSIZEPERTHREAD__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_FS_PVT_MEM_ADDR = 0xa986;
inline constexpr uint32_t REG_A6XX_SP_FS_PVT_MEM_SIZE = 0xa988;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__MASK = 0x0003ffff;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SCALE = 12;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_SIZE_PERWAVEMEMLAYOUT = 0x80000000;
constexpr uint32_t A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(uint32_t v) {
    return field(v >> A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SCALE, A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__SHIFT, A6XX_SP_FS_PVT_MEM_SIZE_TOTALPVTMEMSIZE__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_BLEND_CNTL = 0xa989;
inline constexpr uint32_t A6XX_SP_BLEND_CNTL_ENABLE_BLEND__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_BLEND_CNTL_ENABLE_BLEND__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_BLEND_CNTL_UNK8 = 0x00000100;
inline constexpr uint32_t A6XX_SP_BLEND_CNTL_DUAL_COLOR_IN_ENABLE = 0x00000200;
inline constexpr uint32_t A6XX_SP_BLEND_CNTL_ALPHA_TO_COVERAGE = 0x00000400;
constexpr uint32_t A6XX_SP_BLEND_CNTL_ENABLE_BLEND(uint32_t v) {
    return field(v, A6XX_SP_BLEND_CNTL_ENABLE_BLEND__SHIFT, A6XX_SP_BLEND_CNTL_ENABLE_BLEND__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_SRGB_CNTL = 0xa98a;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT0 = 0x00000001;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT1 = 0x00000002;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT2 = 0x00000004;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT3 = 0x00000008;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT4 = 0x00000010;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT5 = 0x00000020;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT6 = 0x00000040;
inline constexpr uint32_t A6XX_SP_SRGB_CNTL_SRGB_MRT7 = 0x00000080;

inline constexpr uint32_t REG_A6XX_SP_FS_RENDER_COMPONENTS = 0xa98b;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT0__MASK = 0x0000000f;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT0__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT1__MASK = 0x000000f0;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT1__SHIFT = 4;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT2__MASK = 0x00000f00;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT2__SHIFT = 8;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT3__MASK = 0x0000f000;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT3__SHIFT = 12;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT4__MASK = 0x000f0000;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT4__SHIFT = 16;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT5__MASK = 0x00f00000;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT5__SHIFT = 20;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT6__MASK = 0x0f000000;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT6__SHIFT = 24;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT7__MASK = 0xf0000000;
inline constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT7__SHIFT = 28;
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT0(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT0__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT0__MASK);
}
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT1(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT1__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT1__MASK);
}
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT2(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT2__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT2__MASK);
}
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT3(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT3__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT3__MASK);
}
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT4(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT4__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT4__MASK);
}
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT5(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT5__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT5__MASK);
}
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT6(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT6__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT6__MASK);
}
constexpr uint32_t A6XX_SP_FS_RENDER_COMPONENTS_RT7(uint32_t v) {
    return field(v, A6XX_SP_FS_RENDER_COMPONENTS_RT7__SHIFT, A6XX_SP_FS_RENDER_COMPONENTS_RT7__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_OUTPUT_CNTL0 = 0xa98c;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_DUAL_COLOR_IN_ENABLE = 0x00000001;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_DEPTH_REGID__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_DEPTH_REGID__SHIFT = 8;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_SAMPMASK_REGID__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_SAMPMASK_REGID__SHIFT = 16;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_STENCILREF_REGID__MASK = 0xff000000;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_STENCILREF_REGID__SHIFT = 24;
constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_DEPTH_REGID(uint32_t v) {
    return field(v, A6XX_SP_FS_OUTPUT_CNTL0_DEPTH_REGID__SHIFT, A6XX_SP_FS_OUTPUT_CNTL0_DEPTH_REGID__MASK);
}
constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_SAMPMASK_REGID(uint32_t v) {
    return field(v, A6XX_SP_FS_OUTPUT_CNTL0_SAMPMASK_REGID__SHIFT, A6XX_SP_FS_OUTPUT_CNTL0_SAMPMASK_REGID__MASK);
}
constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL0_STENCILREF_REGID(uint32_t v) {
    return field(v, A6XX_SP_FS_OUTPUT_CNTL0_STENCILREF_REGID__SHIFT, A6XX_SP_FS_OUTPUT_CNTL0_STENCILREF_REGID__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_OUTPUT_CNTL1 = 0xa98d;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL1_MRT__MASK = 0x0000000f;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL1_MRT__SHIFT = 0;
constexpr uint32_t A6XX_SP_FS_OUTPUT_CNTL1_MRT(uint32_t v) {
    return field(v, A6XX_SP_FS_OUTPUT_CNTL1_MRT__SHIFT, A6XX_SP_FS_OUTPUT_CNTL1_MRT__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_OUTPUT = 0xa98e;
inline constexpr uint32_t REG_A6XX_SP_FS_OUTPUT__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_SP_FS_OUTPUT_REG = 0xa98e;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_REG_REGID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_REG_REGID__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_OUTPUT_REG_HALF_PRECISION = 0x00000100;
constexpr uint32_t A6XX_SP_FS_OUTPUT_REG_REGID(uint32_t v) {
    return field(v, A6XX_SP_FS_OUTPUT_REG_REGID__SHIFT, A6XX_SP_FS_OUTPUT_REG_REGID__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_MRT = 0xa996;
inline constexpr uint32_t REG_A6XX_SP_FS_MRT__STRIDE = 1;
inline constexpr uint32_t REG_A6XX_SP_FS_MRT_REG = 0xa996;
inline constexpr uint32_t A6XX_SP_FS_MRT_REG_COLOR_FORMAT__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_FS_MRT_REG_COLOR_FORMAT__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_MRT_REG_COLOR_SINT = 0x00000100;
inline constexpr uint32_t A6XX_SP_FS_MRT_REG_COLOR_UINT = 0x00000200;
inline constexpr uint32_t A6XX_SP_FS_MRT_REG_UNK10 = 0x00000400;
constexpr uint32_t A6XX_SP_FS_MRT_REG_COLOR_FORMAT(a6xx_format v) {
    return field(v, A6XX_SP_FS_MRT_REG_COLOR_FORMAT__SHIFT, A6XX_SP_FS_MRT_REG_COLOR_FORMAT__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_PREFETCH_CNTL = 0xa99e;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_COUNT__MASK = 0x00000007;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_COUNT__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_IJ_WRITE_DISABLE = 0x00000008;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_ENDOFQUAD = 0x00000010;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_WRITE_COLOR_TO_OUTPUT = 0x00000020;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID__MASK = 0x00007fc0;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID__SHIFT = 6;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID4COORD__MASK = 0x01ff0000;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID4COORD__SHIFT = 16;
constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_COUNT(uint32_t v) {
    return field(v, A6XX_SP_FS_PREFETCH_CNTL_COUNT__SHIFT, A6XX_SP_FS_PREFETCH_CNTL_COUNT__MASK);
}
constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID(uint32_t v) {
    return field(v, A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID__SHIFT, A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID__MASK);
}
constexpr uint32_t A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID4COORD(uint32_t v) {
    return field(v, A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID4COORD__SHIFT, A6XX_SP_FS_PREFETCH_CNTL_CONSTSLOTID4COORD__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_PREFETCH_CMD = 0xa99f;
inline constexpr uint32_t REG_A6XX_SP_FS_PREFETCH_CMD__STRIDE = 1;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_SRC__MASK = 127;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_SRC__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_SAMP_ID__MASK = 0x00000780;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_SAMP_ID__SHIFT = 7;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_TEX_ID__MASK = 0x0000f800;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_TEX_ID__SHIFT = 11;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_DST__MASK = 0x003f0000;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_DST__SHIFT = 16;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_WRMASK__MASK = 0x03c00000;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_WRMASK__SHIFT = 22;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_HALF = 0x04000000;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_BINDLESS = 0x10000000;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_CMD__MASK = 0xe0000000;
inline constexpr uint32_t A6XX_SP_FS_PREFETCH_CMD_CMD__SHIFT = 29;
enum a6xx_tex_prefetch_cmd : uint32_t {
    TEX_PREFETCH_SAM = 1,
};
constexpr uint32_t spFsPrefetchCmd(uint32_t src, uint32_t sampId, uint32_t texId, uint32_t dst, uint32_t wrmask, bool half, uint32_t cmd) {
    return field(src, A6XX_SP_FS_PREFETCH_CMD_SRC__SHIFT, A6XX_SP_FS_PREFETCH_CMD_SRC__MASK) |
           field(sampId, A6XX_SP_FS_PREFETCH_CMD_SAMP_ID__SHIFT, A6XX_SP_FS_PREFETCH_CMD_SAMP_ID__MASK) |
           field(texId, A6XX_SP_FS_PREFETCH_CMD_TEX_ID__SHIFT, A6XX_SP_FS_PREFETCH_CMD_TEX_ID__MASK) |
           field(dst, A6XX_SP_FS_PREFETCH_CMD_DST__SHIFT, A6XX_SP_FS_PREFETCH_CMD_DST__MASK) |
           field(wrmask, A6XX_SP_FS_PREFETCH_CMD_WRMASK__SHIFT, A6XX_SP_FS_PREFETCH_CMD_WRMASK__MASK) | (half ? A6XX_SP_FS_PREFETCH_CMD_HALF : 0u) |
           field(cmd, A6XX_SP_FS_PREFETCH_CMD_CMD__SHIFT, A6XX_SP_FS_PREFETCH_CMD_CMD__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_FS_TEX_COUNT = 0xa9a7;
inline constexpr uint32_t REG_A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET = 0xa9a9;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET__MASK = 0x0007ffff;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SCALE = 11;
constexpr uint32_t A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET(uint32_t v) {
    return field(v >> A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SCALE, A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET__SHIFT, A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET_OFFSET__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_FS_TEX_SAMP = 0xa9e0;
inline constexpr uint32_t REG_A6XX_SP_FS_TEX_CONST = 0xa9e4;
inline constexpr uint32_t REG_A6XX_SP_FS_CONFIG = 0xab04;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_BINDLESS_TEX = 0x00000001;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_BINDLESS_SAMP = 0x00000002;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_BINDLESS_IBO = 0x00000004;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_BINDLESS_UBO = 0x00000008;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_NTEX__MASK = 0x0001fe00;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_NTEX__SHIFT = 9;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_NSAMP__MASK = 0x003e0000;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_NSAMP__SHIFT = 17;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_NIBO__MASK = 0x1fc00000;
inline constexpr uint32_t A6XX_SP_FS_CONFIG_NIBO__SHIFT = 22;
constexpr uint32_t A6XX_SP_FS_CONFIG_NTEX(uint32_t v) {
    return field(v, A6XX_SP_FS_CONFIG_NTEX__SHIFT, A6XX_SP_FS_CONFIG_NTEX__MASK);
}
constexpr uint32_t A6XX_SP_FS_CONFIG_NSAMP(uint32_t v) {
    return field(v, A6XX_SP_FS_CONFIG_NSAMP__SHIFT, A6XX_SP_FS_CONFIG_NSAMP__MASK);
}
constexpr uint32_t A6XX_SP_FS_CONFIG_NIBO(uint32_t v) {
    return field(v, A6XX_SP_FS_CONFIG_NIBO__SHIFT, A6XX_SP_FS_CONFIG_NIBO__MASK);
}

inline constexpr uint32_t REG_A6XX_SP_IBO = 0xab1a;

inline constexpr uint32_t REG_A6XX_SP_TP_RAS_MSAA_CNTL = 0xb300;
inline constexpr uint32_t A6XX_SP_TP_RAS_MSAA_CNTL_SAMPLES__MASK = 0x00000003;
inline constexpr uint32_t A6XX_SP_TP_RAS_MSAA_CNTL_SAMPLES__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_TP_RAS_MSAA_CNTL_UNK2__MASK = 0x0000000c;
inline constexpr uint32_t A6XX_SP_TP_RAS_MSAA_CNTL_UNK2__SHIFT = 2;
constexpr uint32_t A6XX_SP_TP_RAS_MSAA_CNTL_SAMPLES(a3xx_msaa_samples v) {
    return field(v, A6XX_SP_TP_RAS_MSAA_CNTL_SAMPLES__SHIFT, A6XX_SP_TP_RAS_MSAA_CNTL_SAMPLES__MASK);
}
constexpr uint32_t A6XX_SP_TP_RAS_MSAA_CNTL_UNK2(uint32_t v) {
    return field(v, A6XX_SP_TP_RAS_MSAA_CNTL_UNK2__SHIFT, A6XX_SP_TP_RAS_MSAA_CNTL_UNK2__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_TP_DEST_MSAA_CNTL = 0xb301;
inline constexpr uint32_t A6XX_SP_TP_DEST_MSAA_CNTL_SAMPLES__MASK = 0x00000003;
inline constexpr uint32_t A6XX_SP_TP_DEST_MSAA_CNTL_SAMPLES__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_TP_DEST_MSAA_CNTL_MSAA_DISABLE = 0x00000004;
constexpr uint32_t A6XX_SP_TP_DEST_MSAA_CNTL_SAMPLES(a3xx_msaa_samples v) {
    return field(v, A6XX_SP_TP_DEST_MSAA_CNTL_SAMPLES__SHIFT, A6XX_SP_TP_DEST_MSAA_CNTL_SAMPLES__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_TP_SAMPLE_CONFIG = 0xb304;
inline constexpr uint32_t A6XX_SP_TP_SAMPLE_CONFIG_UNK0 = 0x00000001;
inline constexpr uint32_t A6XX_SP_TP_SAMPLE_CONFIG_LOCATION_ENABLE = 0x00000002;
inline constexpr uint32_t REG_A6XX_SP_TP_WINDOW_OFFSET = 0xb307;
inline constexpr uint32_t A6XX_SP_TP_WINDOW_OFFSET_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_SP_TP_WINDOW_OFFSET_X__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_TP_WINDOW_OFFSET_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_SP_TP_WINDOW_OFFSET_Y__SHIFT = 16;
constexpr uint32_t A6XX_SP_TP_WINDOW_OFFSET_X(uint32_t v) {
    return field(v, A6XX_SP_TP_WINDOW_OFFSET_X__SHIFT, A6XX_SP_TP_WINDOW_OFFSET_X__MASK);
}
constexpr uint32_t A6XX_SP_TP_WINDOW_OFFSET_Y(uint32_t v) {
    return field(v, A6XX_SP_TP_WINDOW_OFFSET_Y__SHIFT, A6XX_SP_TP_WINDOW_OFFSET_Y__MASK);
}
inline constexpr uint32_t REG_A6XX_SP_WINDOW_OFFSET = 0xb4d1;
inline constexpr uint32_t A6XX_SP_WINDOW_OFFSET_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_SP_WINDOW_OFFSET_X__SHIFT = 0;
inline constexpr uint32_t A6XX_SP_WINDOW_OFFSET_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_SP_WINDOW_OFFSET_Y__SHIFT = 16;
constexpr uint32_t A6XX_SP_WINDOW_OFFSET_X(uint32_t v) {
    return field(v, A6XX_SP_WINDOW_OFFSET_X__SHIFT, A6XX_SP_WINDOW_OFFSET_X__MASK);
}
constexpr uint32_t A6XX_SP_WINDOW_OFFSET_Y(uint32_t v) {
    return field(v, A6XX_SP_WINDOW_OFFSET_Y__SHIFT, A6XX_SP_WINDOW_OFFSET_Y__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_VS_CNTL = 0xb800;
inline constexpr uint32_t A6XX_HLSQ_VS_CNTL_CONSTLEN__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_VS_CNTL_CONSTLEN__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_VS_CNTL_CONSTLEN__SCALE = 2;
inline constexpr uint32_t A6XX_HLSQ_VS_CNTL_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_VS_CNTL_READ_IMM_SHARED_CONSTS = 0x00000200;
constexpr uint32_t A6XX_HLSQ_VS_CNTL_CONSTLEN(uint32_t v) {
    return field(v >> A6XX_HLSQ_VS_CNTL_CONSTLEN__SCALE, A6XX_HLSQ_VS_CNTL_CONSTLEN__SHIFT, A6XX_HLSQ_VS_CNTL_CONSTLEN__MASK);
}
inline constexpr uint32_t REG_A6XX_HLSQ_HS_CNTL = 0xb801;
inline constexpr uint32_t A6XX_HLSQ_HS_CNTL_CONSTLEN__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_HS_CNTL_CONSTLEN__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_HS_CNTL_CONSTLEN__SCALE = 2;
inline constexpr uint32_t A6XX_HLSQ_HS_CNTL_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_HS_CNTL_READ_IMM_SHARED_CONSTS = 0x00000200;
constexpr uint32_t A6XX_HLSQ_HS_CNTL_CONSTLEN(uint32_t v) {
    return field(v >> A6XX_HLSQ_HS_CNTL_CONSTLEN__SCALE, A6XX_HLSQ_HS_CNTL_CONSTLEN__SHIFT, A6XX_HLSQ_HS_CNTL_CONSTLEN__MASK);
}
inline constexpr uint32_t REG_A6XX_HLSQ_DS_CNTL = 0xb802;
inline constexpr uint32_t A6XX_HLSQ_DS_CNTL_CONSTLEN__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_DS_CNTL_CONSTLEN__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_DS_CNTL_CONSTLEN__SCALE = 2;
inline constexpr uint32_t A6XX_HLSQ_DS_CNTL_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_DS_CNTL_READ_IMM_SHARED_CONSTS = 0x00000200;
constexpr uint32_t A6XX_HLSQ_DS_CNTL_CONSTLEN(uint32_t v) {
    return field(v >> A6XX_HLSQ_DS_CNTL_CONSTLEN__SCALE, A6XX_HLSQ_DS_CNTL_CONSTLEN__SHIFT, A6XX_HLSQ_DS_CNTL_CONSTLEN__MASK);
}
inline constexpr uint32_t REG_A6XX_HLSQ_GS_CNTL = 0xb803;
inline constexpr uint32_t A6XX_HLSQ_GS_CNTL_CONSTLEN__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_GS_CNTL_CONSTLEN__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_GS_CNTL_CONSTLEN__SCALE = 2;
inline constexpr uint32_t A6XX_HLSQ_GS_CNTL_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_GS_CNTL_READ_IMM_SHARED_CONSTS = 0x00000200;
constexpr uint32_t A6XX_HLSQ_GS_CNTL_CONSTLEN(uint32_t v) {
    return field(v >> A6XX_HLSQ_GS_CNTL_CONSTLEN__SCALE, A6XX_HLSQ_GS_CNTL_CONSTLEN__SHIFT, A6XX_HLSQ_GS_CNTL_CONSTLEN__MASK);
}

inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_0_VARYINGS = 0x00000002;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_0_UNK2__MASK = 0x00000ffc;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_0_UNK2__SHIFT = 2;
constexpr uint32_t A6XX_HLSQ_FS_CNTL_0_UNK2(uint32_t v) {
    return field(v, A6XX_HLSQ_FS_CNTL_0_UNK2__SHIFT, A6XX_HLSQ_FS_CNTL_0_UNK2__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_CONTROL_1_REG = 0xb982;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD__MASK = 0x00000007;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD__SHIFT = 0;
constexpr uint32_t A6XX_HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD__SHIFT, A6XX_HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD__MASK);
}
inline constexpr uint32_t REG_A6XX_HLSQ_CONTROL_2_REG = 0xb983;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_FACEREGID__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_FACEREGID__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_SAMPLEID__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_SAMPLEID__SHIFT = 8;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_SAMPLEMASK__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_SAMPLEMASK__SHIFT = 16;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_CENTERRHW__MASK = 0xff000000;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_CENTERRHW__SHIFT = 24;
constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_FACEREGID(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_2_REG_FACEREGID__SHIFT, A6XX_HLSQ_CONTROL_2_REG_FACEREGID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_SAMPLEID(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_2_REG_SAMPLEID__SHIFT, A6XX_HLSQ_CONTROL_2_REG_SAMPLEID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_SAMPLEMASK(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_2_REG_SAMPLEMASK__SHIFT, A6XX_HLSQ_CONTROL_2_REG_SAMPLEMASK__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_2_REG_CENTERRHW(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_2_REG_CENTERRHW__SHIFT, A6XX_HLSQ_CONTROL_2_REG_CENTERRHW__MASK);
}
inline constexpr uint32_t REG_A6XX_HLSQ_CONTROL_3_REG = 0xb984;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_PIXEL__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_PIXEL__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_PIXEL__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_PIXEL__SHIFT = 8;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_CENTROID__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_CENTROID__SHIFT = 16;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_CENTROID__MASK = 0xff000000;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_CENTROID__SHIFT = 24;
constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_PIXEL(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_PIXEL__SHIFT, A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_PIXEL__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_PIXEL(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_PIXEL__SHIFT, A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_PIXEL__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_CENTROID(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_CENTROID__SHIFT, A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_CENTROID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_CENTROID(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_CENTROID__SHIFT, A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_CENTROID__MASK);
}
inline constexpr uint32_t REG_A6XX_HLSQ_CONTROL_4_REG = 0xb985;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_IJ_PERSP_SAMPLE__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_IJ_PERSP_SAMPLE__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_IJ_LINEAR_SAMPLE__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_IJ_LINEAR_SAMPLE__SHIFT = 8;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_XYCOORDREGID__MASK = 0x00ff0000;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_XYCOORDREGID__SHIFT = 16;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_ZWCOORDREGID__MASK = 0xff000000;
inline constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_ZWCOORDREGID__SHIFT = 24;
constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_IJ_PERSP_SAMPLE(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_4_REG_IJ_PERSP_SAMPLE__SHIFT, A6XX_HLSQ_CONTROL_4_REG_IJ_PERSP_SAMPLE__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_IJ_LINEAR_SAMPLE(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_4_REG_IJ_LINEAR_SAMPLE__SHIFT, A6XX_HLSQ_CONTROL_4_REG_IJ_LINEAR_SAMPLE__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_XYCOORDREGID(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_4_REG_XYCOORDREGID__SHIFT, A6XX_HLSQ_CONTROL_4_REG_XYCOORDREGID__MASK);
}
constexpr uint32_t A6XX_HLSQ_CONTROL_4_REG_ZWCOORDREGID(uint32_t v) {
    return field(v, A6XX_HLSQ_CONTROL_4_REG_ZWCOORDREGID__SHIFT, A6XX_HLSQ_CONTROL_4_REG_ZWCOORDREGID__MASK);
}

inline constexpr uint32_t REG_A6XX_HLSQ_FS_CNTL = 0xbb10;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_CONSTLEN__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_CONSTLEN__SHIFT = 0;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_CONSTLEN__SCALE = 2;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_ENABLED = 0x00000100;
inline constexpr uint32_t A6XX_HLSQ_FS_CNTL_READ_IMM_SHARED_CONSTS = 0x00000200;
constexpr uint32_t A6XX_HLSQ_FS_CNTL_CONSTLEN(uint32_t v) {
    return field(v >> A6XX_HLSQ_FS_CNTL_CONSTLEN__SCALE, A6XX_HLSQ_FS_CNTL_CONSTLEN__SHIFT, A6XX_HLSQ_FS_CNTL_CONSTLEN__MASK);
}

inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_PRIM_TYPE__MASK = 0x0000003f;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_PRIM_TYPE__SHIFT = 0;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_SOURCE_SELECT__MASK = 0x000000c0;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_SOURCE_SELECT__SHIFT = 6;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_VIS_CULL__MASK = 0x00000300;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_VIS_CULL__SHIFT = 8;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__MASK = 0x00000c00;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__SHIFT = 10;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_PATCH_TYPE__MASK = 0x00003000;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_PATCH_TYPE__SHIFT = 12;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_GS_ENABLE = 0x00010000;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_0_TESS_ENABLE = 0x00020000;
constexpr uint32_t CP_DRAW_INDX_OFFSET_0_PRIM_TYPE(pc_di_primtype v) {
    return field(v, CP_DRAW_INDX_OFFSET_0_PRIM_TYPE__SHIFT, CP_DRAW_INDX_OFFSET_0_PRIM_TYPE__MASK);
}
constexpr uint32_t CP_DRAW_INDX_OFFSET_0_SOURCE_SELECT(pc_di_src_sel v) {
    return field(v, CP_DRAW_INDX_OFFSET_0_SOURCE_SELECT__SHIFT, CP_DRAW_INDX_OFFSET_0_SOURCE_SELECT__MASK);
}
constexpr uint32_t CP_DRAW_INDX_OFFSET_0_VIS_CULL(pc_di_vis_cull_mode v) {
    return field(v, CP_DRAW_INDX_OFFSET_0_VIS_CULL__SHIFT, CP_DRAW_INDX_OFFSET_0_VIS_CULL__MASK);
}
constexpr uint32_t CP_DRAW_INDX_OFFSET_0_INDEX_SIZE(a4xx_index_size v) {
    return field(v, CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__SHIFT, CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__MASK);
}
constexpr uint32_t CP_DRAW_INDX_OFFSET_0_PATCH_TYPE(a6xx_patch_type v) {
    return field(v, CP_DRAW_INDX_OFFSET_0_PATCH_TYPE__SHIFT, CP_DRAW_INDX_OFFSET_0_PATCH_TYPE__MASK);
}
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_1_NUM_INSTANCES__MASK = 0xffffffff;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_1_NUM_INSTANCES__SHIFT = 0;
constexpr uint32_t CP_DRAW_INDX_OFFSET_1_NUM_INSTANCES(uint32_t v) {
    return field(v, CP_DRAW_INDX_OFFSET_1_NUM_INSTANCES__SHIFT, CP_DRAW_INDX_OFFSET_1_NUM_INSTANCES__MASK);
}
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_2_NUM_INDICES__MASK = 0xffffffff;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_2_NUM_INDICES__SHIFT = 0;
constexpr uint32_t CP_DRAW_INDX_OFFSET_2_NUM_INDICES(uint32_t v) {
    return field(v, CP_DRAW_INDX_OFFSET_2_NUM_INDICES__SHIFT, CP_DRAW_INDX_OFFSET_2_NUM_INDICES__MASK);
}
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_3_FIRST_INDX__MASK = 0xffffffff;
inline constexpr uint32_t CP_DRAW_INDX_OFFSET_3_FIRST_INDX__SHIFT = 0;
constexpr uint32_t CP_DRAW_INDX_OFFSET_3_FIRST_INDX(uint32_t v) {
    return field(v, CP_DRAW_INDX_OFFSET_3_FIRST_INDX__SHIFT, CP_DRAW_INDX_OFFSET_3_FIRST_INDX__MASK);
}

inline constexpr uint32_t kPrimAllocThreshold = 7;
inline constexpr uint32_t kBranchstackSize = 64;
inline constexpr uint32_t kMaxConstPipeline = 512;
inline constexpr uint32_t kVsConstlenFloor = 8;
inline constexpr uint32_t kProgramAlign = 128;
inline constexpr uint32_t kSpXsPvtMemAddrAlign = 32;
inline constexpr uint32_t kMrtBaseAlign = 64;
inline constexpr uint32_t kMrtPitchAlign = 64;
inline constexpr uint32_t kMrtPitchMax = 0xffff << 6;
inline constexpr uint32_t kLocNone = 0xff;
inline constexpr uint32_t kMaxGuardband = 0x1ff;
inline constexpr uint32_t kVpcVaryingRegs = 8;
inline constexpr uint32_t kVpcVarDisableRegs = 4;
inline constexpr uint32_t kMrtCount = 8;
inline constexpr uint32_t kViewportWords = 6;

enum ir3_bary : uint32_t {
    IJ_PERSP_PIXEL = 0,
    IJ_PERSP_SAMPLE = 1,
    IJ_PERSP_CENTROID = 2,
    IJ_PERSP_CENTER_RHW = 3,
    IJ_LINEAR_PIXEL = 4,
    IJ_LINEAR_CENTROID = 5,
    IJ_LINEAR_SAMPLE = 6,
    IJ_COUNT = 7,
};

constexpr bool validReg(uint32_t regid) { return regid != kRegidNone; }

static_assert(A6XX_RB_BIN_CONTROL_BINW__MASK == A6XX_GRAS_BIN_CONTROL_BINW__MASK && A6XX_RB_BIN_CONTROL_BINW__SCALE == A6XX_GRAS_BIN_CONTROL_BINW__SCALE &&
                  A6XX_RB_BIN_CONTROL_BINH__MASK == A6XX_GRAS_BIN_CONTROL_BINH__MASK && A6XX_RB_BIN_CONTROL_BINH__SCALE == A6XX_GRAS_BIN_CONTROL_BINH__SCALE &&
                  A6XX_RB_BIN_CONTROL_RENDER_MODE__MASK == A6XX_GRAS_BIN_CONTROL_RENDER_MODE__MASK &&
                  A6XX_RB_BIN_CONTROL_FORCE_LRZ_WRITE_DIS == A6XX_GRAS_BIN_CONTROL_FORCE_LRZ_WRITE_DIS &&
                  A6XX_RB_BIN_CONTROL_BUFFERS_LOCATION__MASK == A6XX_GRAS_BIN_CONTROL_BUFFERS_LOCATION__MASK &&
                  A6XX_RB_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__MASK == A6XX_GRAS_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK__MASK,
              "GRAS_BIN_CONTROL and RB_BIN_CONTROL have the same layout: binControl() writes both");
static_assert(A6XX_SP_FS_CONFIG_ENABLED == A6XX_SP_VS_CONFIG_ENABLED && A6XX_SP_FS_CONFIG_NTEX__MASK == A6XX_SP_VS_CONFIG_NTEX__MASK &&
                  A6XX_SP_FS_CONFIG_NSAMP__MASK == A6XX_SP_VS_CONFIG_NSAMP__MASK && A6XX_SP_FS_CONFIG_NIBO__MASK == A6XX_SP_VS_CONFIG_NIBO__MASK &&
                  A6XX_SP_HS_CONFIG_NIBO__MASK == A6XX_SP_VS_CONFIG_NIBO__MASK && A6XX_SP_DS_CONFIG_NIBO__MASK == A6XX_SP_VS_CONFIG_NIBO__MASK &&
                  A6XX_SP_GS_CONFIG_NIBO__MASK == A6XX_SP_VS_CONFIG_NIBO__MASK && A6XX_SP_CS_CONFIG_NIBO__MASK == A6XX_SP_VS_CONFIG_NIBO__MASK,
              "the five SP_xS_CONFIG registers have the same layout: spXsConfig() writes any of them");
static_assert(A6XX_HLSQ_FS_CNTL_CONSTLEN__MASK == A6XX_HLSQ_VS_CNTL_CONSTLEN__MASK && A6XX_HLSQ_FS_CNTL_CONSTLEN__SCALE == A6XX_HLSQ_VS_CNTL_CONSTLEN__SCALE &&
                  A6XX_HLSQ_FS_CNTL_ENABLED == A6XX_HLSQ_VS_CNTL_ENABLED && A6XX_HLSQ_CS_CNTL_CONSTLEN__SCALE == A6XX_HLSQ_VS_CNTL_CONSTLEN__SCALE,
              "HLSQ_VS_CNTL, HLSQ_FS_CNTL and HLSQ_CS_CNTL have the same layout");
static_assert(A6XX_RB_RENDER_CONTROL0_IJ_PERSP_PIXEL == A6XX_GRAS_CNTL_IJ_PERSP_PIXEL && A6XX_RB_RENDER_CONTROL0_IJ_PERSP_CENTROID == A6XX_GRAS_CNTL_IJ_PERSP_CENTROID &&
                  A6XX_RB_RENDER_CONTROL0_IJ_PERSP_SAMPLE == A6XX_GRAS_CNTL_IJ_PERSP_SAMPLE && A6XX_RB_RENDER_CONTROL0_IJ_LINEAR_PIXEL == A6XX_GRAS_CNTL_IJ_LINEAR_PIXEL &&
                  A6XX_RB_RENDER_CONTROL0_IJ_LINEAR_CENTROID == A6XX_GRAS_CNTL_IJ_LINEAR_CENTROID && A6XX_RB_RENDER_CONTROL0_IJ_LINEAR_SAMPLE == A6XX_GRAS_CNTL_IJ_LINEAR_SAMPLE &&
                  A6XX_RB_RENDER_CONTROL0_COORD_MASK__MASK == A6XX_GRAS_CNTL_COORD_MASK__MASK,
              "GRAS_CNTL's IJ bits and COORD_MASK sit where RB_RENDER_CONTROL0's do: one ijBits() value serves both");
static_assert(A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_MASK__MASK == A6XX_VPC_VS_CLIP_CNTL_CLIP_MASK__MASK &&
                  A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_03_LOC__MASK == A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_03_LOC__MASK &&
                  A6XX_VPC_VS_CLIP_CNTL_V2_CLIP_DIST_47_LOC__MASK == A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_47_LOC__MASK &&
                  A6XX_VPC_VS_LAYER_CNTL_V2_LAYERLOC__MASK == A6XX_VPC_VS_LAYER_CNTL_LAYERLOC__MASK &&
                  A6XX_VPC_VS_LAYER_CNTL_V2_VIEWLOC__MASK == A6XX_VPC_VS_LAYER_CNTL_VIEWLOC__MASK &&
                  A6XX_VPC_VS_LAYER_CNTL_V2_SHADINGRATELOC__MASK == A6XX_VPC_VS_LAYER_CNTL_SHADINGRATELOC__MASK,
              "the _V2 copies of VPC_VS_CLIP_CNTL and VPC_VS_LAYER_CNTL take the same word");
static_assert(A6XX_RB_FS_OUTPUT_CNTL1_MRT__MASK == A6XX_SP_FS_OUTPUT_CNTL1_MRT__MASK && A6XX_RB_RENDER_COMPONENTS_RT0__MASK == A6XX_SP_FS_RENDER_COMPONENTS_RT0__MASK &&
                  A6XX_RB_RENDER_COMPONENTS_RT7__MASK == A6XX_SP_FS_RENDER_COMPONENTS_RT7__MASK,
              "the SP and RB copies of FS_OUTPUT_CNTL1 and RENDER_COMPONENTS take the same word");
static_assert(A6XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT__MASK == A6XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT__MASK &&
                  A6XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT__MASK == A6XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT__MASK &&
                  A6XX_SP_FS_CTRL_REG0_BRANCHSTACK__MASK == A6XX_SP_VS_CTRL_REG0_BRANCHSTACK__MASK &&
                  A6XX_SP_FS_CTRL_REG0_MERGEDREGS != A6XX_SP_VS_CTRL_REG0_MERGEDREGS,
              "the footprints and branch stack sit alike in SP_VS_CTRL_REG0 and SP_FS_CTRL_REG0; MERGEDREGS does not (bit 20 vs 31)");
static_assert(A6XX_RB_WINDOW_OFFSET_X__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X__MASK && A6XX_RB_WINDOW_OFFSET_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK &&
                  A6XX_RB_WINDOW_OFFSET2_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK && A6XX_SP_WINDOW_OFFSET_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK &&
                  A6XX_SP_TP_WINDOW_OFFSET_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK && A6XX_GRAS_SC_WINDOW_SCISSOR_BR_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK &&
                  A6XX_GRAS_2D_RESOLVE_CNTL_1_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK && A6XX_GRAS_2D_RESOLVE_CNTL_2_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK,
              "a6xx_reg_xy: the window scissor, the four window offsets and the 2D resolve registers share the 14-bit X/Y form (regXY)");
static_assert(A6XX_GRAS_SC_SCREEN_SCISSOR_BR_Y__MASK == A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y__MASK && A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL_Y__MASK == A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y__MASK &&
                  A6XX_GRAS_SC_VIEWPORT_SCISSOR_BR_Y__MASK == A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y__MASK && A6XX_GRAS_SC_SCREEN_SCISSOR_TL_X__MASK == 0xffff,
              "a6xx_scissor_xy: the screen and viewport scissors share the 16-bit X/Y form (scissorXY)");
static_assert(A6XX_RB_RAS_MSAA_CNTL_SAMPLES__MASK == A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES__MASK && A6XX_SP_TP_RAS_MSAA_CNTL_SAMPLES__MASK == A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES__MASK &&
                  A6XX_RB_DEST_MSAA_CNTL_MSAA_DISABLE == A6XX_GRAS_DEST_MSAA_CNTL_MSAA_DISABLE && A6XX_SP_TP_DEST_MSAA_CNTL_MSAA_DISABLE == A6XX_GRAS_DEST_MSAA_CNTL_MSAA_DISABLE,
              "the GRAS, RB and SP_TP MSAA registers take the same words");
static_assert(A6XX_RB_MRT_PITCH__SCALE == A6XX_RB_MRT_ARRAY_PITCH__SCALE && A6XX_RB_DEPTH_BUFFER_PITCH__SCALE == A6XX_RB_MRT_PITCH__SCALE &&
                  (1u << A6XX_RB_MRT_PITCH__SCALE) == kMrtPitchAlign,
              "the colour and depth pitches are held in 64-byte units");

constexpr uint32_t regRbMrt(uint32_t reg0, uint32_t i) { return reg0 + REG_A6XX_RB_MRT__STRIDE * i; }
constexpr uint32_t regRbMrtFlagBuffer(uint32_t reg0, uint32_t i) { return reg0 + REG_A6XX_RB_MRT_FLAG_BUFFER__STRIDE * i; }
constexpr uint32_t regGrasClVport(uint32_t reg0, uint32_t i) { return reg0 + REG_A6XX_GRAS_CL_VPORT__STRIDE * i; }
constexpr uint32_t regGrasClZClamp(uint32_t reg0, uint32_t i) { return reg0 + REG_A6XX_GRAS_CL_Z_CLAMP__STRIDE * i; }
constexpr uint32_t regGrasScScreenScissor(uint32_t reg0, uint32_t i) { return reg0 + REG_A6XX_GRAS_SC_SCREEN_SCISSOR__STRIDE * i; }
constexpr uint32_t regGrasScViewportScissor(uint32_t reg0, uint32_t i) { return reg0 + REG_A6XX_GRAS_SC_VIEWPORT_SCISSOR__STRIDE * i; }
constexpr uint32_t regSpVsOutReg(uint32_t i) { return REG_A6XX_SP_VS_OUT_REG + REG_A6XX_SP_VS_OUT__STRIDE * i; }
constexpr uint32_t regSpVsVpcDstReg(uint32_t i) { return REG_A6XX_SP_VS_VPC_DST_REG + REG_A6XX_SP_VS_VPC_DST__STRIDE * i; }
constexpr uint32_t regSpFsOutputReg(uint32_t i) { return REG_A6XX_SP_FS_OUTPUT_REG + REG_A6XX_SP_FS_OUTPUT__STRIDE * i; }
constexpr uint32_t regSpFsMrtReg(uint32_t i) { return REG_A6XX_SP_FS_MRT_REG + REG_A6XX_SP_FS_MRT__STRIDE * i; }
constexpr uint32_t regVpcVaryingInterpMode(uint32_t i) { return REG_A6XX_VPC_VARYING_INTERP_MODE + REG_A6XX_VPC_VARYING_INTERP__STRIDE * i; }
constexpr uint32_t regVpcVaryingPsReplMode(uint32_t i) { return REG_A6XX_VPC_VARYING_PS_REPL_MODE + REG_A6XX_VPC_VARYING_PS_REPL__STRIDE * i; }
constexpr uint32_t regVpcVarDisable(uint32_t i) { return REG_A6XX_VPC_VAR_DISABLE + REG_A6XX_VPC_VAR__STRIDE * i; }
constexpr uint32_t regVfdFetchBase(uint32_t i) { return REG_A6XX_VFD_FETCH_BASE + REG_A6XX_VFD_FETCH__STRIDE * i; }
constexpr uint32_t regVfdFetchStride(uint32_t i) { return REG_A6XX_VFD_FETCH_STRIDE + REG_A6XX_VFD_FETCH__STRIDE * i; }
constexpr uint32_t regVfdDecodeInstr(uint32_t i) { return REG_A6XX_VFD_DECODE_INSTR + REG_A6XX_VFD_DECODE__STRIDE * i; }
constexpr uint32_t regVfdDecodeStepRate(uint32_t i) { return REG_A6XX_VFD_DECODE_STEP_RATE + REG_A6XX_VFD_DECODE__STRIDE * i; }
constexpr uint32_t regVfdDestCntlInstr(uint32_t i) { return REG_A6XX_VFD_DEST_CNTL_INSTR + REG_A6XX_VFD_DEST_CNTL__STRIDE * i; }

constexpr uint32_t fui(float f) {
    uint32_t sign = (f < 0.0f || (f == 0.0f && (1.0f / f) < 0.0f)) ? 0x80000000u : 0u;
    if (f != f) {
        return 0x7fc00000u;
    }
    float a = f < 0 ? -f : f;
    if (a == 0.0f) {
        return sign;
    }
    if (a > 3.4028234663852886e38f) {
        return sign | 0x7f800000u;
    }
    int e = 127;
    while (a >= 2.0f) {
        a *= 0.5f;
        e++;
    }
    while (a < 1.0f && e > 1) {
        a *= 2.0f;
        e--;
    }
    if (a < 1.0f) {
        return sign | uint32_t(a * 8388608.0f);
    }
    return sign | (uint32_t(e) << 23) | uint32_t((a - 1.0f) * 8388608.0f);
}

struct ViewportWords {
    uint32_t xoffset, xscale, yoffset, yscale, zoffset, zscale;
};
constexpr ViewportWords viewportWords(double x, double y, double width, double height, double znear, double zfar) {
    float xs = float(width) / 2.0f;
    float ys = float(height) / 2.0f;
    return ViewportWords{fui(float(x) + xs), fui(xs), fui(float(y) + ys), fui(-ys), fui(float(znear)), fui(float(zfar) - float(znear))};
}

constexpr uint32_t calcGuardband(float offset, float scale) {
    float as = scale < 0 ? -scale : scale;
    if (as == 0.0f) {
        return kMaxGuardband;
    }
    float gbMinNdc = (-32768.0f - offset) / as;
    float gbMaxNdc = (32767.0f - offset) / as;
    float gbAdj = -gbMinNdc < gbMaxNdc ? -gbMinNdc : gbMaxNdc;
    if (!(gbAdj >= 1.0f)) {
        return kMaxGuardband;
    }
    int e = 0;
    float m = gbAdj;
    while (m >= 1.0f) {
        m *= 0.5f;
        e++;
    }
    if (e > 8) {
        return kMaxGuardband;
    }
    return (uint32_t(e - 1) << 6) | (uint32_t(m * 128.0f) - 64u);
}

constexpr uint32_t guardbandClipAdj(double xoffset, double xscale, double yoffset, double yscale) {
    uint32_t h = calcGuardband(float(xoffset), float(xscale));
    uint32_t v = calcGuardband(float(yoffset), float(yscale));
    return A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_HORZ(h < 511 ? h : 511) | A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ_VERT(v < 511 ? v : 511);
}

constexpr uint32_t regXY(uint32_t x, uint32_t y) { return A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X(x) | A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y(y); }
constexpr uint32_t scissorXY(uint32_t x, uint32_t y) { return A6XX_GRAS_SC_SCREEN_SCISSOR_TL_X(x) | A6XX_GRAS_SC_SCREEN_SCISSOR_TL_Y(y); }

constexpr uint32_t binControl(a6xx_render_mode mode, a6xx_buffers_location where, a6xx_lrz_feedback_mask lrz, uint32_t binw = 0,
                              uint32_t binh = 0) {
    return A6XX_GRAS_BIN_CONTROL_BINW(binw) | A6XX_GRAS_BIN_CONTROL_BINH(binh) | A6XX_GRAS_BIN_CONTROL_RENDER_MODE(mode) |
           A6XX_GRAS_BIN_CONTROL_BUFFERS_LOCATION(where) | A6XX_GRAS_BIN_CONTROL_LRZ_FEEDBACK_ZMODE_MASK(lrz);
}
constexpr uint32_t binControlSysmem(bool lrzFeedback) {
    return binControl(RENDERING_PASS, BUFFERS_IN_SYSMEM, lrzFeedback ? LRZ_FEEDBACK_EARLY_Z_OR_EARLY_LRZ_LATE_Z : LRZ_FEEDBACK_NONE);
}

constexpr uint32_t binControlGmem(bool lrzFeedback, uint32_t binw, uint32_t binh) {
    return binControl(RENDERING_PASS, BUFFERS_IN_GMEM, lrzFeedback ? LRZ_FEEDBACK_EARLY_LRZ_LATE_Z : LRZ_FEEDBACK_NONE, binw, binh) |
           (lrzFeedback ? 0u : A6XX_GRAS_BIN_CONTROL_FORCE_LRZ_WRITE_DIS);
}
constexpr uint32_t kGmemCcuColorOffset = kGmemBytes - kNumCcu * kSysmemPerCcuColorCacheSize / kGmemCcuColorCacheFraction;
constexpr uint32_t rbCcuCntlGmem() {
    return (kHasGmemFastClear ? 0u : A6XX_RB_CCU_CNTL_GMEM_FAST_CLEAR_DISABLE) | A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI(kGmemCcuColorOffset >> 21) |
           A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE(CCU_CACHE_SIZE_QUARTER) | A6XX_RB_CCU_CNTL_COLOR_OFFSET(kGmemCcuColorOffset & 0x1fffff);
}
static_assert(rbCcuCntlGmem() == 0x3c400000, "the GMEM CCU layout turnip computes for this chip");

inline constexpr uint32_t CP_COND_REG_EXEC = 0x47;
inline constexpr uint32_t CP_REG_TEST = 0x39;
inline constexpr uint32_t CP_COND_REG_EXEC_PRED_TEST = 1u << 28;
inline constexpr uint32_t kVscStateReg = 0x0c38;
constexpr uint32_t vscTileRegTest(uint32_t pipe, uint32_t slot) {
    return (kVscStateReg + pipe) | (slot << 20) | (1u << 25);
}
inline constexpr uint32_t CP_COND_REG_EXEC_RENDER_GMEM_SYSMEM = (3u << 28) | (1u << 26) | (1u << 27);
inline constexpr uint32_t CP_REG_WRITE = 0x6d;
inline constexpr uint32_t kNumVscPipes = 32;
inline constexpr uint32_t REG_A6XX_VSC_BIN_SIZE = 0x0c02;
inline constexpr uint32_t REG_A6XX_VSC_DRAW_STRM_SIZE_ADDRESS = 0x0c03;
inline constexpr uint32_t REG_A6XX_VSC_BIN_COUNT = 0x0c06;
inline constexpr uint32_t REG_A6XX_VSC_PIPE_CONFIG_REG = 0x0c10;
inline constexpr uint32_t REG_A6XX_VSC_PRIM_STRM_ADDRESS = 0x0c30;
inline constexpr uint32_t REG_A6XX_VSC_PRIM_STRM_PITCH = 0x0c32;
inline constexpr uint32_t REG_A6XX_VSC_DRAW_STRM_ADDRESS = 0x0c34;
inline constexpr uint32_t REG_A6XX_VSC_DRAW_STRM_PITCH = 0x0c36;
constexpr uint32_t vscBinSize(uint32_t w, uint32_t h) { return (w >> 5) | (h >> 4) << 8; }
constexpr uint32_t vscBinCount(uint32_t nx, uint32_t ny) { return nx << 1 | ny << 11; }
constexpr uint32_t vscPipeConfig(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { return x | y << 10 | w << 20 | h << 26; }
constexpr uint32_t cpSetBinData5_0(uint32_t vscSize, uint32_t n) { return vscSize << 16 | n << 22; }

constexpr uint32_t rbMrtBufInfo(a6xx_format fmt, a6xx_tile_mode tile, a3xx_color_swap swap) {
    return A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT(fmt) | A6XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE(tile) | A6XX_RB_MRT_BUF_INFO_COLOR_SWAP(swap);
}
constexpr bool rbMrtPitchValid(uint32_t bytes) { return bytes != 0 && bytes % kMrtPitchAlign == 0 && bytes <= kMrtPitchMax; }
constexpr uint32_t rbMrtPitch(uint32_t bytes) { return A6XX_RB_MRT_PITCH(bytes); }
constexpr uint32_t rbMrtArrayPitch(uint32_t bytes) { return A6XX_RB_MRT_ARRAY_PITCH(bytes); }
constexpr uint32_t spFsMrtReg(a6xx_format fmt, bool sint, bool uint_) {
    return A6XX_SP_FS_MRT_REG_COLOR_FORMAT(fmt) | (sint ? A6XX_SP_FS_MRT_REG_COLOR_SINT : 0u) | (uint_ ? A6XX_SP_FS_MRT_REG_COLOR_UINT : 0u);
}
constexpr uint32_t rbMrtControl(uint32_t componentMask) { return A6XX_RB_MRT_CONTROL_COMPONENT_ENABLE(componentMask); }
constexpr uint32_t rbBlendCntl(bool independentBlend, uint32_t sampleMask = 0xffff) {
    return (independentBlend ? A6XX_RB_BLEND_CNTL_INDEPENDENT_BLEND : 0u) | A6XX_RB_BLEND_CNTL_SAMPLE_MASK(sampleMask);
}
constexpr uint32_t renderComponents(uint32_t numColorOutputs) {
    uint32_t v = 0;
    for (uint32_t i = 0; i < numColorOutputs && i < kMrtCount; i++) {
        v |= A6XX_RB_RENDER_COMPONENTS_RT0(0xf) << (i * 4);
    }
    return v;
}
constexpr uint32_t grasScCntlSysmem() { return A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE(2) | A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE(NO_FLUSH); }
constexpr uint32_t rbRenderCntlSysmem() { return A6XX_RB_RENDER_CNTL_CCUSINGLECACHELINESIZE(2); }

constexpr uint32_t drawIndxOffset0(pc_di_primtype prim, pc_di_src_sel src, pc_di_vis_cull_mode vis) {
    return CP_DRAW_INDX_OFFSET_0_PRIM_TYPE(prim) | CP_DRAW_INDX_OFFSET_0_SOURCE_SELECT(src) | CP_DRAW_INDX_OFFSET_0_VIS_CULL(vis);
}

constexpr uint32_t branchstackHw(uint32_t branchstack) { return ((branchstack < kBranchstackSize ? branchstack : kBranchstackSize) + 1) / 2; }
constexpr uint32_t spVsCtrlReg0(uint32_t fullRegs, uint32_t halfRegs, uint32_t branchstack, bool mergedregs = true, bool earlyPreamble = false) {
    return A6XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT(halfRegs) | A6XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT(fullRegs) |
           A6XX_SP_VS_CTRL_REG0_BRANCHSTACK(branchstack) | (mergedregs ? A6XX_SP_VS_CTRL_REG0_MERGEDREGS : 0u) |
           (earlyPreamble ? A6XX_SP_VS_CTRL_REG0_EARLYPREAMBLE : 0u);
}
constexpr uint32_t spFsCtrlReg0(uint32_t fullRegs, uint32_t halfRegs, uint32_t branchstack, a6xx_threadsize threadsize, bool varying,
                                bool lodpixmask, bool pixlodenable, bool earlyPreamble = false, bool mergedregs = true) {
    return A6XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT(halfRegs) | A6XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT(fullRegs) |
           A6XX_SP_FS_CTRL_REG0_BRANCHSTACK(branchstack) | A6XX_SP_FS_CTRL_REG0_THREADSIZE(threadsize) |
           (varying ? A6XX_SP_FS_CTRL_REG0_VARYING : 0u) | (lodpixmask ? A6XX_SP_FS_CTRL_REG0_LODPIXMASK : 0u) | A6XX_SP_FS_CTRL_REG0_UNK24 |
           (pixlodenable ? A6XX_SP_FS_CTRL_REG0_PIXLODENABLE : 0u) | (earlyPreamble ? A6XX_SP_FS_CTRL_REG0_EARLYPREAMBLE : 0u) |
           (mergedregs ? A6XX_SP_FS_CTRL_REG0_MERGEDREGS : 0u);
}
constexpr uint32_t hlsqVsCntl(uint32_t constlenVec4) { return A6XX_HLSQ_VS_CNTL_CONSTLEN((constlenVec4 + 3) & ~3u) | A6XX_HLSQ_VS_CNTL_ENABLED; }
constexpr uint32_t hlsqFsCntl(uint32_t constlenVec4) { return A6XX_HLSQ_FS_CNTL_CONSTLEN((constlenVec4 + 3) & ~3u) | A6XX_HLSQ_FS_CNTL_ENABLED; }
constexpr uint32_t spXsConfig(uint32_t ntex, uint32_t nsamp, uint32_t nibo) {
    return A6XX_SP_VS_CONFIG_ENABLED | A6XX_SP_VS_CONFIG_NTEX(ntex) | A6XX_SP_VS_CONFIG_NSAMP(nsamp) | A6XX_SP_VS_CONFIG_NIBO(nibo);
}
constexpr uint32_t hlsqFsCntl0(a6xx_threadsize threadsize, bool varyings) {
    return A6XX_HLSQ_FS_CNTL_0_THREADSIZE(threadsize) | (varyings ? A6XX_HLSQ_FS_CNTL_0_VARYINGS : 0u);
}

constexpr uint32_t vfdControl1(uint32_t vtx, uint32_t inst, uint32_t primid, uint32_t viewid) {
    return A6XX_VFD_CONTROL_1_REGID4VTX(vtx) | A6XX_VFD_CONTROL_1_REGID4INST(inst) | A6XX_VFD_CONTROL_1_REGID4PRIMID(primid) |
           A6XX_VFD_CONTROL_1_REGID4VIEWID(viewid);
}
constexpr uint32_t vfdControl2None() { return A6XX_VFD_CONTROL_2_REGID_HSRELPATCHID(kRegidNone) | A6XX_VFD_CONTROL_2_REGID_INVOCATIONID(kRegidNone); }
constexpr uint32_t vfdControl3None() {
    return A6XX_VFD_CONTROL_3_REGID_DSPRIMID(kRegidNone) | A6XX_VFD_CONTROL_3_REGID_DSRELPATCHID(kRegidNone) |
           A6XX_VFD_CONTROL_3_REGID_TESSX(kRegidNone) | A6XX_VFD_CONTROL_3_REGID_TESSY(kRegidNone);
}
constexpr uint32_t vfdControl4None() { return A6XX_VFD_CONTROL_4_UNK0(kRegidNone); }
constexpr uint32_t vfdControl5None() { return A6XX_VFD_CONTROL_5_REGID_GSHEADER(kRegidNone) | A6XX_VFD_CONTROL_5_UNK8(kRegidNone); }
constexpr uint32_t vfdDecodeInstr(uint32_t binding, uint32_t offset, bool instanced, a6xx_format fmt, a3xx_color_swap swap, bool isFloat) {
    return A6XX_VFD_DECODE_INSTR_IDX(binding) | A6XX_VFD_DECODE_INSTR_OFFSET(offset) | (instanced ? A6XX_VFD_DECODE_INSTR_INSTANCED : 0u) |
           A6XX_VFD_DECODE_INSTR_FORMAT(fmt) | A6XX_VFD_DECODE_INSTR_SWAP(swap) | A6XX_VFD_DECODE_INSTR_UNK30 |
           (isFloat ? A6XX_VFD_DECODE_INSTR_FLOAT : 0u);
}
constexpr uint32_t vfdDestCntlInstr(uint32_t writemask, uint32_t regid) {
    return A6XX_VFD_DEST_CNTL_INSTR_WRITEMASK(writemask) | A6XX_VFD_DEST_CNTL_INSTR_REGID(regid);
}

constexpr uint32_t spVsOutReg(uint32_t aRegid, uint32_t aCompmask, uint32_t bRegid, uint32_t bCompmask) {
    return A6XX_SP_VS_OUT_REG_A_REGID(aRegid) | A6XX_SP_VS_OUT_REG_A_COMPMASK(aCompmask) | A6XX_SP_VS_OUT_REG_B_REGID(bRegid) |
           A6XX_SP_VS_OUT_REG_B_COMPMASK(bCompmask);
}
constexpr uint32_t spVsVpcDstReg(uint32_t loc0, uint32_t loc1, uint32_t loc2, uint32_t loc3) {
    return A6XX_SP_VS_VPC_DST_REG_OUTLOC0(loc0) | A6XX_SP_VS_VPC_DST_REG_OUTLOC1(loc1) | A6XX_SP_VS_VPC_DST_REG_OUTLOC2(loc2) |
           A6XX_SP_VS_VPC_DST_REG_OUTLOC3(loc3);
}
constexpr uint32_t spVsPrimitiveCntl(uint32_t out, uint32_t flagsRegid = 0) {
    return A6XX_SP_VS_PRIMITIVE_CNTL_OUT(out) | A6XX_SP_VS_PRIMITIVE_CNTL_FLAGS_REGID(flagsRegid);
}
constexpr uint32_t vpcVsPack(uint32_t strideInVpc, uint32_t positionLoc, uint32_t psizeLoc = kLocNone, uint32_t extraPos = 0) {
    return A6XX_VPC_VS_PACK_STRIDE_IN_VPC(strideInVpc) | A6XX_VPC_VS_PACK_POSITIONLOC(positionLoc) | A6XX_VPC_VS_PACK_PSIZELOC(psizeLoc) |
           A6XX_VPC_VS_PACK_EXTRAPOS(extraPos);
}
constexpr uint32_t vpcVsClipCntl(uint32_t clipMask, uint32_t dist03Loc = kLocNone, uint32_t dist47Loc = kLocNone) {
    return A6XX_VPC_VS_CLIP_CNTL_CLIP_MASK(clipMask) | A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_03_LOC(dist03Loc) | A6XX_VPC_VS_CLIP_CNTL_CLIP_DIST_47_LOC(dist47Loc);
}
constexpr uint32_t vpcVsLayerCntl(uint32_t layerLoc = kLocNone, uint32_t viewLoc = kLocNone, uint32_t shadingRateLoc = kLocNone) {
    return A6XX_VPC_VS_LAYER_CNTL_LAYERLOC(layerLoc) | A6XX_VPC_VS_LAYER_CNTL_VIEWLOC(viewLoc) | A6XX_VPC_VS_LAYER_CNTL_SHADINGRATELOC(shadingRateLoc);
}
constexpr uint32_t grasVsClCntl(uint32_t clipMask, uint32_t cullMask) {
    return A6XX_GRAS_VS_CL_CNTL_CLIP_MASK(clipMask) | A6XX_GRAS_VS_CL_CNTL_CULL_MASK(cullMask);
}
constexpr uint32_t pcVsOutCntl(uint32_t strideInVpc, bool psize = false, bool layer = false, bool view = false, bool primitiveId = false,
                               uint32_t clipMask = 0) {
    return A6XX_PC_VS_OUT_CNTL_STRIDE_IN_VPC(strideInVpc) | (psize ? A6XX_PC_VS_OUT_CNTL_PSIZE : 0u) | (layer ? A6XX_PC_VS_OUT_CNTL_LAYER : 0u) |
           (view ? A6XX_PC_VS_OUT_CNTL_VIEW : 0u) | (primitiveId ? A6XX_PC_VS_OUT_CNTL_PRIMITIVE_ID : 0u) | A6XX_PC_VS_OUT_CNTL_CLIP_MASK(clipMask);
}
constexpr uint32_t vpcCntl0(uint32_t numNonPosVar, uint32_t primidLoc, bool varying, uint32_t viewidLoc) {
    return A6XX_VPC_CNTL_0_NUMNONPOSVAR(numNonPosVar) | A6XX_VPC_CNTL_0_PRIMIDLOC(primidLoc) | (varying ? A6XX_VPC_CNTL_0_VARYING : 0u) |
           A6XX_VPC_CNTL_0_VIEWIDLOC(viewidLoc);
}
constexpr uint32_t vpcVarDisable(uint32_t varmaskWord) { return ~varmaskWord; }
constexpr uint32_t vpcVaryingInterpModeReg(uint32_t loc) { return loc / 16; }
constexpr uint32_t vpcVaryingInterpModeBits(uint32_t loc, a6xx_varying_interp_mode mode) { return uint32_t(mode) << ((loc % 16) * 2); }

constexpr uint32_t hlsqControl1Reg() { return A6XX_HLSQ_CONTROL_1_REG_PRIMALLOCTHRESHOLD(kPrimAllocThreshold); }
constexpr uint32_t hlsqControl2Reg(uint32_t faceRegid, uint32_t sampleIdRegid, uint32_t sampleMaskRegid, uint32_t centerRhwRegid) {
    return A6XX_HLSQ_CONTROL_2_REG_FACEREGID(faceRegid) | A6XX_HLSQ_CONTROL_2_REG_SAMPLEID(sampleIdRegid) |
           A6XX_HLSQ_CONTROL_2_REG_SAMPLEMASK(sampleMaskRegid) | A6XX_HLSQ_CONTROL_2_REG_CENTERRHW(centerRhwRegid);
}
constexpr uint32_t hlsqControl3Reg(uint32_t ijPerspPixel, uint32_t ijLinearPixel, uint32_t ijPerspCentroid, uint32_t ijLinearCentroid) {
    return A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_PIXEL(ijPerspPixel) | A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_PIXEL(ijLinearPixel) |
           A6XX_HLSQ_CONTROL_3_REG_IJ_PERSP_CENTROID(ijPerspCentroid) | A6XX_HLSQ_CONTROL_3_REG_IJ_LINEAR_CENTROID(ijLinearCentroid);
}
constexpr uint32_t hlsqControl4Reg(uint32_t ijPerspSample, uint32_t ijLinearSample, uint32_t xyCoordRegid, uint32_t zwCoordRegid) {
    return A6XX_HLSQ_CONTROL_4_REG_IJ_PERSP_SAMPLE(ijPerspSample) | A6XX_HLSQ_CONTROL_4_REG_IJ_LINEAR_SAMPLE(ijLinearSample) |
           A6XX_HLSQ_CONTROL_4_REG_XYCOORDREGID(xyCoordRegid) | A6XX_HLSQ_CONTROL_4_REG_ZWCOORDREGID(zwCoordRegid);
}
constexpr uint32_t ijBits(const uint32_t* ijRegid, bool needSize = false, bool needSizePerSamp = false) {
    return (validReg(ijRegid[IJ_PERSP_PIXEL]) ? A6XX_GRAS_CNTL_IJ_PERSP_PIXEL : 0u) |
           (validReg(ijRegid[IJ_PERSP_CENTROID]) ? A6XX_GRAS_CNTL_IJ_PERSP_CENTROID : 0u) |
           (validReg(ijRegid[IJ_PERSP_SAMPLE]) ? A6XX_GRAS_CNTL_IJ_PERSP_SAMPLE : 0u) |
           (validReg(ijRegid[IJ_LINEAR_PIXEL]) || needSize ? A6XX_GRAS_CNTL_IJ_LINEAR_PIXEL : 0u) |
           (validReg(ijRegid[IJ_LINEAR_CENTROID]) ? A6XX_GRAS_CNTL_IJ_LINEAR_CENTROID : 0u) |
           (validReg(ijRegid[IJ_LINEAR_SAMPLE]) || needSizePerSamp ? A6XX_GRAS_CNTL_IJ_LINEAR_SAMPLE : 0u);
}
constexpr uint32_t grasCntl(uint32_t ij, uint32_t fragcoordCompmask) { return ij | A6XX_GRAS_CNTL_COORD_MASK(fragcoordCompmask); }
constexpr uint32_t rbRenderControl0(uint32_t ij, uint32_t fragcoordCompmask, bool varyings) {
    return ij | A6XX_RB_RENDER_CONTROL0_COORD_MASK(fragcoordCompmask) | (varyings ? A6XX_RB_RENDER_CONTROL0_UNK10 : 0u);
}
constexpr uint32_t rbRenderControl1(bool faceness, bool sampleId, bool sampleMask, bool centerRhw, a6xx_fragcoord_sample_mode mode = FRAGCOORD_CENTER) {
    return A6XX_RB_RENDER_CONTROL1_FRAGCOORDSAMPLEMODE(mode) | (sampleMask ? A6XX_RB_RENDER_CONTROL1_SAMPLEMASK : 0u) |
           (sampleId ? A6XX_RB_RENDER_CONTROL1_SAMPLEID : 0u) | (centerRhw ? A6XX_RB_RENDER_CONTROL1_CENTERRHW : 0u) |
           (faceness ? A6XX_RB_RENDER_CONTROL1_FACENESS : 0u);
}
constexpr uint32_t spFsPrefetchCntl(uint32_t count, bool ijWriteDisable, bool endOfQuad = false) {
    return A6XX_SP_FS_PREFETCH_CNTL_COUNT(count) | (ijWriteDisable ? A6XX_SP_FS_PREFETCH_CNTL_IJ_WRITE_DISABLE : 0u) |
           (endOfQuad ? A6XX_SP_FS_PREFETCH_CNTL_ENDOFQUAD : 0u);
}

constexpr uint32_t spFsOutputCntl0(uint32_t depthRegid, uint32_t sampmaskRegid, uint32_t stencilrefRegid, bool dualColorIn = false) {
    return (dualColorIn ? A6XX_SP_FS_OUTPUT_CNTL0_DUAL_COLOR_IN_ENABLE : 0u) | A6XX_SP_FS_OUTPUT_CNTL0_DEPTH_REGID(depthRegid) |
           A6XX_SP_FS_OUTPUT_CNTL0_SAMPMASK_REGID(sampmaskRegid) | A6XX_SP_FS_OUTPUT_CNTL0_STENCILREF_REGID(stencilrefRegid);
}
constexpr uint32_t spFsOutputReg(uint32_t regid, bool half) { return A6XX_SP_FS_OUTPUT_REG_REGID(regid) | (half ? A6XX_SP_FS_OUTPUT_REG_HALF_PRECISION : 0u); }

constexpr uint32_t grasSuCntl(bool cullFront, bool cullBack, bool frontCw, uint32_t lineHalfWidthQuarters = 2, a5xx_line_mode lineMode = RECTANGULAR,
                              bool polyOffset = false) {
    return (cullFront ? A6XX_GRAS_SU_CNTL_CULL_FRONT : 0u) | (cullBack ? A6XX_GRAS_SU_CNTL_CULL_BACK : 0u) | (frontCw ? A6XX_GRAS_SU_CNTL_FRONT_CW : 0u) |
           A6XX_GRAS_SU_CNTL_LINEHALFWIDTH(lineHalfWidthQuarters) | (polyOffset ? A6XX_GRAS_SU_CNTL_POLY_OFFSET : 0u) |
           A6XX_GRAS_SU_CNTL_LINE_MODE(lineMode);
}
constexpr uint32_t grasClCntl(bool zeroGbScaleZ = true, bool vpClipCodeIgnore = true, bool znearClipDisable = false, bool zfarClipDisable = false,
                              bool zClampEnable = false) {
    return (znearClipDisable ? A6XX_GRAS_CL_CNTL_ZNEAR_CLIP_DISABLE : 0u) | (zfarClipDisable ? A6XX_GRAS_CL_CNTL_ZFAR_CLIP_DISABLE : 0u) |
           (zClampEnable ? A6XX_GRAS_CL_CNTL_Z_CLAMP_ENABLE : 0u) | (zeroGbScaleZ ? A6XX_GRAS_CL_CNTL_ZERO_GB_SCALE_Z : 0u) |
           (vpClipCodeIgnore ? A6XX_GRAS_CL_CNTL_VP_CLIP_CODE_IGNORE : 0u);
}
constexpr uint32_t grasSuPointMinmax(uint32_t minSixteenths, uint32_t maxSixteenths) {
    return A6XX_GRAS_SU_POINT_MINMAX_MIN(minSixteenths) | A6XX_GRAS_SU_POINT_MINMAX_MAX(maxSixteenths);
}
constexpr uint32_t grasSuPointSize(uint32_t sixteenths) { return A6XX_GRAS_SU_POINT_SIZE(sixteenths); }

enum a6xx_2d_ifmt : uint32_t {
    R2D_UNORM8_SRGB = 1,
    R2D_FLOAT16 = 3,
    R2D_FLOAT32 = 4,
    R2D_INT8 = 5,
    R2D_INT16 = 6,
    R2D_INT32 = 7,
    R2D_UNORM8 = 16,
};

inline constexpr uint32_t REG_A6XX_RB_2D_BLIT_CNTL = 0x8c00;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_ROTATE__MASK = 0x00000007;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_SOLID_COLOR = 128;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_MASK__MASK = 0x00f00000;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_MASK__SHIFT = 20;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_IFMT__MASK = 0x1f000000;
inline constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_IFMT__SHIFT = 24;
inline constexpr uint32_t REG_A6XX_GRAS_2D_BLIT_CNTL = 0x8400;
inline constexpr uint32_t A6XX_GRAS_2D_BLIT_CNTL_SOLID_COLOR = 128;
inline constexpr uint32_t A6XX_GRAS_2D_BLIT_CNTL_COLOR_FORMAT__MASK = 0x0000ff00;
inline constexpr uint32_t A6XX_GRAS_2D_BLIT_CNTL_MASK__MASK = 0x00f00000;
inline constexpr uint32_t A6XX_GRAS_2D_BLIT_CNTL_IFMT__MASK = 0x1f000000;
static_assert(A6XX_GRAS_2D_BLIT_CNTL_SOLID_COLOR == A6XX_RB_2D_BLIT_CNTL_SOLID_COLOR &&
                  A6XX_GRAS_2D_BLIT_CNTL_COLOR_FORMAT__MASK == A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT__MASK &&
                  A6XX_GRAS_2D_BLIT_CNTL_MASK__MASK == A6XX_RB_2D_BLIT_CNTL_MASK__MASK && A6XX_GRAS_2D_BLIT_CNTL_IFMT__MASK == A6XX_RB_2D_BLIT_CNTL_IFMT__MASK,
              "one blit word serves both copies");
constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT(uint32_t v) {
    return field(v, A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT__SHIFT, A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT__MASK);
}
constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_MASK(uint32_t v) { return field(v, A6XX_RB_2D_BLIT_CNTL_MASK__SHIFT, A6XX_RB_2D_BLIT_CNTL_MASK__MASK); }
constexpr uint32_t A6XX_RB_2D_BLIT_CNTL_IFMT(uint32_t v) { return field(v, A6XX_RB_2D_BLIT_CNTL_IFMT__SHIFT, A6XX_RB_2D_BLIT_CNTL_IFMT__MASK); }

inline constexpr uint32_t REG_A6XX_SP_2D_DST_FORMAT = 0xacc0;
inline constexpr uint32_t A6XX_SP_2D_DST_FORMAT_SINT = 2;
inline constexpr uint32_t A6XX_SP_2D_DST_FORMAT_UINT = 4;
inline constexpr uint32_t A6XX_SP_2D_DST_FORMAT_COLOR_FORMAT__MASK = 0x000007f8;
inline constexpr uint32_t A6XX_SP_2D_DST_FORMAT_COLOR_FORMAT__SHIFT = 3;
inline constexpr uint32_t A6XX_SP_2D_DST_FORMAT_SRGB = 0x00000800;
inline constexpr uint32_t A6XX_SP_2D_DST_FORMAT_MASK__MASK = 0x0000f000;
inline constexpr uint32_t A6XX_SP_2D_DST_FORMAT_MASK__SHIFT = 12;
inline constexpr uint32_t REG_A6XX_RB_2D_UNKNOWN_8C01 = 0x8c01;
inline constexpr uint32_t REG_A6XX_GRAS_2D_DST_TL = 0x8405;
inline constexpr uint32_t REG_A6XX_GRAS_2D_DST_BR = 0x8406;
inline constexpr uint32_t A6XX_GRAS_2D_DST_TL_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_GRAS_2D_DST_TL_Y__MASK = 0x3fff0000;
inline constexpr uint32_t A6XX_GRAS_2D_DST_BR_X__MASK = 0x00003fff;
inline constexpr uint32_t A6XX_GRAS_2D_DST_BR_Y__MASK = 0x3fff0000;
inline constexpr uint32_t REG_A6XX_RB_2D_SRC_SOLID_C0 = 0x8c2c;
constexpr uint32_t A6XX_SP_2D_DST_FORMAT_COLOR_FORMAT(uint32_t v) {
    return field(v, A6XX_SP_2D_DST_FORMAT_COLOR_FORMAT__SHIFT, A6XX_SP_2D_DST_FORMAT_COLOR_FORMAT__MASK);
}
constexpr uint32_t A6XX_SP_2D_DST_FORMAT_MASK(uint32_t v) { return field(v, A6XX_SP_2D_DST_FORMAT_MASK__SHIFT, A6XX_SP_2D_DST_FORMAT_MASK__MASK); }

inline constexpr uint32_t REG_A6XX_RB_2D_DST_INFO = 0x8c17;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_COLOR_FORMAT__MASK = 255;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_COLOR_FORMAT__SHIFT = 0;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_TILE_MODE__MASK = 0x00000300;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_TILE_MODE__SHIFT = 8;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_COLOR_SWAP__MASK = 0x00000c00;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_COLOR_SWAP__SHIFT = 10;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_SRGB = 0x00002000;
inline constexpr uint32_t REG_A6XX_RB_2D_DST = 0x8c18;
inline constexpr uint32_t REG_A6XX_RB_2D_DST_PITCH = 0x8c1a;
inline constexpr uint32_t A6XX_RB_2D_DST_PITCH__MASK = 0x0000ffff;
inline constexpr uint32_t A6XX_RB_2D_DST_PITCH__SHIFT = 0;
inline constexpr uint32_t REG_A6XX_RB_2D_DST_FLAGS = 0x8c20;
inline constexpr uint32_t A6XX_RB_2D_DST_INFO_FLAGS = 0x00001000;
constexpr uint32_t A6XX_RB_2D_DST_FLAGS_PITCH(uint32_t v) { return (v >> 6) & 0xffu; }
inline constexpr uint32_t A6XX_RB_2D_DST_PITCH__SCALE = 6;
constexpr uint32_t A6XX_RB_2D_DST_INFO_COLOR_FORMAT(uint32_t v) {
    return field(v, A6XX_RB_2D_DST_INFO_COLOR_FORMAT__SHIFT, A6XX_RB_2D_DST_INFO_COLOR_FORMAT__MASK);
}
constexpr uint32_t A6XX_RB_2D_DST_INFO_TILE_MODE(uint32_t v) { return field(v, A6XX_RB_2D_DST_INFO_TILE_MODE__SHIFT, A6XX_RB_2D_DST_INFO_TILE_MODE__MASK); }
constexpr uint32_t A6XX_RB_2D_DST_INFO_COLOR_SWAP(uint32_t v) { return field(v, A6XX_RB_2D_DST_INFO_COLOR_SWAP__SHIFT, A6XX_RB_2D_DST_INFO_COLOR_SWAP__MASK); }
constexpr uint32_t A6XX_RB_2D_DST_PITCH(uint32_t v) { return field(v >> A6XX_RB_2D_DST_PITCH__SCALE, A6XX_RB_2D_DST_PITCH__SHIFT, A6XX_RB_2D_DST_PITCH__MASK); }
static_assert(REG_A6XX_RB_2D_DST == REG_A6XX_RB_2D_DST_INFO + 1 && REG_A6XX_RB_2D_DST_PITCH == REG_A6XX_RB_2D_DST_INFO + 3,
              "INFO, BASE lo, BASE hi, PITCH are four consecutive registers: one pkt4");
static_assert(A6XX_GRAS_2D_DST_TL_X__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X__MASK && A6XX_GRAS_2D_DST_TL_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK &&
                  A6XX_GRAS_2D_DST_BR_X__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_X__MASK && A6XX_GRAS_2D_DST_BR_Y__MASK == A6XX_GRAS_SC_WINDOW_SCISSOR_TL_Y__MASK,
              "GRAS_2D_DST_TL/BR are a6xx_reg_xy: regXY encodes them");

inline constexpr uint32_t BLIT_OP_SCALE = 3;
inline constexpr uint32_t CP_BLIT_0_OP__MASK = 0x0000000f;
inline constexpr uint32_t CP_BLIT_0_OP__SHIFT = 0;

constexpr uint32_t rb2dBlitCntlClear(uint32_t fmt, uint32_t ifmt) {
    return A6XX_RB_2D_BLIT_CNTL_SOLID_COLOR | A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT(fmt) | A6XX_RB_2D_BLIT_CNTL_MASK(0xf) | A6XX_RB_2D_BLIT_CNTL_IFMT(ifmt);
}
constexpr uint32_t sp2dDstFormat(uint32_t fmt, bool sint, bool uint, bool srgb) {
    return (sint ? A6XX_SP_2D_DST_FORMAT_SINT : 0u) | (uint ? A6XX_SP_2D_DST_FORMAT_UINT : 0u) | A6XX_SP_2D_DST_FORMAT_COLOR_FORMAT(fmt) |
           (srgb ? A6XX_SP_2D_DST_FORMAT_SRGB : 0u) | A6XX_SP_2D_DST_FORMAT_MASK(0xf);
}
constexpr uint32_t rb2dDstInfo(uint32_t fmt, uint32_t tileMode, uint32_t swap, bool srgb) {
    return A6XX_RB_2D_DST_INFO_COLOR_FORMAT(fmt) | A6XX_RB_2D_DST_INFO_TILE_MODE(tileMode) | A6XX_RB_2D_DST_INFO_COLOR_SWAP(swap) |
           (srgb ? A6XX_RB_2D_DST_INFO_SRGB : 0u);
}
constexpr uint32_t cpBlit0(uint32_t op) { return field(op, CP_BLIT_0_OP__SHIFT, CP_BLIT_0_OP__MASK); }

inline constexpr uint32_t REG_A6XX_GRAS_2D_SRC_TL_X = 0x8401;
inline constexpr uint32_t REG_A6XX_GRAS_2D_SRC_BR_X = 0x8402;
inline constexpr uint32_t REG_A6XX_GRAS_2D_SRC_TL_Y = 0x8403;
inline constexpr uint32_t REG_A6XX_GRAS_2D_SRC_BR_Y = 0x8404;
inline constexpr uint32_t A6XX_GRAS_2D_SRC_TL_X__MASK = 0x01ffff00;
inline constexpr uint32_t A6XX_GRAS_2D_SRC_TL_X__SHIFT = 8;
inline constexpr uint32_t REG_A6XX_SP_PS_2D_SRC_INFO = 0xb4c0;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_COLOR_FORMAT__MASK = 0x000000ff;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_TILE_MODE__MASK = 0x00000300;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_TILE_MODE__SHIFT = 8;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_COLOR_SWAP__MASK = 0x00000c00;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_COLOR_SWAP__SHIFT = 10;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_SRGB = 0x00002000;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_SAMPLES__MASK = 0x0000c000;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_SAMPLES__SHIFT = 14;
constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_SAMPLES(a3xx_msaa_samples v) { return field(v, A6XX_SP_PS_2D_SRC_INFO_SAMPLES__SHIFT, A6XX_SP_PS_2D_SRC_INFO_SAMPLES__MASK); }
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_FILTER = 0x00010000;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_SAMPLES_AVERAGE = 0x00040000;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_UNK20 = 0x00100000;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_UNK22 = 0x00400000;
inline constexpr uint32_t REG_A6XX_SP_PS_2D_SRC_SIZE = 0xb4c1;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_SIZE_WIDTH__MASK = 0x00007fff;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_SIZE_HEIGHT__MASK = 0x3fff8000;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_SIZE_HEIGHT__SHIFT = 15;
inline constexpr uint32_t REG_A6XX_SP_PS_2D_SRC = 0xb4c2;
inline constexpr uint32_t REG_A6XX_SP_PS_2D_SRC_PITCH = 0xb4c4;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_PITCH_PITCH__MASK = 0x00fffe00;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_PITCH_PITCH__SHIFT = 9;
inline constexpr uint32_t REG_A6XX_SP_PS_2D_SRC_FLAGS = 0xb4ca;
inline constexpr uint32_t REG_A6XX_SP_PS_2D_SRC_FLAGS_PITCH = 0xb4cc;
inline constexpr uint32_t A6XX_SP_PS_2D_SRC_INFO_FLAGS = 0x00001000;
constexpr uint32_t A6XX_SP_PS_2D_SRC_FLAGS_PITCH(uint32_t v) { return (v >> 6) & 0xffu; }
static_assert(REG_A6XX_SP_PS_2D_SRC_SIZE == REG_A6XX_SP_PS_2D_SRC_INFO + 1 && REG_A6XX_SP_PS_2D_SRC == REG_A6XX_SP_PS_2D_SRC_INFO + 2 &&
                  REG_A6XX_SP_PS_2D_SRC_PITCH == REG_A6XX_SP_PS_2D_SRC_INFO + 4 && REG_A6XX_GRAS_2D_DST_TL == REG_A6XX_GRAS_2D_SRC_BR_Y + 1,
              "INFO, SIZE, BASE lo, hi, PITCH are one pkt4; the four source coordinates run on into GRAS_2D_DST_TL");
constexpr uint32_t gras2dSrc(uint32_t v) { return field(v, A6XX_GRAS_2D_SRC_TL_X__SHIFT, A6XX_GRAS_2D_SRC_TL_X__MASK); }
constexpr uint32_t sp2dSrcInfo(uint32_t fmt, uint32_t swap, bool srgb, bool filter) {
    return field(fmt, 0, A6XX_SP_PS_2D_SRC_INFO_COLOR_FORMAT__MASK) | field(TILE6_LINEAR, A6XX_SP_PS_2D_SRC_INFO_TILE_MODE__SHIFT, A6XX_SP_PS_2D_SRC_INFO_TILE_MODE__MASK) |
           field(swap, A6XX_SP_PS_2D_SRC_INFO_COLOR_SWAP__SHIFT, A6XX_SP_PS_2D_SRC_INFO_COLOR_SWAP__MASK) | (srgb ? A6XX_SP_PS_2D_SRC_INFO_SRGB : 0u) |
           (filter ? A6XX_SP_PS_2D_SRC_INFO_FILTER : 0u) | A6XX_SP_PS_2D_SRC_INFO_UNK20 | A6XX_SP_PS_2D_SRC_INFO_UNK22;
}
constexpr uint32_t sp2dSrcSize(uint32_t w, uint32_t h) {
    return field(w, 0, A6XX_SP_PS_2D_SRC_SIZE_WIDTH__MASK) | field(h, A6XX_SP_PS_2D_SRC_SIZE_HEIGHT__SHIFT, A6XX_SP_PS_2D_SRC_SIZE_HEIGHT__MASK);
}
constexpr uint32_t sp2dSrcPitch(uint32_t pitchBytes) { return field(pitchBytes >> 6, A6XX_SP_PS_2D_SRC_PITCH_PITCH__SHIFT, A6XX_SP_PS_2D_SRC_PITCH_PITCH__MASK); }
constexpr uint32_t rb2dBlitCntlCopy(uint32_t fmt, uint32_t ifmt) {
    return A6XX_RB_2D_BLIT_CNTL_COLOR_FORMAT(fmt) | A6XX_RB_2D_BLIT_CNTL_MASK(0xf) | A6XX_RB_2D_BLIT_CNTL_IFMT(ifmt);
}

inline constexpr uint32_t A6XX_UBO_1_SIZE__MASK = 0xfffe0000;
inline constexpr uint32_t A6XX_UBO_1_SIZE__SHIFT = 17;
constexpr uint32_t A6XX_UBO_1_SIZE(uint32_t v) { return field(v, A6XX_UBO_1_SIZE__SHIFT, A6XX_UBO_1_SIZE__MASK); }
inline constexpr uint32_t kUboMaxVec4 = A6XX_UBO_1_SIZE__MASK >> A6XX_UBO_1_SIZE__SHIFT;
constexpr void uboDescriptor(uint64_t address, uint32_t sizeVec4, uint32_t out[2]) {
    out[0] = uint32_t(address);
    out[1] = uint32_t(address >> 32) | A6XX_UBO_1_SIZE(sizeVec4);
}

}
