/* SPDX-License-Identifier: GPL-2.0-only */
/* Register facts from Linux v7.0.14 drivers/phy/qualcomm/phy-qcom-qmp-pcie.c.
 * SM8150 selects sm8250_qmp_gen3x1_pciephy_cfg at :5468; offsets :3416,
 * configuration :3781. Base tables first, then RC overrides.
 * Each group cites the original file:line; symbolic names make review mechanical. */
static const struct { uint16_t offset; uint8_t value; } qca_phy_init[] = {
    /* phy-qcom-qmp-pcie.c:1649 sm8250_qmp_pcie_serdes_tbl */
    { 0x094, 0x08 }, /* QSERDES_V4_COM_SYSCLK_EN_SEL */
    { 0x154, 0x34 }, /* QSERDES_V4_COM_CLK_SELECT */
    { 0x16c, 0x08 }, /* QSERDES_V4_COM_CORECLK_DIV_MODE1 */
    { 0x058, 0x0f }, /* QSERDES_V4_COM_PLL_IVCO */
    { 0x0a4, 0x42 }, /* QSERDES_V4_COM_LOCK_CMP_EN */
    { 0x110, 0x24 }, /* QSERDES_V4_COM_VCO_TUNE1_MODE0 */
    { 0x11c, 0x03 }, /* QSERDES_V4_COM_VCO_TUNE2_MODE1 */
    { 0x118, 0xb4 }, /* QSERDES_V4_COM_VCO_TUNE1_MODE1 */
    { 0x10c, 0x02 }, /* QSERDES_V4_COM_VCO_TUNE_MAP */
    { 0x1bc, 0x11 }, /* QSERDES_V4_COM_BIN_VCOCAL_HSCLK_SEL */
    { 0x0bc, 0x82 }, /* QSERDES_V4_COM_DEC_START_MODE0 */
    { 0x0d4, 0x03 }, /* QSERDES_V4_COM_DIV_FRAC_START3_MODE0 */
    { 0x0d0, 0x55 }, /* QSERDES_V4_COM_DIV_FRAC_START2_MODE0 */
    { 0x0cc, 0x55 }, /* QSERDES_V4_COM_DIV_FRAC_START1_MODE0 */
    { 0x0b0, 0x1a }, /* QSERDES_V4_COM_LOCK_CMP2_MODE0 */
    { 0x0ac, 0x0a }, /* QSERDES_V4_COM_LOCK_CMP1_MODE0 */
    { 0x0c4, 0x68 }, /* QSERDES_V4_COM_DEC_START_MODE1 */
    { 0x0e0, 0x02 }, /* QSERDES_V4_COM_DIV_FRAC_START3_MODE1 */
    { 0x0dc, 0xaa }, /* QSERDES_V4_COM_DIV_FRAC_START2_MODE1 */
    { 0x0d8, 0xab }, /* QSERDES_V4_COM_DIV_FRAC_START1_MODE1 */
    { 0x0b8, 0x34 }, /* QSERDES_V4_COM_LOCK_CMP2_MODE1 */
    { 0x0b4, 0x14 }, /* QSERDES_V4_COM_LOCK_CMP1_MODE1 */
    { 0x158, 0x01 }, /* QSERDES_V4_COM_HSCLK_SEL */
    { 0x074, 0x06 }, /* QSERDES_V4_COM_CP_CTRL_MODE0 */
    { 0x07c, 0x16 }, /* QSERDES_V4_COM_PLL_RCTRL_MODE0 */
    { 0x084, 0x36 }, /* QSERDES_V4_COM_PLL_CCTRL_MODE0 */
    { 0x078, 0x06 }, /* QSERDES_V4_COM_CP_CTRL_MODE1 */
    { 0x080, 0x16 }, /* QSERDES_V4_COM_PLL_RCTRL_MODE1 */
    { 0x088, 0x36 }, /* QSERDES_V4_COM_PLL_CCTRL_MODE1 */
    { 0x1b0, 0x1e }, /* QSERDES_V4_COM_BIN_VCOCAL_CMP_CODE2_MODE0 */
    { 0x1ac, 0xca }, /* QSERDES_V4_COM_BIN_VCOCAL_CMP_CODE1_MODE0 */
    { 0x1b8, 0x18 }, /* QSERDES_V4_COM_BIN_VCOCAL_CMP_CODE2_MODE1 */
    { 0x1b4, 0xa2 }, /* QSERDES_V4_COM_BIN_VCOCAL_CMP_CODE1_MODE1 */
    { 0x010, 0x01 }, /* QSERDES_V4_COM_SSC_EN_CENTER */
    { 0x01c, 0x31 }, /* QSERDES_V4_COM_SSC_PER1 */
    { 0x020, 0x01 }, /* QSERDES_V4_COM_SSC_PER2 */
    { 0x024, 0xde }, /* QSERDES_V4_COM_SSC_STEP_SIZE1_MODE0 */
    { 0x028, 0x07 }, /* QSERDES_V4_COM_SSC_STEP_SIZE2_MODE0 */
    { 0x030, 0x4c }, /* QSERDES_V4_COM_SSC_STEP_SIZE1_MODE1 */
    { 0x034, 0x06 }, /* QSERDES_V4_COM_SSC_STEP_SIZE2_MODE1 */
    { 0x048, 0x90 }, /* QSERDES_V4_COM_CLK_ENABLE1 */
    /* phy-qcom-qmp-pcie.c:1697 sm8250_qmp_pcie_tx_tbl */
    { 0x29c, 0x12 }, /* QSERDES_V4_TX_RCV_DETECT_LVL_2 */
    { 0x284, 0x35 }, /* QSERDES_V4_TX_LANE_MODE_1 */
    { 0x23c, 0x11 }, /* QSERDES_V4_TX_RES_CODE_LANE_OFFSET_TX */
    /* phy-qcom-qmp-pcie.c:1703 sm8250_qmp_pcie_rx_tbl */
    { 0x408, 0x0c }, /* QSERDES_V4_RX_UCDR_FO_GAIN */
    { 0x414, 0x03 }, /* QSERDES_V4_RX_UCDR_SO_GAIN */
    { 0x4dc, 0x1b }, /* QSERDES_V4_RX_GM_CAL */
    { 0x4fc, 0x00 }, /* QSERDES_V4_RX_RX_IDAC_TSETTLE_HIGH */
    { 0x4f8, 0xc0 }, /* QSERDES_V4_RX_RX_IDAC_TSETTLE_LOW */
    { 0x460, 0x30 }, /* QSERDES_V4_RX_AUX_DATA_TCOARSE_TFINE */
    { 0x4d4, 0x04 }, /* QSERDES_V4_RX_VGA_CAL_CNTRL1 */
    { 0x4d8, 0x07 }, /* QSERDES_V4_RX_VGA_CAL_CNTRL2 */
    { 0x434, 0x7f }, /* QSERDES_V4_RX_UCDR_SO_SATURATION_AND_ENABLE */
    { 0x444, 0x70 }, /* QSERDES_V4_RX_UCDR_PI_CONTROLS */
    { 0x4ec, 0x0e }, /* QSERDES_V4_RX_RX_EQU_ADAPTOR_CNTRL2 */
    { 0x4f0, 0x4a }, /* QSERDES_V4_RX_RX_EQU_ADAPTOR_CNTRL3 */
    { 0x4f4, 0x0f }, /* QSERDES_V4_RX_RX_EQU_ADAPTOR_CNTRL4 */
    { 0x51c, 0x03 }, /* QSERDES_V4_RX_SIGDET_CNTRL */
    { 0x518, 0x1c }, /* QSERDES_V4_RX_SIGDET_ENABLES */
    { 0x524, 0x1e }, /* QSERDES_V4_RX_SIGDET_DEGLITCH_CNTRL */
    { 0x510, 0x17 }, /* QSERDES_V4_RX_RX_EQ_OFFSET_ADAPTOR_CNTRL1 */
    { 0x598, 0xd4 }, /* QSERDES_V4_RX_RX_MODE_10_LOW */
    { 0x59c, 0x54 }, /* QSERDES_V4_RX_RX_MODE_10_HIGH */
    { 0x5a0, 0xdb }, /* QSERDES_V4_RX_RX_MODE_10_HIGH2 */
    { 0x5a4, 0x3b }, /* QSERDES_V4_RX_RX_MODE_10_HIGH3 */
    { 0x5a8, 0x31 }, /* QSERDES_V4_RX_RX_MODE_10_HIGH4 */
    { 0x584, 0x24 }, /* QSERDES_V4_RX_RX_MODE_01_LOW */
    { 0x578, 0xff }, /* QSERDES_V4_RX_RX_MODE_00_HIGH2 */
    { 0x57c, 0x7f }, /* QSERDES_V4_RX_RX_MODE_00_HIGH3 */
    { 0x5bc, 0x0c }, /* QSERDES_V4_RX_DCC_CTRL1 */
    { 0x588, 0xe4 }, /* QSERDES_V4_RX_RX_MODE_01_HIGH */
    { 0x58c, 0xec }, /* QSERDES_V4_RX_RX_MODE_01_HIGH2 */
    { 0x590, 0x3b }, /* QSERDES_V4_RX_RX_MODE_01_HIGH3 */
    { 0x594, 0x36 }, /* QSERDES_V4_RX_RX_MODE_01_HIGH4 */
    /* phy-qcom-qmp-pcie.c:1745 sm8250_qmp_pcie_pcs_tbl */
    { 0x9a4, 0x01 }, /* QPHY_V4_PCS_P2U3_WAKEUP_DLY_TIME_AUXCLK_L */
    { 0x988, 0x77 }, /* QPHY_V4_PCS_RX_SIGDET_LVL */
    { 0x998, 0x0b }, /* QPHY_V4_PCS_RATE_SLEW_CNTRL1 */
    /* phy-qcom-qmp-pcie.c:1756 sm8250_qmp_pcie_pcs_misc_tbl */
    { 0xc90, 0x00 }, /* QPHY_V4_PCS_PCIE_OSC_DTCT_ACTIONS */
    { 0xc40, 0x01 }, /* QPHY_V4_PCS_PCIE_L1P1_WAKEUP_DLY_TIME_AUXCLK_L */
    { 0xc48, 0x01 }, /* QPHY_V4_PCS_PCIE_L1P2_WAKEUP_DLY_TIME_AUXCLK_L */
    { 0xcb4, 0x33 }, /* QPHY_V4_PCS_PCIE_PRESET_P6_P7_PRE */
    { 0xcbc, 0x00 }, /* QPHY_V4_PCS_PCIE_PRESET_P10_PRE */
    { 0xce0, 0x58 }, /* QPHY_V4_PCS_PCIE_PRESET_P10_POST */
    { 0xc1c, 0xc1 }, /* QPHY_V4_PCS_PCIE_ENDPOINT_REFCLK_DRIVE */
    /* phy-qcom-qmp-pcie.c:1693 sm8250_qmp_gen3x1_pcie_serdes_tbl */
    { 0x050, 0x07 }, /* QSERDES_V4_COM_SYSCLK_BUF_ENABLE */
    /* phy-qcom-qmp-pcie.c:1736 sm8250_qmp_gen3x1_pcie_rx_tbl */
    { 0x464, 0x00 }, /* QSERDES_V4_RX_RCLK_AUXDATA_SEL */
    { 0x4e8, 0x00 }, /* QSERDES_V4_RX_RX_EQU_ADAPTOR_CNTRL1 */
    { 0x5b4, 0x04 }, /* QSERDES_V4_RX_DFE_EN_TIMER */
    { 0x570, 0x3f }, /* QSERDES_V4_RX_RX_MODE_00_LOW */
    { 0x580, 0x14 }, /* QSERDES_V4_RX_RX_MODE_00_HIGH4 */
    { 0x5b8, 0x30 }, /* QSERDES_V4_RX_DFE_CTLE_POST_CAL_OFFSET */
    /* phy-qcom-qmp-pcie.c:1751 sm8250_qmp_gen3x1_pcie_pcs_tbl */
    { 0x8dc, 0x0d }, /* QPHY_V4_PCS_REFGEN_REQ_CONFIG1 */
    { 0x9ec, 0x12 }, /* QPHY_V4_PCS_EQ_CONFIG5 */
    /* phy-qcom-qmp-pcie.c:1766 sm8250_qmp_gen3x1_pcie_pcs_misc_tbl */
    { 0xc50, 0x00 }, /* QPHY_V4_PCS_PCIE_INT_AUX_CLK_CONFIG1 */
    { 0xca4, 0x0f }, /* QPHY_V4_PCS_PCIE_EQ_CONFIG2 */
};

