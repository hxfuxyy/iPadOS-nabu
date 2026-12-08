#ifndef HAKIOS_DPU_PCC_H
#define HAKIOS_DPU_PCC_H

#define DPU_DSPP0_PCC           0x56700u
#define DPU_DSPP1_PCC           0x58700u

#define DPU_PCC_EN              0x000u
#define DPU_PCC_C_R             0x004u
#define DPU_PCC_C_G             0x008u
#define DPU_PCC_C_B             0x00cu
#define DPU_PCC_R_R             0x010u
#define DPU_PCC_R_G             0x014u
#define DPU_PCC_R_B             0x018u
#define DPU_PCC_G_R             0x01cu
#define DPU_PCC_G_G             0x020u
#define DPU_PCC_G_B             0x024u
#define DPU_PCC_B_R             0x028u
#define DPU_PCC_B_G             0x02cu
#define DPU_PCC_B_B             0x030u

#define DPU_PCC_Q15_ONE         0x8000u
#define DPU_PCC_WARMTH_MAX      1000u
#define DPU_PCC_WARMTH_DEFAULT  500u

#define DPU_CTL0_FLUSH          0x2018u
#define DPU_CTL_FLUSH_DSPP0     (1u << 13)
#define DPU_CTL_FLUSH_DSPP1     (1u << 14)
#define DPU_CTL_FLUSH_DSPP      (DPU_CTL_FLUSH_DSPP0 | DPU_CTL_FLUSH_DSPP1)

static LCK_GRP_DECLARE(pcc_lck_grp, "hakios-dpu-pcc");
static LCK_MTX_DECLARE(pcc_lock, &pcc_lck_grp);

static vm_offset_t pcc_mdss;
static uint32_t pcc_nightshift;
static uint32_t pcc_warmth = DPU_PCC_WARMTH_DEFAULT;
static bool pcc_wake_started;

static bool
dpu_pcc_board_supported(void)
{
	const struct hakios_board *b = hakios_board();

	return b != NULL && strcmp(b->name, "nabu") == 0 && strcmp(b->soc, "sm8150") == 0 && b->display.mdss != 0;
}

static vm_offset_t
dpu_pcc_map(void)
{
	const struct hakios_board *b;

	if (!dpu_pcc_board_supported()) {
		return 0;
	}
	if (!gcc.base || !dispcc.base || !flip_accessible()) {
		if (!display_layout_known() || !display_registers_start(false)) {
			return 0;
		}
	}
	if (!flip_accessible()) {
		return 0;
	}
	if (flip_mdss != 0) {
		pcc_mdss = flip_mdss;
	} else if (pcc_mdss == 0) {
		b = hakios_board();
		pcc_mdss = ml_io_map(b->display.mdss, FLIP_MDSS_SIZE);
	}
	return pcc_mdss;
}

static void
dpu_pcc_write_block(vm_offset_t base, bool enable, uint32_t g_coeff, uint32_t b_coeff)
{
	wr(base + DPU_PCC_C_R, 0);
	wr(base + DPU_PCC_C_G, 0);
	wr(base + DPU_PCC_C_B, 0);
	wr(base + DPU_PCC_R_R, DPU_PCC_Q15_ONE);
	wr(base + DPU_PCC_R_G, 0);
	wr(base + DPU_PCC_R_B, 0);
	wr(base + DPU_PCC_G_R, 0);
	wr(base + DPU_PCC_G_G, g_coeff);
	wr(base + DPU_PCC_G_B, 0);
	wr(base + DPU_PCC_B_R, 0);
	wr(base + DPU_PCC_B_G, 0);
	wr(base + DPU_PCC_B_B, b_coeff);
	wr(base + DPU_PCC_EN, enable ? 1u : 0u);
}