/* Nabu RC0's qcom,phy-sequence differs from the upstream Gen3x1 tables at
 * these registers. Keep the common programming and PCS start/reset sequence
 * in the driver, with the board's PLL, SSC and RX/PCS tuning applied last. */
static const struct { uint16_t offset; uint8_t value; } qca_nabu_phy_tuning[] = {
    { 0x1ac, 0xb9 }, /* QSERDES_V4_COM_BIN_VCOCAL_CMP_CODE1_MODE0 */
    { 0x1b4, 0x94 }, /* QSERDES_V4_COM_BIN_VCOCAL_CMP_CODE1_MODE1 */
    { 0x010, 0x00 }, /* QSERDES_V4_COM_SSC_EN_CENTER */
    { 0x4d4, 0x54 }, /* QSERDES_V4_RX_VGA_CAL_CNTRL1 */
    { 0x570, 0xff }, /* QSERDES_V4_RX_RX_MODE_00_LOW */
    { 0x574, 0xff }, /* QSERDES_V4_RX_RX_MODE_00_HIGH */
    { 0x580, 0x66 }, /* QSERDES_V4_RX_RX_MODE_00_HIGH4 */
    { 0x464, 0xc0 }, /* QSERDES_V4_RX_RCLK_AUXDATA_SEL */
    { 0x4dc, 0x0d }, /* QSERDES_V4_RX_GM_CAL */
    { 0x988, 0x88 }, /* QPHY_V4_PCS_RX_SIGDET_LVL */
    { 0x9ec, 0x01 }, /* QPHY_V4_PCS_EQ_CONFIG5 */
};