static bool
dpu_pcc_apply_locked(bool enable, uint32_t warmth)
{
	vm_offset_t mdss;
	uint32_t ctl_flush, g_coeff, b_coeff, pending, frame0, cur_flush, cur_frame;
	bool latched = false;

	if (hakios_display_dark()) {
		hakios_tl("dpu_pcc: deferred en=%d warmth=%u (display dark)\n", enable ? 1 : 0, warmth);
		return false;
	}
	mdss = dpu_pcc_map();
	if (mdss == 0) {
		hakios_tl("dpu_pcc: failed en=%d warmth=%u (mdss unmapped)\n", enable ? 1 : 0, warmth);
		return false;
	}
	if (warmth > DPU_PCC_WARMTH_MAX) {
		warmth = DPU_PCC_WARMTH_MAX;
	}
	g_coeff = enable ? DPU_PCC_Q15_ONE - ((DPU_PCC_Q15_ONE * 22u * warmth + 50000u) / 100000u) : DPU_PCC_Q15_ONE;
	b_coeff = enable ? DPU_PCC_Q15_ONE - ((DPU_PCC_Q15_ONE * 52u * warmth + 50000u) / 100000u) : DPU_PCC_Q15_ONE;
	ctl_flush = (flip_known && flip_ctl != 0) ? (flip_ctl + DPU_CTL_FLUSH) : DPU_CTL0_FLUSH;

	for (unsigned i = 0; i < 100 && rd(mdss + ctl_flush) != 0; i++) {
		sleep_us(200);
	}
	if (!flip_accessible()) {
		hakios_tl("dpu_pcc: failed en=%d warmth=%u (mdss inaccessible)\n", enable ? 1 : 0, warmth);
		return false;
	}

	dpu_pcc_write_block(mdss + DPU_DSPP0_PCC, enable, g_coeff, b_coeff);
	dpu_pcc_write_block(mdss + DPU_DSPP1_PCC, enable, g_coeff, b_coeff);
	__asm__ volatile ("dsb sy" ::: "memory");

	frame0 = rd(mdss + DPU_INTF(0) + DPU_FRAME_COUNT);
	pending = rd(mdss + ctl_flush);
	wr(mdss + ctl_flush, pending | DPU_CTL_FLUSH_DSPP);
	__asm__ volatile ("dsb sy" ::: "memory");

	cur_flush = rd(mdss + ctl_flush);
	cur_frame = frame0;
	for (unsigned i = 0; i < 150; i++) {
		cur_flush = rd(mdss + ctl_flush);
		cur_frame = rd(mdss + DPU_INTF(0) + DPU_FRAME_COUNT);
		if ((cur_flush & DPU_CTL_FLUSH_DSPP) == 0) {
			if (cur_frame != frame0) {
				latched = true;
				break;
			}
			wr(mdss + ctl_flush, cur_flush | DPU_CTL_FLUSH_DSPP);
			__asm__ volatile ("dsb sy" ::: "memory");
		}
		sleep_us(200);
	}
	hakios_tl("dpu_pcc: applied en=%d warmth=%u g=%#x b=%#x flush=%#x->%#x pcc0=%#x pcc1=%#x frames=%u->%u latched=%d\n",
	    enable ? 1 : 0, warmth, g_coeff, b_coeff, pending | DPU_CTL_FLUSH_DSPP, cur_flush,
	    rd(mdss + DPU_DSPP0_PCC + DPU_PCC_EN), rd(mdss + DPU_DSPP1_PCC + DPU_PCC_EN),
	    frame0, cur_frame, latched ? 1 : 0);
	return true;
}

static void
dpu_pcc_reapply(void)
{
	lck_mtx_lock(&pcc_lock);
	if (pcc_nightshift != 0) {
		(void)dpu_pcc_apply_locked(true, pcc_warmth);
	}
	lck_mtx_unlock(&pcc_lock);
}

static void
dpu_pcc_wake_thread(__unused void *arg, __unused wait_result_t res)
{
	uint32_t gen = hakios_display_sleep_generation();

	for (;;) {
		while (!hakios_display_dark() && hakios_display_sleep_generation() == gen) {
			assert_wait_timeout(&hakios_display_wake_event, THREAD_UNINT, 500, NSEC_PER_MSEC);
			if (hakios_display_dark() || hakios_display_sleep_generation() != gen) {
				clear_wait(current_thread(), THREAD_AWAKENED);
				break;
			}
			thread_block(THREAD_CONTINUE_NULL);
		}
		if (hakios_display_dark()) {
			hakios_display_wait_wake();
		}
		hakios_display_wait_scanout();
		gen = hakios_display_sleep_generation();
		if (!hakios_display_dark()) {
			dpu_pcc_reapply();
		}
	}
}

static void
dpu_pcc_init(void)
{
	thread_t thread;

	if (!dpu_pcc_board_supported()) {
		return;
	}
	lck_mtx_lock(&pcc_lock);
	if (!pcc_wake_started) {
		if (kernel_thread_start(dpu_pcc_wake_thread, NULL, &thread) == KERN_SUCCESS) {
			thread_deallocate(thread);
			pcc_wake_started = true;
		}
	}
	lck_mtx_unlock(&pcc_lock);
}

SYSCTL_NODE(_hw, OID_AUTO, display, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "");

static int
sysctl_dpu_pcc SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg1)
	uint32_t value;
	int changed = 0;
	int error;

	lck_mtx_lock(&pcc_lock);
	value = arg2 == 0 ? pcc_nightshift : pcc_warmth;
	lck_mtx_unlock(&pcc_lock);

	error = sysctl_io_number(req, value, sizeof(value), &value, &changed);
	if (error != 0 || !changed) {
		return error;
	}

	lck_mtx_lock(&pcc_lock);
	if (arg2 == 0) {
		pcc_nightshift = value != 0 ? 1u : 0u;
		(void)dpu_pcc_apply_locked(pcc_nightshift != 0, pcc_warmth);
	} else {
		pcc_warmth = value > DPU_PCC_WARMTH_MAX ? DPU_PCC_WARMTH_MAX : value;
		if (pcc_nightshift != 0) {
			(void)dpu_pcc_apply_locked(true, pcc_warmth);
		}
	}
	lck_mtx_unlock(&pcc_lock);
	return 0;
}

SYSCTL_PROC(_hw_display, OID_AUTO, nightshift, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, sysctl_dpu_pcc, "IU", "");
SYSCTL_PROC(_hw_display, OID_AUTO, warmth, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 1, sysctl_dpu_pcc, "IU", "");

#endif
