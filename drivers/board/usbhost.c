/*
 * Xiaomi Pad 5 (nabu) Type-C USB Host (OTG), PM8150B fast-charging / JEITA policy,
 * and passive USB-PD monitor.
 *
 * Boot arguments:
 *   usbhost=1  enable active Type-C OTG host mode on USB30_PRIM (0x0a600000): hardware DRP,
 *              PM8150B 5 V VBUS boost, isolated loader USB0 handoff, SNPS Femto V1 HS PHY0,
 *              xHCI multi-device enumeration, USB 2.0 hubs, HID keyboards & mice, and USB Mass
 *              Storage exposed as /dev/usbN, /dev/rusbN and MBR/GPT slices /dev/usbNsP.
 *   usbpd=1    monitor pending PM8150B PD PHY RX messages (Source_Capabilities / Accept / PS_RDY).
 *   usbnet=1   loader USB Ethernet gadget; coexists dynamically with usbhost=1 whenever the
 *              loader publishes /chosen/usbhost-handoff-pa, or inhibits OTG under older loaders.
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>
#include <sys/board/audio.h>
#include <sys/board/input.h>
#include <sys/board/usbhost_handoff.h>
#include <sys/buf.h>
#include <sys/conf.h>
#include <sys/disk.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "board.h"
#include "bq25970.h"
#include "display_power.h"
#include "dwc3_sm8150.h"
#include "kernel.h"
#include "log.h"
#include "pd_pm8150b.h"
#include "usb_dma_layout.h"
#include "usb_msc.h"
#include "usb_uac.h"
#include "usbhost_pm8150b.h"
#include "xhci_hid.h"
#include "xhci_usb.h"

static uint32_t
rd(vm_offset_t address)
{
	return *(volatile uint32_t *)address;
}

static void
wr(vm_offset_t address, uint32_t value)
{
	*(volatile uint32_t *)address = value;
}

static vm_offset_t bq_tlmm;
#define HAKIOS_TLMM bq_tlmm
#include "tlmm.h"
#include "i2c_gpio.h"
#include "spmi.h"
#include "cmd_db.h"
#include "rpmh.h"

/* PM8150B SPMI peripheral IDs & SMB5 charger registers. */
#define PM8150B_CHGR          0x210u
#define PM8150B_DCDC          0x211u
#define PM8150B_BATIF         0x212u
#define PM8150B_USBIN         0x213u
#define PM8150B_TYPEC         0x215u
#define PM8150B_MISC          0x216u
#define PM8150B_ADC           0x231u
#define PM8150B_PDPHY         0x217u
#define TYPEC_CCOUT_CONTROL   0x48u
#define PM8150_LDO2           0x141u
#define CHGR_TEMP_STATUS      0x0d
#define CHGR_FCC_CFG          0x61
#define CHGR_FV_CFG           0x70
#define CHGR_JEITA_CFG        0x90
#define DCDC_AICL_ICL_STATUS  0x08
#define USBIN_APSD_STATUS     0x07
#define USBIN_APSD_RESULT     0x08
#define USBIN_QC_STATUS       0x09
#define USBIN_QC_AUTH_DONE    (1u << 2)
#define USBIN_ALLOW_OVERRIDE  0x44
#define USBIN_ADAPTER_ALLOW   0x60
#define USBIN_OPTIONS_1       0x62
#define USBIN_HVDCP_ENABLE    (1u << 2)
#define USBIN_ICL_CFG         0x70
#define USB_POLL_MS           250u
#define PD_ATTACH_POLL_MS     25u
#define PD_ATTACH_DARK_MS     100u
#define USB_POLL_DARK_MS      2000u
#define SMB5_POLL_MS          5000u
#define CHGR_STATUS_2         0x07
#define CHGR_ENABLE_CMD       0x42
#define CHGR_PAUSE_CMD        0x43
#define USBIN_INT_RT_STS      0x10
#define USBIN_RT_PLUGIN       (1u << 4)
#define USBIN_RT_FAULTS       0x0fu
#define USBIN_CMD_HVDCP_2     0x43
#define USBIN_FORCE_5V        (1u << 3)
#define USBIN_QC_ABOVE_5V     0x06u
#define USBIN_QC_AT_5V        0x01u
#define USBIN_CMD_APSD        0x41
#define USBIN_APSD_RERUN      (1u << 0)
#define USBIN_HVDCP_AUTH_ALG  (1u << 6)
#define USBIN_HVDCP_AUTONOMOUS (1u << 5)
#define MISC_AICL_CMD         0x44
#define MISC_RERUN_AICL       (1u << 0)
#define MISC_RESTART_AICL     (1u << 1)
#define USBIN_AICL_OPTIONS    0x80
#define USBIN_AICL_5V         0x81
#define USBIN_AICL_CONT       0x84
#define SMB5_AICL_CONT_4500   5u
#define SMB5_AICL_CONT_8000   28u
#define SMB5_FSW_600_KHZ     15u
#define SMB5_FSW_800_KHZ     11u
#define SMB5_FSW_1050_KHZ    8u
#define USBIN_AICL_SUSPEND    (1u << 7)
#define USBIN_AICL_PERIODIC   (1u << 4)
#define USBIN_AICL_ENABLE     (1u << 2)
#define DCDC_FSW_SELECT       0x50
#define ADC_STATUS            0x08
#define ADC_DIG_PARAM         0x42
#define ADC_CHANNEL           0x44
#define ADC_ENABLE            0x46
#define ADC_REQUEST           0x47
#define ADC_DATA              0x50
#define ADC_USBIN_DIV16       0x08u
#define ADC_ABSOLUTE_CALIB    0x28u
#define ADC_DIG_PARAM_MASK    0x7cu
#define SMB5_AICL_STUCK_MA    500u
#define SMB5_AICL_RERUNS      5

/* nabu DTBO fragment@104 (usb2_phy0): qcom,param-override-seq = <0x04 0x70 0x2c 0x74>. */
#define NABU_PHY0_OVRD1       0x04u
#define NABU_PHY0_OVRD2       0x2cu

/* xHCI runtime interrupter 0 register offsets relative to RTSOFF. */
#define XHCI_IR0_IMAN         0x20u
#define XHCI_IR0_IMOD         0x24u
#define XHCI_IR0_ERSTSZ       0x28u
#define XHCI_IR0_ERSTBA_LO    0x30u
#define XHCI_IR0_ERSTBA_HI    0x34u
#define XHCI_IR0_ERDP_LO      0x38u
#define XHCI_IR0_ERDP_HI      0x3cu

#define USB_CMD_TIMEOUT_MS    1000u
#define USB_CTRL_TIMEOUT_MS   1000u
#define USB_MSC_MAX_DISKS     4u
#define USB_MSC_MINORS_PER_DISK (1u + USB_MSC_MAX_PARTS)
#define USB_MSC_ATTACH_FAILED   (-1)
#define USB_MSC_ATTACH_NO_MEDIA (-2)
#define USB_MSC_ATTACH_RETRY    (-3)
#define USB_HUB_MAX_PORTS     15u
#define USB_HUB_MAX_DEPTH     3u

extern int hakios_battery_temperature(void);
extern bool hakios_battery_charge_sample(int *mv, int *soc, int *temp);
extern void hakios_battery_set_fastcharge(bool active, unsigned vbus_mv, unsigned ibus_ma, unsigned ibat_ma);
void hakios_usbhost_init(void);
void hakios_usbhost_quiesce(void);
extern bool hakios_mtp_host_present(void);

#define SMB5_NO_HOST_POLLS    3
#define BQ_ACTIVE_POLL_MS     250u
#define BQ_QC3_RAMP_POLL_MS   250u
#define BQ_QC3_PULSE_WAIT_MS  60u
#define PD_PPS_KEEPALIVE_US   4500000ULL

struct pm8150b_chan {
	uint32_t index;
	uint32_t owner;
	vm_offset_t observer;
	vm_offset_t write;
	bool found;
};

struct usb_slot_dev {
	bool active;
	uint8_t slot_id;          /* xHCI Slot ID (1..USB_MAX_SLOTS) */
	uint8_t parent_slot;      /* 0 = root hub, else parent Hub slot_id */
	uint8_t parent_port;      /* 1-based port on root hub or parent hub */
	uint8_t depth;            /* 0 = root, 1..USB_HUB_MAX_DEPTH behind hub(s) */
	struct xhci_dev_route route;

	uint16_t vid;
	uint16_t pid;
	uint8_t dev_class;
	uint8_t device_desc[18];
	uint16_t ep0_mps;
	char product[48];

	struct xhci_ring ep0_ring;

	/* HID Keyboard */
	bool has_kbd;
	uint8_t kbd_ep_addr;
	uint8_t kbd_dci;
	uint16_t kbd_mps;
	uint8_t kbd_report_id;
	struct usb_hid_kbd_layout kbd_layout;
	uint8_t kbd_led_iface;
	struct usb_hid_led_desc kbd_led_desc;
	uint32_t kbd_applied_leds;
	bool kbd_pending;
	bool kbd_ready;
	bool kbd_halted;
	bool kbd_stall;
	uint8_t kbd_err_count;
	size_t kbd_got;
	uint8_t kbd_last_pkt[64];
	struct xhci_ring kbd_ring;
	struct usb_hid_kbd_state kbd_state;

	/* HID Mouse / Pointer */
	bool has_mouse;
	bool mouse_shared_ep;
	uint8_t mouse_ep_addr;
	uint8_t mouse_dci;
	uint16_t mouse_mps;
	uint8_t mouse_report_id;
	bool mouse_xy_16bit;
	struct usb_hid_mouse_layout mouse_layout;
	bool mouse_pending;
	bool mouse_ready;
	bool mouse_halted;
	bool mouse_stall;
	uint8_t mouse_err_count;
	size_t mouse_got;
	uint8_t mouse_last_pkt[64];
	uint8_t mouse_buttons;
	struct xhci_ring mouse_ring;

	/* HID Consumer Control */
	bool has_consumer;
	bool consumer_shared_ep;
	uint8_t consumer_ep_addr;
	uint8_t consumer_dci;
	uint16_t consumer_mps;
	struct usb_hid_consumer_layout consumer_layout;
	struct usb_hid_consumer_state consumer_state;
	bool consumer_pending;
	bool consumer_ready;
	bool consumer_halted;
	bool consumer_stall;
	uint8_t consumer_err_count;
	size_t consumer_got;
	uint8_t consumer_last_pkt[64];
	struct xhci_ring consumer_ring;

	/* USB 2.0 Hub */
	bool is_hub;
	uint8_t hub_num_ports;
	uint8_t hub_child_slot[USB_HUB_MAX_PORTS]; /* 0 = empty, else child slot_id */
	uint8_t hub_port_fail[USB_HUB_MAX_PORTS];

	/* USB Mass Storage */
	bool has_msc;
	uint8_t msc_max_dci;
	int msc_disk_idx;
	uint64_t msc_retry_us;

	bool has_uac;
	uint64_t uac_order;
	struct usb_uac_device_streams uac_streams;
	uint8_t uac_dci;
	uint8_t uac_fb_dci;
	uint8_t uac_in_dci;
};

struct usb_uac_dev {
	bool active;
	bool is_high_speed;
	uint8_t slot_id;
	uint8_t dci;
	uint8_t xhci_interval;
	uint32_t frames_per_pkt;
	uint32_t max_frames_per_pkt;
	uint32_t fb_frames_q16;
	uint32_t fb_accum_q16;
	uint32_t target_inflight;
	uint32_t inflight;
	uint32_t pkt_cursor;
	uint32_t comp_cursor;
	uint16_t pkt_frames[USB_UAC_PKT_SLOTS];
	uint32_t completed_frames;
	bool payload_logged;
	bool completion_logged;
	bool tx_error_logged;
	uint32_t out_cc[256];
	uint32_t out_nonzero_done;
	uint32_t out_skipped;
	uint32_t out_unmatched;
	uint32_t in_done;
	bool pkt_nonzero[USB_UAC_PKT_SLOTS];
	uint64_t next_stats_us;
	bool primed;
	uint8_t prime_wait_ticks;
	struct usb_uac_stream stream;
	struct xhci_ring ring;
	bool has_fb;
	uint8_t fb_dci;
	uint16_t fb_mps;
	bool fb_pending;
	struct xhci_ring fb_ring;
	bool has_in;
	uint8_t in_dci;
	uint8_t in_xhci_interval;
	uint32_t in_pkt_bytes;
	uint32_t in_target_inflight;
	uint32_t in_inflight;
	uint32_t in_submit_cursor;
	uint32_t in_comp_cursor;
	struct usb_uac_stream in_stream;
	struct xhci_ring in_ring;
	uint32_t applied_vol_gen;
	bool applied_muted;
	bool hw_vol_ok;
	uint32_t vid_pid;
	char sink_name[64];
};

enum {
	USB_MSC_LOG_EP_RETRY = 1u << 0,
	USB_MSC_LOG_XACT = 1u << 1,
	USB_MSC_LOG_BOT_OK = 1u << 2,
	USB_MSC_LOG_BOT_FAIL = 1u << 3,
	USB_MSC_LOG_CMD_RETRY = 1u << 4,
	USB_MSC_LOG_TIMEOUT = 1u << 5,
};

struct usb_msc_disk {
	uint32_t generation;
	bool online;
	uint8_t slot_id;
	uint8_t iface_num;
	uint8_t bulk_in_ep;
	uint8_t bulk_in_dci;
	uint16_t bulk_in_mps;
	uint8_t bulk_out_ep;
	uint8_t bulk_out_dci;
	uint16_t bulk_out_mps;
	uint32_t next_tag;
	uint8_t last_cc;
	uint8_t last_csw_status;
	bool last_sense_valid;
	bool bot_reset_needed;
	uint8_t recovery_logged;
	struct usb_msc_sense_info last_sense;
	uint32_t block_size;
	uint32_t logical_bsize[USB_MSC_MINORS_PER_DISK];
	uint64_t num_blocks;
	bool use_rw16;
	char vendor[9];
	char product[17];
	struct xhci_ring bulk_in_ring;
	struct xhci_ring bulk_out_ring;
	size_t part_count;
	struct usb_msc_partition parts[USB_MSC_MAX_PARTS];
	void *bdev_nodes[USB_MSC_MINORS_PER_DISK];
	void *cdev_nodes[USB_MSC_MINORS_PER_DISK];
};

/* PM8150B / SPMI globals. */
static struct hakios_spmi arb;
static struct pm8150b_chan chgr_ch, dcdc_ch, usbin_ch, typec_ch, pd_ch, batif_ch, misc_ch, adc_ch;
static struct smb5_spmi_owners smb5_owners;
static vm_offset_t typec_observer, dcdc_observer, pd_observer;
static void usbhost_log_power(const char *reason);
static vm_offset_t chgr_observer, usbin_observer;

/* MMIO & loader handoff state. */
static vm_offset_t gcc_base, phy0_base, usb0_base;
static uint32_t phy0_rcal = UINT32_MAX;
static struct hk_usbhost_handoff *usb_handoff;
static bool monitor_host, monitor_pd, usbnet_active;
static bool usb0_owned_by_kernel;
static bool usb_handoff_present;
static bool usb_handoff_timeout_logged;
static volatile bool usb_otg_boost_live;
static volatile bool usb_otg_hw_overridden;
static bool usb_otg_software_policy;
static bool usb_typec_software_cc;
static uint8_t usb_otg_saved_cfg;

/* Saved UEFI DWC3 peripheral registers for clean restore on detach. */
static bool dwc3_saved_valid;
static uint32_t dwc3_saved_qscratch, dwc3_saved_gctl, dwc3_saved_phycfg, dwc3_saved_gfladj;
static bool dwc3_host_configured;
static uint32_t dwc3_saved_guctl1;
static uint32_t dwc3_saved_hs_phy_ctrl, dwc3_saved_ss_phy_ctrl;
static uint32_t phy0_saved_common1, phy0_saved_ctrl1;
static bool phy0_saved_vbus_valid;
static uint32_t dwc3_saved_guctl3;
static bool dwc3_saved_guctl3_valid;

/* xHCI controller & DMA arena state. */
static LCK_GRP_DECLARE(usbhost_lck_grp, "hakios-usbhost");
static LCK_MTX_DECLARE(usb_xhci_lock, &usbhost_lck_grp);
static LCK_MTX_DECLARE(usb_state_lock, &usbhost_lck_grp);

static vm_offset_t usb_dma_va;
static uint64_t usb_dma_pa;
static vm_offset_t usb_scratch_va;
static uint64_t usb_scratch_pa;
static uint32_t usb_scratch_pages;

static struct xhci_probe_info usb_xhci;
static struct xhci_ring usb_cmd_ring;
static struct xhci_event_ring usb_evt_ring;
static unsigned usb_event_batch_max;
static unsigned usb_event_ring_full;
static unsigned usb_host_event_cc;
static bool usb_xhci_running;
static bool usb_xhci_failed;
static volatile bool usb_session_wanted;
static volatile bool usb_session_active;
static bool usb_worker_started;

/* Synchronous event waiter slots (protected by usb_xhci_lock). */
static bool usb_cmd_ev_ready;
static uint64_t usb_cmd_expected;
static struct xhci_trb usb_cmd_ev;
static uint8_t usb_sync_slot, usb_sync_dci;
static uint64_t usb_sync_trb;
static uint64_t usb_sync_setup_trb, usb_sync_data_trb;
static uint32_t usb_sync_data_resid;
static bool usb_sync_ev_ready;
static struct xhci_trb usb_sync_ev;

/* Device & Mass Storage tables (protected by usb_xhci_lock). */
static struct usb_slot_dev usb_devs[USB_MAX_SLOTS];
static uint8_t usb_root_port_slot[8];
static uint8_t usb_root_port_fail[8];
static uint64_t usb_root_port_stable_since[8];
static struct usb_msc_disk usb_disks[USB_MSC_MAX_DISKS];
static int usb_msc_bmajor = -1;
static int usb_msc_cmajor = -1;
static struct usb_uac_dev usb_uac;
static bool usb_uac_blocked;
static bool usb_uac_fallback_pending;
static uint64_t usb_uac_order;
static int16_t usb_uac_pcm_ring[USB_UAC_PCM_FRAMES * HAKIOS_AUDIO_CHANNELS];
static uint32_t usb_uac_pcm_head;
static uint32_t usb_uac_pcm_tail;
static int16_t usb_uac_in_pcm_ring[USB_UAC_PCM_FRAMES];
static uint32_t usb_uac_in_pcm_head;
static uint32_t usb_uac_in_pcm_tail;

/* Live sysctl counters under kern.hakios. */
static unsigned int sysctl_usbhost_active;
static unsigned int sysctl_usbhost_devices;
static unsigned int sysctl_usbhost_kbd;
static unsigned int sysctl_usbhost_mouse;
static unsigned int sysctl_usbhost_msc;
static unsigned int sysctl_usbhost_audio;

SYSCTL_DECL(_kern_hakios);
SYSCTL_UINT(_kern_hakios, OID_AUTO, usbhost, CTLFLAG_RD | CTLFLAG_LOCKED,
    &sysctl_usbhost_active, 0, "USB Host (OTG) xHCI controller active on Type-C port");
SYSCTL_UINT(_kern_hakios, OID_AUTO, usbhost_devices, CTLFLAG_RD | CTLFLAG_LOCKED,
    &sysctl_usbhost_devices, 0, "Number of enumerated USB Host devices");
SYSCTL_UINT(_kern_hakios, OID_AUTO, usbhost_kbd, CTLFLAG_RD | CTLFLAG_LOCKED,
    &sysctl_usbhost_kbd, 0, "Number of connected USB Host HID keyboards");
SYSCTL_UINT(_kern_hakios, OID_AUTO, usbhost_mouse, CTLFLAG_RD | CTLFLAG_LOCKED,
    &sysctl_usbhost_mouse, 0, "Number of connected USB Host HID mice");
SYSCTL_UINT(_kern_hakios, OID_AUTO, usbhost_msc, CTLFLAG_RD | CTLFLAG_LOCKED,
    &sysctl_usbhost_msc, 0, "Number of connected USB Host Mass Storage disks");
SYSCTL_UINT(_kern_hakios, OID_AUTO, usbhost_audio, CTLFLAG_RD | CTLFLAG_LOCKED,
    &sysctl_usbhost_audio, 0, "Number of connected USB Host audio devices");

static const char *
usb_speed_name(uint8_t speed)
{
	switch (speed) {
	case XHCI_SPEED_LOW:   return "LS";
	case XHCI_SPEED_FULL:  return "FS";
	case XHCI_SPEED_HIGH:  return "HS";
	case XHCI_SPEED_SUPER: return "SS";
	default:               return "?";
	}
}

static int
sysctl_usbhost_list_fn(__unused struct sysctl_oid *oidp, __unused void *arg1,
    __unused int arg2, struct sysctl_req *req)
{
	char buf[512];
	size_t off = 0;
	buf[0] = '\0';

	lck_mtx_lock(&usb_xhci_lock);
	for (unsigned i = 0; i < USB_MAX_SLOTS && off + 4u < sizeof(buf); i++) {
		const struct usb_slot_dev *d = &usb_devs[i];
		if (!d->active) {
			continue;
		}
		int n = snprintf(buf + off, sizeof(buf) - off,
		    "slot=%u %04x:%04x %s cls=0x%02x%s%s%s%s%s \"%s\"\n",
		    d->slot_id, d->vid, d->pid, usb_speed_name(d->route.speed), d->dev_class,
		    d->is_hub ? " HUB" : "",
		    d->has_kbd ? " KBD" : "",
		    d->has_mouse ? " MOUSE" : "",
		    d->has_msc ? " MSC" : "",
		    d->has_uac ? " UAC" : "",
		    d->product[0] ? d->product : "USB Device");
		if (n > 0) {
			off += (size_t)n < sizeof(buf) - off ? (size_t)n : (sizeof(buf) - off - 1u);
		}
	}
	lck_mtx_unlock(&usb_xhci_lock);
	return SYSCTL_OUT(req, buf, off + 1u);
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, usbhost_list, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, sysctl_usbhost_list_fn, "A", "Connected USB Host devices");

static void
usb_refresh_sysctl_counts_locked(void)
{
	unsigned devs = 0, kbds = 0, mice = 0, mscs = 0, audios = 0;
	for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
		if (!usb_devs[i].active) {
			continue;
		}
		devs++;
		if (usb_devs[i].has_kbd) kbds++;
		if (usb_devs[i].has_mouse) mice++;
		if (usb_devs[i].has_msc) mscs++;
		if (usb_devs[i].has_uac) audios++;
	}
	sysctl_usbhost_devices = devs;
	sysctl_usbhost_kbd = kbds;
	sysctl_usbhost_mouse = mice;
	sysctl_usbhost_msc = mscs;
	sysctl_usbhost_audio = audios;
}

static uint32_t
mmio_read32(void *ctx, uint32_t offset)
{
	return rd(*(vm_offset_t *)ctx + offset);
}

static void
mmio_write32(void *ctx, uint32_t offset, uint32_t value)
{
	wr(*(vm_offset_t *)ctx + offset, value);
}

static inline void
usb_dma_sync(uint32_t off, size_t len)
{
	FlushPoC_DcacheRegion(usb_dma_va + off, len);
}

static inline void
usb_ring_doorbell(uint8_t slot, uint32_t target)
{
	__asm__ volatile("dsb sy" ::: "memory");
	wr(usb0_base + usb_xhci.dboff + (uint32_t)slot * 4u, target);
}

static void
usb_update_erdp(void)
{
	uint64_t erdp = xhci_event_ring_erdp(&usb_evt_ring);
	uint32_t rt = usb_xhci.rtsoff;
	wr(usb0_base + rt + XHCI_IR0_ERDP_LO,
	    (uint32_t)(erdp & 0xffffffffu) | (uint32_t)XHCI_ERDP_EHB);
	wr(usb0_base + rt + XHCI_IR0_ERDP_HI, (uint32_t)(erdp >> 32));
	wr(usb0_base + rt + XHCI_IR0_IMAN, XHCI_IMAN_IP | XHCI_IMAN_IE);
}

/* ---- Loader USB0 Ownership Handoff ------------------------------------------------------------ */

static bool
usbhost_handoff_available(void)
{
	return usb_handoff != NULL;
}

/* Returns true when USB0 may be claimed for Host mode (either via handoff or standalone). */
static bool
usbhost_can_claim_usb0(void)
{
	if (!monitor_host || !usb_worker_started || gcc_base == 0 || phy0_base == 0 || usb0_base == 0) {
		return false;
	}
	if (usbhost_handoff_available()) {
		return true;
	}
	return !usb_handoff_present && !usbnet_active;
}

static bool
usbhost_acquire_usb0(void)
{
	if (usb0_owned_by_kernel) {
		return true;
	}
	if (usb_handoff != NULL && usb_handoff->loader_usb.value != 0) {
		if (usb_handoff->kernel_req.value == HK_USB0_OWNER_LOADER &&
		    usb_handoff->loader_ack.value != HK_USB0_OWNER_LOADER) return false;
		usb_handoff->kernel_req.value = HK_USB0_OWNER_KERNEL;
		__asm__ volatile("dsb sy" ::: "memory");
		if (usb_handoff->loader_ack.value == HK_USB0_OWNER_KERNEL) {
			usb0_owned_by_kernel = true;
			usb_handoff_timeout_logged = false;
			hakios_say("usbhost: acquired USB0 from isolated gadget\n");
			return true;
		}
		if (!usb_handoff_timeout_logged) {
			usb_handoff_timeout_logged = true;
			hakios_say("usbhost: isolated gadget handoff pending\n");
		}
		return false;
	}
	usb0_owned_by_kernel = true;
	return true;
}

static void
usbhost_release_usb0(void)
{
	if (!usb0_owned_by_kernel && (usb_handoff == NULL ||
	    usb_handoff->kernel_req.value != HK_USB0_OWNER_KERNEL)) {
		return;
	}
	if (usb_handoff != NULL && usb_handoff->loader_usb.value != 0) {
		usb_handoff->kernel_req.value = HK_USB0_OWNER_LOADER;
		__asm__ volatile("dsb sy" ::: "memory");
		for (unsigned ms = 0; ms < 500u; ms += 2u) {
			__asm__ volatile("dsb sy" ::: "memory");
			if (usb_handoff->loader_ack.value == HK_USB0_OWNER_LOADER) {
				hakios_say("usbhost: returned USB0 to loader (%u ms)\n", ms);
				break;
			}
			delay_for_interval(2u, NSEC_PER_MSEC);
		}
	}
	usb0_owned_by_kernel = false;
}

/* ---- xHCI Event Pump, Commands, Control & Bulk Transfers (called with usb_xhci_lock held) ---- */

static struct usb_slot_dev *
usb_find_slot_locked(uint8_t slot_id)
{
	if (slot_id == 0 || slot_id > USB_MAX_SLOTS) {
		return NULL;
	}
	struct usb_slot_dev *d = &usb_devs[slot_id - 1u];
	return d->active ? d : NULL;
}

static void
usb_pump_events_locked(void)
{
	if (!usb_xhci_running) {
		return;
	}
	usb_dma_sync(USB_DMA_EVT_RING_OFF, USB_EVT_RING_TRBS * sizeof(struct xhci_trb));
	struct xhci_trb ev;
	unsigned popped = 0;
	while (popped < USB_EVT_RING_TRBS && xhci_event_pop(&usb_evt_ring, &ev)) {
		popped++;
		if (popped % 32u == 0) {
			usb_update_erdp();
		}
		uint32_t type = xhci_trb_type(&ev);
		if (type == XHCI_TRB_TYPE_HOST_EVENT) {
			usb_host_event_cc = xhci_trb_comp_code(&ev);
			if (usb_host_event_cc == XHCI_TRB_COMP_EVENT_RING_FULL) {
				usb_event_ring_full++;
			}
		}
		if (type == XHCI_TRB_TYPE_CMD_COMPLETION) {
			if (ev.param != usb_cmd_expected) continue;
			usb_cmd_ev = ev;
			usb_cmd_ev_ready = true;
		} else if (type == XHCI_TRB_TYPE_TRANSFER_EVENT) {
			uint8_t slot = xhci_trb_slot_id(&ev);
			uint8_t dci = xhci_trb_ep_id(&ev);
			uint8_t cc = xhci_trb_comp_code(&ev);
			if (usb_sync_slot != 0 && slot == usb_sync_slot && dci == usb_sync_dci) {
				if (!usb_sync_ev_ready &&
				    xhci_sync_event_matches(&ev, usb_sync_trb, usb_sync_setup_trb, usb_sync_data_trb)) {
					if (ev.param == usb_sync_data_trb && cc == XHCI_TRB_COMP_SHORT_PACKET) {
						usb_sync_data_resid = xhci_trb_xfer_len(&ev);
					} else {
						usb_sync_ev = ev;
						usb_sync_ev_ready = true;
					}
				}
			} else {
				struct usb_slot_dev *d = usb_find_slot_locked(slot);
				if (d != NULL) {
					uint32_t idx = (uint32_t)(slot - 1u);
					if (d->has_kbd && dci == d->kbd_dci) {
						d->kbd_pending = false;
						if (cc == XHCI_TRB_COMP_SUCCESS || cc == XHCI_TRB_COMP_SHORT_PACKET) {
							d->kbd_err_count = 0;
							uint32_t resid = xhci_trb_xfer_len(&ev);
							size_t got = resid <= d->kbd_mps ? (size_t)(d->kbd_mps - resid) : 0u;
							if (got > sizeof(d->kbd_last_pkt)) {
								got = sizeof(d->kbd_last_pkt);
							}
							usb_dma_sync(USB_SLOT_HID_BUF_OFF(idx, 0u), d->kbd_mps);
							if (got > 0) {
								memcpy(d->kbd_last_pkt,
								    (const void *)(usb_dma_va + USB_SLOT_HID_BUF_OFF(idx, 0u)),
								    got);
								d->kbd_got = got;
								d->kbd_ready = true;
							}
						} else {
							d->kbd_halted = true;
							d->kbd_stall = (cc == XHCI_TRB_COMP_STALL_ERR);
							if (d->kbd_err_count < 255u) {
								d->kbd_err_count++;
							}
						}
					} else if (d->has_mouse && !d->mouse_shared_ep && dci == d->mouse_dci) {
						d->mouse_pending = false;
						if (cc == XHCI_TRB_COMP_SUCCESS || cc == XHCI_TRB_COMP_SHORT_PACKET) {
							d->mouse_err_count = 0;
							uint32_t resid = xhci_trb_xfer_len(&ev);
							size_t got = resid <= d->mouse_mps ? (size_t)(d->mouse_mps - resid) : 0u;
							if (got > sizeof(d->mouse_last_pkt)) {
								got = sizeof(d->mouse_last_pkt);
							}
							usb_dma_sync(USB_SLOT_HID_BUF_OFF(idx, 1u), d->mouse_mps);
							if (got > 0) {
								memcpy(d->mouse_last_pkt,
								    (const void *)(usb_dma_va + USB_SLOT_HID_BUF_OFF(idx, 1u)),
								    got);
								d->mouse_got = got;
								d->mouse_ready = true;
							}
						} else {
							d->mouse_halted = true;
							d->mouse_stall = (cc == XHCI_TRB_COMP_STALL_ERR);
							if (d->mouse_err_count < 255u) {
								d->mouse_err_count++;
							}
						}
					} else if (d->has_consumer && !d->consumer_shared_ep && dci == d->consumer_dci) {
						d->consumer_pending = false;
						if (cc == XHCI_TRB_COMP_SUCCESS || cc == XHCI_TRB_COMP_SHORT_PACKET) {
							d->consumer_err_count = 0;
							uint32_t resid = xhci_trb_xfer_len(&ev);
							size_t got = resid <= d->consumer_mps ? (size_t)(d->consumer_mps - resid) : 0u;
							if (got > sizeof(d->consumer_last_pkt)) {
								got = sizeof(d->consumer_last_pkt);
							}
							uint32_t coff = USB_SLOT_HID_BUF_OFF(idx, 0u) + 256u;
							usb_dma_sync(coff, d->consumer_mps);
							if (got > 0) {
								memcpy(d->consumer_last_pkt,
								    (const void *)(usb_dma_va + coff),
								    got);
								d->consumer_got = got;
								d->consumer_ready = true;
							}
						} else {
							d->consumer_halted = true;
							d->consumer_stall = (cc == XHCI_TRB_COMP_STALL_ERR);
							if (d->consumer_err_count < 255u) {
								d->consumer_err_count++;
							}
						}
					} else if (d->has_uac && usb_uac.active && usb_uac.slot_id == slot) {
						if (dci == usb_uac.dci) {
							usb_uac.out_cc[cc]++;
							if (cc != XHCI_TRB_COMP_RING_UNDERRUN) {
								uint32_t done = xhci_isoch_completed_tds(&usb_uac.ring,
								    usb_uac.inflight, ev.param);
								if (done == 0u) {
									usb_uac.out_unmatched++;
									continue;
								}
								usb_uac.inflight -= done;
								usb_uac.out_skipped += done - 1u;
								uint32_t pslot = (usb_uac.comp_cursor + done - 1u) % USB_UAC_PKT_SLOTS;
								usb_uac.comp_cursor = (pslot + 1u) % USB_UAC_PKT_SLOTS;
								if (cc == XHCI_TRB_COMP_SUCCESS ||
								    cc == XHCI_TRB_COMP_SHORT_PACKET) {
									uint32_t done_f = usb_uac.pkt_frames[pslot];
									if (usb_uac.pkt_nonzero[pslot])
										usb_uac.out_nonzero_done++;
									usb_uac.completed_frames += done_f != 0u ?
									    done_f : usb_uac.frames_per_pkt;
									if (!usb_uac.completion_logged) {
										usb_uac.completion_logged = true;
										hakios_say("usbhost: UAC OUT completed slot=%u cc=%u frames=%u residual=%u\n",
										    slot, cc, done_f, xhci_trb_xfer_len(&ev));
									}
								} else if (!usb_uac.tx_error_logged) {
									usb_uac.tx_error_logged = true;
									hakios_say("usbhost: UAC OUT slot=%u cc=%u residual=%u\n",
									    slot, cc, xhci_trb_xfer_len(&ev));
								}
							}
						} else if (usb_uac.has_fb && dci == usb_uac.fb_dci) {
							if (cc != XHCI_TRB_COMP_RING_OVERRUN) {
								usb_uac.fb_pending = false;
								if (cc == XHCI_TRB_COMP_SUCCESS ||
								    cc == XHCI_TRB_COMP_SHORT_PACKET) {
									uint32_t resid = xhci_trb_xfer_len(&ev);
									size_t got = resid <= usb_uac.fb_mps ?
									    (size_t)(usb_uac.fb_mps - resid) : 0u;
									if (got >= 3u) {
										usb_dma_sync(USB_DMA_UAC_FB_BUF_OFF, got);
										uint32_t fb_q16 = 0u;
										if (usb_uac_parse_feedback_q16(
										    (const uint8_t *)(usb_dma_va + USB_DMA_UAC_FB_BUF_OFF),
										    got, usb_uac.is_high_speed,
										    usb_uac.stream.rate, usb_uac.xhci_interval,
										    &fb_q16)) {
											usb_uac.fb_frames_q16 = fb_q16;
										}
									}
								}
							}
						} else if (usb_uac.has_in && dci == usb_uac.in_dci) {
							if (cc != XHCI_TRB_COMP_RING_OVERRUN) {
								uint32_t done = xhci_isoch_completed_tds(&usb_uac.in_ring,
								    usb_uac.in_inflight, ev.param);
								if (done == 0u)
									continue;
								usb_uac.in_inflight -= done;
								uint32_t pslot = (usb_uac.in_comp_cursor + done - 1u) % USB_UAC_IN_PKT_SLOTS;
								usb_uac.in_comp_cursor = (pslot + 1u) % USB_UAC_IN_PKT_SLOTS;
								if (cc == XHCI_TRB_COMP_SUCCESS ||
								    cc == XHCI_TRB_COMP_SHORT_PACKET) {
									usb_uac.in_done++;
									uint32_t resid = xhci_trb_xfer_len(&ev);
									size_t got = resid <= usb_uac.in_pkt_bytes ?
									    (size_t)(usb_uac.in_pkt_bytes - resid) : 0u;
									uint32_t pkt_off = USB_UAC_IN_PKT_OFF(pslot);
									if (!usb_uac.has_fb) {
										(void)usb_uac_implicit_feedback_q16(&usb_uac.stream,
										    &usb_uac.in_stream, got, usb_uac.xhci_interval,
										    usb_uac.in_xhci_interval, &usb_uac.fb_frames_q16);
									}
									if (got > 0u) {
										int16_t mono_tmp[USB_UAC_MAX_PKT_FRAMES];
										usb_dma_sync(pkt_off, got);
										size_t nf = usb_uac_convert_pcm_in(
										    (const uint8_t *)(usb_dma_va + pkt_off),
										    got, usb_uac.in_stream.channels,
										    usb_uac.in_stream.subslot_bytes,
										    mono_tmp, USB_UAC_MAX_PKT_FRAMES);
										uint32_t head = __atomic_load_n(&usb_uac_in_pcm_head, __ATOMIC_RELAXED);
										uint32_t tail = __atomic_load_n(&usb_uac_in_pcm_tail, __ATOMIC_ACQUIRE);
										uint32_t room = USB_UAC_PCM_FRAMES - (head - tail);
										uint32_t put = nf < room ? (uint32_t)nf : room;
										for (uint32_t k = 0; k < put; k++) {
											usb_uac_in_pcm_ring[(head + k) % USB_UAC_PCM_FRAMES] = mono_tmp[k];
										}
										if (put > 0u) {
											__atomic_store_n(&usb_uac_in_pcm_head, head + put, __ATOMIC_RELEASE);
										}
									}
								}
							}
						}
					}
				}
			}
		}
	}
	if (popped > usb_event_batch_max) {
		usb_event_batch_max = popped;
	}
	if (popped % 32u != 0) {
		usb_update_erdp();
	}
}

static bool
usb_send_cmd_locked(struct xhci_trb cmd, struct xhci_trb *comp_out)
{
	if (!usb_xhci_running || usb_xhci_failed) {
		return false;
	}
	usb_pump_events_locked();
	usb_cmd_ev_ready = false;

	usb_cmd_expected = xhci_ring_enqueue_phys(&usb_cmd_ring);
	if (!xhci_ring_push(&usb_cmd_ring, cmd)) {
		return false;
	}
	usb_dma_sync(USB_DMA_CMD_RING_OFF, USB_RING_TRBS * sizeof(struct xhci_trb));
	usb_ring_doorbell(0u, 0u);

	uint64_t deadline = now_us() + USB_CMD_TIMEOUT_MS * 1000ULL;
	for (;;) {
		usb_pump_events_locked();
		if (usb_cmd_ev_ready) {
			usb_cmd_ev_ready = false;
			if (comp_out != NULL) {
				*comp_out = usb_cmd_ev;
			}
			return xhci_trb_comp_code(&usb_cmd_ev) == XHCI_TRB_COMP_SUCCESS;
		}
		if (now_us() >= deadline) break;
		delay_for_interval(1u, NSEC_PER_MSEC);
	}
	usb_xhci_failed = true;
	return false;
}

static uint32_t usb_root_portsc_locked(uint8_t port);

static bool
usb_wait_sync_xfer_locked(uint64_t deadline, uint8_t root_port, struct xhci_trb *ev_out)
{
	for (;;) {
		if (!usb_xhci_running || (root_port != 0 &&
		    (!usb_session_wanted || !(usb_root_portsc_locked(root_port) & XHCI_PORTSC_CCS)))) {
			usb_sync_slot = 0;
			usb_sync_dci = 0;
			return false;
		}
		usb_pump_events_locked();
		if (usb_sync_ev_ready) {
			usb_sync_ev_ready = false;
			usb_sync_slot = 0;
			usb_sync_dci = 0;
			if (ev_out != NULL) {
				*ev_out = usb_sync_ev;
			}
			return true;
		}
		if (now_us() >= deadline) break;
		delay_for_interval(1u, NSEC_PER_MSEC);
	}
	usb_sync_slot = 0;
	usb_sync_dci = 0;
	return false;
}

static void
usb_abort_timed_out_td_locked(uint8_t slot, uint8_t dci, const struct xhci_ring *ring);

static bool
usb_reset_halted_ep_locked(uint8_t slot_id, uint8_t dci, struct xhci_ring *ring, uint8_t ep_addr,
    bool send_clear_halt);

static bool
usb_ctrl_xfer_until_locked(uint8_t slot_id, struct xhci_ring *ep0, struct xhci_trb setup,
    void *data_buf, uint16_t data_len, bool dir_in, size_t *actual_out, uint64_t deadline)
{
	if (!usb_xhci_running || usb_xhci_failed || slot_id == 0 || slot_id > USB_MAX_SLOTS || ep0 == NULL) {
		return false;
	}
	if (data_len > USB_CTRL_BUF_SIZE || now_us() >= deadline) {
		return false;
	}
	uint32_t idx = (uint32_t)(slot_id - 1u);
	uint32_t ring_off = USB_SLOT_RING_OFF(idx, 0u);

	usb_pump_events_locked();
	usb_sync_ev_ready = false;
	usb_sync_slot = slot_id;
	usb_sync_dci = 1u;
	usb_sync_setup_trb = xhci_ring_enqueue_phys(ep0);
	usb_sync_data_trb = 0;
	usb_sync_data_resid = 0;

	if (!xhci_ring_push(ep0, setup)) {
		usb_sync_slot = 0;
		return false;
	}
	if (data_len > 0 && data_buf != NULL) {
		if (!dir_in) {
			memcpy((void *)(usb_dma_va + USB_DMA_CTRL_BUF_OFF), data_buf, data_len);
			usb_dma_sync(USB_DMA_CTRL_BUF_OFF, data_len);
		} else {
			memset((void *)(usb_dma_va + USB_DMA_CTRL_BUF_OFF), 0, data_len);
			usb_dma_sync(USB_DMA_CTRL_BUF_OFF, data_len);
		}
		usb_sync_data_trb = xhci_ring_enqueue_phys(ep0);
		struct xhci_trb data = xhci_trb_data_stage(usb_dma_pa + USB_DMA_CTRL_BUF_OFF, data_len, dir_in);
		if (dir_in) data.control |= XHCI_TRB_ISP;
		if (!xhci_ring_push(ep0, data)) {
			usb_sync_slot = 0;
			return false;
		}
	}
	usb_sync_trb = xhci_ring_enqueue_phys(ep0);
	if (!xhci_ring_push(ep0, xhci_trb_status_stage(data_len == 0 || !dir_in, true))) {
		usb_sync_slot = 0;
		return false;
	}

	usb_dma_sync(ring_off, USB_RING_TRBS * sizeof(struct xhci_trb));
	usb_ring_doorbell(slot_id, 1u);

	struct xhci_trb ev;
	if (!usb_wait_sync_xfer_locked(deadline, 0u, &ev)) {
		usb_abort_timed_out_td_locked(slot_id, 1u, ep0);
		return false;
	}
	uint8_t cc = xhci_trb_comp_code(&ev);
	if (cc == XHCI_TRB_COMP_STALL_ERR || cc == XHCI_TRB_COMP_USB_XACT_ERR ||
	    cc == XHCI_TRB_COMP_BABBLE_ERR) {
		(void)usb_reset_halted_ep_locked(slot_id, 1u, ep0, 0u, false);
		return false;
	}
	if (cc != XHCI_TRB_COMP_SUCCESS && cc != XHCI_TRB_COMP_SHORT_PACKET) {
		return false;
	}
	if (data_len > 0 && data_buf != NULL && dir_in) {
		usb_dma_sync(USB_DMA_CTRL_BUF_OFF, data_len);
		memcpy(data_buf, (const void *)(usb_dma_va + USB_DMA_CTRL_BUF_OFF), data_len);
	}
	if (actual_out != NULL) {
		*actual_out = usb_sync_data_resid <= data_len ? data_len - usb_sync_data_resid : 0u;
	}
	return true;
}

static bool
usb_ctrl_xfer_locked(uint8_t slot_id, struct xhci_ring *ep0, struct xhci_trb setup,
    void *data_buf, uint16_t data_len, bool dir_in, size_t *actual_out)
{
	return usb_ctrl_xfer_until_locked(slot_id, ep0, setup, data_buf, data_len, dir_in,
	    actual_out, now_us() + USB_CTRL_TIMEOUT_MS * 1000ULL);
}

static bool
usb_reset_halted_ep_locked(uint8_t slot_id, uint8_t dci, struct xhci_ring *ring, uint8_t ep_addr,
    bool send_clear_halt)
{
	if (!usb_xhci_running || usb_xhci_failed || slot_id == 0 || slot_id > USB_MAX_SLOTS || ring == NULL) {
		return false;
	}
	if (!usb_send_cmd_locked(xhci_trb_reset_ep(slot_id, dci, false), NULL)) {
		(void)usb_send_cmd_locked(xhci_trb_stop_ep(slot_id, dci), NULL);
	}
	usb_pump_events_locked();
	if (send_clear_halt && ep_addr != 0) {
		struct usb_slot_dev *d = &usb_devs[slot_id - 1u];
		(void)usb_ctrl_xfer_locked(slot_id, &d->ep0_ring,
		    xhci_trb_clear_ep_halt(ep_addr), NULL, 0u, false, NULL);
	}
	uint64_t deq = xhci_ring_enqueue_phys(ring);
	return usb_send_cmd_locked(xhci_trb_set_tr_deq(slot_id, dci, deq, ring->cycle), NULL);
}

static uint32_t
usb_root_portsc_locked(uint8_t port)
{
	return rd(usb0_base + usb_xhci.caplength + XHCI_OP_PORTSC(port - 1u));
}

static bool
usb_msc_path_ready_locked(const struct usb_slot_dev *dev)
{
	if (!usb_xhci_running || usb_xhci_failed || !usb_session_wanted || dev == NULL) return false;
	uint32_t portsc = usb_root_portsc_locked(dev->route.root_port);
	return xhci_port_connected_unchanged(portsc) && (portsc & XHCI_PORTSC_PED);
}

static enum xhci_ep_state usb_ep_state_locked(uint8_t slot, uint8_t dci);

static bool
usb_bulk_xfer_locked(struct usb_msc_disk *disk, uint32_t dma_off, uint32_t len, bool dir_in,
    const char *phase, uint8_t opcode, uint32_t *actual_out, struct usb_msc_timeout timeout)
{
	uint64_t addr = usb_dma_pa + dma_off;
	uint8_t slot_id = disk->slot_id;
	struct usb_slot_dev *dev = usb_find_slot_locked(slot_id);
	uint64_t now = now_us();
	disk->last_cc = 0xffu;
	if (!usb_msc_path_ready_locked(dev) || now >= timeout.deadline ||
	    !xhci_bulk_single_trb_fits(addr, len)) {
		return false;
	}
	uint64_t deadline = usb_msc_phase_deadline(now, timeout.deadline, timeout.phase_ms);
	uint8_t dci = dir_in ? disk->bulk_in_dci : disk->bulk_out_dci;
	struct xhci_ring *ring = dir_in ? &disk->bulk_in_ring : &disk->bulk_out_ring;
	uint32_t ring_off = USB_MSC_RING_OFF(slot_id - 1u, dir_in ? 0u : 1u);
	uint64_t td = xhci_ring_enqueue_phys(ring);
	uint8_t cycle = ring->cycle;

	usb_dma_sync(dma_off, len);
	if (!xhci_ring_push(ring, xhci_trb_bulk(addr, len, dir_in))) {
		return false;
	}
	usb_dma_sync(ring_off, USB_RING_TRBS * sizeof(struct xhci_trb));

	for (unsigned attempt = 0; attempt < 2u; attempt++) {
		usb_pump_events_locked();
		usb_sync_ev_ready = false;
		usb_sync_slot = slot_id;
		usb_sync_dci = dci;
		usb_sync_trb = td;
		usb_sync_setup_trb = 0;
		usb_sync_data_trb = 0;
		usb_ring_doorbell(slot_id, dci);

		struct xhci_trb ev;
		if (!usb_wait_sync_xfer_locked(deadline, dev->route.root_port, &ev)) {
			disk->last_cc = 0xffu;
			usb_abort_timed_out_td_locked(slot_id, dci, ring);
			if (!(disk->recovery_logged & USB_MSC_LOG_TIMEOUT)) {
				disk->recovery_logged |= USB_MSC_LOG_TIMEOUT;
				hakios_say("usbhost: MSC timeout slot=%u gen=%u phase=%s dci=%u len=%u op=%02x\n",
				    slot_id, disk->generation, phase, dci, len, opcode);
			}
			return false;
		}
		uint8_t cc = xhci_trb_comp_code(&ev);
		uint32_t resid = xhci_trb_xfer_len(&ev);
		disk->last_cc = cc;
		if (xhci_bulk_result(cc, len, resid, dir_in, actual_out)) {
			if (dir_in) usb_dma_sync(dma_off, len);
			if (attempt != 0 && !(disk->recovery_logged & USB_MSC_LOG_EP_RETRY)) {
				disk->recovery_logged |= USB_MSC_LOG_EP_RETRY;
				hakios_say("usbhost: MSC endpoint retry ok slot=%u gen=%u phase=%s dci=%u cc=%u\n",
				    slot_id, disk->generation, phase, dci, cc);
			}
			return true;
		}
		if (cc == XHCI_TRB_COMP_STALL_ERR && resid <= len) {
			*actual_out = len - resid;
			if (dir_in) usb_dma_sync(dma_off, len);
		}
		if (cc != XHCI_TRB_COMP_USB_XACT_ERR || attempt != 0) return false;

		bool retry = now_us() < deadline &&
		    xhci_bulk_can_retry(len, resid, dev->route.tt_hub_slot) &&
		    usb_msc_path_ready_locked(dev) && usb_ep_state_locked(slot_id, dci) == XHCI_EP_HALTED &&
		    xhci_retry_bulk_td(slot_id, dci, td, cycle, usb_send_cmd_locked);
		if (!(disk->recovery_logged & USB_MSC_LOG_XACT)) {
			disk->recovery_logged |= USB_MSC_LOG_XACT;
			hakios_say("usbhost: MSC transaction error slot=%u gen=%u phase=%s dci=%u residual=%u/%u portsc=%08x session=%u retry=%u op=%02x\n",
			    slot_id, disk->generation, phase, dci, resid, len,
			    usb_root_portsc_locked(dev->route.root_port), (unsigned)usb_session_wanted,
			    (unsigned)retry, opcode);
		}
		if (!retry || !usb_session_wanted) return false;
	}
	return false;
}

/* ---- USB Mass Storage BOT / SCSI Engine + BSD Block/Raw Disk (/dev/usbN) ---------------------- */

static uint8_t
usb_slot_max_dci_locked(const struct usb_slot_dev *d, const struct usb_msc_disk *disk, bool audio)
{
	uint8_t max_dci = d->msc_max_dci ? d->msc_max_dci : 1u;
	if (d->has_kbd && d->kbd_dci > max_dci) max_dci = d->kbd_dci;
	if (d->has_mouse && d->mouse_dci > max_dci) max_dci = d->mouse_dci;
	if (d->has_consumer && d->consumer_dci > max_dci) max_dci = d->consumer_dci;
	if (audio && d->has_uac && d->uac_dci > max_dci) max_dci = d->uac_dci;
	if (audio && d->has_uac && d->uac_fb_dci > max_dci) max_dci = d->uac_fb_dci;
	if (audio && d->has_uac && d->uac_in_dci > max_dci) max_dci = d->uac_in_dci;
	if (disk != NULL) {
		if (disk->bulk_in_dci > max_dci) max_dci = disk->bulk_in_dci;
		if (disk->bulk_out_dci > max_dci) max_dci = disk->bulk_out_dci;
	}
	return max_dci;
}

static enum xhci_ep_state
usb_ep_state_locked(uint8_t slot, uint8_t dci)
{
	uint32_t stride = (usb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) ? 64u : 32u;
	uint32_t off = USB_SLOT_DEV_CTX_OFF(slot - 1u) + dci * stride;
	usb_dma_sync(off, stride);
	return (enum xhci_ep_state)(*(volatile uint32_t *)(usb_dma_va + off) & 7u);
}

static void
usb_abort_timed_out_td_locked(uint8_t slot, uint8_t dci, const struct xhci_ring *ring)
{
	if (usb_xhci_running && !usb_xhci_failed &&
	    !xhci_quiesce_endpoint(slot, dci, usb_ep_state_locked(slot, dci), ring, usb_send_cmd_locked) &&
	    usb_ep_state_locked(slot, dci) == XHCI_EP_RUNNING) {
		usb_xhci_failed = true;
	}
}

static bool
usb_msc_reset_request_locked(void *ctx, struct xhci_trb setup, uint64_t deadline)
{
	struct usb_slot_dev *dev = ctx;
	return usb_msc_path_ready_locked(dev) && usb_ctrl_xfer_until_locked(dev->slot_id,
	    &dev->ep0_ring, setup, NULL, 0u, false, NULL,
	    usb_msc_phase_deadline(now_us(), deadline, USB_CTRL_TIMEOUT_MS));
}

static void
usb_msc_reset_settle(void)
{
	delay_for_interval(50u, NSEC_PER_MSEC);
}

static bool
usb_msc_clear_stall_locked(struct usb_msc_disk *disk, bool dir_in, uint64_t deadline)
{
	struct usb_slot_dev *dev = usb_find_slot_locked(disk->slot_id);
	uint8_t dci = dir_in ? disk->bulk_in_dci : disk->bulk_out_dci;
	uint8_t ep = dir_in ? disk->bulk_in_ep : disk->bulk_out_ep;
	const struct xhci_ring *ring = dir_in ? &disk->bulk_in_ring : &disk->bulk_out_ring;
	return now_us() < deadline && usb_msc_path_ready_locked(dev) &&
	    usb_ep_state_locked(disk->slot_id, dci) == XHCI_EP_HALTED &&
	    xhci_quiesce_endpoint(disk->slot_id, dci, XHCI_EP_HALTED, ring, usb_send_cmd_locked) &&
	    usb_msc_reset_request_locked(dev, xhci_trb_clear_ep_halt(ep), deadline);
}

static bool
usb_msc_configure_bulk_locked(struct usb_slot_dev *dev, struct usb_msc_disk *disk, bool replace)
{
	uint32_t sidx = disk->slot_id - 1u;
	uint32_t in_off = USB_MSC_RING_OFF(sidx, 0u);
	uint32_t out_off = USB_MSC_RING_OFF(sidx, 1u);
	if (!replace) {
		xhci_ring_init(&disk->bulk_in_ring, (struct xhci_trb *)(usb_dma_va + in_off),
		    usb_dma_pa + in_off, USB_RING_TRBS);
		xhci_ring_init(&disk->bulk_out_ring, (struct xhci_trb *)(usb_dma_va + out_off),
		    usb_dma_pa + out_off, USB_RING_TRBS);
		usb_dma_sync(in_off, USB_RING_TRBS * sizeof(struct xhci_trb));
		usb_dma_sync(out_off, USB_RING_TRBS * sizeof(struct xhci_trb));
	}

	struct xhci_ep_cfg eps[2] = {
		{
			.ep_addr = disk->bulk_in_ep,
			.ep_type = XHCI_EP_TYPE_BULK_IN,
			.max_packet_size = disk->bulk_in_mps,
			.ring_phys = xhci_ring_enqueue_phys(&disk->bulk_in_ring),
		},
		{
			.ep_addr = disk->bulk_out_ep,
			.ep_type = XHCI_EP_TYPE_BULK_OUT,
			.max_packet_size = disk->bulk_out_mps,
			.ring_phys = xhci_ring_enqueue_phys(&disk->bulk_out_ring),
		},
	};
	void *ctx = (void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF);
	bool csz = (usb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) != 0;
	uint8_t max_dci = usb_slot_max_dci_locked(dev, disk, true);
	bool built = replace ? xhci_build_reconfigure_eps_ctx(ctx, csz, &dev->route, eps, 2u, max_dci) :
	    xhci_build_configure_eps_ctx_dci(ctx, csz, &dev->route, eps, 2u, max_dci);
	if (!built) return false;
	uint32_t stride = csz ? 64u : 32u;
	uint32_t *in_ctx = (uint32_t *)((uint8_t *)ctx + (1u + disk->bulk_in_dci) * stride);
	uint32_t *out_ctx = (uint32_t *)((uint8_t *)ctx + (1u + disk->bulk_out_dci) * stride);
	in_ctx[2] = (in_ctx[2] & ~1u) | disk->bulk_in_ring.cycle;
	out_ctx[2] = (out_ctx[2] & ~1u) | disk->bulk_out_ring.cycle;
	usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
	return usb_send_cmd_locked(xhci_trb_configure_ep(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, disk->slot_id), NULL);
}

static bool
usb_msc_bot_reset_locked(struct usb_msc_disk *disk, uint64_t deadline)
{
	struct usb_slot_dev *dev = usb_find_slot_locked(disk->slot_id);
	uint8_t slot = disk->slot_id;
	bool ok = usb_msc_path_ready_locked(dev) &&
	    xhci_quiesce_endpoint(slot, disk->bulk_in_dci, usb_ep_state_locked(slot, disk->bulk_in_dci),
	    &disk->bulk_in_ring, usb_send_cmd_locked) && now_us() < deadline &&
	    xhci_quiesce_endpoint(slot, disk->bulk_out_dci, usb_ep_state_locked(slot, disk->bulk_out_dci),
	    &disk->bulk_out_ring, usb_send_cmd_locked) &&
	    usb_msc_reset_requests(disk->iface_num, disk->bulk_in_ep, disk->bulk_out_ep, deadline,
	    usb_msc_reset_request_locked, usb_msc_reset_settle, dev) &&
	    now_us() < deadline && usb_msc_path_ready_locked(dev) &&
	    usb_msc_configure_bulk_locked(dev, disk, true);
	uint8_t log_flag = ok ? USB_MSC_LOG_BOT_OK : USB_MSC_LOG_BOT_FAIL;
	if (!(disk->recovery_logged & log_flag)) {
		disk->recovery_logged |= log_flag;
		hakios_say("usbhost: MSC BOT reset slot=%u gen=%u cc=%u csw=%u ok=%u\n",
		    slot, disk->generation, disk->last_cc, disk->last_csw_status, (unsigned)ok);
	}
	disk->bot_reset_needed = !ok;
	return ok;
}

static bool
usb_msc_bot_command_locked(struct usb_msc_disk *disk, uint8_t lun, const uint8_t *cdb,
    uint8_t cdb_len, void *data_buf, uint32_t data_len, bool dir_in, struct usb_msc_csw *csw,
    uint32_t *actual, struct usb_msc_timeout timeout)
{
	uint32_t tag = ++disk->next_tag;
	struct usb_msc_cbw cbw;
	usb_msc_build_cbw(&cbw, tag, data_len, dir_in, lun, cdb, cdb_len);
	memcpy((void *)(usb_dma_va + USB_DMA_MSC_CBW_OFF), &cbw, sizeof(cbw));
	uint32_t got = 0;
	disk->last_cc = 0;
	disk->last_csw_status = 0xffu;
	if (!usb_bulk_xfer_locked(disk, USB_DMA_MSC_CBW_OFF, sizeof(cbw), false, "cbw", cdb[0], &got, timeout) ||
	    got != sizeof(cbw)) {
		return false;
	}

	uint32_t data_off = usb_msc_data_offset(usb_dma_pa);
	*actual = 0;
	if (data_len > 0) {
		if (!dir_in) memcpy((void *)(usb_dma_va + data_off), data_buf, data_len);
		if (!usb_bulk_xfer_locked(disk, data_off, data_len, dir_in, "data", cdb[0], actual, timeout)) {
			if (disk->last_cc != XHCI_TRB_COMP_STALL_ERR ||
			    !usb_msc_clear_stall_locked(disk, dir_in, timeout.deadline)) {
				return false;
			}
		}
	}

	if (!usb_bulk_xfer_locked(disk, USB_DMA_MSC_CSW_OFF, sizeof(*csw), true, "csw", cdb[0], &got, timeout)) {
		if (disk->last_cc != XHCI_TRB_COMP_STALL_ERR ||
		    !usb_msc_clear_stall_locked(disk, true, timeout.deadline) ||
		    !usb_bulk_xfer_locked(disk, USB_DMA_MSC_CSW_OFF, sizeof(*csw), true, "csw", cdb[0], &got, timeout)) {
			return false;
		}
	}
	if (got != sizeof(*csw)) return false;
	memcpy(csw, (const void *)(usb_dma_va + USB_DMA_MSC_CSW_OFF), sizeof(*csw));
	disk->last_csw_status = csw->status;
	if (!usb_msc_csw_valid(csw, tag, data_len) || csw->status == USB_MSC_CSW_PHASE_ERR) {
		return false;
	}
	if (dir_in && data_len != 0) {
		memcpy(data_buf, (const void *)(usb_dma_va + data_off), *actual);
		if (*actual < data_len) memset((uint8_t *)data_buf + *actual, 0, data_len - *actual);
	}
	return true;
}

static int
usb_msc_bot_xfer_locked(struct usb_msc_disk *disk, uint8_t lun, const uint8_t *cdb, uint8_t cdb_len,
    void *data_buf, uint32_t data_len, bool dir_in, uint8_t *csw_status_out,
    uint32_t *actual_out, uint32_t *residue_out, struct usb_msc_timeout timeout)
{
	if (!disk->online || !usb_xhci_running || usb_xhci_failed || !usb_session_wanted ||
	    data_len > USB_MSC_IO_BUF_SIZE || (data_len != 0 && data_buf == NULL)) {
		return ENXIO;
	}
	struct usb_slot_dev *dev = usb_find_slot_locked(disk->slot_id);
	for (unsigned round = 0;; round++) {
		enum usb_msc_bot_action action = usb_msc_bot_next(round, usb_msc_path_ready_locked(dev),
		    disk->bot_reset_needed, now_us(), timeout.deadline);
		if (action == USB_MSC_BOT_DONE) break;
		if (action == USB_MSC_BOT_RESET &&
		    (!usb_msc_bot_reset_locked(disk, timeout.deadline) || now_us() >= timeout.deadline)) {
			continue;
		}
		struct usb_msc_csw csw;
		uint32_t actual;
		if (usb_msc_bot_command_locked(disk, lun, cdb, cdb_len, data_buf, data_len, dir_in,
		    &csw, &actual, timeout)) {
			if (csw_status_out != NULL) *csw_status_out = csw.status;
			if (actual_out != NULL) *actual_out = actual;
			if (residue_out != NULL) *residue_out = csw.data_residue;
			if (action == USB_MSC_BOT_RESET && csw.status == USB_MSC_CSW_OK &&
			    actual == data_len && csw.data_residue == 0 &&
			    !(disk->recovery_logged & USB_MSC_LOG_CMD_RETRY)) {
				disk->recovery_logged |= USB_MSC_LOG_CMD_RETRY;
				hakios_say("usbhost: MSC command retry ok slot=%u gen=%u op=0x%02x attempt=%u\n",
				    disk->slot_id, disk->generation, cdb[0], round + 1u);
			}
			return 0;
		}
		disk->bot_reset_needed = true;
	}
	return usb_session_wanted ? EIO : ENXIO;
}

static int
usb_msc_scsi_cmd_until_locked(struct usb_msc_disk *disk, uint8_t lun, const uint8_t *cdb, uint8_t cdb_len,
    void *data_buf, uint32_t data_len, bool dir_in, uint8_t *csw_status_out, struct usb_msc_timeout timeout)
{
	if (!disk->online || !usb_xhci_running || usb_xhci_failed || !usb_session_wanted ||
	    data_len > USB_MSC_IO_BUF_SIZE) {
		return ENXIO;
	}
	disk->last_sense_valid = false;
	for (unsigned attempt = 0; attempt < 4u; attempt++) {
		uint8_t csw_status = 0xffu;
		uint32_t actual = 0;
		uint32_t residue = 0;
		int err = usb_msc_bot_xfer_locked(disk, lun, cdb, cdb_len, data_buf, data_len,
		    dir_in, &csw_status, &actual, &residue, timeout);
		if (err != 0) {
			return err;
		}
		if (csw_status_out != NULL) {
			*csw_status_out = csw_status;
		}
		if (csw_status == USB_MSC_CSW_OK) {
			if ((actual != data_len || residue != 0) &&
			    cdb[0] != SCSI_OP_INQUIRY && cdb[0] != SCSI_OP_REQUEST_SENSE) {
				disk->bot_reset_needed = true;
				continue;
			}
			return 0;
		}
		if (csw_status != USB_MSC_CSW_FAILED || cdb[0] == SCSI_OP_REQUEST_SENSE) {
			return EIO;
		}

		uint8_t scdb[16];
		uint8_t scdb_len = scsi_cdb_request_sense(scdb, 18u);
		uint8_t sbuf[18] = {0};
		uint8_t scsw = 0xffu;
		uint32_t sactual = 0;
		int sense_err = usb_msc_bot_xfer_locked(disk, lun, scdb, scdb_len, sbuf, sizeof(sbuf),
		    true, &scsw, &sactual, NULL, timeout);
		if (sense_err != 0 || scsw != USB_MSC_CSW_OK) {
			return sense_err != 0 ? sense_err : EIO;
		}
		struct usb_msc_sense_info si;
		if (!scsi_parse_sense(sbuf, sactual, &si)) {
			return EIO;
		}
		disk->last_sense = si;
		disk->last_sense_valid = true;

		enum usb_msc_sense_action act = scsi_classify_sense(&si);
		if (act == USB_MSC_SENSE_OK) {
			if (si.sense_key == SCSI_SK_RECOVERED_ERR &&
			    (data_len == 0 || (actual == data_len && residue == 0))) {
				return 0;
			}
			continue;
		}
		if (act == USB_MSC_SENSE_RETRY_IMMEDIATE) {
			continue;
		}
		if (act == USB_MSC_SENSE_RETRY_DELAY) {
			if (cdb[0] == SCSI_OP_TEST_UNIT_READY) {
				return EIO;
			}
			delay_for_interval(100u, NSEC_PER_MSEC);
			continue;
		}
		return EIO;
	}
	return EIO;
}

static int
usb_msc_scsi_cmd_locked(struct usb_msc_disk *disk, uint8_t lun, const uint8_t *cdb, uint8_t cdb_len,
    void *data_buf, uint32_t data_len, bool dir_in, uint8_t *csw_status_out)
{
	return usb_msc_scsi_cmd_until_locked(disk, lun, cdb, cdb_len, data_buf, data_len, dir_in,
	    csw_status_out, usb_msc_timeout_start(now_us(), cdb[0]));
}

static bool
usb_msc_slice_bounds(uint32_t minor_num, struct usb_msc_disk **disk_out,
    uint32_t *slice_out, uint64_t *start_lba_out, uint64_t *num_blocks_out)
{
	uint32_t didx = (minor_num & 0xffu) / USB_MSC_MINORS_PER_DISK;
	uint32_t slice = (minor_num & 0xffu) % USB_MSC_MINORS_PER_DISK;
	if (didx >= USB_MSC_MAX_DISKS) {
		return false;
	}
	struct usb_msc_disk *disk = &usb_disks[didx];
	if (!disk->online || disk->generation != (minor_num >> 8)) {
		return false;
	}
	if (slice == 0) {
		*start_lba_out = 0;
		*num_blocks_out = disk->num_blocks;
	} else if (slice <= disk->part_count) {
		*start_lba_out = disk->parts[slice - 1u].start_lba;
		*num_blocks_out = disk->parts[slice - 1u].num_blocks;
	} else {
		return false;
	}
	*disk_out = disk;
	*slice_out = slice;
	return true;
}

static int
usb_msc_rw_blocks_locked(struct usb_msc_disk *disk, bool is_write, uint64_t lba,
    uint8_t *buf, uint64_t byte_len)
{
	uint32_t bsize = disk->block_size;
	if (!disk->online || bsize == 0 || (byte_len % bsize) != 0) {
		return EINVAL;
	}
	uint64_t total_blocks = byte_len / bsize;
	if (lba > disk->num_blocks || total_blocks > disk->num_blocks - lba) {
		return EINVAL;
	}
	uint32_t max_blocks_per_io = USB_MSC_IO_BUF_SIZE / bsize;
	if (max_blocks_per_io == 0) {
		return EINVAL;
	}
	if (max_blocks_per_io > 0xffffu) {
		max_blocks_per_io = 0xffffu;
	}

	uint64_t done = 0;
	while (done < total_blocks) {
		uint32_t chunk = (uint32_t)((total_blocks - done) > max_blocks_per_io ?
		    max_blocks_per_io : (total_blocks - done));
		uint64_t cur_lba = lba + done;
		uint8_t cdb[16];
		uint8_t cdb_len;
		if (disk->use_rw16 || cur_lba > 0xffffffffull) {
			cdb_len = scsi_cdb_rw16(cdb, is_write, cur_lba, chunk);
		} else {
			cdb_len = scsi_cdb_rw10(cdb, is_write, (uint32_t)cur_lba, (uint16_t)chunk);
		}
		int err = usb_msc_scsi_cmd_locked(disk, 0u, cdb, cdb_len,
		    buf + done * bsize, chunk * bsize, !is_write, NULL);
		if (err != 0) {
			return err;
		}
		done += chunk;
	}
	return 0;
}

static int
usb_msc_open(dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	struct usb_msc_disk *disk;
	uint32_t slice;
	uint64_t start_lba, num_blocks;
	lck_mtx_lock(&usb_xhci_lock);
	bool ok = usb_msc_slice_bounds((uint32_t)minor(dev), &disk, &slice, &start_lba, &num_blocks);
	lck_mtx_unlock(&usb_xhci_lock);
	return ok ? 0 : ENXIO;
}

static int
usb_msc_close(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static void
usb_msc_strategy(buf_t bp)
{
	uint32_t m = (uint32_t)minor(buf_device(bp));
	uint64_t len = buf_count(bp);
	bool writing = !(buf_flags(bp) & B_READ);
	int error = 0;
	int mapped = 0;
	caddr_t addr = NULL;

	buf_setresid(bp, buf_count(bp));
	if (buf_blkno(bp) < 0) {
		error = EINVAL;
		goto done;
	}

	struct usb_msc_disk *disk = NULL;
	uint32_t slice = 0;
	uint64_t start_lba = 0, num_blocks = 0;
	uint32_t lbsize = 0, pbsize = 0;

	lck_mtx_lock(&usb_xhci_lock);
	if (!usb_msc_slice_bounds(m, &disk, &slice, &start_lba, &num_blocks)) {
		lck_mtx_unlock(&usb_xhci_lock);
		error = ENXIO;
		goto done;
	}
	lbsize = disk->logical_bsize[slice];
	pbsize = disk->block_size;
	lck_mtx_unlock(&usb_xhci_lock);

	if (lbsize == 0 || pbsize == 0 || (uint64_t)buf_blkno(bp) > UINT64_MAX / lbsize) {
		error = EINVAL;
		goto done;
	}
	uint64_t offset = (uint64_t)buf_blkno(bp) * lbsize;
	uint64_t part_bytes = num_blocks * pbsize;
	if (offset > part_bytes || (writing && len > part_bytes - offset)) {
		error = EINVAL;
		goto done;
	}
	if (len > part_bytes - offset) {
		len = part_bytes - offset;
	}
	if (len == 0) {
		goto done;
	}
	if ((offset % pbsize) != 0 || (len % pbsize) != 0) {
		error = EINVAL;
		goto done;
	}

	error = buf_map(bp, &addr);
	if (error != 0) {
		goto done;
	}
	mapped = 1;
	lck_mtx_lock(&usb_xhci_lock);
	if (!disk->online || disk->generation != (m >> 8)) {
		error = ENXIO;
	} else {
		error = usb_msc_rw_blocks_locked(disk, writing, start_lba + (offset / pbsize),
		    (uint8_t *)addr, len);
	}
	lck_mtx_unlock(&usb_xhci_lock);
	if (error == 0) {
		buf_setresid(bp, (uint32_t)(buf_count(bp) - len));
	}
done:
	if (mapped) {
		(void)buf_unmap(bp);
	}
	if (error != 0) {
		buf_seterror(bp, error);
	}
	buf_biodone(bp);
}

static int
usb_msc_ioctl(dev_t dev, u_long cmd, caddr_t data, __unused int fflag, __unused proc_t p)
{
	uint32_t m = (uint32_t)minor(dev);
	struct usb_msc_disk *disk = NULL;
	uint32_t slice = 0;
	uint64_t start_lba = 0, num_blocks = 0;
	int error = 0;

	lck_mtx_lock(&usb_xhci_lock);
	if (!usb_msc_slice_bounds(m, &disk, &slice, &start_lba, &num_blocks)) {
		lck_mtx_unlock(&usb_xhci_lock);
		return ENXIO;
	}
	uint32_t pbsize = disk->block_size;
	uint32_t lbsize = disk->logical_bsize[slice];
	uint64_t part_bytes = num_blocks * pbsize;

	switch (cmd) {
	case DKIOCGETBLOCKSIZE:
		*(uint32_t *)data = lbsize;
		break;
	case DKIOCSETBLOCKSIZE: {
		uint32_t req_bs = *(uint32_t *)data;
		if (req_bs < pbsize || req_bs > 65536u || (req_bs & (req_bs - 1u)) != 0) {
			error = EINVAL;
		} else {
			disk->logical_bsize[slice] = req_bs;
		}
		break;
	}
	case DKIOCGETPHYSICALBLOCKSIZE:
		*(uint32_t *)data = pbsize;
		break;
	case DKIOCGETBLOCKCOUNT:
		*(uint64_t *)data = part_bytes / lbsize;
		break;
	case DKIOCISWRITABLE:
		*(uint32_t *)data = 1u;
		break;
	case DKIOCSYNCHRONIZECACHE:
	case DKIOCSYNCHRONIZE: {
		uint8_t cdb[16];
		uint8_t cdb_len = scsi_cdb_sync_cache10(cdb);
		error = usb_msc_scsi_cmd_locked(disk, 0u, cdb, cdb_len, NULL, 0u, false, NULL);
		break;
	}
	case DKIOCGETMAXBLOCKCOUNTREAD:
	case DKIOCGETMAXBLOCKCOUNTWRITE:
		*(uint64_t *)data = USB_MSC_IO_BUF_SIZE / lbsize;
		break;
	case DKIOCGETMAXBYTECOUNTWRITE:
		*(uint64_t *)data = USB_MSC_IO_BUF_SIZE;
		break;
	default:
		error = ENOTTY;
		break;
	}
	lck_mtx_unlock(&usb_xhci_lock);
	return error;
}

static int
usb_msc_psize(dev_t dev)
{
	struct usb_msc_disk *disk;
	uint32_t slice;
	uint64_t start_lba, num_blocks;
	int sz = -1;
	lck_mtx_lock(&usb_xhci_lock);
	if (usb_msc_slice_bounds((uint32_t)minor(dev), &disk, &slice, &start_lba, &num_blocks)) {
		sz = (int)disk->logical_bsize[slice];
	}
	lck_mtx_unlock(&usb_xhci_lock);
	return sz;
}

static int
usb_msc_cread(dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint32_t m = (uint32_t)minor(dev);
	struct usb_msc_disk *disk = NULL;
	uint32_t slice = 0;
	uint64_t start_lba = 0, num_blocks = 0;
	uint32_t pbsize = 0;
	if (uio_offset(uio) < 0) {
		return EINVAL;
	}
	lck_mtx_lock(&usb_xhci_lock);
	if (!usb_msc_slice_bounds(m, &disk, &slice, &start_lba, &num_blocks)) {
		lck_mtx_unlock(&usb_xhci_lock);
		return ENXIO;
	}
	pbsize = disk->block_size;
	uint64_t part_bytes = num_blocks * pbsize;
	lck_mtx_unlock(&usb_xhci_lock);

	uint8_t *bounce = kalloc_data(USB_MSC_IO_BUF_SIZE, Z_WAITOK);
	if (bounce == NULL) {
		return ENOMEM;
	}

	int error = 0;
	while (error == 0 && uio_resid(uio) > 0 && (uint64_t)uio_offset(uio) < part_bytes) {
		uint64_t at = (uint64_t)uio_offset(uio);
		uint64_t want = (uint64_t)uio_resid(uio);
		if (want > part_bytes - at) {
			want = part_bytes - at;
		}
		uint64_t aligned_off = (at / pbsize) * pbsize;
		uint32_t lead = (uint32_t)(at - aligned_off);
		uint64_t read_bytes = lead + want;
		read_bytes = ((read_bytes + pbsize - 1u) / pbsize) * pbsize;
		if (read_bytes > USB_MSC_IO_BUF_SIZE) {
			read_bytes = (USB_MSC_IO_BUF_SIZE / pbsize) * pbsize;
		}
		uint64_t copy_bytes = read_bytes - lead;
		if (copy_bytes > want) {
			copy_bytes = want;
		}

		lck_mtx_lock(&usb_xhci_lock);
		if (!disk->online || disk->generation != (m >> 8)) {
			error = ENXIO;
		} else {
			error = usb_msc_rw_blocks_locked(disk, false,
			    start_lba + (aligned_off / pbsize), bounce, read_bytes);
		}
		lck_mtx_unlock(&usb_xhci_lock);
		if (error == 0) {
			error = uiomove((caddr_t)(bounce + lead), (int)copy_bytes, uio);
		}
	}
	kfree_data(bounce, USB_MSC_IO_BUF_SIZE);
	return error;
}

static int
usb_msc_cwrite(dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint32_t m = (uint32_t)minor(dev);
	struct usb_msc_disk *disk = NULL;
	uint32_t slice = 0;
	uint64_t start_lba = 0, num_blocks = 0;
	uint32_t pbsize = 0;

	if (uio_offset(uio) < 0 || uio_resid(uio) < 0) {
		return EINVAL;
	}
	lck_mtx_lock(&usb_xhci_lock);
	if (!usb_msc_slice_bounds(m, &disk, &slice, &start_lba, &num_blocks)) {
		lck_mtx_unlock(&usb_xhci_lock);
		return ENXIO;
	}
	pbsize = disk->block_size;
	uint64_t part_bytes = num_blocks * pbsize;
	lck_mtx_unlock(&usb_xhci_lock);

	if ((uint64_t)uio_offset(uio) % pbsize != 0 || (uint64_t)uio_resid(uio) % pbsize != 0 ||
	    (uint64_t)uio_offset(uio) > part_bytes ||
	    (uint64_t)uio_resid(uio) > part_bytes - (uint64_t)uio_offset(uio)) {
		return EINVAL;
	}

	uint8_t *bounce = kalloc_data(USB_MSC_IO_BUF_SIZE, Z_WAITOK);
	if (bounce == NULL) {
		return ENOMEM;
	}
	uint32_t max_chunk = (USB_MSC_IO_BUF_SIZE / pbsize) * pbsize;
	int error = 0;
	while (error == 0 && uio_resid(uio) > 0) {
		off_t at = uio_offset(uio);
		user_ssize_t before = uio_resid(uio);
		uint32_t n = before > (user_ssize_t)max_chunk ? max_chunk : (uint32_t)before;
		error = uiomove((caddr_t)bounce, (int)n, uio);
		if (error == 0) {
			lck_mtx_lock(&usb_xhci_lock);
			if (!disk->online || disk->generation != (m >> 8)) {
				error = ENXIO;
			} else {
				error = usb_msc_rw_blocks_locked(disk, true,
				    start_lba + ((uint64_t)at / pbsize), bounce, n);
			}
			lck_mtx_unlock(&usb_xhci_lock);
			if (error != 0) {
				uio_setoffset(uio, at);
				uio_setresid(uio, before);
			}
		}
	}
	kfree_data(bounce, USB_MSC_IO_BUF_SIZE);
	return error;
}

static const struct bdevsw usb_msc_bdevsw = {
	.d_open     = usb_msc_open,
	.d_close    = usb_msc_close,
	.d_strategy = usb_msc_strategy,
	.d_ioctl    = usb_msc_ioctl,
	.d_dump     = eno_dump,
	.d_psize    = usb_msc_psize,
	.d_type     = D_DISK,
};

static const struct cdevsw usb_msc_cdevsw = {
	.d_open       = usb_msc_open,
	.d_close      = usb_msc_close,
	.d_read       = usb_msc_cread,
	.d_write      = usb_msc_cwrite,
	.d_ioctl      = usb_msc_ioctl,
	.d_stop       = eno_stop,
	.d_reset      = eno_reset,
	.d_ttys       = NULL,
	.d_select     = eno_select,
	.d_mmap       = eno_mmap,
	.d_strategy   = eno_strat,
	.d_reserved_1 = eno_getc,
	.d_reserved_2 = eno_putc,
	.d_type       = D_DISK,
};

static void
usb_msc_detach_locked(int disk_idx)
{
	if (disk_idx < 0 || (unsigned)disk_idx >= USB_MSC_MAX_DISKS) {
		return;
	}
	struct usb_msc_disk *disk = &usb_disks[disk_idx];
	if (!disk->online) {
		return;
	}
	disk->online = false;
	if (disk->bdev_nodes[0] == NULL) return;
	/* Remove devfs nodes outside usb_xhci_lock? Safe to snapshot pointers and clear here. */
	void *bn[USB_MSC_MINORS_PER_DISK];
	void *cn[USB_MSC_MINORS_PER_DISK];
	memcpy(bn, disk->bdev_nodes, sizeof(bn));
	memcpy(cn, disk->cdev_nodes, sizeof(cn));
	memset(disk->bdev_nodes, 0, sizeof(disk->bdev_nodes));
	memset(disk->cdev_nodes, 0, sizeof(disk->cdev_nodes));
	hakios_say("usbhost: detached /dev/usb%d (%s %s) gen=%u session=%u failed=%u\n",
	    disk_idx, disk->vendor, disk->product, disk->generation,
	    (unsigned)usb_session_wanted, (unsigned)usb_xhci_failed);
	lck_mtx_unlock(&usb_xhci_lock);
	for (unsigned s = 0; s < USB_MSC_MINORS_PER_DISK; s++) {
		if (bn[s] != NULL) devfs_remove(bn[s]);
		if (cn[s] != NULL) devfs_remove(cn[s]);
	}
	lck_mtx_lock(&usb_xhci_lock);
}

static int
usb_msc_probe_locked(struct usb_slot_dev *dev, int disk_idx)
{
	struct usb_msc_disk *disk = &usb_disks[disk_idx];
	uint32_t generation = disk->generation;
	disk->part_count = 0;
	disk->use_rw16 = false;

	uint8_t cdb[16];
	uint8_t inq_buf[36] = {0};
	uint8_t cdb_len = scsi_cdb_inquiry(cdb, sizeof(inq_buf));
	if (usb_msc_scsi_cmd_locked(disk, 0u, cdb, cdb_len, inq_buf, sizeof(inq_buf), true, NULL) != 0) {
		hakios_say("usbhost: MSC INQUIRY failed (slot=%u cc=%u csw=%u)\n",
		    dev->slot_id, disk->last_cc, disk->last_csw_status);
		return USB_MSC_ATTACH_FAILED;
	}
	struct usb_msc_inquiry_info info;
	if (scsi_parse_inquiry(inq_buf, sizeof(inq_buf), &info)) {
		memcpy(disk->vendor, info.vendor, sizeof(disk->vendor));
		memcpy(disk->product, info.product, sizeof(disk->product));
	}

	bool unit_ready = false;
	bool no_media = false;
	unsigned no_media_tries = 0;
	struct usb_msc_timeout ready_timeout = usb_msc_timeout_start(now_us(), SCSI_OP_TEST_UNIT_READY);
	while (usb_msc_path_ready_locked(dev) && now_us() < ready_timeout.deadline) {
		cdb_len = scsi_cdb_test_unit_ready(cdb);
		if (usb_msc_scsi_cmd_until_locked(disk, 0u, cdb, cdb_len, NULL, 0u, false, NULL,
		    ready_timeout) == 0) {
			unit_ready = true;
			break;
		}
		enum usb_msc_sense_action sense = scsi_classify_sense(
		    disk->last_sense_valid ? &disk->last_sense : NULL);
		if (sense == USB_MSC_SENSE_NO_MEDIA) {
			if (++no_media_tries >= 2u) {
				no_media = true;
				break;
			}
		}
		if (sense == USB_MSC_SENSE_FATAL && !disk->bot_reset_needed) break;
		delay_for_interval(100u, NSEC_PER_MSEC);
	}
	if (!unit_ready) {
		hakios_say("usbhost: MSC unit not ready (%s %s sense=%02x/%02x/%02x)\n",
		    disk->vendor, disk->product,
		    disk->last_sense_valid ? disk->last_sense.sense_key : 0xffu,
		    disk->last_sense_valid ? disk->last_sense.asc : 0xffu,
		    disk->last_sense_valid ? disk->last_sense.ascq : 0xffu);
		return no_media ? USB_MSC_ATTACH_NO_MEDIA : USB_MSC_ATTACH_FAILED;
	}

	/* READ CAPACITY(10), upgrading to READ CAPACITY(16) if > 2 TiB. */
	uint8_t cap10[8] = {0};
	cdb_len = scsi_cdb_read_capacity10(cdb);
	if (usb_msc_scsi_cmd_locked(disk, 0u, cdb, cdb_len, cap10, sizeof(cap10), true, NULL) != 0) {
		hakios_say("usbhost: MSC READ CAPACITY(10) failed\n");
		return -1;
	}
	bool needs_cap16 = false;
	if (!scsi_parse_read_capacity10(cap10, &disk->num_blocks, &disk->block_size, &needs_cap16)) {
		hakios_say("usbhost: MSC invalid READ CAPACITY(10) geometry\n");
		return -1;
	}
	if (needs_cap16) {
		uint8_t cap16[32] = {0};
		cdb_len = scsi_cdb_read_capacity16(cdb, sizeof(cap16));
		if (usb_msc_scsi_cmd_locked(disk, 0u, cdb, cdb_len, cap16, sizeof(cap16), true, NULL) != 0 ||
		    !scsi_parse_read_capacity16(cap16, &disk->num_blocks, &disk->block_size)) {
			hakios_say("usbhost: MSC READ CAPACITY(16) failed\n");
			return -1;
		}
		disk->use_rw16 = true;
	}
	if (!disk->block_size || disk->num_blocks > UINT64_MAX / disk->block_size) {
		return -1;
	}
	for (unsigned s = 0; s < USB_MSC_MINORS_PER_DISK; s++) {
		disk->logical_bsize[s] = disk->block_size;
	}

	/* Read LBA 0 (and GPT if protective MBR) to expose partition slices /dev/usbNsP. */
	if (disk->block_size <= 4096u && disk->num_blocks >= 2u) {
		static uint8_t sec0[4096];
		if (usb_msc_rw_blocks_locked(disk, false, 0u, sec0, disk->block_size) == 0) {
			bool is_gpt = false;
			disk->part_count = usb_msc_parse_mbr(sec0, disk->num_blocks,
			    disk->parts, USB_MSC_MAX_PARTS, &is_gpt);
			if (is_gpt && disk->num_blocks >= 34u) {
				static uint8_t gpt_hdr[4096];
				if (usb_msc_rw_blocks_locked(disk, false, 1u, gpt_hdr, disk->block_size) == 0) {
					uint64_t elba = 0;
					uint32_t ecount = 0, esize = 0;
					if (usb_msc_parse_gpt_header(gpt_hdr, disk->block_size,
					    disk->num_blocks, &elba, &ecount, &esize)) {
						uint32_t read_bytes = ecount * esize;
						if (read_bytes > 16384u) {
							read_bytes = 16384u;
						}
						read_bytes = ((read_bytes + disk->block_size - 1u) /
						    disk->block_size) * disk->block_size;
						uint8_t *ebuf = kalloc_data(read_bytes, Z_WAITOK);
						if (ebuf != NULL) {
							if (usb_msc_rw_blocks_locked(disk, false, elba,
							    ebuf, read_bytes) == 0) {
								disk->part_count = usb_msc_parse_gpt_entries(
								    ebuf, read_bytes, ecount, esize,
								    disk->num_blocks, disk->parts,
								    USB_MSC_MAX_PARTS);
							}
							kfree_data(ebuf, read_bytes);
						}
					}
				}
			}
		}
	}

	if (disk->bot_reset_needed) return USB_MSC_ATTACH_FAILED;

	for (size_t i = 0; i < disk->part_count; i++) {
		const struct usb_msc_partition *a = &disk->parts[i];
		for (size_t j = 0; j < i; j++) {
			const struct usb_msc_partition *b = &disk->parts[j];
			if (a->start_lba < b->start_lba + b->num_blocks &&
			    b->start_lba < a->start_lba + a->num_blocks) {
				return -1;
			}
		}
	}

	/* Create /dev/usbN, /dev/rusbN and partition slices /dev/usbNsP, /dev/rusbNsP outside usb_xhci_lock. */
	uint64_t total_mb = (disk->num_blocks * disk->block_size) >> 20;
	size_t pcnt = disk->part_count;
	void *bn[USB_MSC_MINORS_PER_DISK] = {0};
	void *cn[USB_MSC_MINORS_PER_DISK] = {0};
	lck_mtx_unlock(&usb_xhci_lock);
	for (unsigned i = 0; i <= pcnt; i++) {
		unsigned s = usb_msc_publish_slice(i, (unsigned)pcnt);
		uint32_t m = (generation << 8) | ((uint32_t)disk_idx * USB_MSC_MINORS_PER_DISK + s);
		char bname[24], cname[24];
		if (s == 0) {
			snprintf(bname, sizeof(bname), "usb%d", disk_idx);
			snprintf(cname, sizeof(cname), "rusb%d", disk_idx);
		} else {
			snprintf(bname, sizeof(bname), "usb%ds%u", disk_idx, s);
			snprintf(cname, sizeof(cname), "rusb%ds%u", disk_idx, s);
		}
		cn[s] = devfs_make_node(makedev(usb_msc_cmajor, m),
		    DEVFS_CHAR, UID_ROOT, GID_OPERATOR, 0660, "%s", cname);
		if (cn[s] != NULL) bn[s] = devfs_make_node(makedev(usb_msc_bmajor, m),
		    DEVFS_BLOCK, UID_ROOT, GID_OPERATOR, 0660, "%s", bname);
		if (bn[s] == NULL) break;
	}
	lck_mtx_lock(&usb_xhci_lock);
	if (!disk->online || disk->generation != generation || !bn[0] || !usb_session_wanted) {
		if (disk->generation == generation) disk->online = false;
		lck_mtx_unlock(&usb_xhci_lock);
		for (unsigned s = 0; s <= pcnt; s++) {
			if (bn[s] != NULL) devfs_remove(bn[s]);
			if (cn[s] != NULL) devfs_remove(cn[s]);
		}
		lck_mtx_lock(&usb_xhci_lock);
		return -1;
	}
	memcpy(disk->bdev_nodes, bn, sizeof(bn));
	memcpy(disk->cdev_nodes, cn, sizeof(cn));
	hakios_say("usbhost: attached /dev/usb%d (%s %s, %llu MiB, %llu x %uB, %u slice(s))\n",
	    disk_idx, disk->vendor[0] ? disk->vendor : "USB",
	    disk->product[0] ? disk->product : "Disk",
	    (unsigned long long)total_mb, (unsigned long long)disk->num_blocks,
	    disk->block_size, (unsigned)disk->part_count);
	return disk_idx;
}

static int
usb_msc_attach_locked(struct usb_slot_dev *dev, const struct usb_msc_endpoint *ep)
{
	if (usb_msc_bmajor < 0 || usb_msc_cmajor < 0) {
		return -1;
	}
	int disk_idx = -1;
	for (unsigned i = 0; i < USB_MSC_MAX_DISKS; i++) {
		if (!usb_disks[i].online && usb_disks[i].generation < 0xffffu) {
			disk_idx = (int)i;
			break;
		}
	}
	if (disk_idx < 0) {
		hakios_say("usbhost: no free MSC disk slots\n");
		return -1;
	}

	struct usb_msc_disk *disk = &usb_disks[disk_idx];
	uint32_t generation = disk->generation + 1u;
	memset(disk, 0, sizeof(*disk));
	disk->generation = generation;
	disk->online = true;
	disk->slot_id = dev->slot_id;
	disk->iface_num = ep->interface_num;
	disk->bulk_in_ep = ep->bulk_in_ep;
	disk->bulk_in_dci = xhci_ep_dci(ep->bulk_in_ep);
	disk->bulk_in_mps = ep->bulk_in_mps;
	disk->bulk_out_ep = ep->bulk_out_ep;
	disk->bulk_out_dci = xhci_ep_dci(ep->bulk_out_ep);
	disk->bulk_out_mps = ep->bulk_out_mps;

	if (!usb_msc_configure_bulk_locked(dev, disk, false)) {
		hakios_say("usbhost: MSC CONFIGURE_ENDPOINT failed (slot=%u)\n", dev->slot_id);
		disk->online = false;
		return -1;
	}

	dev->msc_max_dci = usb_slot_max_dci_locked(dev, disk, true);
	uint8_t max_lun = 0;
	(void)usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring,
	    xhci_trb_msc_get_max_lun(ep->interface_num), &max_lun, 1u, true, NULL);
	delay_for_interval(50u, NSEC_PER_MSEC);

	dev->msc_disk_idx = disk_idx;
	int result = usb_msc_probe_locked(dev, disk_idx);
	if (result >= 0) {
		dev->has_msc = true;
	} else if (result == USB_MSC_ATTACH_FAILED &&
	    (disk->bot_reset_needed || disk->last_cc == 0xffu) && usb_msc_path_ready_locked(dev)) {
		dev->msc_retry_us = now_us() + 250000ULL;
		return USB_MSC_ATTACH_RETRY;
	} else {
		disk->online = false;
		dev->msc_disk_idx = -1;
	}
	return result;
}

static void
usb_msc_retry_probe_locked(void)
{
	for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
		struct usb_slot_dev *dev = &usb_devs[i];
		if (!dev->active || dev->msc_retry_us == 0 || now_us() < dev->msc_retry_us) continue;
		dev->msc_retry_us = 0;
		int disk_idx = dev->msc_disk_idx;
		if (usb_msc_path_ready_locked(dev) && usb_msc_probe_locked(dev, disk_idx) >= 0) {
			dev->has_msc = true;
			usb_refresh_sysctl_counts_locked();
		} else {
			usb_disks[disk_idx].online = false;
			dev->msc_disk_idx = -1;
		}
		break;
	}
}

/* ---- HID Keyboard & Mouse Input Callbacks ----------------------------------------------------- */

static void
usb_post_key_cb(void *ctx __unused, uint16_t usage_page, uint16_t usage, bool down)
{
	if (down && usage_page == USB_HID_PAGE_KEYBOARD && usage == USB_HID_KEY_CAPS_LOCK) {
		(void)hakios_kbd_leds_toggle_caps();
	}
	hakios_touch_post(down ? HAKIOS_KEY_DOWN : HAKIOS_KEY_UP,
	    (uint32_t)usage_page, (uint32_t)usage, 0u);
}

static uint32_t
usb_mouse_encode_delta(int32_t delta)
{
	int32_t biased = delta + (int32_t)HAKIOS_MOUSE_DELTA_BIAS;
	if (biased < 0) biased = 0;
	if (biased > 65535) biased = 65535;
	return (uint32_t)biased;
}

/* ---- USB Audio Class (UAC1/UAC2) Isochronous OUT Sink ----------------------------------------- */

static uint32_t
usb_uac_audio_sink(const int16_t *frames, uint32_t count)
{
	uint32_t head = __atomic_load_n(&usb_uac_pcm_head, __ATOMIC_RELAXED);
	uint32_t tail = __atomic_load_n(&usb_uac_pcm_tail, __ATOMIC_ACQUIRE);
	uint32_t room = USB_UAC_PCM_FRAMES - (head - tail);
	uint32_t taken = count < room ? count : room;

	for (uint32_t i = 0; i < taken; i++) {
		uint32_t pos = (head + i) % USB_UAC_PCM_FRAMES;
		usb_uac_pcm_ring[2u * pos] = frames[2u * i];
		usb_uac_pcm_ring[2u * pos + 1u] = frames[2u * i + 1u];
	}
	__atomic_store_n(&usb_uac_pcm_head, head + taken, __ATOMIC_RELEASE);
	return taken;
}

static uint32_t
usb_uac_audio_source(int16_t *frames, uint32_t max_frames)
{
	uint32_t head = __atomic_load_n(&usb_uac_in_pcm_head, __ATOMIC_ACQUIRE);
	uint32_t tail = __atomic_load_n(&usb_uac_in_pcm_tail, __ATOMIC_RELAXED);
	uint32_t avail = head - tail;
	uint32_t taken = max_frames < avail ? max_frames : avail;

	for (uint32_t i = 0; i < taken; i++) {
		frames[i] = usb_uac_in_pcm_ring[(tail + i) % USB_UAC_PCM_FRAMES];
	}
	if (taken > 0u) {
		__atomic_store_n(&usb_uac_in_pcm_tail, tail + taken, __ATOMIC_RELEASE);
	}
	return taken;
}

static bool
usb_uac_is_cmedia_headset(const struct usb_slot_dev *dev, const struct usb_uac_stream *stream)
{
	return dev->vid == 0x0d8cu && dev->pid == 0x0343u && stream->uac_ver == 1u;
}

static void
usb_uac_apply_fu_mute_locked(struct usb_slot_dev *dev, const struct usb_uac_stream *stream, bool muted)
{
	if (dev == NULL || stream == NULL || stream->fu_id == 0u) {
		return;
	}
	struct usb_uac_setup_req req;
	uint8_t mask = stream->fu_has_mute ? stream->fu_mute_ch_mask : 1u;
	for (uint8_t ch = 0u; ch <= stream->channels; ch++) {
		if ((mask & (1u << ch)) == 0u) {
			continue;
		}
		if (usb_uac_build_set_mute_ch(stream, ch, muted, &req)) {
			struct xhci_trb setup = xhci_trb_setup_stage(req.bm_request_type,
			    req.b_request, req.w_value, req.w_index, req.w_length,
			    XHCI_TRB_TRT_OUT_DATA);
			bool ok = usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, setup,
			    req.data, req.w_length, false, NULL);
			if (!ok || usb_uac_is_cmedia_headset(dev, stream)) {
				hakios_say("usbhost: UAC mute slot=%u fu=%u ch=%u value=%u %s\n",
				    dev->slot_id, stream->fu_id, ch, (unsigned)muted,
				    ok ? "ok" : "failed");
			}
			if (!ok && ch == 0u) {
				mask |= 0x06u;
			}
		}
	}
}

static bool
usb_uac_get_control_locked(struct usb_slot_dev *dev, const struct usb_uac_setup_req *req,
    uint8_t request, uint8_t *data)
{
	struct xhci_trb get = xhci_trb_setup_stage(req->bm_request_type | 0x80u, request,
	    req->w_value, req->w_index, req->w_length, XHCI_TRB_TRT_IN_DATA);
	size_t actual = 0u;
	return usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, get,
	    data, req->w_length, true, &actual) && actual == req->w_length;
}

static void
usb_uac_set_rate_locked(struct usb_slot_dev *dev, const struct usb_uac_stream *stream)
{
	if (stream->uac_ver != 2u && !stream->ep_sample_rate_ctrl) {
		return;
	}
	struct usb_uac_setup_req req;
	if (usb_uac_build_set_rate(stream, stream->rate, &req)) {
		struct xhci_trb setup = xhci_trb_setup_stage(req.bm_request_type,
		    req.b_request, req.w_value, req.w_index, req.w_length, XHCI_TRB_TRT_OUT_DATA);
		bool ok = usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, setup,
		    req.data, req.w_length, false, NULL);
		if (!ok || usb_uac_is_cmedia_headset(dev, stream)) {
			hakios_say("usbhost: UAC%u set rate %u Hz slot=%u ep=0x%02x type=0x%02x request=0x%02x value=0x%04x index=0x%04x %s\n",
			    stream->uac_ver, stream->rate, dev->slot_id, stream->ep_addr,
			    req.bm_request_type, req.b_request, req.w_value, req.w_index,
			    ok ? "ok" : "failed");
		}
		if (usb_uac_is_cmedia_headset(dev, stream)) {
			uint8_t current[3];
			bool readback = usb_uac_get_control_locked(dev, &req, USB_UAC1_REQ_GET_CUR, current);
			hakios_say("usbhost: UAC rate slot=%u ep=0x%02x read=%u current=%u Hz\n",
			    dev->slot_id, stream->ep_addr, (unsigned)readback,
			    readback ? usb_uac_le24(current) : 0u);
		}
	}
}

static void
usb_uac_select_path_locked(struct usb_slot_dev *dev, const struct usb_uac_stream *stream)
{
	for (uint8_t i = 0; i < stream->selector_count; i++) {
		const struct usb_uac_selector *selector = &stream->selectors[i];
		struct usb_uac_setup_req req = usb_uac_build_set_selector(stream, selector);
		struct xhci_trb set = xhci_trb_setup_stage(req.bm_request_type,
		    req.b_request, req.w_value, req.w_index, req.w_length, XHCI_TRB_TRT_OUT_DATA);
		bool ok = usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, set,
		    req.data, req.w_length, false, NULL);
		uint8_t current = 0;
		bool readback = usb_uac_get_control_locked(dev, &req,
		    stream->uac_ver == 1u ? USB_UAC1_REQ_GET_CUR : USB_UAC2_REQ_CUR, &current);
		hakios_say("usbhost: UAC selector slot=%u id=%u pin=%u set=%u read=%u current=%u\n",
		    dev->slot_id, selector->id, selector->pin, (unsigned)ok, (unsigned)readback, current);
	}
}

static void
usb_uac_log_topology(struct usb_slot_dev *dev, const uint8_t *buf, size_t len,
    const struct usb_uac_device_streams *streams)
{
	bool in_ac = false;
	bool in_as = false;
	uint8_t iface = 0, alt = 0;
	for (size_t off = 0; off + 2u <= len;) {
		const uint8_t *d = buf + off;
		uint8_t n = d[0];
		if (n < 2u || off + n > len)
			break;
		if (d[1] == USB_UAC_DESC_INTERFACE && n >= 9u) {
			in_ac = d[5] == USB_UAC_CLASS_AUDIO && d[6] == USB_UAC_SUBCLASS_AUDIOCONTROL;
			in_as = d[5] == USB_UAC_CLASS_AUDIO && d[6] == USB_UAC_SUBCLASS_AUDIOSTREAMING;
			iface = d[2];
			alt = d[3];
			if (in_ac)
				hakios_say("usbhost: UAC AC slot=%u iface=%u proto=0x%02x\n",
				    dev->slot_id, d[2], d[7]);
		} else if ((in_ac && d[1] == USB_UAC_DESC_CS_INTERFACE && n >= 3u) ||
		    (in_as && (d[1] == USB_UAC_DESC_CS_INTERFACE ||
		    d[1] == USB_UAC_DESC_ENDPOINT || d[1] == USB_UAC_DESC_CS_ENDPOINT))) {
			const char *kind = "other";
			switch (in_ac ? d[2] : 0u) {
			case USB_UAC_AC_HEADER: kind = "header"; break;
			case USB_UAC_AC_INPUT_TERMINAL: kind = "IT"; break;
			case USB_UAC_AC_OUTPUT_TERMINAL: kind = "OT"; break;
			case USB_UAC_AC_FEATURE_UNIT: kind = "FU"; break;
			case USB_UAC_AC_MIXER_UNIT: kind = "mixer"; break;
			case USB_UAC_AC_SELECTOR_UNIT: kind = "selector"; break;
			}
			char raw[3u * 255u + 1u];
			for (size_t i = 0; i < n; i++)
				snprintf(raw + 3u * i, 4u, "%02x ", d[i]);
			if (in_ac) {
				hakios_say("usbhost: UAC AC slot=%u iface=%u %s %s\n",
				    dev->slot_id, iface, kind, raw);
			} else {
				hakios_say("usbhost: UAC AS slot=%u iface=%u alt=%u %s\n",
				    dev->slot_id, iface, alt, raw);
			}
		}
		off += n;
	}
	const struct usb_uac_stream *out = &streams->out;
	hakios_say("usbhost: UAC path slot=%u AC=%u IT=%u OT=%u FU=%u capture OT=%u FU=%u\n",
	    dev->slot_id, out->ac_iface, out->terminal_link, out->output_terminal, out->fu_id,
	    streams->in.terminal_link, streams->in.fu_id);
	for (uint8_t i = 0; i < out->path_fu_count; i++) {
		const struct usb_uac_path_fu *fu = &out->path_fu[i];
		hakios_say("usbhost: UAC playback FU slot=%u id=%u mute=0x%02x volume=0x%02x\n",
		    dev->slot_id, fu->id, fu->mute_mask, fu->vol_mask);
	}
}

static void
usb_uac_init_cmedia_controls_locked(struct usb_slot_dev *dev, const struct usb_uac_stream *stream)
{
	for (uint8_t ch = 0u; ch <= stream->channels; ch++) {
		struct usb_uac_setup_req req;
		uint8_t data[2];
		if ((stream->fu_vol_ch_mask & (1u << ch)) == 0u ||
		    !usb_uac_build_set_volume(stream, ch, 0, &req)) {
			continue;
		}
		bool got_max = usb_uac_get_control_locked(dev, &req, USB_UAC1_REQ_GET_MAX, data) &&
		    usb_uac_le16(data) != 0x8000u;
		if (got_max) {
			memcpy(req.data, data, sizeof(data));
		}
		struct xhci_trb set = xhci_trb_setup_stage(req.bm_request_type,
		    req.b_request, req.w_value, req.w_index, req.w_length, XHCI_TRB_TRT_OUT_DATA);
		bool ok = usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, set,
		    req.data, req.w_length, false, NULL);
		bool readback = usb_uac_get_control_locked(dev, &req, USB_UAC1_REQ_GET_CUR, data);
		hakios_say("usbhost: UAC volume slot=%u fu=%u ch=%u target=%d set=%u read=%u current=%d\n",
		    dev->slot_id, stream->fu_id, ch, (int16_t)usb_uac_le16(req.data),
		    (unsigned)ok, (unsigned)readback, readback ? (int16_t)usb_uac_le16(data) : 0);
	}
	for (uint8_t ch = 0u; ch <= stream->channels; ch++) {
		struct usb_uac_setup_req req;
		uint8_t current = 0u;
		if ((stream->fu_mute_ch_mask & (1u << ch)) == 0u ||
		    !usb_uac_build_set_mute_ch(stream, ch, false, &req)) {
			continue;
		}
		struct xhci_trb set = xhci_trb_setup_stage(req.bm_request_type,
		    req.b_request, req.w_value, req.w_index, req.w_length, XHCI_TRB_TRT_OUT_DATA);
		bool ok = usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, set,
		    req.data, req.w_length, false, NULL);
		bool readback = usb_uac_get_control_locked(dev, &req, USB_UAC1_REQ_GET_CUR, &current);
		hakios_say("usbhost: UAC mute slot=%u fu=%u ch=%u set=%u read=%u current=%u\n",
		    dev->slot_id, stream->fu_id, ch, (unsigned)ok, (unsigned)readback, current);
	}
}

static bool
usb_uac_apply_fu_volume_locked(struct usb_slot_dev *dev, const struct usb_uac_stream *stream,
    uint32_t below_eighth_db, bool muted)
{
	if (dev == NULL || stream == NULL || stream->fu_id == 0u || !stream->fu_has_volume) {
		return false;
	}
	int16_t vol_db = usb_uac_below_eighth_to_uac_db(below_eighth_db, muted);
	struct usb_uac_setup_req req;
	bool any = false;
	bool all_ok = true;

	if ((stream->fu_vol_ch_mask & 0x01u) != 0u) {
		if (usb_uac_build_set_volume(stream, 0u, vol_db, &req)) {
			struct xhci_trb setup = xhci_trb_setup_stage(req.bm_request_type,
			    req.b_request, req.w_value, req.w_index, req.w_length,
			    XHCI_TRB_TRT_OUT_DATA);
			if (usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, setup,
			    req.data, req.w_length, false, NULL)) {
				return true;
			}
		}
	}
	for (uint8_t c = 1u; c <= stream->channels && c <= 2u; c++) {
		if ((stream->fu_vol_ch_mask & (uint8_t)(1u << c)) == 0u) {
			continue;
		}
		if (usb_uac_build_set_volume(stream, c, vol_db, &req)) {
			struct xhci_trb setup = xhci_trb_setup_stage(req.bm_request_type,
			    req.b_request, req.w_value, req.w_index, req.w_length,
			    XHCI_TRB_TRT_OUT_DATA);
			any = true;
			if (!usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, setup,
			    req.data, req.w_length, false, NULL)) {
				all_ok = false;
			}
		}
	}
	return any && all_ok;
}

static void
usb_uac_fill_locked(uint16_t gain_q15)
{
	if (!usb_uac.active || !usb_xhci_running || usb_xhci_failed || usb_uac.frames_per_pkt == 0u) {
		return;
	}
	int16_t pcm_tmp[USB_UAC_MAX_PKT_FRAMES * HAKIOS_AUDIO_CHANNELS];
	bool queued = false;

	while (usb_uac.inflight < usb_uac.target_inflight) {
		uint32_t next_accum = usb_uac.fb_accum_q16;
		uint32_t want = usb_uac_next_packet_frames(usb_uac.fb_frames_q16,
		    &next_accum, usb_uac.max_frames_per_pkt);
		if (want == 0u) {
			want = usb_uac.frames_per_pkt;
		}
		uint32_t head = __atomic_load_n(&usb_uac_pcm_head, __ATOMIC_ACQUIRE);
		uint32_t tail = __atomic_load_n(&usb_uac_pcm_tail, __ATOMIC_RELAXED);
		uint32_t avail = head - tail;
		uint32_t take = 0u;

		if (!usb_uac.primed) {
			uint32_t prefill = USB_UAC_PREFILL_FRAMES;
			if (prefill < want) {
				prefill = want;
			}
			if (avail >= prefill) {
				usb_uac.primed = true;
				usb_uac.prime_wait_ticks = 0u;
			} else if (avail > 0u) {
				if (++usb_uac.prime_wait_ticks >= 5u) {
					usb_uac.primed = true;
					usb_uac.prime_wait_ticks = 0u;
				}
			} else {
				usb_uac.prime_wait_ticks = 0u;
			}
		}
		if (usb_uac.primed) {
			take = avail < want ? avail : want;
			if (take < want) {
				usb_uac.primed = false;
				usb_uac.prime_wait_ticks = 0u;
			}
		}

		if (usb_uac.stream.channels == 1u) {
			for (uint32_t i = 0; i < take; i++) {
				uint32_t pos = (tail + i) % USB_UAC_PCM_FRAMES;
				int32_t l = usb_uac_pcm_ring[2u * pos];
				int32_t r = usb_uac_pcm_ring[2u * pos + 1u];
				pcm_tmp[i] = (int16_t)((l + r) / 2);
			}
			if (take < want) {
				memset(pcm_tmp + take, 0, (size_t)(want - take) * sizeof(int16_t));
			}
		} else {
			for (uint32_t i = 0; i < take; i++) {
				uint32_t pos = (tail + i) % USB_UAC_PCM_FRAMES;
				pcm_tmp[2u * i] = usb_uac_pcm_ring[2u * pos];
				pcm_tmp[2u * i + 1u] = usb_uac_pcm_ring[2u * pos + 1u];
			}
			if (take < want) {
				memset(pcm_tmp + 2u * take, 0,
				    (size_t)(want - take) * HAKIOS_AUDIO_CHANNELS * sizeof(int16_t));
			}
		}

		uint32_t pslot = usb_uac.pkt_cursor;
		uint32_t pkt_off = USB_UAC_PKT_OFF(pslot);
		size_t pkt_bytes = usb_uac_convert_pcm(pcm_tmp, want, usb_uac.stream.channels,
		    usb_uac.stream.subslot_bytes, gain_q15,
		    (uint8_t *)(usb_dma_va + pkt_off), USB_UAC_PKT_STRIDE);
		if (pkt_bytes == 0u) {
			break;
		}
		usb_dma_sync(pkt_off, pkt_bytes);
		if (!xhci_ring_push(&usb_uac.ring,
		    xhci_trb_isoch(usb_dma_pa + pkt_off, (uint32_t)pkt_bytes, true))) {
			break;
		}
		if (take > 0u) {
			__atomic_store_n(&usb_uac_pcm_tail, tail + take, __ATOMIC_RELEASE);
		}
		usb_uac.pkt_nonzero[pslot] = false;
		if (take > 0u && gain_q15 != 0u) {
			const uint8_t *payload = (const uint8_t *)(usb_dma_va + pkt_off);
			for (size_t i = 0; i < pkt_bytes; i++) {
				if (payload[i] != 0u) {
					usb_uac.pkt_nonzero[pslot] = true;
					if (!usb_uac.payload_logged) {
						char hex[3u * HAKIOS_AUDIO_CHANNELS * 4u + 1u];
						unsigned frame_bytes = usb_uac.stream.channels * usb_uac.stream.subslot_bytes;
						size_t frame = i / frame_bytes;

						for (unsigned j = 0; j < frame_bytes; j++)
							snprintf(hex + 3u * j, 4u, "%02x ", payload[frame * frame_bytes + j]);
						usb_uac.payload_logged = true;
						hakios_say("usbhost: UAC nonzero OUT slot=%u ep=0x%02x frames=%u bytes=%zu gain=%u frame[%zu]=%s\n",
						    usb_uac.slot_id, usb_uac.stream.ep_addr, want, pkt_bytes, gain_q15, frame, hex);
					}
					break;
				}
			}
		}
		usb_uac.fb_accum_q16 = next_accum;
		usb_uac.pkt_frames[pslot] = (uint16_t)want;
		usb_uac.pkt_cursor = (pslot + 1u) % USB_UAC_PKT_SLOTS;
		usb_uac.inflight++;
		queued = true;
	}

	if (queued) {
		usb_dma_sync(USB_DMA_UAC_RING_OFF, USB_UAC_RING_TRBS * sizeof(struct xhci_trb));
		usb_ring_doorbell(usb_uac.slot_id, usb_uac.dci);
	}

	if (usb_uac.has_fb && !usb_uac.fb_pending && usb_uac.fb_mps > 0u) {
		usb_dma_sync(USB_DMA_UAC_FB_BUF_OFF, usb_uac.fb_mps);
		if (xhci_ring_push(&usb_uac.fb_ring,
		    xhci_trb_isoch(usb_dma_pa + USB_DMA_UAC_FB_BUF_OFF, usb_uac.fb_mps, true))) {
			usb_uac.fb_pending = true;
			usb_dma_sync(USB_DMA_UAC_FB_RING_OFF,
			    USB_UAC_FB_RING_TRBS * sizeof(struct xhci_trb));
			usb_ring_doorbell(usb_uac.slot_id, usb_uac.fb_dci);
		}
	}

	if (usb_uac.has_in && usb_uac.in_pkt_bytes > 0u) {
		bool in_queued = false;
		while (usb_uac.in_inflight < usb_uac.in_target_inflight) {
			uint32_t pslot = usb_uac.in_submit_cursor;
			uint32_t pkt_off = USB_UAC_IN_PKT_OFF(pslot);
			usb_dma_sync(pkt_off, usb_uac.in_pkt_bytes);
			if (!xhci_ring_push(&usb_uac.in_ring,
			    xhci_trb_isoch(usb_dma_pa + pkt_off, usb_uac.in_pkt_bytes, true))) {
				break;
			}
			usb_uac.in_submit_cursor = (pslot + 1u) % USB_UAC_IN_PKT_SLOTS;
			usb_uac.in_inflight++;
			in_queued = true;
		}
		if (in_queued) {
			usb_dma_sync(USB_DMA_UAC_IN_RING_OFF,
			    USB_UAC_IN_RING_TRBS * sizeof(struct xhci_trb));
			usb_ring_doorbell(usb_uac.slot_id, usb_uac.in_dci);
		}
	}
}

static bool
usb_uac_set_interface_locked(struct usb_slot_dev *dev, uint8_t iface, uint8_t alt)
{
	struct xhci_trb set = xhci_trb_set_interface(iface, alt);
	if (usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, set, NULL, 0u, false, NULL)) {
		hakios_say("usbhost: UAC SET_INTERFACE(%u, %u) ok (slot=%u)\n", iface, alt, dev->slot_id);
		return true;
	}

	struct usb_uac_setup_req req = usb_uac_build_get_interface(iface);
	struct xhci_trb get = xhci_trb_setup_stage(req.bm_request_type, req.b_request,
	    req.w_value, req.w_index, req.w_length, XHCI_TRB_TRT_IN_DATA);
	uint8_t current = 0;
	size_t actual = 0;
	bool already_set = usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring, get,
	    &current, req.w_length, true, &actual) && actual == req.w_length && current == alt;
	if (already_set || usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring,
	    set, NULL, 0u, false, NULL)) {
		hakios_say("usbhost: UAC SET_INTERFACE(%u, %u) recovered (slot=%u)\n",
		    iface, alt, dev->slot_id);
		return true;
	}
	hakios_say("usbhost: UAC SET_INTERFACE(%u, %u) failed (slot=%u)\n",
	    iface, alt, dev->slot_id);
	return false;
}

static bool
usb_uac_release_locked(struct usb_slot_dev *old)
{
	bool csz = (usb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) != 0;
	if (!xhci_build_drop_audio_ctx((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF), csz,
	    &old->route, usb_slot_max_dci_locked(old, NULL, false), old->uac_dci,
	    old->uac_fb_dci, old->uac_in_dci))
		return false;
	usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
	if (!usb_send_cmd_locked(xhci_trb_configure_ep(usb_dma_pa + USB_DMA_INPUT_CTX_OFF,
	    old->slot_id), NULL))
		return false;
	(void)usb_ctrl_xfer_locked(old->slot_id, &old->ep0_ring,
	    xhci_trb_set_interface(usb_uac.stream.as_iface, 0u), NULL, 0u, false, NULL);
	if (usb_uac.has_in)
		(void)usb_ctrl_xfer_locked(old->slot_id, &old->ep0_ring,
		    xhci_trb_set_interface(usb_uac.in_stream.as_iface, 0u), NULL, 0u, false, NULL);
	old->uac_dci = old->uac_fb_dci = old->uac_in_dci = 0;
	memset(&usb_uac, 0, sizeof(usb_uac));
	lck_mtx_unlock(&usb_xhci_lock);
	hakios_usb_audio_detach(usb_uac_audio_sink);
	lck_mtx_lock(&usb_xhci_lock);
	return true;
}

static bool
usb_uac_attach_locked(struct usb_slot_dev *dev, const struct usb_uac_device_streams *streams)
{
	if (dev == NULL || streams == NULL || !streams->has_out) {
		return false;
	}
	const struct usb_uac_stream *stream = &streams->out;
	uint8_t dci = xhci_ep_dci(stream->ep_addr);
	if (dci < 2u || dci > 31u) {
		return false;
	}
	uint8_t xhci_interval = xhci_iso_ep_interval(dev->route.speed, stream->interval);
	uint32_t frames_per_pkt = usb_uac_packet_frames(stream, xhci_interval);
	uint32_t frame_bytes = (uint32_t)stream->channels * (uint32_t)stream->subslot_bytes;
	if (frames_per_pkt == 0u || frame_bytes == 0u) {
		return false;
	}
	if (frames_per_pkt > USB_UAC_MAX_PKT_FRAMES) {
		frames_per_pkt = USB_UAC_MAX_PKT_FRAMES;
	}
	if (frames_per_pkt * frame_bytes > USB_UAC_PKT_STRIDE) {
		frames_per_pkt = USB_UAC_PKT_STRIDE / frame_bytes;
	}
	if (frames_per_pkt == 0u) {
		return false;
	}

	if (usb_uac.active || usb_uac_blocked || usb_xhci_failed) {
		return false;
	}

	bool cmedia = usb_uac_is_cmedia_headset(dev, stream);
	if (cmedia && !usb_uac_set_interface_locked(dev, stream->as_iface, 0u))
		return false;
	if (!usb_uac_set_interface_locked(dev, stream->as_iface, stream->alt_setting))
		return false;

	usb_uac_set_rate_locked(dev, stream);

	xhci_ring_init(&usb_uac.ring, (struct xhci_trb *)(usb_dma_va + USB_DMA_UAC_RING_OFF),
	    usb_dma_pa + USB_DMA_UAC_RING_OFF, USB_UAC_RING_TRBS);
	usb_dma_sync(USB_DMA_UAC_RING_OFF, USB_UAC_RING_TRBS * sizeof(struct xhci_trb));

	struct xhci_ep_cfg iso_eps[3];
	size_t ep_cnt = 0;
	iso_eps[ep_cnt++] = (struct xhci_ep_cfg){
		.ep_addr = stream->ep_addr,
		.ep_type = XHCI_EP_TYPE_ISOCH_OUT,
		.max_packet_size = stream->max_packet,
		.max_burst = stream->max_burst,
		.bInterval = stream->interval,
		.ring_phys = usb_dma_pa + USB_DMA_UAC_RING_OFF,
	};

	bool has_fb = false;
	uint8_t fb_dci = 0;
	uint16_t fb_mps = 0;
	if (stream->fb_ep_addr != 0u && stream->fb_max_packet > 0u) {
		fb_dci = xhci_ep_dci(stream->fb_ep_addr);
		if (fb_dci >= 2u && fb_dci <= 31u && fb_dci != dci) {
			fb_mps = stream->fb_max_packet > 64u ? 64u : stream->fb_max_packet;
			xhci_ring_init(&usb_uac.fb_ring,
			    (struct xhci_trb *)(usb_dma_va + USB_DMA_UAC_FB_RING_OFF),
			    usb_dma_pa + USB_DMA_UAC_FB_RING_OFF, USB_UAC_FB_RING_TRBS);
			usb_dma_sync(USB_DMA_UAC_FB_RING_OFF,
			    USB_UAC_FB_RING_TRBS * sizeof(struct xhci_trb));
			iso_eps[ep_cnt++] = (struct xhci_ep_cfg){
				.ep_addr = stream->fb_ep_addr,
				.ep_type = XHCI_EP_TYPE_ISOCH_IN,
				.max_packet_size = fb_mps,
				.bInterval = stream->fb_interval != 0u ? stream->fb_interval : stream->interval,
				.ring_phys = usb_dma_pa + USB_DMA_UAC_FB_RING_OFF,
			};
			has_fb = true;
		}
	}

	bool has_in = false;
	uint8_t in_dci = 0;
	uint8_t in_iv = 0;
	uint32_t in_pkt_bytes = 0;
	if (streams->has_in) {
		const struct usb_uac_stream *ins = &streams->in;
		uint8_t cand_in_dci = xhci_ep_dci(ins->ep_addr);
		uint32_t cand_mps = ins->max_packet;
		if (cand_mps > USB_UAC_IN_PKT_STRIDE) {
			cand_mps = USB_UAC_IN_PKT_STRIDE;
		}
		if (cand_in_dci >= 2u && cand_in_dci <= 31u && cand_in_dci != dci &&
		    cand_in_dci != fb_dci && cand_mps > 0u &&
		    ins->as_iface != stream->as_iface &&
		    (!usb_uac_is_cmedia_headset(dev, ins) ||
		    usb_uac_set_interface_locked(dev, ins->as_iface, 0u)) &&
		    usb_uac_set_interface_locked(dev, ins->as_iface, ins->alt_setting)) {
			usb_uac_set_rate_locked(dev, ins);
			usb_uac_apply_fu_mute_locked(dev, ins, false);
			xhci_ring_init(&usb_uac.in_ring,
			    (struct xhci_trb *)(usb_dma_va + USB_DMA_UAC_IN_RING_OFF),
			    usb_dma_pa + USB_DMA_UAC_IN_RING_OFF, USB_UAC_IN_RING_TRBS);
			usb_dma_sync(USB_DMA_UAC_IN_RING_OFF,
			    USB_UAC_IN_RING_TRBS * sizeof(struct xhci_trb));
			iso_eps[ep_cnt++] = (struct xhci_ep_cfg){
				.ep_addr = ins->ep_addr,
				.ep_type = XHCI_EP_TYPE_ISOCH_IN,
				.max_packet_size = (uint16_t)cand_mps,
				.max_burst = ins->max_burst,
				.bInterval = ins->interval,
				.ring_phys = usb_dma_pa + USB_DMA_UAC_IN_RING_OFF,
			};
			in_dci = cand_in_dci;
			in_iv = xhci_iso_ep_interval(dev->route.speed, ins->interval);
			in_pkt_bytes = cand_mps;
			has_in = true;
		}
	}

	uint8_t min_dci = usb_slot_max_dci_locked(dev, NULL, true);
	bool csz = (usb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) != 0;
	if (!xhci_build_configure_eps_ctx_dci((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF), csz,
	    &dev->route, iso_eps, ep_cnt, min_dci)) {
		(void)usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring,
		    xhci_trb_set_interface(stream->as_iface, 0u), NULL, 0u, false, NULL);
		if (has_in) {
			(void)usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring,
			    xhci_trb_set_interface(streams->in.as_iface, 0u), NULL, 0u, false, NULL);
		}
		return false;
	}
	usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
	if (!usb_send_cmd_locked(
	    xhci_trb_configure_ep(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, dev->slot_id), NULL)) {
		if (ep_cnt > 1u &&
		    xhci_build_configure_eps_ctx_dci((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF),
		        csz, &dev->route, iso_eps, 1u, min_dci)) {
			usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
			if (usb_send_cmd_locked(
			    xhci_trb_configure_ep(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, dev->slot_id),
			    NULL)) {
				if (has_in) {
					(void)usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring,
					    xhci_trb_set_interface(streams->in.as_iface, 0u),
					    NULL, 0u, false, NULL);
				}
				has_fb = false;
				has_in = false;
				fb_dci = 0;
				in_dci = 0;
				goto ep_configured;
			}
		}
		hakios_say("usbhost: UAC CONFIGURE_ENDPOINT failed (slot=%u ep=0x%02x)\n",
		    dev->slot_id, stream->ep_addr);
		(void)usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring,
		    xhci_trb_set_interface(stream->as_iface, 0u), NULL, 0u, false, NULL);
		if (has_in) {
			(void)usb_ctrl_xfer_locked(dev->slot_id, &dev->ep0_ring,
			    xhci_trb_set_interface(streams->in.as_iface, 0u), NULL, 0u, false, NULL);
		}
		return false;
	}

ep_configured:
	__atomic_store_n(&usb_uac_pcm_head, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&usb_uac_pcm_tail, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&usb_uac_in_pcm_head, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&usb_uac_in_pcm_tail, 0u, __ATOMIC_RELAXED);
	uint32_t max_frames_per_pkt = (uint32_t)stream->max_packet / frame_bytes;
	if (max_frames_per_pkt > USB_UAC_MAX_PKT_FRAMES) {
		max_frames_per_pkt = USB_UAC_MAX_PKT_FRAMES;
	}
	if (max_frames_per_pkt * frame_bytes > USB_UAC_PKT_STRIDE) {
		max_frames_per_pkt = USB_UAC_PKT_STRIDE / frame_bytes;
	}
	if (max_frames_per_pkt < frames_per_pkt) {
		max_frames_per_pkt = frames_per_pkt;
	}
	uint32_t nominal_q16 = usb_uac_nominal_frames_q16(stream->rate, xhci_interval);
	if (nominal_q16 == 0u) {
		nominal_q16 = frames_per_pkt << 16;
	}

	usb_uac.active = true;
	usb_uac.is_high_speed = dev->route.speed == XHCI_SPEED_HIGH;
	usb_uac.slot_id = dev->slot_id;
	usb_uac.dci = dci;
	usb_uac.xhci_interval = xhci_interval;
	usb_uac.frames_per_pkt = frames_per_pkt;
	usb_uac.max_frames_per_pkt = max_frames_per_pkt;
	usb_uac.fb_frames_q16 = nominal_q16;
	usb_uac.fb_accum_q16 = 0u;
	usb_uac.target_inflight = usb_uac_target_inflight(xhci_interval, USB_UAC_PKT_SLOTS);
	usb_uac.inflight = 0u;
	usb_uac.pkt_cursor = 0u;
	usb_uac.comp_cursor = 0u;
	memset(usb_uac.pkt_frames, 0, sizeof(usb_uac.pkt_frames));
	usb_uac.completed_frames = 0u;
	usb_uac.payload_logged = false;
	usb_uac.completion_logged = false;
	usb_uac.tx_error_logged = false;
	memset(usb_uac.out_cc, 0, sizeof(usb_uac.out_cc));
	usb_uac.out_nonzero_done = 0u;
	usb_uac.out_skipped = 0u;
	usb_uac.out_unmatched = 0u;
	usb_uac.in_done = 0u;
	usb_uac.next_stats_us = now_us() + 5000000u;
	usb_uac.primed = false;
	usb_uac.prime_wait_ticks = 0u;
	usb_uac.stream = *stream;
	usb_uac.has_fb = has_fb;
	usb_uac.fb_dci = fb_dci;
	usb_uac.fb_mps = fb_mps;
	usb_uac.fb_pending = false;
	usb_uac.has_in = has_in;
	usb_uac.in_dci = in_dci;
	usb_uac.in_xhci_interval = in_iv;
	usb_uac.in_pkt_bytes = in_pkt_bytes;
	usb_uac.in_target_inflight = has_in ?
	    usb_uac_target_inflight(in_iv, USB_UAC_IN_PKT_SLOTS) : 0u;
	usb_uac.in_inflight = 0u;
	usb_uac.in_submit_cursor = 0u;
	usb_uac.in_comp_cursor = 0u;
	if (has_in) {
		usb_uac.in_stream = streams->in;
	}
	usb_uac.applied_vol_gen = 0u;
	usb_uac.applied_muted = false;
	usb_uac_select_path_locked(dev, stream);
	if (cmedia) {
		for (uint8_t i = 0; i < stream->path_fu_count; i++) {
			const struct usb_uac_path_fu *fu = &stream->path_fu[i];
			struct usb_uac_stream controls = *stream;

			controls.fu_id = fu->id;
			controls.fu_mute_ch_mask = fu->mute_mask;
			controls.fu_vol_ch_mask = fu->vol_mask;
			usb_uac_init_cmedia_controls_locked(dev, &controls);
		}
		usb_uac.hw_vol_ok = false;
	} else {
		usb_uac_apply_fu_mute_locked(dev, stream, false);
		usb_uac.hw_vol_ok = usb_uac_apply_fu_volume_locked(dev, stream, 0u, false);
	}
	usb_uac.vid_pid = ((uint32_t)dev->vid << 16) | (uint32_t)dev->pid;
	snprintf(usb_uac.sink_name, sizeof(usb_uac.sink_name), "%s",
	    dev->product[0] ? dev->product : "USB Audio");

	dev->uac_dci = dci;
	dev->uac_fb_dci = has_fb ? fb_dci : 0;
	dev->uac_in_dci = in_dci;

	usb_uac_fill_locked(0u);
	hakios_say("usbhost: UAC%u audio slot=%u ep=0x%02x alt=%u %uHz %uch %ubit(%uB) pkt=%uF mps=%u sync=%u synch=0x%02x interval=%u tt=%u:%u fb=0x%02x in=0x%02x(%uch) \"%s\"\n",
	    stream->uac_ver, dev->slot_id, stream->ep_addr, stream->alt_setting,
	    stream->rate, stream->channels, stream->bit_res, stream->subslot_bytes,
	    frames_per_pkt, stream->max_packet, stream->sync_type, stream->synch_addr, xhci_interval,
	    dev->route.tt_hub_slot, dev->route.tt_port, has_fb ? stream->fb_ep_addr : 0u,
	    has_in ? streams->in.ep_addr : 0u, has_in ? streams->in.channels : 0u,
	    usb_uac.sink_name);
	return true;
}

static void
usb_uac_fallback_locked(void)
{
	if (!usb_uac_fallback_pending)
		return;
	usb_uac_fallback_pending = false;
	if (usb_uac.active || usb_uac_blocked || usb_xhci_failed || !usb_session_wanted)
		return;

	uint64_t before = usb_uac_order + 1u;
	for (;;) {
		struct usb_slot_dev *cand = NULL;
		for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
			struct usb_slot_dev *dev = &usb_devs[i];
			if (dev->active && dev->has_uac && dev->uac_order < before &&
			    (cand == NULL || dev->uac_order > cand->uac_order))
				cand = dev;
		}
		if (cand == NULL)
			return;
		before = cand->uac_order;
		if (!usb_uac_attach_locked(cand, &cand->uac_streams))
			continue;

		char name[64];
		snprintf(name, sizeof(name), "%s", usb_uac.sink_name);
		uint32_t vid_pid = usb_uac.vid_pid;
		uint32_t rate = usb_uac.stream.rate;
		uint32_t out_channels = usb_uac.stream.channels;
		uint32_t in_channels = usb_uac.has_in ? usb_uac.in_stream.channels : 0u;
		lck_mtx_unlock(&usb_xhci_lock);
		hakios_usb_audio_attach(name, vid_pid, rate, out_channels, usb_uac_audio_sink,
		    in_channels, in_channels != 0u ? usb_uac_audio_source : NULL);
		lck_mtx_lock(&usb_xhci_lock);
		return;
	}
}

/* ---- Device Enumeration & Teardown (xHCI Multi-Device + USB 2.0 Hubs) ------------------------- */

static void usb_detach_slot_locked(uint8_t slot_id);

static void
usb_detach_slot_locked(uint8_t slot_id)
{
	struct usb_slot_dev *d = usb_find_slot_locked(slot_id);
	if (d == NULL) {
		return;
	}
	/* Recursively detach any downstream hub children first. */
	if (d->is_hub) {
		for (unsigned p = 0; p < d->hub_num_ports && p < USB_HUB_MAX_PORTS; p++) {
			uint8_t child = d->hub_child_slot[p];
			if (child != 0) {
				d->hub_child_slot[p] = 0;
				usb_detach_slot_locked(child);
			}
		}
	}
	if (d->msc_disk_idx >= 0) {
		int didx = d->msc_disk_idx;
		d->msc_disk_idx = -1;
		d->has_msc = false;
		usb_msc_detach_locked(didx);
	}
	bool need_uac_pop = false;
	if (d->has_uac) {
		d->has_uac = false;
		if (usb_uac.active && usb_uac.slot_id == slot_id) {
			memset(&usb_uac, 0, sizeof(usb_uac));
			need_uac_pop = true;
		}
	}
	struct usb_hid_kbd_state kbd_release = d->kbd_state;
	struct usb_hid_consumer_state cons_release = d->consumer_state;
	bool need_kbd_release = d->has_kbd;
	bool need_cons_release = d->has_consumer;
	bool was_mouse = d->has_mouse;
	bool need_mouse_release = d->has_mouse && d->mouse_buttons != 0;

	uint16_t vid = d->vid, pid = d->pid;
	char prod[48];
	memcpy(prod, d->product, sizeof(prod));

	d->active = false;
	if (usb_xhci_running) {
		if (!usb_send_cmd_locked(xhci_trb_disable_slot(slot_id), NULL) && need_uac_pop)
			usb_uac_blocked = true;
	}
	memset(d, 0, sizeof(*d));
	if (need_uac_pop) {
		lck_mtx_unlock(&usb_xhci_lock);
		hakios_usb_audio_detach(usb_uac_audio_sink);
		lck_mtx_lock(&usb_xhci_lock);
	}
	if (need_uac_pop)
		usb_uac_fallback_pending = true;
	usb_refresh_sysctl_counts_locked();
	bool notify_kbd_gone = need_kbd_release && sysctl_usbhost_kbd == 0;
	bool notify_mouse_gone = was_mouse && sysctl_usbhost_mouse == 0;

	hakios_say("usbhost: detached slot=%u %04x:%04x \"%s\"\n",
	    slot_id, vid, pid, prod[0] ? prod : "USB Device");

	if (need_kbd_release || need_cons_release || was_mouse) {
		lck_mtx_unlock(&usb_xhci_lock);
		if (need_kbd_release) {
			usb_hid_kbd_release_all(&kbd_release, usb_post_key_cb, NULL);
		}
		if (need_cons_release) {
			usb_hid_consumer_release_all(&cons_release, usb_post_key_cb, NULL);
		}
		if (notify_kbd_gone) {
			hakios_touch_post(HAKIOS_DEVICE_STATE, HAKIOS_DEV_KEYBOARD, 0u, 0u);
		}
		if (need_mouse_release) {
			hakios_touch_post(HAKIOS_MOUSE_MOVE, 0u,
			    HAKIOS_MOUSE_DELTA_BIAS, HAKIOS_MOUSE_DELTA_BIAS);
		}
		if (notify_mouse_gone) {
			hakios_touch_post(HAKIOS_DEVICE_STATE, HAKIOS_DEV_MOUSE, 0u, 0u);
		}
		lck_mtx_lock(&usb_xhci_lock);
	}
}

static uint8_t
usb_enumerate_device_locked(const struct xhci_dev_route *in_route, uint8_t parent_slot,
    uint8_t parent_port, uint8_t depth)
{
	if (!usb_xhci_running || usb_xhci_failed || in_route == NULL) {
		return 0;
	}
	struct xhci_trb comp = {0};
	if (!usb_send_cmd_locked(xhci_trb_enable_slot(0u), &comp)) {
		hakios_say("usbhost: ENABLE_SLOT failed (port=%u speed=%u cc=%u)\n",
		    parent_port, in_route->speed, xhci_trb_comp_code(&comp));
		return 0;
	}
	uint8_t slot_id = xhci_trb_slot_id(&comp);
	if (slot_id == 0 || slot_id > USB_MAX_SLOTS) {
		if (slot_id != 0) {
			(void)usb_send_cmd_locked(xhci_trb_disable_slot(slot_id), NULL);
		}
		return 0;
	}

	uint32_t sidx = (uint32_t)(slot_id - 1u);
	struct usb_slot_dev *dev = &usb_devs[sidx];
	memset(dev, 0, sizeof(*dev));
	dev->active = true;
	dev->slot_id = slot_id;
	dev->parent_slot = parent_slot;
	dev->parent_port = parent_port;
	dev->depth = depth;
	dev->route = *in_route;
	dev->msc_disk_idx = -1;

	/* Prepare Output Device Context and EP0 Transfer Ring. */
	uint32_t dev_ctx_off = USB_SLOT_DEV_CTX_OFF(sidx);
	uint32_t ep0_ring_off = USB_SLOT_RING_OFF(sidx, 0u);
	memset((void *)(usb_dma_va + dev_ctx_off), 0, 4096u);
	uint64_t *dcbaa = (uint64_t *)(usb_dma_va + USB_DMA_DCBAA_OFF);
	dcbaa[slot_id] = usb_dma_pa + dev_ctx_off;

	xhci_ring_init(&dev->ep0_ring, (struct xhci_trb *)(usb_dma_va + ep0_ring_off),
	    usb_dma_pa + ep0_ring_off, USB_RING_TRBS);

	bool csz = (usb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) != 0;
	uint32_t ep0_mps = xhci_default_ep0_mps(dev->route.speed);
	xhci_build_address_input_ctx_route((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF), csz,
	    &dev->route, ep0_mps, usb_dma_pa + ep0_ring_off);

	usb_dma_sync(USB_DMA_DCBAA_OFF, 2048u);
	usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
	usb_dma_sync(dev_ctx_off, 4096u);
	usb_dma_sync(ep0_ring_off, USB_RING_TRBS * sizeof(struct xhci_trb));

	/* Address Device (try standard BSR=0 first; fallback to 2-phase BSR=1 -> GET_DESC(8) -> BSR=0). */
	if (!usb_send_cmd_locked(xhci_trb_address_device(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, slot_id, false), &comp)) {
		uint8_t dev8[8] = {0};
		if (!usb_send_cmd_locked(xhci_trb_address_device(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, slot_id, true), &comp) ||
		    !usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
		    xhci_trb_get_descriptor(USB_DESC_DEVICE, 0u, 0u, 8u), dev8, sizeof(dev8), true, NULL)) {
			hakios_say("usbhost: ADDRESS_DEVICE failed (slot=%u port=%u speed=%u cc=%u)\n",
			    slot_id, parent_port, dev->route.speed, xhci_trb_comp_code(&comp));
			usb_detach_slot_locked(slot_id);
			return 0;
		}
		if (dev->route.speed == XHCI_SPEED_FULL &&
		    (dev8[7] == 8u || dev8[7] == 16u || dev8[7] == 32u || dev8[7] == 64u) &&
		    dev8[7] != ep0_mps) {
			ep0_mps = dev8[7];
			xhci_build_address_input_ctx_route((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF), csz,
			    &dev->route, ep0_mps, usb_dma_pa + ep0_ring_off);
			usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
		}
		if (!usb_send_cmd_locked(xhci_trb_address_device(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, slot_id, false), &comp)) {
			hakios_say("usbhost: ADDRESS_DEVICE 2-phase failed (slot=%u cc=%u)\n",
			    slot_id, xhci_trb_comp_code(&comp));
			usb_detach_slot_locked(slot_id);
			return 0;
		}
	}

	/* Full-Speed devices may report bMaxPacketSize0 = 8/16/32: update EP0 via EVALUATE_CONTEXT. */
	if (dev->route.speed == XHCI_SPEED_FULL) {
		uint8_t dev8[8] = {0};
		if (usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
		    xhci_trb_get_descriptor(USB_DESC_DEVICE, 0u, 0u, 8u), dev8, sizeof(dev8), true, NULL)) {
			uint8_t real_mps = dev8[7];
			if ((real_mps == 8u || real_mps == 16u || real_mps == 32u || real_mps == 64u) &&
			    real_mps != ep0_mps) {
				xhci_build_eval_ep0_mps_ctx((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF), csz, real_mps);
				usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
				if (usb_send_cmd_locked(
				    xhci_trb_evaluate_ctx(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, slot_id), NULL)) {
					ep0_mps = real_mps;
				}
			}
		}
	}

	/* GET_DESCRIPTOR (Device, 18 bytes). */
	uint8_t *dev_desc = dev->device_desc;
	dev->ep0_mps = (uint16_t)ep0_mps;
	if (!usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
	    xhci_trb_get_descriptor(USB_DESC_DEVICE, 0u, 0u, sizeof(dev->device_desc)),
	    dev_desc, sizeof(dev->device_desc), true, NULL)) {
		hakios_say("usbhost: GET_DESCRIPTOR(Device) failed (slot=%u)\n", slot_id);
		usb_detach_slot_locked(slot_id);
		return 0;
	}
	dev->vid = (uint16_t)dev_desc[8] | ((uint16_t)dev_desc[9] << 8);
	dev->pid = (uint16_t)dev_desc[10] | ((uint16_t)dev_desc[11] << 8);
	dev->dev_class = dev_desc[4];
	uint8_t dev_proto = dev_desc[6];
	uint8_t idx_product = dev_desc[15];

	/* Best-effort String Descriptor (Product name, lang 0x0409). */
	if (idx_product != 0) {
		uint8_t sbuf[128] = {0};
		size_t got = 0;
		if (usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
		    xhci_trb_get_descriptor(USB_DESC_STRING, idx_product, 0x0409u, sizeof(sbuf)),
		    sbuf, sizeof(sbuf), true, &got)) {
			(void)usb_decode_string_desc(sbuf, got, dev->product, sizeof(dev->product));
		}
	}

	/* GET_DESCRIPTOR (Configuration header 9 bytes, then full config). */
	uint8_t cfg_hdr[9] = {0};
	if (!usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
	    xhci_trb_get_descriptor(USB_DESC_CONFIGURATION, 0u, 0u, 9u), cfg_hdr, sizeof(cfg_hdr), true, NULL)) {
		hakios_say("usbhost: GET_DESCRIPTOR(Config hdr) failed (slot=%u %04x:%04x)\n",
		    slot_id, dev->vid, dev->pid);
		usb_detach_slot_locked(slot_id);
		return 0;
	}
	uint16_t total_len = (uint16_t)cfg_hdr[2] | ((uint16_t)cfg_hdr[3] << 8);
	if (total_len < 9u) {
		total_len = 9u;
	}
	if (total_len > 2048u) {
		total_len = 2048u;
	}
	static uint8_t cfg_buf[2048];
	memset(cfg_buf, 0, total_len);
	if (!usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
	    xhci_trb_get_descriptor(USB_DESC_CONFIGURATION, 0u, 0u, total_len),
	    cfg_buf, total_len, true, NULL)) {
		hakios_say("usbhost: GET_DESCRIPTOR(Config %uB) failed (slot=%u)\n", total_len, slot_id);
		usb_detach_slot_locked(slot_id);
		return 0;
	}

	struct usb_parsed_config parsed = usb_parse_config(cfg_buf, total_len);
	if (dev->dev_class == 0 && parsed.primary_class != 0) {
		dev->dev_class = parsed.primary_class;
	}
	uint8_t cfg_val = parsed.config_value != 0 ? parsed.config_value : 1u;
	if (!usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
	    xhci_trb_set_configuration(cfg_val), NULL, 0u, false, NULL)) {
		hakios_say("usbhost: SET_CONFIGURATION(%u) failed (slot=%u)\n", cfg_val, slot_id);
		usb_detach_slot_locked(slot_id);
		return 0;
	}

	hakios_say("usbhost: enumerated slot=%u %04x:%04x %s cls=0x%02x route=0x%x \"%s\"\n",
	    slot_id, dev->vid, dev->pid, usb_speed_name(dev->route.speed),
	    dev->dev_class, dev->route.route_str,
	    dev->product[0] ? dev->product : "USB Device");

	/* ---- Class 1: USB 2.0 Hub (bDeviceClass == 0x09) ---- */
	if (dev->dev_class == USB_CLASS_HUB && depth < USB_HUB_MAX_DEPTH) {
		uint8_t hdesc[16] = {0};
		if (usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
		    xhci_trb_hub_get_descriptor(sizeof(hdesc)), hdesc, sizeof(hdesc), true, NULL) &&
		    hdesc[0] >= 9u && hdesc[1] == USB_DESC_HUB) {
			uint8_t nports = hdesc[2];
			if (nports > USB_HUB_MAX_PORTS) {
				nports = USB_HUB_MAX_PORTS;
			}
			uint16_t hub_chars = (uint16_t)hdesc[3] | ((uint16_t)hdesc[4] << 8);
			uint8_t pwr_good_ms = hdesc[5] * 2u;
			if (pwr_good_ms < 20u) pwr_good_ms = 20u;
			if (pwr_good_ms > 200u) pwr_good_ms = 200u;

			dev->route.is_hub = true;
			dev->route.num_ports = nports;
			dev->route.ttt = (uint8_t)((hub_chars >> 5) & 0x3u);
			dev->route.mtt = (dev_proto == 2u) || parsed.hub.is_mtt;

			struct xhci_ep_cfg hub_ep;
			size_t ep_cnt = 0;
			if (parsed.hub.found) {
				uint32_t r1 = USB_SLOT_RING_OFF(sidx, 1u);
				struct xhci_ring dummy_ring;
				xhci_ring_init(&dummy_ring, (struct xhci_trb *)(usb_dma_va + r1),
				    usb_dma_pa + r1, USB_RING_TRBS);
				usb_dma_sync(r1, USB_RING_TRBS * sizeof(struct xhci_trb));
				hub_ep = (struct xhci_ep_cfg){
					.ep_addr = parsed.hub.int_in_ep,
					.ep_type = XHCI_EP_TYPE_INT_IN,
					.max_packet_size = parsed.hub.max_packet_size,
					.bInterval = parsed.hub.interval,
					.ring_phys = usb_dma_pa + r1,
				};
				ep_cnt = 1u;
			}
			if (xhci_build_configure_eps_ctx((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF), csz,
			    &dev->route, &hub_ep, ep_cnt)) {
				usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
				if (usb_send_cmd_locked(
				    xhci_trb_configure_ep(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, slot_id), NULL)) {
					dev->is_hub = true;
					dev->hub_num_ports = nports;
					for (uint8_t p = 1u; p <= nports; p++) {
						(void)usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
						    xhci_trb_hub_set_port_feature(p, USB_HUB_FEAT_PORT_POWER),
						    NULL, 0u, false, NULL);
					}
					delay_for_interval(pwr_good_ms, NSEC_PER_MSEC);
					hakios_say("usbhost: hub slot=%u ready (%u ports, mtt=%u, pwr=%u ms)\n",
					    slot_id, nports, (unsigned)dev->route.mtt, pwr_good_ms);
				}
			}
		}
	}

	/* ---- Class 2: USB Mass Storage (BOT / SCSI) ---- */
	if (parsed.msc.found) {
		int didx = usb_msc_attach_locked(dev, &parsed.msc);
		if (didx == USB_MSC_ATTACH_FAILED && !dev->is_hub &&
		    !parsed.has_hid && !parsed.kbd.found && !parsed.mouse.found) {
			usb_detach_slot_locked(slot_id);
			return 0;
		}
	}

	/* ---- Class 3: USB HID (Keyboard and/or Mouse — including composite dongles!) ---- */
	if (parsed.has_hid || parsed.kbd.found || parsed.mouse.found) {
		struct usb_hid_iface hid_ifaces[8];
		size_t hid_cnt = usb_parse_hid_interfaces(cfg_buf, total_len, hid_ifaces, 8u);
		static uint8_t rdesc_buf[1024];
		uint8_t kbd_rptid = 0;
		struct usb_hid_kbd_layout kbd_layout = {0};
		struct usb_hid_led_desc kbd_led = {0};
		uint8_t kbd_led_iface = parsed.kbd.interface_num;
		struct usb_hid_mouse_layout mouse_layout = {0};
		struct usb_hid_consumer_layout cons_layout = {0};
		uint8_t cons_ep = 0;
		uint16_t cons_mps = 0;
		uint8_t cons_interval = 0;

		for (size_t i = 0; i < hid_cnt; i++) {
			uint8_t ifn = hid_ifaces[i].interface_num;
			uint16_t rlen = hid_ifaces[i].report_desc_len;
			if (rlen == 0) rlen = 64u;
			if (rlen > sizeof(rdesc_buf)) rlen = (uint16_t)sizeof(rdesc_buf);
			(void)usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
			    xhci_trb_hid_set_idle(ifn, 0u, 0u), NULL, 0u, false, NULL);
			memset(rdesc_buf, 0, rlen);
			if (usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
			    xhci_trb_hid_get_report_desc(ifn, rlen), rdesc_buf, rlen, true, NULL)) {
				struct usb_hid_kbd_layout parsed_kbd = usb_hid_parse_kbd_layout(rdesc_buf, rlen);
				struct usb_hid_led_desc parsed_led = usb_hid_parse_led_output(rdesc_buf, rlen);
				struct usb_hid_mouse_layout parsed_mouse = usb_hid_find_mouse_layout(rdesc_buf, rlen);
				struct usb_hid_consumer_layout parsed_cons = usb_hid_parse_consumer_layout(rdesc_buf, rlen);

				if (!parsed.kbd.found && parsed_kbd.found &&
				    hid_ifaces[i].in_ep_addr != 0 && hid_ifaces[i].in_max_packet_size >= 7u) {
					parsed.kbd.found = true;
					parsed.kbd.is_boot_kbd = false;
					parsed.kbd.config_value = cfg_val;
					parsed.kbd.interface_num = ifn;
					parsed.kbd.ep_addr = hid_ifaces[i].in_ep_addr;
					parsed.kbd.max_packet_size = hid_ifaces[i].in_max_packet_size;
					parsed.kbd.interval = hid_ifaces[i].in_interval;
				}
				if (parsed.kbd.found && ifn == parsed.kbd.interface_num) {
					kbd_layout = parsed_kbd;
					kbd_rptid = parsed_kbd.found ? parsed_kbd.report_id : 0u;
					if (parsed_led.found) {
						kbd_led = parsed_led;
						kbd_led_iface = ifn;
					}
				} else if (parsed.kbd.found && parsed_led.found && !kbd_led.found) {
					kbd_led = parsed_led;
					kbd_led_iface = ifn;
				}

				if (!parsed.mouse.found && parsed_mouse.found &&
				    hid_ifaces[i].in_ep_addr != 0 && hid_ifaces[i].in_max_packet_size >= 3u) {
					parsed.mouse.found = true;
					parsed.mouse.is_boot_mouse = false;
					parsed.mouse.interface_num = ifn;
					parsed.mouse.ep_addr = hid_ifaces[i].in_ep_addr;
					parsed.mouse.max_packet_size = hid_ifaces[i].in_max_packet_size;
					parsed.mouse.interval = hid_ifaces[i].in_interval;
				}
				if (parsed.mouse.found && ifn == parsed.mouse.interface_num) {
					mouse_layout = parsed_mouse;
				}

				if (!cons_layout.found && parsed_cons.found &&
				    hid_ifaces[i].in_ep_addr != 0 && hid_ifaces[i].in_max_packet_size >= 1u) {
					cons_layout = parsed_cons;
					cons_ep = hid_ifaces[i].in_ep_addr;
					cons_mps = hid_ifaces[i].in_max_packet_size;
					cons_interval = hid_ifaces[i].in_interval;
				}
			}
		}
		if (!kbd_led.found) {
			kbd_led.report_id = kbd_rptid;
			kbd_led.num_bit = 0u;
			kbd_led.caps_bit = 1u;
			kbd_led.scroll_bit = 2u;
			kbd_led.report_bytes = 1u;
		}

		/* Stay in Report Protocol when a mouse report descriptor was parsed so wheel and side buttons work. */
		bool mouse_boot_ok = false;
		if (parsed.mouse.found && parsed.mouse.is_boot_mouse && !mouse_layout.found &&
		    (!parsed.kbd.found || parsed.mouse.interface_num != parsed.kbd.interface_num)) {
			mouse_boot_ok = usb_ctrl_xfer_locked(slot_id, &dev->ep0_ring,
			    xhci_trb_hid_set_protocol(parsed.mouse.interface_num, 0u), NULL, 0u, false, NULL);
		}

		struct xhci_ep_cfg hid_eps[3];
		size_t hid_ep_cnt = 0;

		if (parsed.kbd.found) {
			uint32_t k_off = USB_SLOT_RING_OFF(sidx, 1u);
			uint16_t kmps = parsed.kbd.max_packet_size > 64u ? 64u : parsed.kbd.max_packet_size;
			xhci_ring_init(&dev->kbd_ring, (struct xhci_trb *)(usb_dma_va + k_off),
			    usb_dma_pa + k_off, USB_RING_TRBS);
			usb_dma_sync(k_off, USB_RING_TRBS * sizeof(struct xhci_trb));
			hid_eps[hid_ep_cnt++] = (struct xhci_ep_cfg){
				.ep_addr = parsed.kbd.ep_addr,
				.ep_type = XHCI_EP_TYPE_INT_IN,
				.max_packet_size = kmps,
				.bInterval = parsed.kbd.interval,
				.ring_phys = usb_dma_pa + k_off,
			};
			dev->kbd_ep_addr = parsed.kbd.ep_addr;
			dev->kbd_dci = xhci_ep_dci(parsed.kbd.ep_addr);
			dev->kbd_mps = kmps;
			dev->kbd_report_id = kbd_rptid;
			dev->kbd_layout = kbd_layout;
			dev->kbd_led_iface = kbd_led_iface;
			dev->kbd_led_desc = kbd_led;
			dev->kbd_applied_leds = 0xffffffffu;
		}
		if (parsed.mouse.found) {
			bool shared = (dev->kbd_dci != 0 && parsed.mouse.ep_addr == dev->kbd_ep_addr);
			dev->mouse_shared_ep = shared;
			dev->mouse_ep_addr = parsed.mouse.ep_addr;
			dev->mouse_dci = xhci_ep_dci(parsed.mouse.ep_addr);
			dev->mouse_mps = parsed.mouse.max_packet_size > 64u ? 64u : parsed.mouse.max_packet_size;
			dev->mouse_layout = mouse_boot_ok ? (struct usb_hid_mouse_layout){0} : mouse_layout;
			dev->mouse_report_id = mouse_boot_ok ? 0u : mouse_layout.report_id;
			dev->mouse_xy_16bit = mouse_boot_ok ? false : mouse_layout.xy_16bit;
			if (!shared) {
				uint32_t m_off = USB_SLOT_RING_OFF(sidx, 2u);
				xhci_ring_init(&dev->mouse_ring, (struct xhci_trb *)(usb_dma_va + m_off),
				    usb_dma_pa + m_off, USB_RING_TRBS);
				usb_dma_sync(m_off, USB_RING_TRBS * sizeof(struct xhci_trb));
				hid_eps[hid_ep_cnt++] = (struct xhci_ep_cfg){
					.ep_addr = parsed.mouse.ep_addr,
					.ep_type = XHCI_EP_TYPE_INT_IN,
					.max_packet_size = dev->mouse_mps,
					.bInterval = parsed.mouse.interval,
					.ring_phys = usb_dma_pa + m_off,
				};
			}
		}
		if (cons_layout.found && cons_ep != 0) {
			bool shared = (dev->kbd_dci != 0 && cons_ep == dev->kbd_ep_addr) ||
			    (dev->mouse_dci != 0 && cons_ep == dev->mouse_ep_addr);
			dev->consumer_shared_ep = shared;
			dev->consumer_ep_addr = cons_ep;
			dev->consumer_dci = xhci_ep_dci(cons_ep);
			dev->consumer_mps = cons_mps > 64u ? 64u : cons_mps;
			dev->consumer_layout = cons_layout;
			if (!shared) {
				uint32_t c_off = USB_SLOT_RING_OFF(sidx, 3u);
				xhci_ring_init(&dev->consumer_ring, (struct xhci_trb *)(usb_dma_va + c_off),
				    usb_dma_pa + c_off, USB_RING_TRBS);
				usb_dma_sync(c_off, USB_RING_TRBS * sizeof(struct xhci_trb));
				hid_eps[hid_ep_cnt++] = (struct xhci_ep_cfg){
					.ep_addr = cons_ep,
					.ep_type = XHCI_EP_TYPE_INT_IN,
					.max_packet_size = dev->consumer_mps,
					.bInterval = cons_interval,
					.ring_phys = usb_dma_pa + c_off,
				};
			}
		}

		if (hid_ep_cnt > 0 &&
		    xhci_build_configure_eps_ctx_dci((void *)(usb_dma_va + USB_DMA_INPUT_CTX_OFF), csz,
		    &dev->route, hid_eps, hid_ep_cnt, dev->msc_max_dci)) {
			usb_dma_sync(USB_DMA_INPUT_CTX_OFF, 4096u);
			if (usb_send_cmd_locked(
			    xhci_trb_configure_ep(usb_dma_pa + USB_DMA_INPUT_CTX_OFF, slot_id), NULL)) {
				if (dev->kbd_dci != 0) {
					dev->has_kbd = true;
					hakios_say("usbhost: HID keyboard slot=%u ep=0x%02x mps=%u rptid=0x%02x\n",
					    slot_id, parsed.kbd.ep_addr, dev->kbd_mps, dev->kbd_report_id);
				}
				if (dev->mouse_dci != 0) {
					dev->has_mouse = true;
					hakios_say("usbhost: HID mouse slot=%u ep=0x%02x mps=%u boot=%u rptid=0x%02x xy16=%u wheel=%u pan=%u\n",
					    slot_id, parsed.mouse.ep_addr, dev->mouse_mps,
					    (unsigned)mouse_boot_ok, dev->mouse_report_id,
					    (unsigned)dev->mouse_xy_16bit, (unsigned)dev->mouse_layout.has_wheel,
					    (unsigned)dev->mouse_layout.has_pan);
				}
				if (dev->consumer_dci != 0) {
					dev->has_consumer = true;
					hakios_say("usbhost: HID consumer slot=%u ep=0x%02x rptid=0x%02x shared=%u\n",
					    slot_id, dev->consumer_ep_addr, dev->consumer_layout.report_id,
					    (unsigned)dev->consumer_shared_ep);
				}
			}
		}
	}

	struct usb_uac_device_streams uac_streams;
	bool uac_attached = false;
	char uac_name[64] = {0};
	uint32_t uac_vid_pid = 0;
	uint32_t uac_rate = 0;
	uint32_t uac_out_ch = 0;
	uint32_t uac_in_ch = 0;
	if (usb_uac_parse_config_full(cfg_buf, total_len, USB_UAC_DEFAULT_RATE, &uac_streams) &&
	    uac_streams.has_out) {
		usb_uac_log_topology(dev, cfg_buf, total_len, &uac_streams);
		dev->has_uac = true;
		dev->uac_order = ++usb_uac_order;
		dev->uac_streams = uac_streams;
		struct usb_slot_dev *old = usb_uac.active ? usb_find_slot_locked(usb_uac.slot_id) : NULL;
		if ((!old || usb_uac_release_locked(old)) &&
		    (usb_uac_attach_locked(dev, &dev->uac_streams) ||
		    (old && usb_uac_attach_locked(old, &old->uac_streams)))) {
			uac_attached = true;
			snprintf(uac_name, sizeof(uac_name), "%s", usb_uac.sink_name);
			uac_vid_pid = usb_uac.vid_pid;
			uac_rate = usb_uac.stream.rate;
			uac_out_ch = usb_uac.stream.channels;
			uac_in_ch = usb_uac.has_in ? usb_uac.in_stream.channels : 0u;
		} else if (!usb_uac.active) {
			usb_uac_fallback_pending = true;
		}
	}

	usb_refresh_sysctl_counts_locked();

	bool notify_kbd = dev->has_kbd;
	bool notify_mouse = dev->has_mouse;
	if (notify_kbd || notify_mouse || uac_attached) {
		lck_mtx_unlock(&usb_xhci_lock);
		if (notify_kbd) {
			hakios_touch_post(HAKIOS_DEVICE_STATE, HAKIOS_DEV_KEYBOARD, 1u, 0u);
		}
		if (notify_mouse) {
			hakios_touch_post(HAKIOS_DEVICE_STATE, HAKIOS_DEV_MOUSE, 1u, 0u);
		}
		if (uac_attached) {
			hakios_usb_audio_attach(uac_name, uac_vid_pid, uac_rate,
			    uac_out_ch, usb_uac_audio_sink,
			    uac_in_ch, uac_in_ch > 0u ? usb_uac_audio_source : NULL);
		}
		lck_mtx_lock(&usb_xhci_lock);
	}
	return slot_id;
}

/* ---- Root Hub & External Hub Port Polling ----------------------------------------------------- */

static bool
usb_reset_root_port_locked(uint8_t port_idx, uint8_t *speed_out)
{
	uint32_t op = usb_xhci.caplength;
	uint32_t reg = op + XHCI_OP_PORTSC(port_idx);
	uint32_t portsc = rd(usb0_base + reg);
	if (!usb_session_wanted || !xhci_port_connected_unchanged(portsc)) return false;

	wr(usb0_base + reg, xhci_portsc_neutral(portsc) | XHCI_PORTSC_PR);
	for (unsigned elapsed = 0; elapsed < 500u; elapsed += 5u) {
		delay_for_interval(5u, NSEC_PER_MSEC);
		portsc = rd(usb0_base + reg);
		if (!usb_session_wanted || !xhci_port_connected_unchanged(portsc)) {
			return false;
		}
		if ((portsc & XHCI_PORTSC_PR) == 0 && (portsc & XHCI_PORTSC_PED) != 0) {
			wr(usb0_base + reg, xhci_portsc_neutral(portsc) | XHCI_PORTSC_PRC);
			uint32_t after = rd(usb0_base + reg);
			if (!xhci_port_connected_unchanged(after)) {
				return false;
			}
			struct xhci_port_status st = xhci_decode_portsc(after);
			hakios_say("usbhost: root port %u reset ok PORTSC=0x%08x (CCS=%u PED=%u SPD=%u)\n",
			    port_idx + 1u, after, (unsigned)st.connected, (unsigned)st.enabled, st.speed);
			if (speed_out != NULL) {
				*speed_out = st.speed;
			}
			return st.enabled;
		}
	}
	return false;
}

static void
usb_poll_hub_ports_locked(struct usb_slot_dev *hub)
{
	if (!hub->active || !hub->is_hub || hub->depth >= USB_HUB_MAX_DEPTH) {
		return;
	}
	for (uint8_t p = 1u; p <= hub->hub_num_ports && p <= USB_HUB_MAX_PORTS; p++) {
		uint8_t stbuf[4] = {0};
		if (!usb_ctrl_xfer_locked(hub->slot_id, &hub->ep0_ring,
		    xhci_trb_hub_get_port_status(p), stbuf, sizeof(stbuf), true, NULL)) {
			break;
		}
		uint16_t pstat = usb_msc_le16(stbuf);
		uint16_t pchg = usb_msc_le16(stbuf + 2);
		uint8_t child_slot = hub->hub_child_slot[p - 1u];

		if ((pchg & USB_HUB_CHG_CONNECTION) != 0) {
			(void)usb_ctrl_xfer_locked(hub->slot_id, &hub->ep0_ring,
			    xhci_trb_hub_clear_port_feature(p, USB_HUB_FEAT_C_PORT_CONN),
			    NULL, 0u, false, NULL);
		}
		if ((pchg & USB_HUB_CHG_ENABLE) != 0) {
			(void)usb_ctrl_xfer_locked(hub->slot_id, &hub->ep0_ring,
			    xhci_trb_hub_clear_port_feature(p, USB_HUB_FEAT_C_PORT_ENABLE),
			    NULL, 0u, false, NULL);
		}
		if ((pchg & USB_HUB_CHG_OVER_CURRENT) != 0) {
			(void)usb_ctrl_xfer_locked(hub->slot_id, &hub->ep0_ring,
			    xhci_trb_hub_clear_port_feature(p, USB_HUB_FEAT_C_PORT_OC),
			    NULL, 0u, false, NULL);
		}

		bool connected = (pstat & USB_HUB_STAT_CONNECTION) != 0;
		bool enabled = (pstat & USB_HUB_STAT_ENABLE) != 0;
		if (child_slot != 0 && (!connected || !enabled || (pchg & USB_HUB_CHG_CONNECTION))) {
			hakios_say("usbhost: hub detach slot=%u port=%u child=%u status=%04x change=%04x\n",
			    hub->slot_id, p, child_slot, pstat, pchg);
		}
		if (!connected) {
			hub->hub_port_fail[p - 1u] = 0;
			if (child_slot != 0) {
				hub->hub_child_slot[p - 1u] = 0;
				usb_detach_slot_locked(child_slot);
			}
			continue;
		}
		if (child_slot != 0) {
			if (!enabled || (pchg & USB_HUB_CHG_CONNECTION) != 0) {
				hub->hub_child_slot[p - 1u] = 0;
				usb_detach_slot_locked(child_slot);
			} else {
				continue;
			}
		}
		if (hub->hub_port_fail[p - 1u] >= 3u) {
			continue;
		}

		/* Reset hub port and wait for enable. */
		if (!usb_ctrl_xfer_locked(hub->slot_id, &hub->ep0_ring,
		    xhci_trb_hub_set_port_feature(p, USB_HUB_FEAT_PORT_RESET),
		    NULL, 0u, false, NULL)) {
			hub->hub_port_fail[p - 1u]++;
			continue;
		}
		bool reset_ok = false;
		uint16_t after_stat = 0;
		for (unsigned ms = 0; ms < 300u; ms += 10u) {
			delay_for_interval(10u, NSEC_PER_MSEC);
			if (!usb_ctrl_xfer_locked(hub->slot_id, &hub->ep0_ring,
			    xhci_trb_hub_get_port_status(p), stbuf, sizeof(stbuf), true, NULL)) {
				break;
			}
			after_stat = usb_msc_le16(stbuf);
			if ((after_stat & USB_HUB_STAT_RESET) == 0 && (after_stat & USB_HUB_STAT_ENABLE) != 0) {
				reset_ok = true;
				break;
			}
		}
		(void)usb_ctrl_xfer_locked(hub->slot_id, &hub->ep0_ring,
		    xhci_trb_hub_clear_port_feature(p, USB_HUB_FEAT_C_PORT_RESET),
		    NULL, 0u, false, NULL);
		if (!reset_ok) {
			hub->hub_port_fail[p - 1u]++;
			continue;
		}
		delay_for_interval(25u, NSEC_PER_MSEC);

		uint8_t child_speed = usb_hub_port_speed(after_stat);
		struct xhci_dev_route route = {
			.root_port = hub->route.root_port,
			.speed = child_speed,
			.route_str = xhci_route_append(hub->route.route_str, hub->depth, p),
		};
		if (child_speed == XHCI_SPEED_LOW || child_speed == XHCI_SPEED_FULL) {
			if (hub->route.speed == XHCI_SPEED_HIGH) {
				route.tt_hub_slot = hub->slot_id;
				route.tt_port = p;
				route.mtt = hub->route.mtt;
			} else {
				route.tt_hub_slot = hub->route.tt_hub_slot;
				route.tt_port = hub->route.tt_port;
				route.mtt = hub->route.mtt;
			}
		}
		uint8_t new_slot = usb_enumerate_device_locked(&route, hub->slot_id, p,
		    (uint8_t)(hub->depth + 1u));
		if (new_slot != 0) {
			hub->hub_child_slot[p - 1u] = new_slot;
			hub->hub_port_fail[p - 1u] = 0;
		} else {
			hub->hub_port_fail[p - 1u]++;
		}
	}
}

static void
usb_dispatch_mouse_pkt_locked(struct usb_slot_dev *d, const uint8_t *pkt, size_t got)
{
	struct usb_hid_mouse_layout mlayout = d->mouse_layout;
	uint8_t prev_btn = d->mouse_buttons;
	struct usb_hid_mouse_event mev = mlayout.found ?
	    usb_hid_mouse_parse_report_layout(&mlayout, pkt, got) :
	    usb_hid_mouse_parse_report(pkt, got, d->mouse_report_id, d->mouse_xy_16bit);
	if (mev.valid) {
		d->mouse_buttons = mev.buttons;
		bool moved = (mev.dx != 0 || mev.dy != 0 || mev.buttons != prev_btn);
		bool scrolled = (mev.wheel != 0 || mev.pan != 0);
		if (moved || scrolled) {
			lck_mtx_unlock(&usb_xhci_lock);
			if (moved) {
				hakios_touch_post(HAKIOS_MOUSE_MOVE, mev.buttons,
				    usb_mouse_encode_delta(mev.dx),
				    usb_mouse_encode_delta(mev.dy));
			}
			if (scrolled) {
				hakios_touch_post(HAKIOS_MOUSE_SCROLL, mev.buttons,
				    usb_mouse_encode_delta(mev.pan),
				    usb_mouse_encode_delta(mev.wheel));
			}
			lck_mtx_lock(&usb_xhci_lock);
		}
	}
}

static void
usb_detach_slot_from_parent_locked(uint8_t slot_id)
{
	struct usb_slot_dev *d = usb_find_slot_locked(slot_id);
	if (d == NULL) {
		return;
	}
	if (d->parent_slot == 0) {
		for (uint8_t p = 0; p < 8u; p++) {
			if (usb_root_port_slot[p] == slot_id) {
				usb_root_port_slot[p] = 0;
			}
		}
	} else {
		struct usb_slot_dev *hub = usb_find_slot_locked(d->parent_slot);
		if (hub != NULL && hub->is_hub) {
			for (unsigned p = 0; p < USB_HUB_MAX_PORTS; p++) {
				if (hub->hub_child_slot[p] == slot_id) {
					hub->hub_child_slot[p] = 0;
				}
			}
		}
	}
	usb_detach_slot_locked(slot_id);
}

static void
usb_arm_and_dispatch_hid_locked(void)
{
	/* Collect ready HID reports under lock, then dispatch to /dev/hakios-touch outside lock. */
	for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
		struct usb_slot_dev *d = &usb_devs[i];
		if (!d->active) {
			continue;
		}
		if (d->has_kbd && d->kbd_halted) {
			d->kbd_halted = false;
			if (d->kbd_err_count >= 5u ||
			    !usb_reset_halted_ep_locked(d->slot_id, d->kbd_dci, &d->kbd_ring,
			    d->kbd_ep_addr, d->kbd_stall)) {
				usb_detach_slot_from_parent_locked(d->slot_id);
				continue;
			}
		}
		if (d->has_mouse && !d->mouse_shared_ep && d->mouse_halted) {
			d->mouse_halted = false;
			if (d->mouse_err_count >= 5u ||
			    !usb_reset_halted_ep_locked(d->slot_id, d->mouse_dci, &d->mouse_ring,
			    d->mouse_ep_addr, d->mouse_stall)) {
				usb_detach_slot_from_parent_locked(d->slot_id);
				continue;
			}
		}
		if (d->has_consumer && !d->consumer_shared_ep && d->consumer_halted) {
			d->consumer_halted = false;
			if (d->consumer_err_count >= 5u ||
			    !usb_reset_halted_ep_locked(d->slot_id, d->consumer_dci, &d->consumer_ring,
			    d->consumer_ep_addr, d->consumer_stall)) {
				usb_detach_slot_from_parent_locked(d->slot_id);
				continue;
			}
		}
		if (d->has_kbd && !d->kbd_pending) {
			uint32_t buf_off = USB_SLOT_HID_BUF_OFF(i, 0u);
			uint32_t ring_off = USB_SLOT_RING_OFF(i, 1u);
			memset((void *)(usb_dma_va + buf_off), 0, d->kbd_mps);
			usb_dma_sync(buf_off, d->kbd_mps);
			if (xhci_ring_push(&d->kbd_ring,
			    xhci_trb_normal(usb_dma_pa + buf_off, d->kbd_mps, true))) {
				usb_dma_sync(ring_off, USB_RING_TRBS * sizeof(struct xhci_trb));
				usb_ring_doorbell(d->slot_id, d->kbd_dci);
				d->kbd_pending = true;
			}
		}
		if (d->has_mouse && !d->mouse_shared_ep && !d->mouse_pending) {
			uint32_t buf_off = USB_SLOT_HID_BUF_OFF(i, 1u);
			uint32_t ring_off = USB_SLOT_RING_OFF(i, 2u);
			memset((void *)(usb_dma_va + buf_off), 0, d->mouse_mps);
			usb_dma_sync(buf_off, d->mouse_mps);
			if (xhci_ring_push(&d->mouse_ring,
			    xhci_trb_normal(usb_dma_pa + buf_off, d->mouse_mps, true))) {
				usb_dma_sync(ring_off, USB_RING_TRBS * sizeof(struct xhci_trb));
				usb_ring_doorbell(d->slot_id, d->mouse_dci);
				d->mouse_pending = true;
			}
		}
		if (d->has_consumer && !d->consumer_shared_ep && !d->consumer_pending) {
			uint32_t buf_off = USB_SLOT_HID_BUF_OFF(i, 0u) + 256u;
			uint32_t ring_off = USB_SLOT_RING_OFF(i, 3u);
			memset((void *)(usb_dma_va + buf_off), 0, d->consumer_mps);
			usb_dma_sync(buf_off, d->consumer_mps);
			if (xhci_ring_push(&d->consumer_ring,
			    xhci_trb_normal(usb_dma_pa + buf_off, d->consumer_mps, true))) {
				usb_dma_sync(ring_off, USB_RING_TRBS * sizeof(struct xhci_trb));
				usb_ring_doorbell(d->slot_id, d->consumer_dci);
				d->consumer_pending = true;
			}
		}
	}

	usb_pump_events_locked();

	for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
		struct usb_slot_dev *d = &usb_devs[i];
		if (!d->active) {
			continue;
		}
		if (d->has_kbd && d->kbd_ready) {
			uint8_t pkt[64];
			size_t got = d->kbd_got;
			struct usb_hid_kbd_layout klayout = d->kbd_layout;
			struct usb_hid_kbd_state st = d->kbd_state;
			bool shared_mouse = d->has_mouse && d->mouse_shared_ep;
			bool shared_cons = d->has_consumer && d->consumer_shared_ep &&
			    d->consumer_ep_addr == d->kbd_ep_addr;
			struct usb_hid_consumer_layout clayout = d->consumer_layout;
			struct usb_hid_consumer_state cst = d->consumer_state;
			memcpy(pkt, d->kbd_last_pkt, got);
			d->kbd_ready = false;

			lck_mtx_unlock(&usb_xhci_lock);
			if (klayout.found) {
				usb_hid_kbd_process_report_layout(&st, &klayout, pkt, got, usb_post_key_cb, NULL);
			} else if (got >= 8u) {
				usb_hid_kbd_process_report_id(&st, pkt, got, d->kbd_report_id, usb_post_key_cb, NULL);
			}
			if (shared_cons) {
				usb_hid_consumer_process_report(&cst, &clayout, pkt, got, usb_post_key_cb, NULL);
			}
			lck_mtx_lock(&usb_xhci_lock);
			if (d->active && d->has_kbd) {
				d->kbd_state = st;
			}
			if (d->active && shared_cons) {
				d->consumer_state = cst;
			}
			if (d->active && shared_mouse) {
				usb_dispatch_mouse_pkt_locked(d, pkt, got);
			}
		}
		if (d->active && d->has_kbd) {
			uint32_t want_leds = hakios_kbd_leds_get();
			if (want_leds != d->kbd_applied_leds) {
				uint8_t led_buf[9];
				size_t plen = usb_hid_build_led_report(&d->kbd_led_desc, (uint8_t)want_leds, led_buf);
				if (plen > 0) {
					bool ok = usb_ctrl_xfer_locked(d->slot_id, &d->ep0_ring,
					    xhci_trb_hid_set_report(d->kbd_led_iface, USB_HID_REPORT_TYPE_OUTPUT,
					        d->kbd_led_desc.report_id, (uint16_t)plen),
					    led_buf, (uint16_t)plen, false, NULL);
					if (!ok && d->kbd_led_desc.report_id != 0 && plen > 1u) {
						(void)usb_ctrl_xfer_locked(d->slot_id, &d->ep0_ring,
						    xhci_trb_hid_set_report(d->kbd_led_iface, USB_HID_REPORT_TYPE_OUTPUT,
						        0u, (uint16_t)(plen - 1u)),
						    led_buf + 1, (uint16_t)(plen - 1u), false, NULL);
					}
				}
				d->kbd_applied_leds = want_leds;
			}
		}
		if (d->active && d->has_mouse && !d->mouse_shared_ep && d->mouse_ready) {
			uint8_t pkt[64];
			size_t got = d->mouse_got;
			bool shared_cons = d->has_consumer && d->consumer_shared_ep &&
			    d->consumer_ep_addr == d->mouse_ep_addr;
			struct usb_hid_consumer_layout clayout = d->consumer_layout;
			struct usb_hid_consumer_state cst = d->consumer_state;
			memcpy(pkt, d->mouse_last_pkt, got);
			d->mouse_ready = false;

			usb_dispatch_mouse_pkt_locked(d, pkt, got);
			if (d->active && shared_cons) {
				lck_mtx_unlock(&usb_xhci_lock);
				usb_hid_consumer_process_report(&cst, &clayout, pkt, got, usb_post_key_cb, NULL);
				lck_mtx_lock(&usb_xhci_lock);
				if (d->active && d->has_consumer) {
					d->consumer_state = cst;
				}
			}
		}
		if (d->active && d->has_consumer && !d->consumer_shared_ep && d->consumer_ready) {
			uint8_t pkt[64];
			size_t got = d->consumer_got;
			struct usb_hid_consumer_layout clayout = d->consumer_layout;
			struct usb_hid_consumer_state cst = d->consumer_state;
			memcpy(pkt, d->consumer_last_pkt, got);
			d->consumer_ready = false;

			lck_mtx_unlock(&usb_xhci_lock);
			usb_hid_consumer_process_report(&cst, &clayout, pkt, got, usb_post_key_cb, NULL);
			lck_mtx_lock(&usb_xhci_lock);
			if (d->active && d->has_consumer) {
				d->consumer_state = cst;
			}
		}
	}
}

/* ---- USB30_PRIM + SNPS Femto V1 PHY0 + xHCI Start & Teardown ---------------------------------- */

static void
usbhost_phy_delay_ms(unsigned ms)
{
	delay_for_interval(ms, NSEC_PER_MSEC);
}

static void
usbhost_init_phy0(void)
{
	/* Reset primary SNPS Femto V1 HS USB2 PHY0 via GCC_QUSB2PHY_PRIM_BCR, then init with nabu DT overrides. */
	wr(gcc_base + GCC_QUSB2PHY_PRIM_BCR, GCC_BCR_BLK_ARES);
	delay_for_interval(1u, NSEC_PER_MSEC);
	wr(gcc_base + GCC_QUSB2PHY_PRIM_BCR, 0);
	delay_for_interval(1u, NSEC_PER_MSEC);

	struct dwc3_mmio phy_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &phy0_base };
	(void)snps_femto_hsphy_init_ovrd(&phy_io, NABU_PHY0_OVRD1, NABU_PHY0_OVRD2,
	    phy0_rcal, usbhost_phy_delay_ms);
}

static bool
usbhost_start_controller(void)
{
	if (!usb0_owned_by_kernel || gcc_base == 0 || phy0_base == 0 || usb0_base == 0) {
		return false;
	}
	struct dwc3_mmio gcc_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &gcc_base };
	struct dwc3_mmio usb0_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &usb0_base };

	/* Snapshot UEFI peripheral registers if GCC_USB30_PRIM was already running. */
	if (!dwc3_saved_valid && gcc_usb30_prim_powered(&gcc_io, NULL, NULL)) {
		dwc3_saved_qscratch = rd(usb0_base + QSCRATCH_GENERAL_CFG);
		dwc3_saved_gctl = rd(usb0_base + DWC3_GCTL);
		dwc3_saved_phycfg = rd(usb0_base + DWC3_GUSB2PHYCFG0);
		dwc3_saved_gfladj = rd(usb0_base + DWC3_GFLADJ);
		dwc3_saved_valid = true;
	}

	if (!gcc_usb30_prim_enable(&gcc_io, 10000u)) {
		uint32_t gdscr = 0, master = 0;
		(void)gcc_usb30_prim_powered(&gcc_io, &gdscr, &master);
		hakios_say("usbhost: GCC USB30_PRIM enable failed (gdscr=0x%08x master=0x%08x)\n",
		    gdscr, master);
		return false;
	}

	dwc3_saved_guctl1 = rd(usb0_base + DWC3_GUCTL1);
	dwc3_saved_hs_phy_ctrl = rd(usb0_base + QSCRATCH_HS_PHY_CTRL);
	dwc3_saved_ss_phy_ctrl = rd(usb0_base + QSCRATCH_SS_PHY_CTRL);
	uint32_t initial_id = rd(usb0_base + DWC3_GSNPSID);
	uint32_t version_type = 0;
	dwc3_saved_guctl3_valid = false;
	if ((initial_id & DWC3_GSNPSID_MASK) == DWC3_GSNPSID_DWC31) {
		version_type = rd(usb0_base + DWC3_VER_TYPE);
		dwc3_saved_guctl3_valid = dwc31_usb20_retry_quirk(initial_id,
		    rd(usb0_base + DWC3_VER_NUMBER), version_type);
		if (dwc3_saved_guctl3_valid) {
			dwc3_saved_guctl3 = rd(usb0_base + DWC3_GUCTL3);
		}
	}
	phy0_saved_vbus_valid = dwc3_saved_valid;
	if (phy0_saved_vbus_valid) {
		phy0_saved_common1 = rd(phy0_base + SNPS_HSPHY_CTRL_COMMON1);
		phy0_saved_ctrl1 = rd(phy0_base + SNPS_HSPHY_CTRL1);
	}
	dwc3_host_configured = true;
	usbhost_init_phy0();

	/* Route UTMI clock to PIPE3 so HS-only OTG host works cleanly without SS QMP PHY. */
	dwc3_qcom_select_utmi_clk(&usb0_io, usbhost_phy_delay_ms);
	delay_for_interval(1u, NSEC_PER_MSEC);

	/* DWC3 core soft reset after PHY init (Linux dwc3_core_soft_reset). */
	wr(usb0_base + DWC3_GCTL, rd(usb0_base + DWC3_GCTL) | DWC3_GCTL_CORESOFTRESET);
	wr(usb0_base + DWC3_GUSB2PHYCFG0, rd(usb0_base + DWC3_GUSB2PHYCFG0) | DWC3_GUSB2PHYCFG_PHYSOFTRST);
	wr(usb0_base + DWC3_GUSB3PIPECTL0, rd(usb0_base + DWC3_GUSB3PIPECTL0) | DWC3_GUSB3PIPECTL_PHYSOFTRST);
	delay_for_interval(5u, NSEC_PER_MSEC);
	wr(usb0_base + DWC3_GUSB2PHYCFG0, rd(usb0_base + DWC3_GUSB2PHYCFG0) & ~DWC3_GUSB2PHYCFG_PHYSOFTRST);
	wr(usb0_base + DWC3_GUSB3PIPECTL0, rd(usb0_base + DWC3_GUSB3PIPECTL0) & ~DWC3_GUSB3PIPECTL_PHYSOFTRST);
	delay_for_interval(5u, NSEC_PER_MSEC);
	wr(usb0_base + DWC3_GCTL, rd(usb0_base + DWC3_GCTL) & ~DWC3_GCTL_CORESOFTRESET);
	delay_for_interval(2u, NSEC_PER_MSEC);

	wr(usb0_base + QSCRATCH_HS_PHY_CTRL,
	    rd(usb0_base + QSCRATCH_HS_PHY_CTRL) & ~QSCRATCH_HS_VBUS_OVERRIDE);
	wr(usb0_base + QSCRATCH_SS_PHY_CTRL,
	    rd(usb0_base + QSCRATCH_SS_PHY_CTRL) & ~QSCRATCH_SS_PWR_PRESENT);
	(void)rd(usb0_base + QSCRATCH_SS_PHY_CTRL);
	uint32_t snpsid = 0;
	if (!dwc3_set_host_mode(&usb0_io, false, &snpsid)) {
		hakios_say("usbhost: DWC3 host mode switch failed (GSNPSID=0x%08x)\n", snpsid);
		return false;
	}
	wr(usb0_base + DWC3_GCTL,
	    (rd(usb0_base + DWC3_GCTL) & ~DWC3_GCTL_SCALEDOWN_MASK) | DWC3_GCTL_DSBLCLKGTNG);
	wr(usb0_base + DWC3_GFLADJ,
	    (dwc3_saved_valid && dwc3_saved_gfladj != 0) ? dwc3_saved_gfladj : DWC3_GFLADJ_SM8150_DEFAULT);
	uint32_t phycfg = rd(usb0_base + DWC3_GUSB2PHYCFG0);
	phycfg &= ~(DWC3_GUSB2PHYCFG_SUSPHY | DWC3_GUSB2PHYCFG_ENBLSLPM |
	    DWC3_GUSB2PHYCFG_PHYIF | DWC3_GUSB2PHYCFG_USBTRDTIM_MASK);
	phycfg |= (9u << DWC3_GUSB2PHYCFG_USBTRDTIM_SHIFT);
	wr(usb0_base + DWC3_GUSB2PHYCFG0, phycfg);
	uint32_t revision = 0;
	if ((snpsid & DWC3_GSNPSID_MASK) == DWC3_GSNPSID_DWC31) {
		revision = rd(usb0_base + DWC3_VER_NUMBER);
		uint32_t guctl1 = rd(usb0_base + DWC3_GUCTL1);
		uint32_t host_guctl1 = dwc31_hs_host_guctl1(guctl1, revision);
		if (host_guctl1 != guctl1) {
			wr(usb0_base + DWC3_GUCTL1, host_guctl1);
		}
	}
	delay_for_interval(1u, NSEC_PER_MSEC);

	if (!xhci_reset_and_probe(&usb0_io, false, 10000u, &usb_xhci)) {
		hakios_say("usbhost: xHCI reset/probe failed on USB30_PRIM\n");
		return false;
	}
	if (dwc3_saved_guctl3_valid) {
		wr(usb0_base + DWC3_GUCTL3,
		    rd(usb0_base + DWC3_GUCTL3) | DWC31_GUCTL3_USB20_RETRY_DISABLE);
	}

	/* Lazily allocate 160 KiB contiguous DMA arena (< 4 GiB) on first OTG session. */
	if (usb_dma_va == 0) {
		if (kmem_alloc_contig(kernel_map, &usb_dma_va, USB_DMA_TOTAL_SIZE, PAGE_MASK,
		    (0xffffffffull >> PAGE_SHIFT), 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
		    VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
			hakios_say("usbhost: DMA arena allocation failed\n");
			return false;
		}
		usb_dma_pa = kvtophys(usb_dma_va);
	} else {
		memset((void *)usb_dma_va, 0, USB_DMA_TOTAL_SIZE);
	}

	/* Allocate xHCI scratchpad buffers if requested by HCSPARAMS2. */
	uint32_t hcs2 = rd(usb0_base + XHCI_CAP_HCSPARAMS2);
	uint32_t max_sp = (((hcs2 >> 21) & 0x1fu) << 5) | ((hcs2 >> 27) & 0x1fu);
	if (max_sp > 0 && usb_scratch_va == 0) {
		size_t sp_bytes = (size_t)(max_sp + 1u) * PAGE_SIZE;
		if (kmem_alloc_contig(kernel_map, &usb_scratch_va, sp_bytes, PAGE_MASK,
		    (0xffffffffull >> PAGE_SHIFT), 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
		    VM_KERN_MEMORY_IOKIT) == KERN_SUCCESS) {
			usb_scratch_pa = kvtophys(usb_scratch_va);
			usb_scratch_pages = max_sp;
			uint64_t *arr = (uint64_t *)usb_scratch_va;
			for (uint32_t i = 0; i < max_sp; i++) {
				arr[i] = usb_scratch_pa + (uint64_t)(i + 1u) * PAGE_SIZE;
			}
			FlushPoC_DcacheRegion(usb_scratch_va, sp_bytes);
		}
	}

	uint64_t *dcbaa = (uint64_t *)(usb_dma_va + USB_DMA_DCBAA_OFF);
	if (usb_scratch_pages > 0) {
		dcbaa[0] = usb_scratch_pa;
	}

	xhci_ring_init(&usb_cmd_ring, (struct xhci_trb *)(usb_dma_va + USB_DMA_CMD_RING_OFF),
	    usb_dma_pa + USB_DMA_CMD_RING_OFF, USB_RING_TRBS);
	xhci_event_ring_init(&usb_evt_ring, (struct xhci_trb *)(usb_dma_va + USB_DMA_EVT_RING_OFF),
	    usb_dma_pa + USB_DMA_EVT_RING_OFF, USB_EVT_RING_TRBS);

	struct xhci_erst_entry *erst = (struct xhci_erst_entry *)(usb_dma_va + USB_DMA_ERST_OFF);
	erst[0].base = usb_dma_pa + USB_DMA_EVT_RING_OFF;
	erst[0].size = USB_EVT_RING_TRBS;
	erst[0].rsvd = 0;
	usb_dma_sync(0u, USB_DMA_DEV_CTX_BASE);

	uint32_t op = usb_xhci.caplength;
	uint32_t rt = usb_xhci.rtsoff;
	uint32_t max_slots = usb_xhci.max_slots > USB_MAX_SLOTS ? USB_MAX_SLOTS : usb_xhci.max_slots;
	wr(usb0_base + op + XHCI_OP_CONFIG, max_slots);
	wr(usb0_base + op + XHCI_OP_DCBAAP_LO, (uint32_t)(usb_dma_pa + USB_DMA_DCBAA_OFF));
	wr(usb0_base + op + XHCI_OP_DCBAAP_HI, (uint32_t)((usb_dma_pa + USB_DMA_DCBAA_OFF) >> 32));

	uint64_t crcr = (usb_dma_pa + USB_DMA_CMD_RING_OFF) | 1ull;
	wr(usb0_base + op + XHCI_OP_CRCR_LO, (uint32_t)crcr);
	wr(usb0_base + op + XHCI_OP_CRCR_HI, (uint32_t)(crcr >> 32));

	wr(usb0_base + rt + XHCI_IR0_ERSTSZ, 1u);
	uint64_t erdp = usb_dma_pa + USB_DMA_EVT_RING_OFF;
	wr(usb0_base + rt + XHCI_IR0_ERDP_LO, (uint32_t)erdp);
	wr(usb0_base + rt + XHCI_IR0_ERDP_HI, (uint32_t)(erdp >> 32));
	uint64_t erstba = usb_dma_pa + USB_DMA_ERST_OFF;
	wr(usb0_base + rt + XHCI_IR0_ERSTBA_LO, (uint32_t)erstba);
	wr(usb0_base + rt + XHCI_IR0_ERSTBA_HI, (uint32_t)(erstba >> 32));
	wr(usb0_base + rt + XHCI_IR0_IMOD, 0u);
	wr(usb0_base + rt + XHCI_IR0_IMAN, XHCI_IMAN_IP | XHCI_IMAN_IE);

	wr(usb0_base + op + XHCI_OP_USBCMD, XHCI_CMD_RUN | XHCI_CMD_INTE);
	for (unsigned i = 0; i < 1000u; i++) {
		if ((rd(usb0_base + op + XHCI_OP_USBSTS) & XHCI_STS_HCH) == 0) {
			break;
		}
		delay_for_interval(1u, NSEC_PER_MSEC);
	}
	if ((rd(usb0_base + op + XHCI_OP_USBSTS) & XHCI_STS_HCH) != 0) {
		wr(usb0_base + op + XHCI_OP_USBCMD, 0u);
		hakios_say("usbhost: xHCI failed to leave halted state\n");
		return false;
	}

	for (uint8_t p = 0; p < usb_xhci.max_ports && p < 8u; p++) {
		uint32_t portsc = rd(usb0_base + op + XHCI_OP_PORTSC(p));
		if ((portsc & XHCI_PORTSC_PP) == 0) {
			wr(usb0_base + op + XHCI_OP_PORTSC(p),
			    xhci_portsc_neutral(portsc) | XHCI_PORTSC_PP);
		}
		usb_root_port_slot[p] = 0;
		usb_root_port_fail[p] = 0;
		usb_root_port_stable_since[p] = 0;
	}

	memset(usb_devs, 0, sizeof(usb_devs));
	usb_cmd_ev_ready = false;
	usb_sync_ev_ready = false;
	usb_sync_slot = 0;
	usb_sync_dci = 0;
	usb_xhci_failed = false;
	usb_event_batch_max = 0;
	usb_event_ring_full = 0;
	usb_host_event_cc = 0;
	usb_uac_blocked = false;
	usb_uac_fallback_pending = false;
	usb_uac_order = 0;
	usb_xhci_running = true;
	sysctl_usbhost_active = 1u;
	usb_refresh_sysctl_counts_locked();

	static uint64_t next_hs_setup_log_us;
	uint64_t now = now_us();
	if (now >= next_hs_setup_log_us) {
		hakios_say("usbhost: HS setup rcal=%08x rtune=%08x tune=%02x/%02x rev=%08x guctl1=%08x phycfg=%08x\n",
		    phy0_rcal == UINT32_MAX ? UINT32_MAX : phy0_rcal & SM8150_USB0_PHY_RCAL_MASK,
		    rd(phy0_base + SNPS_HSPHY_RTUNE_SEL), rd(phy0_base + SNPS_HSPHY_PARAM_OVRD1),
		    rd(phy0_base + SNPS_HSPHY_PARAM_OVRD2), revision, rd(usb0_base + DWC3_GUCTL1),
		    rd(usb0_base + DWC3_GUSB2PHYCFG0));
		hakios_say("usbhost: HS retry type=%08x quirk=%u guctl3=%08x imod=%08x gctl=%08x scratch=%08x/%08x->%08x/%08x\n",
		    version_type, (unsigned)dwc3_saved_guctl3_valid,
		    dwc3_saved_guctl3_valid ? rd(usb0_base + DWC3_GUCTL3) : 0u,
		    rd(usb0_base + rt + XHCI_IR0_IMOD), rd(usb0_base + DWC3_GCTL),
		    dwc3_saved_hs_phy_ctrl, dwc3_saved_ss_phy_ctrl,
		    rd(usb0_base + QSCRATCH_HS_PHY_CTRL), rd(usb0_base + QSCRATCH_SS_PHY_CTRL));
		next_hs_setup_log_us = now + 1000000u;
	}
	hakios_say("usbhost: USB30_PRIM xHCI active (GSNPSID=0x%08x v%x.%02x slots=%u ports=%u csz=%u sp=%u)\n",
	    snpsid, usb_xhci.hciversion >> 8, usb_xhci.hciversion & 0xffu, max_slots,
	    usb_xhci.max_ports, (usb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) ? 64u : 32u,
	    usb_scratch_pages);
	return true;
}

static void
usbhost_restore_dwc3(bool reset_phy)
{
	if (!dwc3_host_configured) {
		return;
	}
	if (reset_phy) {
		usbhost_init_phy0();
	}
	if (phy0_saved_vbus_valid) {
		uint32_t cfg = rd(phy0_base + SNPS_HSPHY_CFG0);
		wr(phy0_base + SNPS_HSPHY_CFG0, cfg | SNPS_HSPHY_CMN_CTRL_OVRD_EN);
		wr(phy0_base + SNPS_HSPHY_CTRL_COMMON1,
		    (rd(phy0_base + SNPS_HSPHY_CTRL_COMMON1) & ~SNPS_HSPHY_VBUSVLDEXTSEL0) |
		    (phy0_saved_common1 & SNPS_HSPHY_VBUSVLDEXTSEL0));
		wr(phy0_base + SNPS_HSPHY_CTRL1,
		    (rd(phy0_base + SNPS_HSPHY_CTRL1) & ~SNPS_HSPHY_VBUSVLDEXT0) |
		    (phy0_saved_ctrl1 & SNPS_HSPHY_VBUSVLDEXT0));
		wr(phy0_base + SNPS_HSPHY_CFG0, cfg);
	}
	if (dwc3_saved_valid) {
		wr(usb0_base + QSCRATCH_GENERAL_CFG, dwc3_saved_qscratch);
	}
	if (reset_phy) {
		wr(usb0_base + DWC3_GCTL, rd(usb0_base + DWC3_GCTL) | DWC3_GCTL_CORESOFTRESET);
		delay_for_interval(2u, NSEC_PER_MSEC);
		wr(usb0_base + DWC3_GCTL, rd(usb0_base + DWC3_GCTL) & ~DWC3_GCTL_CORESOFTRESET);
		delay_for_interval(2u, NSEC_PER_MSEC);
	}
	wr(usb0_base + DWC3_GUCTL1, dwc3_saved_guctl1);
	wr(usb0_base + QSCRATCH_HS_PHY_CTRL, dwc3_saved_hs_phy_ctrl);
	wr(usb0_base + QSCRATCH_SS_PHY_CTRL, dwc3_saved_ss_phy_ctrl);
	if (dwc3_saved_guctl3_valid) {
		wr(usb0_base + DWC3_GUCTL3, dwc3_saved_guctl3);
		dwc3_saved_guctl3_valid = false;
	}
	if (dwc3_saved_valid) {
		wr(usb0_base + DWC3_GUSB2PHYCFG0, dwc3_saved_phycfg);
		wr(usb0_base + DWC3_GFLADJ, dwc3_saved_gfladj);
		wr(usb0_base + DWC3_GCTL, dwc3_saved_gctl);
	}
	struct dwc3_mmio usb0_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &usb0_base };
	if (!dwc3_set_device_mode(&usb0_io)) {
		hakios_say("usbhost: DWC3 device mode restore failed\n");
		return;
	}
	dwc3_host_configured = false;
}

static void
usbhost_stop_controller_locked(void)
{
	/* Detach every active device (and remove any /dev/usb* nodes + release held keys). */
	for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
		if (usb_devs[i].active) {
			usb_detach_slot_locked((uint8_t)(i + 1u));
		}
	}
	for (unsigned i = 0; i < USB_MSC_MAX_DISKS; i++) {
		if (usb_disks[i].online) {
			usb_msc_detach_locked((int)i);
		}
	}
	memset(usb_root_port_slot, 0, sizeof(usb_root_port_slot));
	memset(usb_root_port_fail, 0, sizeof(usb_root_port_fail));
	memset(usb_root_port_stable_since, 0, sizeof(usb_root_port_stable_since));

	bool stopped = !dwc3_host_configured;
	if (dwc3_host_configured && usb0_base != 0) {
		uint32_t op = rd(usb0_base) & 0xffu;
		if (op >= 0x20u && op != 0xffu) {
			wr(usb0_base + op + XHCI_OP_USBCMD, 0u);
			for (unsigned i = 0; i < 200u; i++) {
				uint32_t status = rd(usb0_base + op + XHCI_OP_USBSTS);
				if (status != UINT32_MAX && (status & XHCI_STS_HCH) != 0) {
					wr(usb0_base + op + XHCI_OP_USBCMD, XHCI_CMD_HCRST);
					for (unsigned j = 0; j < 200u; j++) {
						if ((rd(usb0_base + op + XHCI_OP_USBCMD) & XHCI_CMD_HCRST) == 0) {
							stopped = true;
							break;
						}
						delay_for_interval(1u, NSEC_PER_MSEC);
					}
					break;
				}
				delay_for_interval(1u, NSEC_PER_MSEC);
			}
		}
	}
	usb_xhci_running = false;
	sysctl_usbhost_active = 0u;
	usb_refresh_sysctl_counts_locked();

	/* Restore DWC3 peripheral mode + clean PHY0 so UEFI UsbDeviceDxe (usbnet/fastboot) can resume. */
	if (stopped) usbhost_restore_dwc3(true);
	else hakios_say("usbhost: xHCI stop failed; retaining USB0\n");
}

/* ---- USB Host Worker Thread (Hot-Plug + Hubs + HID Polling) ----------------------------------- */

static void
usbhost_worker(void *arg __unused, wait_result_t result __unused)
{
	thread_set_thread_name(current_thread(), "nabu USB host xHCI");
	unsigned hub_tick = 0;
	uint64_t next_power_log_us = 0;

	for (;;) {
		lck_mtx_lock(&usb_state_lock);
		while (!usb_session_wanted) {
			msleep((void *)&usb_session_wanted, &usb_state_lock, PZERO, "usbhost-idle", NULL);
		}
		usb_session_active = true;
		lck_mtx_unlock(&usb_state_lock);

		lck_mtx_lock(&usb_xhci_lock);
		bool started = usbhost_start_controller();
		lck_mtx_unlock(&usb_xhci_lock);

		if (started) {
			while (usb_session_wanted) {
				bool any_hid = false;
				bool any_uac = false;
				uint32_t uac_done = 0;
				uint16_t uac_gain_q15 = USB_UAC_Q15_UNITY;

				uint32_t uac_vol_gen = 0;
				uint32_t uac_vol_below = 0;
				bool uac_muted = false;
				if (sysctl_usbhost_audio > 0u) {
					if (hakios_usb_audio_volume(&uac_vol_below, &uac_muted, &uac_vol_gen)) {
						uac_gain_q15 = usb_uac_db_eighth_to_q15(uac_vol_below, uac_muted);
					}
				}

				lck_mtx_lock(&usb_xhci_lock);
				if (usb_xhci_failed) {
					hakios_say("usbhost: controller recovery failed, waiting for disconnect\n");
					lck_mtx_unlock(&usb_xhci_lock);
					break;
				}
				if (usb_xhci_running) {
					usb_pump_events_locked();
					uint32_t op = usb_xhci.caplength;
					for (uint8_t p = 0; p < usb_xhci.max_ports && p < 8u; p++) {
						uint32_t portsc = rd(usb0_base + op + XHCI_OP_PORTSC(p));
						bool ccs = (portsc & XHCI_PORTSC_CCS) != 0;
						bool ped = (portsc & XHCI_PORTSC_PED) != 0;
						bool csc = (portsc & XHCI_PORTSC_CSC) != 0;
						uint8_t cur_slot = usb_root_port_slot[p];
						if (cur_slot != 0 && (!ccs || !ped || csc)) {
							hakios_say("usbhost: root detach port=%u slot=%u PORTSC=%08x\n", p + 1u, cur_slot, portsc);
							uint64_t now = now_us();
							if (now >= next_power_log_us) {
								usbhost_log_power("root detach");
								hakios_say("usbhost: root link sts=%08x pmsc=%08x phycfg=%08x events=%u full=%u hostcc=%u audio=%u/%u/%u\n",
								    rd(usb0_base + op + XHCI_OP_USBSTS),
								    rd(usb0_base + op + XHCI_OP_PORTPMSC(p)),
								    rd(usb0_base + DWC3_GUSB2PHYCFG0),
								    usb_event_batch_max, usb_event_ring_full, usb_host_event_cc,
								    (unsigned)usb_uac.active, usb_uac.inflight, usb_uac.in_inflight);
								next_power_log_us = now + 1000000u;
							}
						}
						if (!ccs) {
							usb_root_port_fail[p] = 0;
							usb_root_port_stable_since[p] = 0;
							if (cur_slot != 0) {
								usb_root_port_slot[p] = 0;
								usb_detach_slot_locked(cur_slot);
							}
						} else {
							if (cur_slot != 0 && (!ped || csc)) {
								usb_root_port_slot[p] = 0;
								usb_root_port_stable_since[p] = 0;
								usb_detach_slot_locked(cur_slot);
								cur_slot = 0;
							}
							if (cur_slot == 0 && csc) {
								wr(usb0_base + op + XHCI_OP_PORTSC(p),
								    xhci_portsc_neutral(portsc) | XHCI_PORTSC_CSC);
								usb_root_port_fail[p] = 0;
							}
							if (cur_slot == 0 && usb_root_port_fail[p] < 4u &&
							    xhci_root_port_debounced(portsc, now_us(), &usb_root_port_stable_since[p])) {
								usb_root_port_stable_since[p] = 0;
								uint8_t speed = 0;
								if (usb_reset_root_port_locked(p, &speed)) {
									delay_for_interval(25u, NSEC_PER_MSEC);
									struct xhci_dev_route route = {
										.root_port = (uint8_t)(p + 1u),
										.speed = speed,
									};
									uint8_t new_slot = usb_enumerate_device_locked(
									    &route, 0u, (uint8_t)(p + 1u), 0u);
									if (new_slot != 0) {
										usb_root_port_slot[p] = new_slot;
										usb_root_port_fail[p] = 0;
									} else {
										usb_root_port_fail[p]++;
									}
								} else {
									usb_root_port_fail[p]++;
								}
							}
						}
					}

					/* Poll external USB 2.0 hub ports every ~200 ms. */
					unsigned hub_period = usb_uac.active ? 100u : 20u;
					if (++hub_tick >= hub_period) {
						hub_tick = 0;
						for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
							if (usb_devs[i].active && usb_devs[i].is_hub) {
								usb_poll_hub_ports_locked(&usb_devs[i]);
							}
						}
					}

					usb_msc_retry_probe_locked();
					usb_arm_and_dispatch_hid_locked();
					usb_uac_fallback_locked();
					if (usb_uac.active) {
						if (uac_vol_gen != 0u && uac_vol_gen != usb_uac.applied_vol_gen) {
							struct usb_slot_dev *udev = usb_find_slot_locked(usb_uac.slot_id);
							usb_uac.applied_vol_gen = uac_vol_gen;
							bool hw_controls = udev != NULL && !usb_uac_is_cmedia_headset(udev, &usb_uac.stream);
							if (hw_controls && uac_muted != usb_uac.applied_muted) {
								usb_uac.applied_muted = uac_muted;
								usb_uac_apply_fu_mute_locked(udev, &usb_uac.stream, uac_muted);
							}
							if (hw_controls && usb_uac.stream.fu_has_volume) {
								usb_uac.hw_vol_ok = usb_uac_apply_fu_volume_locked(
								    udev, &usb_uac.stream, uac_vol_below, uac_muted);
							}
						}
						uint16_t eff_gain = usb_uac.hw_vol_ok ?
						    (uac_muted ? 0u : USB_UAC_Q15_UNITY) : uac_gain_q15;
						usb_uac_fill_locked(eff_gain);
						uint64_t stats_now = now_us();
						if (stats_now >= usb_uac.next_stats_us) {
							hakios_say("usbhost: UAC 5s slot=%u OUT ok=%u short=%u nonzero=%u underrun=%u missed=%u skipped=%u unmatched=%u IN ok=%u inflight=%u\n",
							    usb_uac.slot_id, usb_uac.out_cc[XHCI_TRB_COMP_SUCCESS],
							    usb_uac.out_cc[XHCI_TRB_COMP_SHORT_PACKET], usb_uac.out_nonzero_done,
							    usb_uac.out_cc[XHCI_TRB_COMP_RING_UNDERRUN],
							    usb_uac.out_cc[XHCI_TRB_COMP_MISSED_SERVICE], usb_uac.out_skipped,
							    usb_uac.out_unmatched, usb_uac.in_done, usb_uac.inflight);
							for (unsigned cc = 0; cc < 256u; cc++) {
								if (usb_uac.out_cc[cc] && cc != XHCI_TRB_COMP_SUCCESS &&
								    cc != XHCI_TRB_COMP_SHORT_PACKET && cc != XHCI_TRB_COMP_RING_UNDERRUN &&
								    cc != XHCI_TRB_COMP_MISSED_SERVICE)
									hakios_say("usbhost: UAC OUT slot=%u cc=%u count=%u\n",
									    usb_uac.slot_id, cc, usb_uac.out_cc[cc]);
							}
							memset(usb_uac.out_cc, 0, sizeof(usb_uac.out_cc));
							usb_uac.out_nonzero_done = 0u;
							usb_uac.out_skipped = 0u;
							usb_uac.out_unmatched = 0u;
							usb_uac.in_done = 0u;
							usb_uac.next_stats_us = stats_now + 5000000u;
						}
						uac_done = usb_uac.completed_frames;
						usb_uac.completed_frames = 0u;
						any_uac = true;
					}
					any_hid = (sysctl_usbhost_kbd > 0 || sysctl_usbhost_mouse > 0);
				}
				lck_mtx_unlock(&usb_xhci_lock);

				if (uac_done > 0u) {
					hakios_usb_audio_period_complete(usb_uac_audio_sink, uac_done);
				}

				delay_for_interval(any_uac ? 2u : (any_hid ? 8u : 40u), NSEC_PER_MSEC);
			}
		}
		lck_mtx_lock(&usb_xhci_lock);
		usbhost_stop_controller_locked();
		lck_mtx_unlock(&usb_xhci_lock);
		while (usb_session_wanted) {
			delay_for_interval(50u, NSEC_PER_MSEC);
		}

		lck_mtx_lock(&usb_state_lock);
		usb_session_active = false;
		wakeup((void *)&usb_session_active);
		lck_mtx_unlock(&usb_state_lock);
	}
}

static void
usbhost_start_session(void)
{
	if (!usb_worker_started) {
		return;
	}
	lck_mtx_lock(&usb_state_lock);
	if (!usb_session_wanted) {
		usb_session_wanted = true;
		wakeup((void *)&usb_session_wanted);
	}
	lck_mtx_unlock(&usb_state_lock);
}

static void
usbhost_stop_session(void)
{
	if (!usb_worker_started) {
		return;
	}
	lck_mtx_lock(&usb_state_lock);
	usb_session_wanted = false;
	while (usb_session_active) {
		msleep((void *)&usb_session_active, &usb_state_lock, PZERO, "usbhost-stop", NULL);
	}
	lck_mtx_unlock(&usb_state_lock);
}

/* ---- PM8150B SPMI, Fast Charging (smb5), Type-C & Passive PD Monitor -------------------------- */

static bool
find_channel(struct pm8150b_chan *ch, uint32_t peripheral)
{
	memset(ch, 0, sizeof(*ch));
	for (uint32_t n = 0; n < arb.channels; n++) {
		if (SPMI_ID_OF(hakios_spmi_channel_map(&arb, n)) == peripheral) {
			ch->index = n;
			ch->owner = hakios_spmi_channel_owner(&arb, n);
			ch->observer = hakios_spmi_observer(&arb, n);
			if (ch->owner == arb.system) {
				ch->write = hakios_spmi_map_write(n);
			}
			ch->found = true;
			return true;
		}
	}
	return false;
}

static bool
read_registers(vm_offset_t observer, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	if (observer == 0) {
		return false;
	}
	for (unsigned attempt = 0; attempt < 3; attempt++) {
		hakios_spmi_lock();
		const char *problem = hakios_spmi_read(observer, reg, bytes, count);
		hakios_spmi_unlock();
		if (problem == NULL) {
			return true;
		}
	}
	return false;
}

static bool
read_typec(struct typec_sample *sample)
{
	uint8_t status[TYPEC_MISC_STATUS - TYPEC_SINK_STATUS + 1];
	if (!read_registers(typec_observer, TYPEC_SINK_STATUS, status, sizeof(status))) {
		return false;
	}
	*sample = (struct typec_sample){
		.sink = status[0],
		.source = status[TYPEC_SOURCE_STATUS - TYPEC_SINK_STATUS],
		.fsm = status[TYPEC_STATE_MACHINE_STATUS - TYPEC_SINK_STATUS],
		.sm = status[TYPEC_SM_STATUS - TYPEC_SINK_STATUS],
		.misc = status[TYPEC_MISC_STATUS - TYPEC_SINK_STATUS],
	};
	return true;
}

static bool
usbhost_source_powered(uint8_t cc)
{
	struct typec_sample sample;
	uint8_t rt, command, config;
	return read_typec(&sample) && (sample.misc & TYPEC_CC2) == cc &&
	    read_registers(dcdc_observer, DCDC_INT_RT_STS, &rt, 1) &&
	    read_registers(dcdc_observer, DCDC_OTG_COMMAND, &command, 1) &&
	    read_registers(dcdc_observer, DCDC_OTG_CONFIG, &config, 1) &&
	    ((config & DCDC_OTG_HW_ENABLE) || (command & DCDC_OTG_ENABLE)) &&
	    usbhost_otg_ramp_ready(typec_port_attachment(sample), sample.misc, sample.sm, true, rt);
}

static void
usbhost_log_power(const char *reason)
{
	uint8_t rt = 0xff, latched = 0xff, cmd = 0xff, cfg[2] = {0xff, 0xff};
	struct typec_sample sample = { .fsm = 0xff, .sm = 0xff, .misc = 0xff };
	(void)read_registers(dcdc_observer, DCDC_INT_RT_STS, &rt, 1);
	(void)read_registers(dcdc_observer, DCDC_INT_LATCHED_STS, &latched, 1);
	(void)read_registers(dcdc_observer, DCDC_OTG_COMMAND, &cmd, 1);
	(void)read_registers(dcdc_observer, DCDC_OTG_LIMIT, cfg, sizeof(cfg));
	(void)read_typec(&sample);
	hakios_say("usbhost: power %s rt=%02x latched=%02x cmd=%02x limit=%02x cfg=%02x fsm=%02x sm=%02x misc=%02x\n",
	    reason, rt, latched, cmd, cfg[0], cfg[1], sample.fsm, sample.sm, sample.misc);
}

static bool
write_register(vm_offset_t writer, uint8_t reg, uint8_t value)
{
	if (writer == 0) {
		return false;
	}
	hakios_spmi_lock();
	const char *problem = hakios_spmi_write(writer, reg, value);
	hakios_spmi_unlock();
	return problem == NULL;
}

static void
usb_typec_configure_debounce(const char *prefix)
{
	uint8_t before, after, mode = 0xff, vconn = 0xff;
	(void)read_registers(typec_observer, TYPEC_MODE_CFG, &mode, 1);
	(void)read_registers(typec_observer, TYPEC_VCONN_CONTROL, &vconn, 1);
	if (!read_registers(typec_observer, TYPEC_DEBOUNCE_OPTION, &before, 1)) {
		usb_typec_software_cc = true;
		hakios_say("%s: Type-C tCCDebounce software mode=%02x vconn=%02x\n", prefix, mode, vconn);
		return;
	}
	after = before;
	if (before & TYPEC_TCC_2MS) {
		if (!write_register(typec_ch.write, TYPEC_DEBOUNCE_OPTION,
		    (uint8_t)(before & ~TYPEC_TCC_2MS)) ||
		    !read_registers(typec_observer, TYPEC_DEBOUNCE_OPTION, &after, 1)) {
			after = before;
		}
	}
	usb_typec_software_cc = (after & TYPEC_TCC_2MS) != 0;
	hakios_say("%s: Type-C tCCDebounce %s cfg=%02x->%02x mode=%02x vconn=%02x\n",
	    prefix, usb_typec_software_cc ? "software" : "normal", before, after, mode, vconn);
}

static void
usbhost_prepare_otg(uint8_t mode, uint8_t config)
{
	uint8_t command, actual = config;
	if ((mode & TYPEC_ROLE_MASK) != TYPEC_ROLE_SINK ||
	    !(config & DCDC_OTG_HW_ENABLE) || !typec_ch.write ||
	    !usbhost_otg_writable(&smb5_owners) ||
	    (!usbhost_handoff_available() && usbnet_active) ||
	    !read_registers(dcdc_observer, DCDC_OTG_COMMAND, &command, 1) ||
	    (command & DCDC_OTG_ENABLE)) {
		return;
	}
	usb_otg_saved_cfg = config;
	usb_otg_hw_overridden = write_register(dcdc_ch.write, DCDC_OTG_CONFIG,
	    (uint8_t)(config & ~DCDC_OTG_HW_ENABLE));
	usb_otg_software_policy = usb_otg_hw_overridden;
	bool ready = usb_otg_software_policy &&
	    read_registers(dcdc_observer, DCDC_OTG_CONFIG, &actual, 1) &&
	    actual == (uint8_t)(config & ~DCDC_OTG_HW_ENABLE);
	hakios_say("usbhost: OTG VBUS control %s cfg=%02x->%02x\n",
	    ready ? "software" : "unverified", config, actual);
}

static bool
read_pd(void *context, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	return read_registers(*(vm_offset_t *)context, reg, bytes, count);
}

struct pd_phy_io {
	vm_offset_t observer;
	vm_offset_t write;
};

static bool
pd_io_read(void *context, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	const struct pd_phy_io *io = (const struct pd_phy_io *)context;
	return read_registers(io->observer, reg, bytes, count);
}

static bool
pd_io_write(void *context, uint8_t reg, uint8_t value)
{
	const struct pd_phy_io *io = (const struct pd_phy_io *)context;
	return write_register(io->write, reg, value);
}

static bool
pd_io_write_bytes(void *context, uint8_t reg, const uint8_t *bytes, uint32_t count)
{
	const struct pd_phy_io *io = (const struct pd_phy_io *)context;
	hakios_spmi_lock();
	const char *problem = hakios_spmi_write_bytes(io->write, reg, bytes, count);
	hakios_spmi_unlock();
	return problem == NULL;
}

static void
pd_io_delay(void *context, unsigned us)
{
	(void)context;
	delay_for_interval(us, NSEC_PER_USEC);
}

struct pd_source_state {
	bool rx_enabled;
	uint8_t cc;
	uint8_t caps_attempts;
	bool have_caps;
	bool caps_unreported;
	bool pps_contract;
	bool pps_failed;
	bool fixed_contract;
	bool fixed_9v_failed;
	uint8_t caps_gen;
	uint8_t fixed_attempts;
	uint8_t fixed_caps_gen;
	uint8_t spec_rev;
	uint8_t tx_msg_id;
	unsigned fixed_count;
	struct pd_fixed_pdo fixed[PD_MAX_OBJECTS];
	unsigned apdo_count;
	struct pd_pps_apdo apdos[PD_MAX_OBJECTS];
	unsigned negotiated_mv;
	unsigned negotiated_ma;
	uint64_t last_pps_req_us;
};

static struct i2c_gpio bq_bus;
static struct bq25970_dev bq_master;
static struct bq25970_dev bq_slave;
static bool bq_dual;
static enum bq25970_phase bq_phase = BQ_PHASE_IDLE;
static enum bq25970_source bq_active_source = BQ_SRC_NONE;
static struct bq25970_qc3_tracker bq_qc3_tracker;
static unsigned bq_qc3_ceiling_vbat_mv;
static bool bq_reset_pending;
static uint64_t bq_pps_deadline;
static uint64_t bq_cooldown_until_us;
static uint64_t bq_last_log_us;

static bool
bq_i2c_read(void *ctx, uint8_t addr, uint8_t reg, uint8_t *val)
{
	struct i2c_gpio *bus = (struct i2c_gpio *)ctx;
	unsigned clocks = 0;

	if (bq_tlmm == 0 || bus == NULL || val == NULL) {
		return false;
	}
	if (!i2c_gpio_take(bus) && !i2c_gpio_unwedge(bus, &clocks)) {
		return false;
	}
	i2c_gpio_start(bus);
	bool ok = i2c_gpio_write(bus, (uint8_t)(addr << 1)) &&
	    i2c_gpio_write(bus, reg);
	if (ok) {
		i2c_gpio_start(bus);
		ok = i2c_gpio_write(bus, (uint8_t)((addr << 1) | 1u));
		if (ok) {
			*val = i2c_gpio_read(bus, false);
		}
	}
	i2c_gpio_stop(bus);
	i2c_gpio_give_back(bus);
	return ok && !bus->clock_timeout;
}

static bool
bq_i2c_write(void *ctx, uint8_t addr, uint8_t reg, uint8_t val)
{
	struct i2c_gpio *bus = (struct i2c_gpio *)ctx;
	unsigned clocks = 0;

	if (bq_tlmm == 0 || bus == NULL) {
		return false;
	}
	if (!i2c_gpio_take(bus) && !i2c_gpio_unwedge(bus, &clocks)) {
		return false;
	}
	i2c_gpio_start(bus);
	bool ok = i2c_gpio_write(bus, (uint8_t)(addr << 1)) &&
	    i2c_gpio_write(bus, reg) &&
	    i2c_gpio_write(bus, val);
	i2c_gpio_stop(bus);
	i2c_gpio_give_back(bus);
	return ok && !bus->clock_timeout;
}

static void
bq_probe_bus(void)
{
	const struct hakios_board *board = hakios_board();

	if (board == NULL || board->pins.tlmm == 0 ||
	    board->charge_pump.type == HAKIOS_CHARGE_PUMP_NONE) {
		return;
	}
	if (!bq25970_bus_config_valid(board->charge_pump.i2c, board->charge_pump.address,
	    board->charge_pump.sda, board->charge_pump.scl)) {
		hakios_say("bq25970: %s: incomplete charge-pump profile; nothing done\n", board->name);
		return;
	}
	if (board->charge_pump.type != HAKIOS_CHARGE_PUMP_BQ25970 &&
	    board->charge_pump.type != HAKIOS_CHARGE_PUMP_LN8000) {
		return;
	}
	bq_tlmm = ml_io_map(board->pins.tlmm, TLMM_SIZE);
	if (bq_tlmm == 0) {
		return;
	}
	struct bq25970_i2c_ops ops = {
		.read_byte = bq_i2c_read,
		.write_byte = bq_i2c_write,
		.ctx = &bq_bus,
	};
	bq_bus = (struct i2c_gpio){
		.claim_egpio = true,
		.sda = board->charge_pump.sda,
		.scl = board->charge_pump.scl,
	};
	bq_master = (struct bq25970_dev){ .ops = ops, .addr = board->charge_pump.address };
	bq_slave = (struct bq25970_dev){ .ops = ops, .addr = board->charge_pump.slave_address };
	bq_dual = false;
	if (board->charge_pump.type == HAKIOS_CHARGE_PUMP_LN8000) {
		if (ln8000_probe(&bq_master)) {
			bool ok = bq25970_init_safe(&bq_master, false);
			hakios_say("%s: found master=0x%02x part=0x%02x slave=0 on SE %#x GPIO %u/%u (init=%s)\n",
			    bq25970_chip_name(bq_master.chip), (unsigned)bq_master.addr,
			    (unsigned)bq_master.part_info, board->charge_pump.i2c,
			    bq_bus.sda, bq_bus.scl, ok ? "ok" : "failed");
			return;
		}
		hakios_say("charge-pump: not detected on SE %#x GPIO %u/%u (addr 0x%02x / alt 0x%02x); using PM8150B 5 V charging\n",
		    board->charge_pump.i2c, bq_bus.sda, bq_bus.scl,
		    (unsigned)board->charge_pump.address, (unsigned)board->charge_pump.alt_address);
		return;
	}
	if (bq25970_probe(&bq_master)) {
		if (board->charge_pump.slave_address >= 0x08u &&
		    board->charge_pump.slave_address <= 0x77u &&
		    board->charge_pump.slave_address != board->charge_pump.address) {
			bq_dual = bq25970_probe(&bq_slave);
		}
		bool ok = bq25970_init_safe(&bq_master, bq_dual);
		if (bq_dual && !bq25970_init_safe(&bq_slave, true)) {
			bq_master.initialized = false;
			ok = false;
		}
		hakios_say("%s: found master=0x%02x part=0x%02x slave=%u on SE %#x GPIO %u/%u (init=%s)\n",
		    bq25970_chip_name(bq_master.chip), (unsigned)bq_master.addr,
		    (unsigned)bq_master.part_info, (unsigned)bq_dual,
		    board->charge_pump.i2c, bq_bus.sda, bq_bus.scl, ok ? "ok" : "failed");
		return;
	}
	if (board->charge_pump.alt_address >= 0x08u &&
	    board->charge_pump.alt_address <= 0x77u) {
		bq_master = (struct bq25970_dev){ .ops = ops, .addr = board->charge_pump.alt_address };
		if (ln8000_probe(&bq_master)) {
			bool ok = bq25970_init_safe(&bq_master, false);
			hakios_say("%s: found master=0x%02x part=0x%02x slave=0 on SE %#x GPIO %u/%u (init=%s)\n",
			    bq25970_chip_name(bq_master.chip), (unsigned)bq_master.addr,
			    (unsigned)bq_master.part_info, board->charge_pump.i2c,
			    bq_bus.sda, bq_bus.scl, ok ? "ok" : "failed");
			return;
		}
	}
	hakios_say("charge-pump: not detected on SE %#x GPIO %u/%u (addr 0x%02x / alt 0x%02x); using PM8150B 5 V charging\n",
	    board->charge_pump.i2c, bq_bus.sda, bq_bus.scl,
	    (unsigned)board->charge_pump.address, (unsigned)board->charge_pump.alt_address);
}

static vm_offset_t pd_supply_observer, pd_irq_channel;

static bool
pd_supply_read(unsigned *mv, uint8_t *status, uint8_t *enable)
{
	uint8_t voltage[2];
	if (!read_registers(pd_supply_observer, 0x08, status, 1) ||
	    !read_registers(pd_supply_observer, 0x40, voltage, sizeof(voltage)) ||
	    !read_registers(pd_supply_observer, 0x46, enable, 1)) {
		return false;
	}
	*mv = voltage[0] | ((unsigned)voltage[1] << 8);
	return true;
}

static bool
pd_supply_ready(unsigned attempt)
{
	static vm_offset_t rsc;
	static uint32_t resource;
	const struct hakios_board *board = hakios_board();
	unsigned mv = 0;
	uint8_t type, status = 0, enable = 0;
	const char *problem = "readback";

	if (!read_registers(pd_supply_observer, 0x04, &type, 1) || type != 4u ||
	    !pd_supply_read(&mv, &status, &enable)) {
		goto failed;
	}
	if (pd_phy_supply_ready(mv, status, enable)) {
		if (attempt == 1u) {
			hakios_say("usbpd: PHY L2A ready %u mV vote=0\n", mv);
		}
		return true;
	}
	if ((enable & 0x80u) && mv != PDPHY_SUPPLY_MV) {
		problem = "unexpected enabled voltage";
		goto failed;
	}
	if (!resource) {
		problem = "RPMh mapping";
		if (!board->rpmh.cmd_db || !board->rpmh.cmd_db_size || !board->rpmh.rsc ||
		    !board->rpmh.tcs_offset) {
			goto failed;
		}
		vm_offset_t db = ml_io_map_unmappable(board->rpmh.cmd_db, board->rpmh.cmd_db_size,
		    VM_WIMG_WCOMB);
		if (!db) {
			goto failed;
		}
		uint32_t address = hakios_cmd_db_address((const void *)db, board->rpmh.cmd_db_size, "ldoa2");
		ml_io_unmap(trunc_page(db), round_page(board->rpmh.cmd_db_size + db - trunc_page(db)));
		if (((address >> 16) & 15u) != CMD_DB_VRM || (address & 3u)) {
			goto failed;
		}
		rsc = ml_io_map(board->rpmh.rsc, 0x10000);
		if (!rsc) {
			goto failed;
		}
		resource = address;
	}
	uint32_t address[] = { resource, resource + 8u, resource + 4u };
	uint32_t value[] = { PDPHY_SUPPLY_MV, PDPHY_SUPPLY_LPM, 1u };
	hakios_rpmh_lock();
	problem = hakios_rpmh_send_rsc(rsc, board->rpmh.tcs_offset, address, value, 3);
	hakios_rpmh_unlock();
	if (problem) {
		goto failed;
	}
	problem = "not in regulation";
	for (unsigned i = 0; i < 20u; i++) {
		if (!pd_supply_read(&mv, &status, &enable)) {
			problem = "readback";
			break;
		}
		if (pd_phy_supply_ready(mv, status, enable)) {
			hakios_say("usbpd: PHY L2A ready %u mV vote=1\n", mv);
			return true;
		}
		delay_for_interval(1u, NSEC_PER_MSEC);
	}
failed:
	hakios_say("usbpd: PHY L2A unavailable attempt=%u mv=%u status=0x%02x enable=0x%02x (%s)\n",
	    attempt, mv, (unsigned)status, (unsigned)enable, problem);
	return false;
}

static bool
pd_active_capable(void)
{
	return pd_ch.observer != 0 && pd_ch.write != 0 && pd_irq_channel != 0;
}

static bool
pd_parse_caps_frame(struct pd_source_state *ps, const struct pd_frame *frame)
{
	uint16_t header = pd_header(frame);
	if (!pd_source_caps(header)) {
		return false;
	}
	struct pd_fixed_pdo fixed_tmp[PD_MAX_OBJECTS] = { 0 };
	struct pd_pps_apdo apdos_tmp[PD_MAX_OBJECTS] = { 0 };
	unsigned fixed_count = pd_parse_source_caps(frame, fixed_tmp, PD_MAX_OBJECTS);
	unsigned apdo_count = pd_parse_pps_apdos(frame, apdos_tmp, PD_MAX_OBJECTS);
	uint8_t rev = pd_spec_rev(header);
	if (rev < PD_REV_2_0 || rev > PD_REV_3_0 || !fixed_count ||
	    fixed_tmp[0].object_pos != 1 || fixed_tmp[0].voltage_mv != 5000u) {
		return false;
	}
	struct pd_phy_io io = { .observer = pd_ch.observer, .write = pd_ch.write };
	if (!pd_phy_configure_sink(pd_io_read, pd_io_write, &io, rev)) {
		return false;
	}
	bool changed = !ps->have_caps || ps->spec_rev != rev || ps->fixed_count != fixed_count ||
	    ps->apdo_count != apdo_count ||
	    (fixed_count > 0 && memcmp(ps->fixed, fixed_tmp, fixed_count * sizeof(fixed_tmp[0])) != 0) ||
	    (apdo_count > 0 && memcmp(ps->apdos, apdos_tmp, apdo_count * sizeof(apdos_tmp[0])) != 0);

	ps->spec_rev = rev;
	ps->fixed_count = fixed_count;
	if (fixed_count > 0) {
		memcpy(ps->fixed, fixed_tmp, fixed_count * sizeof(fixed_tmp[0]));
	}
	ps->apdo_count = apdo_count;
	if (apdo_count > 0) {
		memcpy(ps->apdos, apdos_tmp, apdo_count * sizeof(apdos_tmp[0]));
	}
	ps->have_caps = true;
	if (changed) {
		ps->caps_gen++;
		ps->fixed_attempts = 0;
		if (ps->negotiated_mv <= 5000u) {
			ps->fixed_contract = false;
		}
		ps->fixed_9v_failed = false;
		ps->caps_unreported = true;
	}
	return true;
}

static void
pd_report_caps(struct pd_source_state *ps)
{
	if (!ps->caps_unreported) {
		return;
	}
	ps->caps_unreported = false;
	hakios_say("usbpd: Source_Capabilities rev=%u fixed=%u pps=%u\n",
	    (unsigned)ps->spec_rev + 1u, ps->fixed_count, ps->apdo_count);
}

static bool pd_sink_ready(uint8_t cc);

static bool
pd_drain_rx(struct pd_source_state *ps)
{
	struct pd_phy_io io = { .observer = pd_ch.observer, .write = pd_ch.write };
	struct pd_frame frame;
	bool saw_caps = false;

	if (!pd_active_capable() || !ps->rx_enabled || !pd_sink_ready(ps->cc)) {
		return false;
	}
	for (unsigned i = 0; i < 4u; i++) {
		if (pd_phy_rx_pop(pd_io_read, pd_io_write, &io, &frame) != PD_FRAME) {
			break;
		}
		saw_caps |= pd_parse_caps_frame(ps, &frame);
	}
	return saw_caps;
}

static bool bq_sink_ready(void);

static bool
pd_send_frame(struct pd_phy_io *io, const struct pd_frame *frame, uint8_t cc)
{
	return pd_sink_ready(cc) &&
	    pd_phy_send_frame(pd_io_read, pd_io_write, pd_io_write_bytes, pd_io_delay, io, frame);
}

static bool
pd_request_caps(struct pd_source_state *ps, uint8_t misc, uint8_t sink)
{
	struct pd_phy_io io = { .observer = pd_ch.observer, .write = pd_ch.write };
	struct pd_frame frame;
	uint8_t phy_status = 0xff, token = 0xff, rt = 0xff;
	uint8_t control = 0xff, enable = 0xff, config = 0xff, tx_size = 0xff;
	bool probed = false, started = false, transmitted = false;

	uint8_t cc = misc & TYPEC_CC2;
	if (!pd_active_capable() || (ps->rx_enabled && ps->cc != cc) || !pd_sink_ready(cc)) {
		return false;
	}
	ps->cc = cc;
	ps->caps_attempts++;
	if ((!ps->rx_enabled && !pd_supply_ready(ps->caps_attempts)) ||
	    !pd_sink_ready(ps->cc) || !pd_phy_tx_status(pd_io_read, &io, &phy_status)) {
		goto failed;
	}
	uint8_t rev = ps->caps_attempts == 1u ? PD_REV_3_0 : PD_REV_2_0;
	if (phy_status & PDPHY_INT_SIG_RX) {
		ps->tx_msg_id = 0;
		ps->rx_enabled = false;
	}
	if (!ps->rx_enabled) {
		if (!hakios_spmi_mask_irq_delivery(pd_irq_channel, PDPHY_POLL_IRQS)) {
			goto failed;
		}
		bool pending = !(phy_status & PDPHY_INT_SIG_RX) &&
		    pd_peek(pd_io_read, &io, &frame) == PD_FRAME && pd_source_caps(pd_header(&frame)) &&
		    pd_io_read(&io, PDPHY_BIST_MODE, &enable, 1) && !(enable & PDPHY_BIST_ENABLE) &&
		    pd_io_read(&io, PDPHY_MSG_CONFIG, &config, 1) && !(config & PDPHY_ROLE_MASK);
		bool adopted = pending && pd_phy_poll_irqs(pd_io_read, pd_io_write, &io);
		if (!adopted && !pd_phy_enable_rx(pd_io_read, pd_io_write, pd_io_delay, &io)) {
			goto failed;
		}
		ps->rx_enabled = true;
		uint8_t cc_out = 0xff, vconn = 0xff, irq_enable = 0xff;
		(void)read_registers(typec_observer, TYPEC_CCOUT_CONTROL, &cc_out, 1);
		(void)read_registers(typec_observer, TYPEC_VCONN_CONTROL, &vconn, 1);
		(void)pd_io_read(&io, PDPHY_INT_EN_SET, &irq_enable, 1);
		hakios_say("usbpd: PHY RX ready attempt=%u CC%u misc=0x%02x sink=0x%02x ccout=0x%02x vconn=0x%02x irq=0x%02x preserved=%u\n",
		    ps->caps_attempts, misc & TYPEC_CC2 ? 2u : 1u, (unsigned)misc, (unsigned)sink,
		    (unsigned)cc_out, (unsigned)vconn, (unsigned)irq_enable, (unsigned)adopted);
	}

	uint64_t start = now_us();
	uint64_t probe_us = ps->caps_attempts == 1u ? 250000ULL : 0;
	while (now_us() - start < 500000ULL) {
		if (!pd_sink_ready(ps->cc) || !pd_phy_tx_status(pd_io_read, &io, &phy_status) ||
		    (phy_status & PDPHY_INT_SIG_RX)) {
			goto failed;
		}
		enum pd_capture result = pd_phy_rx_pop(pd_io_read, pd_io_write, &io, &frame);
		if (result == PD_READ_ERROR ||
		    (result == PD_FRAME && (!pd_phy_tx_status(pd_io_read, &io, &phy_status) ||
		    (phy_status & PDPHY_INT_SIG_RX)))) {
			goto failed;
		}
		if (started && !transmitted && (phy_status & PDPHY_INT_MSG_TX)) {
			ps->tx_msg_id = (uint8_t)((ps->tx_msg_id + 1u) & 7u);
			transmitted = true;
			hakios_say("usbpd: Get_Source_Cap acknowledged attempt=%u\n", ps->caps_attempts);
		}
		if (result == PD_FRAME && pd_parse_caps_frame(ps, &frame)) {
			return true;
		}
		if (!probed && now_us() - start >= probe_us) {
			if (!pd_phy_configure_sink(pd_io_read, pd_io_write, &io, rev)) {
				goto failed;
			}
			struct pd_frame get_cap;
			pd_build_ctrl_msg(&get_cap, ps->tx_msg_id, rev, PD_CTRL_GET_SRC_CAP);
			started = pd_send_frame(&io, &get_cap, ps->cc);
			probed = true;
		}
		delay_for_interval(1u, NSEC_PER_MSEC);
	}
failed:
	(void)pd_io_read(&io, PDPHY_RX_ACK, &token, 1);
	(void)pd_io_read(&io, PDPHY_INT_RT_STS, &rt, 1);
	(void)pd_io_read(&io, PDPHY_TX_CONTROL, &control, 1);
	(void)pd_io_read(&io, PDPHY_TX_SIZE, &tx_size, 1);
	(void)pd_io_read(&io, PDPHY_ENABLE, &enable, 1);
	(void)pd_io_read(&io, PDPHY_MSG_CONFIG, &config, 1);
	if (started) {
		(void)pd_phy_tx_idle(pd_io_read, pd_io_write, &io);
	}
	if (!transmitted && ps->caps_attempts < PD_CAPS_MAX_ATTEMPTS) {
		pd_phy_disable(pd_io_write, &io);
		ps->rx_enabled = false;
	}
	hakios_say("usbpd: no source capabilities attempt=%u rev=%u rx=%u started=%u sent=%u phy=0x%02x rt=0x%02x token=0x%02x tx=0x%02x size=0x%02x enable=0x%02x config=0x%02x\n",
	    ps->caps_attempts, ps->caps_attempts == 1u ? 3u : 2u, (unsigned)ps->rx_enabled,
	    (unsigned)started, (unsigned)transmitted,
	    (unsigned)phy_status, (unsigned)rt, (unsigned)token, (unsigned)control,
	    (unsigned)tx_size, (unsigned)enable, (unsigned)config);
	return false;
}

static bool
pd_send_rdo_and_wait(struct pd_source_state *ps, const struct pd_frame *req)
{
	struct pd_phy_io io = { .observer = pd_ch.observer, .write = pd_ch.write };
	struct pd_frame rx;

	if (!pd_active_capable() || !ps->rx_enabled || req == NULL || req->length != 6u) {
		return false;
	}
	struct pd_frame tx = *req;
	uint8_t rev = pd_spec_rev(pd_header(&tx));
	uint8_t caps_gen = ps->caps_gen;
	for (unsigned attempt = 0; attempt < 2u; attempt++) {
		bool accepted = false;
		bool transmitted = false;
		bool resend = false;
		if (!pd_sink_ready(ps->cc)) {
			return false;
		}
		(void)pd_drain_rx(ps);
		if (ps->caps_gen != caps_gen || ps->spec_rev != rev) {
			return false;
		}
		tx.bytes[1] = (uint8_t)((tx.bytes[1] & ~0x0eu) | (ps->tx_msg_id << 1));
		if (!pd_send_frame(&io, &tx, ps->cc)) {
			continue;
		}
		uint64_t start = now_us();
		while (now_us() - start < 1000000ULL) {
			uint8_t tx_sts;
			if (!pd_sink_ready(ps->cc) || !pd_phy_tx_status(pd_io_read, &io, &tx_sts) ||
			    (tx_sts & (PDPHY_INT_SIG_RX | PDPHY_INT_MSG_TX_FAIL))) {
				return false;
			}
			enum pd_capture result = pd_phy_rx_pop(pd_io_read, pd_io_write, &io, &rx);
			if (result == PD_READ_ERROR ||
			    (result == PD_FRAME && (!pd_phy_tx_status(pd_io_read, &io, &tx_sts) ||
			    (tx_sts & (PDPHY_INT_SIG_RX | PDPHY_INT_MSG_TX_FAIL))))) {
				return false;
			}
			if (!transmitted && (tx_sts & PDPHY_INT_MSG_TX)) {
				ps->tx_msg_id = (uint8_t)((ps->tx_msg_id + 1u) & 7u);
				transmitted = true;
			}
			if (result == PD_FRAME) {
				uint16_t hdr = pd_header(&rx);
				if (pd_source_caps(hdr)) {
					if (!pd_parse_caps_frame(ps, &rx) || accepted || ps->caps_gen != caps_gen) {
						return false;
					}
					resend = true;
					break;
				}
				switch (pd_request_reply(hdr, rev, transmitted, accepted)) {
				case PD_REPLY_ACCEPT:
					accepted = true;
					break;
				case PD_REPLY_READY:
					return true;
				case PD_REPLY_FAILED:
					return false;
				case PD_REPLY_OTHER:
					break;
				}
			}
			if (tx_sts & PDPHY_INT_MSG_TX_DISCARD) {
				resend = !transmitted && !accepted;
				break;
			}
			if (result == PD_NO_FRAME) {
				delay_for_interval(now_us() - start < 30000ULL ? 1u : 5u, NSEC_PER_MSEC);
			}
		}
		if (!resend) {
			return false;
		}
	}
	return false;
}

static bool
pd_start_sink_contract(struct pd_source_state *ps)
{
	struct pd_frame req;
	uint8_t icl, aicl;
	unsigned ma = ps->fixed[0].current_ma;
	if (ma > SMB5_SAFE_ICL_MA) {
		ma = SMB5_SAFE_ICL_MA;
	}
	if (!read_registers(usbin_observer, USBIN_ICL_CFG, &icl, 1) ||
	    !read_registers(dcdc_observer, DCDC_AICL_ICL_STATUS, &aicl, 1) ||
	    icl * SMB5_CURRENT_STEP_MA > ma || aicl * SMB5_CURRENT_STEP_MA > ma ||
	    !pd_build_request(&req, ps->tx_msg_id, ps->spec_rev, 1u, ma, ma) ||
	    !pd_send_rdo_and_wait(ps, &req)) {
		return false;
	}
	ps->fixed_contract = true;
	ps->negotiated_mv = 5000u;
	ps->negotiated_ma = ma;
	hakios_say("usbpd: initial sink contract 5000 mV / %u mA\n", ma);
	return true;
}

static bool
pd_negotiate_pps(struct pd_source_state *ps, unsigned target_mv, unsigned target_ma)
{
	struct pd_pps_apdo apdo;
	struct pd_frame req;

	if (!pd_select_best_pps_apdo(ps->apdos, ps->apdo_count, target_mv, target_ma + BQ25970_SMB5_RAMP_ICL_MA, &apdo)) {
		return false;
	}
	if (apdo.max_ma < target_ma + BQ25970_SMB5_RAMP_ICL_MA ||
	    !pd_build_pps_request(&req, ps->tx_msg_id, apdo.object_pos, target_mv,
	    target_ma + BQ25970_SMB5_RAMP_ICL_MA)) {
		return false;
	}
	ps->pps_contract = true;
	ps->fixed_contract = false;
	if (!pd_send_rdo_and_wait(ps, &req)) {
		return false;
	}
	ps->negotiated_mv = target_mv;
	ps->negotiated_ma = target_ma + BQ25970_SMB5_RAMP_ICL_MA;
	ps->last_pps_req_us = now_us();
	return true;
}

static bool
pd_fallback_5v(struct pd_source_state *ps)
{
	struct pd_fixed_pdo pdo;
	struct pd_frame req;

	if (!ps->pps_contract && !(ps->fixed_contract && ps->negotiated_mv > 5000u)) {
		return true;
	}
	if (!pd_select_best_fixed_pdo(ps->fixed, ps->fixed_count, 5000u, PD_SINK_MAX_MA, &pdo) ||
	    pdo.voltage_mv != 5000u || pdo.object_pos != 1 ||
	    !pd_build_request(&req, ps->tx_msg_id, ps->spec_rev ? ps->spec_rev : PD_REV_3_0,
	    pdo.object_pos, pdo.current_ma, pdo.current_ma) ||
	    !pd_send_rdo_and_wait(ps, &req)) {
		return false;
	}
	ps->pps_contract = false;
	ps->fixed_contract = true;
	ps->negotiated_mv = 5000u;
	ps->negotiated_ma = pdo.current_ma;
	return true;
}

static bool
bq_cp_in_flight(void)
{
	return bq_phase == BQ_PHASE_PPS_REQUESTED ||
	    bq_phase == BQ_PHASE_QC3_RAMPING ||
	    bq_phase == BQ_PHASE_ACTIVE;
}

static bool
bq_stop_pending(void)
{
	return bq_master.enabled || bq_slave.enabled || bq_reset_pending;
}

static bool
bq_disable_all(void)
{
	hakios_battery_set_fastcharge(false, 0u, 0u, 0u);
	for (unsigned attempt = 0; attempt < 3; attempt++) {
		bool ok = !bq_master.present || bq25970_set_charge_enable(&bq_master, false);
		if (bq_slave.present && !bq25970_set_charge_enable(&bq_slave, false)) {
			ok = false;
		}
		if (ok) {
			return true;
		}
	}
	return false;
}

struct smb5_status {
	uint8_t apsd[USBIN_QC_STATUS - USBIN_APSD_STATUS + 1];
	uint8_t allow, allow_override, options, icl, aicl, fcc, fv, temp, jeita;
	uint8_t usbin, error, command, pause;
	uint8_t aicl_options, aicl_5v, aicl_cont, load, icl_options, icl_override;
};

static bool write_smb5_reg(void *context, enum smb5_reg_target target, uint8_t reg, uint8_t value);
static bool read_smb5_status(struct smb5_status *status);
static bool qc_authenticate(struct smb5_status *status);

static bool
bq_charger_ready(const struct smb5_status *charge)
{
	return smb5_pump_ready(charge->usbin, charge->error, charge->command, charge->pause,
	    charge->temp, charge->jeita) && !(charge->allow_override & 0x07u);
}

static bool
bq_battery_ready(void)
{
	uint8_t rt;
	return read_registers(batif_ch.observer, 0x10, &rt, 1) && !(rt & 0xfdu);
}

static bool
bq_read_ready_sink(struct typec_sample *sample)
{
	uint8_t command;
	return read_typec(sample) && typec_sink_sample_ready(*sample) &&
	    read_registers(dcdc_observer, DCDC_OTG_COMMAND, &command, 1) &&
	    smb5_sink_ready(sample->misc, sample->sink, sample->source, command);
}

static bool
bq_sink_ready(void)
{
	struct typec_sample sample;
	return bq_read_ready_sink(&sample);
}

static bool
pd_sink_ready(uint8_t cc)
{
	struct typec_sample sample;
	return bq_read_ready_sink(&sample) && (sample.misc & TYPEC_CC2) == cc;
}

static bool
smb5_icl_mode(bool override)
{
	const uint8_t regs[] = { SMB5_REG_USBIN_ICL_OPTIONS, SMB5_REG_USBIN_ICL_CMD,
	    SMB5_REG_USBIN_LOAD_CFG };
	const uint8_t masks[] = { SMB5_ICL_MODE_CHG, SMB5_ICL_OVERRIDE, SMB5_ICL_AFTER_APSD };
	const uint8_t values[] = { SMB5_ICL_MODE_CHG, 0, override ? SMB5_ICL_AFTER_APSD : 0 };

	if (!smb5_fastcharge_writable(&smb5_owners)) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(regs); i++) {
		uint8_t old;
		if (!read_registers(usbin_observer, regs[i], &old, 1)) {
			return false;
		}
		uint8_t want = (old & ~masks[i]) | values[i];
		if (want != old && (!write_register(usbin_ch.write, regs[i], want) ||
		    !read_registers(usbin_observer, regs[i], &old, 1) || (old & masks[i]) != values[i])) {
			return false;
		}
	}
	return true;
}

static bool qc_config_saved;
static uint8_t qc_saved_aicl, qc_saved_threshold, qc_saved_fsw;

static bool
qc_restore_config(void)
{
	if (!qc_config_saved) {
		return true;
	}
	bool ok = write_register(usbin_ch.write, USBIN_AICL_OPTIONS, qc_saved_aicl);
	ok = write_register(usbin_ch.write, USBIN_AICL_CONT, qc_saved_threshold) && ok;
	ok = write_register(dcdc_ch.write, DCDC_FSW_SELECT, qc_saved_fsw) && ok;
	qc_config_saved = !ok;
	return ok;
}

static bool
qc_prepare_config(const struct smb5_status *status)
{
	if (!misc_ch.write || !dcdc_ch.write || !read_registers(dcdc_observer, DCDC_FSW_SELECT, &qc_saved_fsw, 1)) {
		return false;
	}
	qc_saved_aicl = status->aicl_options;
	qc_saved_threshold = status->aicl_cont;
	qc_config_saved = true;
	return write_register(usbin_ch.write, USBIN_AICL_OPTIONS,
	    (status->aicl_options & ~USBIN_AICL_SUSPEND) | USBIN_AICL_PERIODIC | USBIN_AICL_ENABLE) &&
	    write_register(usbin_ch.write, USBIN_AICL_CONT, SMB5_AICL_CONT_4500);
}

static void
bq_abort_to_normal(struct pd_source_state *ps, const struct smb5_status *charge,
    bool enter_cooldown, const char *reason)
{
	bool was_pending = bq_reset_pending;
	if (enter_cooldown && (ps->pps_contract || bq_active_source == BQ_SRC_PPS)) {
		ps->pps_failed = true;
	}
	if (enter_cooldown && bq_active_source == BQ_SRC_QC3) {
		bq_qc3_tracker.unresponsive = true;
	}
	bool stopped = bq_disable_all();
	bool pps = ps->pps_contract || (ps->fixed_contract && ps->negotiated_mv > 5000u);
	uint8_t phy_status = 0;
	bool hard_reset = (pps || ps->fixed_contract) && pd_phy_tx_status(read_pd, &pd_ch.observer, &phy_status) &&
	    (phy_status & PDPHY_INT_SIG_RX);
	bool limited = smb5_fastcharge_writable(&smb5_owners) &&
	    write_register(usbin_ch.write, USBIN_ICL_CFG, SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA);
	bool normal = !pps || hard_reset || (limited && bq_sink_ready() && pd_fallback_5v(ps));
	bool reset = (pps || ps->fixed_contract) ? smb5_reset_fastcharge(&smb5_owners, charge->options, write_smb5_reg, NULL) :
	    smb5_force_5v_and_reset(&smb5_owners, charge->options, write_smb5_reg, NULL);
	bool mode_reset = reset && smb5_icl_mode(false);
	mode_reset = qc_restore_config() && mode_reset;
	bq_reset_pending = !stopped || !normal || !reset || !mode_reset;
	if (hard_reset && !bq_reset_pending) {
		memset(ps, 0, sizeof(*ps));
	}
	bq_active_source = BQ_SRC_NONE;
	bq_phase = enter_cooldown || bq_reset_pending ? BQ_PHASE_COOLDOWN : BQ_PHASE_IDLE;
	bq_cooldown_until_us = now_us() + (uint64_t)BQ25970_FAULT_COOLDOWN_MS * 1000ULL;
	if (!was_pending || !bq_reset_pending) {
		hakios_say("%s: %s (%s)\n", bq25970_chip_name(bq_master.chip),
		    bq_reset_pending ? "shutdown pending" : "stopped, requested 5 V", reason);
	}
}

static bool
bq_read_combined_telemetry(struct bq25970_telemetry *out)
{
	if (!bq25970_read_telemetry(&bq_master, out)) {
		return false;
	}
	if (bq_dual && bq_slave.present) {
		struct bq25970_telemetry st;
		if (!bq25970_read_telemetry(&bq_slave, &st)) {
			return false;
		}
		if (out->switching != st.switching || st.vbat_mv < BQ25970_ENTRY_VBAT_MIN_MV ||
		    out->vbat_mv < BQ25970_ENTRY_VBAT_MIN_MV || st.vbus_mv != out->vbus_mv ||
		    st.vbat_mv != out->vbat_mv) {
			return false;
		}
		out->voltage_fault |= st.voltage_fault;
		out->ibus_ma += st.ibus_ma;
		out->ibat_ma += st.ibat_ma;
		if (st.tdie_c > out->tdie_c) {
			out->tdie_c = st.tdie_c;
		}
		out->flt_stat |= st.flt_stat;
		out->flt_flag |= st.flt_flag;
		out->temp_flt |= st.temp_flt;
		out->conv_state |= st.conv_state;
	}
	return true;
}

static bool
bq_qc3_step_verified(int dir, bool active, struct bq25970_inputs *in)
{
	unsigned before = in->tel.vbus_mv;
	if ((!active && bq_qc3_tracker.ramp_pulses >= BQ25970_QC3_MAX_RAMP_PULSES) ||
	    !bq_sink_ready() || !smb5_qc3_pulse(&smb5_owners, dir > 0, write_smb5_reg, NULL)) {
		return false;
	}
	delay_for_interval(BQ_QC3_PULSE_WAIT_MS, NSEC_PER_MSEC);
	if (!bq_read_combined_telemetry(&in->tel) || !bq_sink_ready() || !bq_battery_ready()) {
		return false;
	}
	unsigned after = in->tel.vbus_mv;
	hakios_say("%s: QC3 pulse %d VBUS=%u -> %u mV IBUS=%u mA\n",
	    bq25970_chip_name(bq_master.chip), dir, before, after, in->tel.ibus_ma);
	struct bq25970_decision next = bq25970_policy_step(bq_phase, in);
	if (next.action == BQ_ACT_ABORT_FAULT || next.action == BQ_ACT_STOP_TAPER ||
	    (active && !next.enable_cp) || (dir < 0 && active && !bq25970_qc3_verify_pulse(dir, before, after)) ||
	    after > before + 400u || before > after + 400u ||
	    !bq25970_qc3_record_pulse(&bq_qc3_tracker, dir, before, after, active)) {
		return false;
	}
	if (active && bq_qc3_tracker.at_ceiling) {
		bq_qc3_ceiling_vbat_mv = in->vbat_mv;
	}
	return true;
}

static bool
bq_start(struct bq25970_inputs *in)
{
	if (!bq_sink_ready() || !bq_battery_ready() || !bq25970_set_charge_enable(&bq_master, true) ||
	    (bq_dual && !bq25970_set_charge_enable(&bq_slave, true))) {
		return false;
	}
	delay_for_interval(10u, NSEC_PER_MSEC);
	if (!bq_read_combined_telemetry(&in->tel) || !bq_sink_ready() || !bq_battery_ready()) {
		return false;
	}
	in->active_source = bq_active_source;
	struct bq25970_decision check = bq25970_policy_step(BQ_PHASE_ACTIVE, in);
	if (!check.enable_cp || check.qc3_step_dir < 0) {
		return false;
	}
	return bq_master.chip != BQ_CHIP_LN8000 || ln8000_arm_reverse_protection(&bq_master, &in->tel);
}

static void
bq_charge_pump_step(struct pd_source_state *ps, const struct smb5_status *charge,
    bool sink_vbus, bool otg_active)
{
	if (bq_reset_pending || (!bq_cp_in_flight() && bq_stop_pending())) {
		bq_abort_to_normal(ps, charge, true, "retry shutdown");
		return;
	}
	if (!bq_master.present || !bq_master.initialized || !smb5_fastcharge_writable(&smb5_owners)) {
		if (bq_cp_in_flight()) {
			bq_abort_to_normal(ps, charge, true, "charger unavailable");
		}
		return;
	}
	const char *chip_name = bq25970_chip_name(bq_master.chip);
	uint64_t now = now_us();
	if (bq_phase == BQ_PHASE_COOLDOWN) {
		if (now < bq_cooldown_until_us) {
			return;
		}
		bq_phase = BQ_PHASE_IDLE;
	}
	if ((bq_active_source == BQ_SRC_PPS && !ps->pps_contract) ||
	    (bq_phase == BQ_PHASE_PPS_REQUESTED && now >= bq_pps_deadline) ||
	    (bq_cp_in_flight() && (charge->icl != (bq_phase == BQ_PHASE_ACTIVE ? BQ25970_SMB5_CP_ICL_MA :
	    BQ25970_SMB5_RAMP_ICL_MA) / SMB5_CURRENT_STEP_MA ||
	    charge->allow != SMB5_ADAPTER_ALLOW_5V_TO_9V))) {
		bq_abort_to_normal(ps, charge, true, "charger configuration or PPS timeout");
		return;
	}
	struct bq25970_telemetry tel = { 0 };
	bool i2c_ok = bq_read_combined_telemetry(&tel);
	int vbat_sys = 0, soc = -1, temp = -273;
	bool valid = hakios_battery_charge_sample(&vbat_sys, &soc, &temp);
	unsigned vbat_mv = valid ? (unsigned)vbat_sys : 0;
	unsigned pps_min_mv = 0u, pps_max_mv = 0u, pps_max_ma = 0u;
	struct pd_pps_apdo apdo;
	unsigned probe_mv = bq25970_target_vbus_mv(vbat_mv > 0 ? vbat_mv : 3800u, 0u, 0u);
	if (!ps->pps_failed && ps->spec_rev == PD_REV_3_0 &&
	    pd_select_best_pps_apdo(ps->apdos, ps->apdo_count, probe_mv, PD_PPS_HARD_MAX_MA, &apdo) &&
	    apdo.max_ma > BQ25970_SMB5_RAMP_ICL_MA) {
		pps_min_mv = apdo.min_mv;
		pps_max_mv = apdo.max_mv;
		pps_max_ma = apdo.max_ma - BQ25970_SMB5_RAMP_ICL_MA;
	}
	uint8_t apsd_sts = charge->apsd[0];
	uint8_t apsd_res = charge->apsd[USBIN_APSD_RESULT - USBIN_APSD_STATUS];
	bool qc3_available = !ps->have_caps && !ps->pps_contract &&
	    !pd_caps_pending(pd_active_capable(), ps->have_caps, ps->caps_attempts) &&
	    (apsd_sts & USBIN_QC_AUTH_DONE) && !(apsd_res & (SMB5_APSD_SDP | SMB5_APSD_CDP)) &&
	    !bq_qc3_tracker.unresponsive &&
	    (apsd_sts & SMB5_APSD_DONE) != 0 &&
	    (apsd_res & SMB5_APSD_QC3) != 0;
	if (bq_qc3_tracker.at_ceiling && vbat_mv >= bq_qc3_ceiling_vbat_mv + 50u) {
		bq_qc3_tracker.at_ceiling = false;
	}

	struct bq25970_inputs in = {
		.battery_present = valid && bq_battery_ready(),
		.vbus_present = sink_vbus && bq_sink_ready(),
		.otg_active = otg_active,
		.jeita_ok = bq_charger_ready(charge),
		.fixed_pd_9v = ps->fixed_contract && ps->negotiated_mv == PD_SINK_MAX_MV,
		.pps_available = pps_max_ma >= BQ25970_MIN_IBUS_MA,
		.qc3_available = qc3_available,
		.qc3_at_ceiling = bq_qc3_tracker.at_ceiling,
		.i2c_ok = i2c_ok,
		.active_source = bq_active_source,
		.soc_percent = soc,
		.temp_c = temp,
		.vbat_mv = vbat_mv,
		.pps_min_mv = pps_min_mv,
		.pps_max_mv = pps_max_mv,
		.pps_max_ma = pps_max_ma,
		.negotiated_mv = ps->negotiated_mv,
		.negotiated_ma = ps->pps_contract && ps->negotiated_ma > BQ25970_SMB5_RAMP_ICL_MA ?
		    ps->negotiated_ma - BQ25970_SMB5_RAMP_ICL_MA : 0u,
		.tel = tel,
	};
	struct bq25970_decision dec = bq25970_policy_step(bq_phase, &in);
	const char *src_name = dec.source == BQ_SRC_QC3 || bq_active_source == BQ_SRC_QC3 ? "QC3" : "PPS";

	if (dec.enable_cp && bq_master.chip == BQ_CHIP_LN8000 &&
	    !ln8000_limit_input(&bq_master, dec.target_ibus_ma)) {
		bq_abort_to_normal(ps, charge, true, "input current limit failed");
		return;
	}
	switch (dec.action) {
	case BQ_ACT_IDLE:
		if (bq_master.enabled || (bq_dual && bq_slave.enabled)) {
			bq_abort_to_normal(ps, charge, true, "unexpected pump state");
		}
		break;
	case BQ_ACT_STOP_TAPER:
		bq_abort_to_normal(ps, charge, false, dec.reason);
		break;
	case BQ_ACT_ABORT_FAULT:
		bq_abort_to_normal(ps, charge, true, dec.reason);
		break;
	case BQ_ACT_NEGOTIATE_PPS:
		if (bq_phase == BQ_PHASE_IDLE &&
		    (!smb5_prepare_charge_pump(&smb5_owners, charge->options, dec.smb5_icl_ma,
		    write_smb5_reg, NULL) || !smb5_icl_mode(true))) {
			ps->pps_failed = true;
			bq_abort_to_normal(ps, charge, true, "smb5 prepare failed");
			break;
		}
		if (!bq_sink_ready() || !pd_negotiate_pps(ps, dec.target_vbus_mv, dec.target_ibus_ma)) {
			ps->pps_failed = true;
			bq_abort_to_normal(ps, charge, true, "pps request rejected");
			break;
		}
		if (bq_phase == BQ_PHASE_IDLE) {
			bq_pps_deadline = now_us() + 3000000ULL;
			bq_active_source = BQ_SRC_PPS;
			bq_phase = BQ_PHASE_PPS_REQUESTED;
			hakios_say("%s: PPS negotiated %u mV / %u mA (VBAT=%u mV)\n",
			    chip_name, ps->negotiated_mv, ps->negotiated_ma, vbat_mv);
		} else if (bq_phase == BQ_PHASE_ACTIVE) {
			hakios_say("%s: PPS adjusted %u mV / %u mA (IBUS=%u mA)\n",
			    chip_name, ps->negotiated_mv, ps->negotiated_ma, tel.ibus_ma);
			if (!bq25970_pet_watchdog(&bq_master) ||
			    (bq_dual && !bq25970_pet_watchdog(&bq_slave))) {
				bq_abort_to_normal(ps, charge, true, "watchdog pet failed");
				break;
			}
			hakios_battery_set_fastcharge(true, tel.vbus_mv, tel.ibus_ma, tel.ibat_ma);
		}
		break;
	case BQ_ACT_STEP_QC3:
		if (bq_phase == BQ_PHASE_IDLE) {
			struct smb5_status auth = *charge;
			bq_active_source = BQ_SRC_QC3;
			if (!smb5_prepare_qc3_charge_pump(&smb5_owners, charge->options, dec.smb5_icl_ma,
			    write_smb5_reg, NULL) || !smb5_icl_mode(true) || !qc_authenticate(&auth) ||
			    !(auth.apsd[1] & SMB5_APSD_QC3) || !bq_read_combined_telemetry(&in.tel)) {
				bq_abort_to_normal(ps, charge, true, "smb5 qc3 prepare failed");
				break;
			}
			memset(&bq_qc3_tracker, 0, sizeof(bq_qc3_tracker));
			bq_qc3_ceiling_vbat_mv = 0u;
			bq_phase = BQ_PHASE_QC3_RAMPING;
			hakios_say("%s: QC3 detected, ramping VBUS to %u mV (VBAT=%u mV)\n",
			    chip_name, dec.target_vbus_mv, vbat_mv);
		}
		if (bq_phase == BQ_PHASE_ACTIVE) {
			if (!bq25970_pet_watchdog(&bq_master) ||
			    (bq_dual && !bq25970_pet_watchdog(&bq_slave))) {
				bq_abort_to_normal(ps, charge, true, "watchdog pet failed");
				break;
			}
		}
		if (!bq_qc3_step_verified(dec.qc3_step_dir, bq_phase == BQ_PHASE_ACTIVE, &in)) {
			bq_abort_to_normal(ps, charge, true, "qc3 pulse failed safety checks");
		} else if (bq_phase == BQ_PHASE_ACTIVE) {
			hakios_battery_set_fastcharge(true, in.tel.vbus_mv, in.tel.ibus_ma, in.tel.ibat_ma);
		}
		break;
	case BQ_ACT_ENABLE_CP: {
		uint8_t icl;
		if (!bq_start(&in) || !write_register(usbin_ch.write, USBIN_ICL_CFG,
		    BQ25970_SMB5_CP_ICL_MA / SMB5_CURRENT_STEP_MA) ||
		    !read_registers(usbin_observer, USBIN_ICL_CFG, &icl, 1) ||
		    icl != BQ25970_SMB5_CP_ICL_MA / SMB5_CURRENT_STEP_MA) {
			bq_abort_to_normal(ps, charge, true, "charge pump startup failed");
			break;
		}
		tel = in.tel;
		bq_phase = BQ_PHASE_ACTIVE;
		bq_last_log_us = now;
		hakios_battery_set_fastcharge(true, tel.vbus_mv, tel.ibus_ma, tel.ibat_ma);
		hakios_say("%s: active (%s) VBUS=%u mV IBUS=%u mA VBAT=%u mV IBAT=%u mA Tdie=%d C\n",
		    chip_name, src_name, tel.vbus_mv, tel.ibus_ma, tel.vbat_mv, tel.ibat_ma, tel.tdie_c);
		break;
	}
	case BQ_ACT_RUN_CP:
		if (!bq25970_pet_watchdog(&bq_master) ||
		    (bq_dual && !bq25970_pet_watchdog(&bq_slave))) {
			bq_abort_to_normal(ps, charge, true, "watchdog pet failed");
			break;
		}
		if (bq_active_source == BQ_SRC_PPS &&
		    now - ps->last_pps_req_us >= PD_PPS_KEEPALIVE_US &&
		    (!bq_sink_ready() || !pd_negotiate_pps(ps, dec.target_vbus_mv, dec.target_ibus_ma))) {
			bq_abort_to_normal(ps, charge, true, "pps keepalive failed");
			break;
		}
		hakios_battery_set_fastcharge(true, tel.vbus_mv, tel.ibus_ma, tel.ibat_ma);
		if (now - bq_last_log_us >= 15000000ULL) {
			bq_last_log_us = now;
			hakios_say("%s: active (%s) VBUS=%u mV IBUS=%u mA VBAT=%u mV IBAT=%u mA Tdie=%d C\n",
			    chip_name, src_name, tel.vbus_mv, tel.ibus_ma, tel.vbat_mv, tel.ibat_ma, tel.tdie_c);
		}
		break;
	}
}

static bool
read_smb5_status(struct smb5_status *status)
{
	return read_registers(usbin_observer, USBIN_INT_RT_STS, &status->usbin, 1) &&
	    read_registers(chgr_observer, CHGR_STATUS_2, &status->error, 1) &&
	    read_registers(chgr_observer, CHGR_ENABLE_CMD, &status->command, 1) &&
	    read_registers(chgr_observer, CHGR_PAUSE_CMD, &status->pause, 1) &&
	    read_registers(usbin_observer, USBIN_APSD_STATUS, status->apsd, sizeof(status->apsd)) &&
	    read_registers(usbin_observer, USBIN_ADAPTER_ALLOW, &status->allow, 1) &&
	    read_registers(usbin_observer, USBIN_ALLOW_OVERRIDE, &status->allow_override, 1) &&
	    read_registers(usbin_observer, USBIN_OPTIONS_1, &status->options, 1) &&
	    read_registers(usbin_observer, USBIN_ICL_CFG, &status->icl, 1) &&
	    read_registers(usbin_observer, USBIN_AICL_OPTIONS, &status->aicl_options, 1) &&
	    read_registers(usbin_observer, USBIN_AICL_5V, &status->aicl_5v, 1) &&
	    read_registers(usbin_observer, USBIN_AICL_CONT, &status->aicl_cont, 1) &&
	    read_registers(usbin_observer, SMB5_REG_USBIN_LOAD_CFG, &status->load, 1) &&
	    read_registers(usbin_observer, SMB5_REG_USBIN_ICL_OPTIONS, &status->icl_options, 1) &&
	    read_registers(usbin_observer, SMB5_REG_USBIN_ICL_CMD, &status->icl_override, 1) &&
	    read_registers(dcdc_observer, DCDC_AICL_ICL_STATUS, &status->aicl, 1) &&
	    read_registers(chgr_observer, CHGR_FCC_CFG, &status->fcc, 1) &&
	    read_registers(chgr_observer, CHGR_FV_CFG, &status->fv, 1) &&
	    read_registers(chgr_observer, CHGR_TEMP_STATUS, &status->temp, 1) &&
	    read_registers(chgr_observer, CHGR_JEITA_CFG, &status->jeita, 1);
}

static void
report_smb5(const struct smb5_status *status)
{
	hakios_say("smb5: APSD=0x%02x result=0x%02x QC=0x%02x auth_done=%u HVDCP=%u "
	    "allow=0x%02x override=0x%02x options=0x%02x aicl_opts=0x%02x threshold5=0x%02x threshold_cont=0x%02x load=0x%02x icl_opts=0x%02x icl_override=0x%02x "
	    "ICL_cfg=%u mA AICL=%u mA FCC_cfg=%u mA FV_cfg=%u mV temp_status=0x%02x JEITA_cfg=0x%02x rt=0x%02x err=0x%02x cmd=0x%02x pause=0x%02x\n",
	    (unsigned)status->apsd[0], (unsigned)status->apsd[USBIN_APSD_RESULT - USBIN_APSD_STATUS],
	    (unsigned)status->apsd[USBIN_QC_STATUS - USBIN_APSD_STATUS],
	    (unsigned)!!(status->apsd[0] & USBIN_QC_AUTH_DONE),
	    (unsigned)!!(status->options & USBIN_HVDCP_ENABLE), (unsigned)status->allow,
	    (unsigned)status->allow_override, (unsigned)status->options,
	    (unsigned)status->aicl_options, (unsigned)status->aicl_5v, (unsigned)status->aicl_cont,
	    (unsigned)status->load, (unsigned)status->icl_options, (unsigned)status->icl_override,
	    status->icl * SMB5_CURRENT_STEP_MA, status->aicl * SMB5_CURRENT_STEP_MA,
	    status->fcc * SMB5_CURRENT_STEP_MA, 3600u + status->fv * 10u,
	    (unsigned)status->temp, (unsigned)status->jeita, (unsigned)status->usbin,
	    (unsigned)status->error, (unsigned)status->command, (unsigned)status->pause);
}

static bool
write_smb5_reg(void *context __unused, enum smb5_reg_target target, uint8_t reg, uint8_t value)
{
	switch (target) {
	case SMB5_TARGET_USBIN:
		return write_register(usbin_ch.write, reg, value);
	case SMB5_TARGET_CHGR:
		return write_register(chgr_ch.write, reg, value);
	case SMB5_TARGET_DCDC:
		if (reg == DCDC_OTG_COMMAND && !(value & DCDC_OTG_ENABLE)) {
			for (unsigned attempt = 0; attempt < 3; attempt++) {
				uint8_t command;
				if (write_register(dcdc_ch.write, reg, value) &&
				    read_registers(dcdc_observer, reg, &command, 1) &&
				    !(command & DCDC_OTG_ENABLE)) {
					return true;
				}
			}
			return false;
		}
		return write_register(dcdc_ch.write, reg, value);
	case SMB5_TARGET_TYPEC:
		return write_register(typec_ch.write, reg, value);
	}
	return false;
}

static bool qc_high, qc_tried;
static unsigned qc_icl_ma = SMB5_QC2_9V_ICL_MA;
static struct smb5_qc_retry qc_retry;

static void
apply_fastcharge_plan(const struct smb5_status *status, uint8_t typec_sink,
    bool *fastcharge_active, bool *logged_sdp)
{
	struct smb5_regs regs = {
		.apsd_status = status->apsd[0],
		.apsd_result = status->apsd[USBIN_APSD_RESULT - USBIN_APSD_STATUS],
		.typec_sink = typec_sink,
		.allow = status->allow,
		.options = status->options,
		.icl = status->icl,
		.fcc = status->fcc,
		.temp_status = status->temp,
		.jeita_cfg = status->jeita,
	};

	if ((regs.apsd_result & SMB5_APSD_SDP) != 0) {
		if (*fastcharge_active) {
			bool ok = smb5_reset_fastcharge(&smb5_owners, status->options,
			    write_smb5_reg, NULL);
			ok = smb5_icl_mode(false) && ok;
			hakios_say("smb5: SDP detected; fastcharge reset %s (5000 mV ICL=%u mA)\n",
			    ok ? "ok" : "failed", SMB5_SAFE_ICL_MA);
			*fastcharge_active = false;
			*logged_sdp = true;
		} else if (!*logged_sdp) {
			hakios_say("smb5: SDP detected; keeping ICL=%u mA (5000 mV)\n",
			    status->icl * SMB5_CURRENT_STEP_MA);
			*logged_sdp = true;
		}
		return;
	}
	*logged_sdp = false;

	if (!smb5_fastcharge_writable(&smb5_owners)) {
		return;
	}
	static int no_host_polls;
	if (!(regs.apsd_status & SMB5_APSD_DONE) && !hakios_mtp_host_present()) {
		if (no_host_polls < SMB5_NO_HOST_POLLS && ++no_host_polls == SMB5_NO_HOST_POLLS) {
			hakios_say("smb5: no charger type and no USB host: taking it for a wall charger (%u mA)\n", 1500u);
		}
	} else {
		no_host_polls = 0;
	}
	if (no_host_polls >= SMB5_NO_HOST_POLLS) {
		regs.apsd_status |= SMB5_APSD_DONE;
		regs.apsd_result = SMB5_APSD_OCP;
	}

	int temp_c = hakios_battery_temperature();
	struct usbhost_fastcharge_plan plan = smb5_qc_fixed_plan(&regs, temp_c, qc_high);
	if (plan.hvdcp_enable) {
		plan.icl_ma = qc_icl_ma;
	}
	struct smb5_apply_result res = smb5_apply_plan(&smb5_owners, &regs, plan,
	    write_smb5_reg, NULL);
	if (res.plan.permit_write && smb5_qc_eligible(regs.apsd_status, regs.apsd_result)) {
		res.ok = smb5_icl_mode(true) && res.ok;
		if (res.changed && res.ok) {
			(void)write_register(misc_ch.write, MISC_AICL_CMD, MISC_RERUN_AICL);
		}
	}
	if (res.plan.permit_write) {
		*fastcharge_active = true;
	}
	if (res.changed) {
		hakios_say("smb5: fastcharge %s target=%u mV HVDCP=%u ICL=%u mA FCC=%u mA T=%d C temp_status=0x%02x\n",
		    res.ok ? "applied" : "write failed", res.plan.voltage_mv,
		    (unsigned)res.plan.hvdcp_enable, res.plan.icl_ma, res.plan.fcc_ma,
		    temp_c, (unsigned)status->temp);
	}
}

static int aicl_reruns, aicl_low_polls;
static bool forced_5v;

static bool
adc_wait_complete(void)
{
	for (unsigned i = 0; i < 10; i++) {
		uint8_t status;
		delay_for_interval(10u, NSEC_PER_MSEC);
		if (!read_registers(adc_ch.observer, ADC_STATUS, &status, 1)) {
			return false;
		}
		if ((status & 3u) == 1u) {
			return true;
		}
	}
	return false;
}

static unsigned
qc_usbin_adc_mv(void)
{
	uint8_t saved[5], data[2], status;
	if (!adc_ch.write ||
	    !read_registers(adc_ch.observer, ADC_STATUS, &status, 1) || (status & 2u) ||
	    !read_registers(adc_ch.observer, ADC_DIG_PARAM, saved, sizeof(saved))) {
		return 0;
	}
	bool ok = write_register(adc_ch.write, ADC_DIG_PARAM,
	    (saved[0] & ~ADC_DIG_PARAM_MASK) | ADC_ABSOLUTE_CALIB) &&
	    write_register(adc_ch.write, ADC_CHANNEL, ADC_USBIN_DIV16) &&
	    write_register(adc_ch.write, ADC_ENABLE, saved[4] | 0x80u) &&
	    write_register(adc_ch.write, ADC_REQUEST, 0x80u) &&
	    adc_wait_complete() && read_registers(adc_ch.observer, ADC_DATA, data, sizeof(data));
	ok = write_register(adc_ch.write, ADC_ENABLE, saved[4]) && ok;
	ok = write_register(adc_ch.write, ADC_CHANNEL, saved[2]) && ok;
	ok = write_register(adc_ch.write, ADC_DIG_PARAM, saved[0]) && ok;
	if (!ok) {
		return 0;
	}
	unsigned raw = data[0] | ((unsigned)data[1] << 8);
	return raw <= 0x7fffu ? raw * 30000u / 0x70e4u : 0u;
}

static unsigned
qc_measured_vbus(unsigned *adc_mv)
{
	unsigned mv = qc_usbin_adc_mv();
	if (adc_mv != NULL) {
		*adc_mv = mv;
	}
	if (mv != 0u) {
		return mv;
	}
	struct bq25970_telemetry tel;
	return bq_master.present && bq_master.initialized &&
	    bq25970_read_telemetry(&bq_master, &tel) ? tel.vbus_mv : 0u;
}

static unsigned
qc_read_vbus(const char *step, const struct smb5_status *status)
{
	unsigned adc_mv;
	unsigned mv = qc_measured_vbus(&adc_mv);
	hakios_say("smb5: QC %s USBIN ADC=%u mV VBUS=%u mV APSD=0x%02x result=0x%02x mode=0x%02x AICL=%u mA\n",
	    step, adc_mv, mv, (unsigned)status->apsd[0], (unsigned)status->apsd[1],
	    (unsigned)status->apsd[2], status->aicl * SMB5_CURRENT_STEP_MA);
	return mv;
}

static void
charger_type_again(struct smb5_status *status)
{
	uint8_t before = status->apsd[1];
	bool restarted = false;

	if (!write_register(usbin_ch.write, USBIN_CMD_APSD, USBIN_APSD_RERUN)) {
		return;
	}
	for (unsigned i = 0; i < 25; i++) {
		delay_for_interval(100u, NSEC_PER_MSEC);
		if (!bq_sink_ready() || !read_smb5_status(status)) {
			return;
		}
		if (!(status->apsd[0] & SMB5_APSD_DONE)) {
			restarted = true;
		} else if (restarted || i >= 14) {
			break;
		}
	}
	hakios_say("smb5: charger type looked at again without USB on the lines: 0x%02x, was 0x%02x\n",
	    (unsigned)status->apsd[1], (unsigned)before);
}

static bool
qc_authenticate(struct smb5_status *status)
{
	const uint8_t mask = USBIN_HVDCP_AUTH_ALG | USBIN_HVDCP_ENABLE | USBIN_HVDCP_AUTONOMOUS;
	const uint8_t enable = USBIN_HVDCP_AUTH_ALG | USBIN_HVDCP_ENABLE;
	uint8_t options = (status->options & ~mask) | enable;
	if (!bq_sink_ready() || !write_register(usbin_ch.write, USBIN_OPTIONS_1, options) ||
	    !read_smb5_status(status) || (status->options & mask) != enable) {
		hakios_say("smb5: QC HVDCP enable failed\n");
		return false;
	}
	(void)qc_read_vbus("HVDCP enabled", status);
	if (!write_register(usbin_ch.write, USBIN_CMD_APSD, USBIN_APSD_RERUN)) {
		hakios_say("smb5: QC APSD rerun failed\n");
		return false;
	}
	const uint8_t done = SMB5_APSD_DONE | SMB5_APSD_QC_AUTH_DONE;
	bool restarted = false;
	for (unsigned i = 0; i < 60; i++) {
		if (!bq_sink_ready() || !read_smb5_status(status)) {
			return false;
		}
		if (!(status->apsd[0] & SMB5_APSD_QC_AUTH_DONE)) {
			restarted = true;
		} else if (restarted && (status->apsd[0] & done) == done) {
			(void)qc_read_vbus("authentication complete", status);
			return smb5_qc_eligible(status->apsd[0], status->apsd[1]) &&
			    (status->apsd[1] & (SMB5_APSD_QC2 | SMB5_APSD_QC3)) &&
			    smb5_qc_ready(status->usbin, status->error, status->command, status->pause,
			    status->temp, status->jeita);
		}
		if ((status->apsd[0] & SMB5_APSD_DONE) &&
		    (status->apsd[1] & (SMB5_APSD_SDP | SMB5_APSD_CDP))) {
			return false;
		}
		delay_for_interval(100u, NSEC_PER_MSEC);
	}
	(void)qc_read_vbus("authentication timed out", status);
	return false;
}

static bool
qc_raise_voltage(struct smb5_status *status)
{
	unsigned mv = qc_read_vbus("before voltage request", status);
	if (mv < 4500u || mv > 5500u) {
		return false;
	}
	if (status->apsd[1] & SMB5_APSD_QC3) {
		for (unsigned pulse = 1; pulse <= 20; pulse++) {
			uint8_t fsw = pulse < 5 ? SMB5_FSW_600_KHZ :
			    pulse < 20 ? SMB5_FSW_800_KHZ : SMB5_FSW_1050_KHZ;
			if (!bq_sink_ready() || !bq_battery_ready() ||
			    !write_register(dcdc_ch.write, DCDC_FSW_SELECT, fsw) ||
			    !smb5_qc3_pulse(&smb5_owners, true, write_smb5_reg, NULL)) {
				return false;
			}
			delay_for_interval(100u, NSEC_PER_MSEC);
			if (!bq_sink_ready() || !read_smb5_status(status)) {
				return false;
			}
			unsigned next = qc_read_vbus("SINGLE_INCREMENT", status);
			if (!bq25970_qc3_verify_pulse(1, mv, next)) {
				if (pulse == 1 && next >= 4500u && next <= 5500u) {
					break;
				}
				return false;
			}
			mv = next;
			if (mv > 9500u || (status->apsd[2] & SMB5_QC_STATUS_12V)) {
				return false;
			}
			if (pulse == 20 || mv >= 9000u) {
				return smb5_qc_voltage_confirmed(status->apsd[2], mv);
			}
		}
	}
	if (!bq_sink_ready() || !bq_battery_ready() ||
	    !write_register(dcdc_ch.write, DCDC_FSW_SELECT, SMB5_FSW_1050_KHZ) ||
	    !write_register(usbin_ch.write, USBIN_CMD_HVDCP_2, SMB5_HVDCP_FORCE_9V)) {
		hakios_say("smb5: QC FORCE_9V write failed\n");
		return false;
	}
	for (unsigned i = 0; i < 15; i++) {
		delay_for_interval(100u, NSEC_PER_MSEC);
		if (!bq_sink_ready() || !read_smb5_status(status)) {
			return false;
		}
		mv = qc_read_vbus("FORCE_9V", status);
		if (mv > 9500u || (status->apsd[2] & SMB5_QC_STATUS_12V)) {
			return false;
		}
		if (smb5_qc_voltage_confirmed(status->apsd[2], mv)) {
			return true;
		}
	}
	return false;
}

static bool
qc_return_5v(struct smb5_status *status)
{
	if (!write_register(usbin_ch.write, USBIN_ICL_CFG, SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA) ||
	    !write_register(usbin_ch.write, USBIN_CMD_HVDCP_2, USBIN_FORCE_5V)) {
		return false;
	}
	for (unsigned i = 0; i < 30; i++) {
		delay_for_interval(100u, NSEC_PER_MSEC);
		if (!bq_sink_ready() || !read_smb5_status(status)) {
			return false;
		}
		uint8_t qc = status->apsd[USBIN_QC_STATUS - USBIN_APSD_STATUS];
		struct typec_sample sample;
		if ((qc & 0x0fu) == SMB5_QC_STATUS_5V ||
		    (!(qc & 0x0fu) && bq_read_ready_sink(&sample) && (sample.sm & TYPEC_VSAFE5V))) {
			unsigned mv = qc_read_vbus("FORCE_5V", status);
			if (mv > 5500u) {
				continue;
			}
			qc_high = false;
			aicl_reruns = aicl_low_polls = 0;
			return qc_restore_config() &&
			    write_register(misc_ch.write, MISC_AICL_CMD, MISC_RESTART_AICL);
		}
	}
	return false;
}

static bool
qc_negotiate(struct smb5_status *status)
{
	uint8_t result = status->apsd[USBIN_APSD_RESULT - USBIN_APSD_STATUS];
	int temp = hakios_battery_temperature();
	bool eligible = smb5_qc_eligible(status->apsd[0], result) &&
	    smb5_qc_ready(status->usbin, status->error, status->command, status->pause,
	    status->temp, status->jeita) && !(status->allow_override & 7u) &&
	    bq_battery_ready() && temp >= 15 && temp <= 40;
	uint8_t qc = status->apsd[USBIN_QC_STATUS - USBIN_APSD_STATUS];
	if (qc_high) {
		unsigned mv = qc_measured_vbus(NULL);
		if (eligible && (status->apsd[0] & SMB5_APSD_QC_AUTH_DONE) &&
		    smb5_qc_voltage_held(qc, mv)) {
			bool collapsed = (status->usbin & SMB5_USBIN_COLLAPSE) ||
			    status->aicl * SMB5_CURRENT_STEP_MA <= SMB5_AICL_STUCK_MA;
			if (!collapsed) {
				aicl_reruns = aicl_low_polls = 0;
				return true;
			}
			if (aicl_reruns < SMB5_AICL_RERUNS) {
				aicl_reruns++;
				hakios_say("smb5: QC AICL recovery %d, VBUS=%u mV limit=%u mA\n", aicl_reruns,
				    mv, status->aicl * SMB5_CURRENT_STEP_MA);
				if (write_register(misc_ch.write, MISC_AICL_CMD, MISC_RESTART_AICL)) {
					return true;
				}
			}
		}
		hakios_say("smb5: QC falling back to 5 V, VBUS=%u mV rt=0x%02x AICL=%u mA\n",
		    mv, (unsigned)status->usbin, status->aicl * SMB5_CURRENT_STEP_MA);
		smb5_qc_retry_later(&qc_retry, now_us(), eligible);
		return qc_return_5v(status);
	}
	if (qc_tried && eligible && smb5_qc_may_try(&qc_retry, now_us())) {
		qc_tried = false;
	}
	if (qc_tried || !eligible || (status->usbin & SMB5_USBIN_COLLAPSE) || !misc_ch.write) {
		return true;
	}
	qc_tried = true;
	bool ok = write_register(usbin_ch.write, USBIN_ICL_CFG,
	    SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA) &&
	    smb5_icl_mode(true) && qc_prepare_config(status) &&
	    write_register(usbin_ch.write, USBIN_ADAPTER_ALLOW, SMB5_ADAPTER_ALLOW_5V_TO_9V);
	if (!ok) {
		hakios_say("smb5: QC input preparation failed\n");
	}
	qc_high = ok && qc_authenticate(status) && smb5_icl_mode(true) && qc_raise_voltage(status);
	if (qc_high) {
		qc_high = smb5_icl_mode(true) && write_register(usbin_ch.write, USBIN_AICL_CONT, SMB5_AICL_CONT_8000) &&
		    write_register(misc_ch.write, MISC_AICL_CMD, MISC_RESTART_AICL);
		qc_icl_ma = 0;
		for (unsigned ma = 1000u; qc_high && ma <= SMB5_QC2_9V_ICL_MA; ma += 500u) {
			qc_high = write_register(usbin_ch.write, USBIN_ICL_CFG, ma / SMB5_CURRENT_STEP_MA) &&
			    write_register(misc_ch.write, MISC_AICL_CMD, MISC_RESTART_AICL);
			delay_for_interval(300u, NSEC_PER_MSEC);
			qc_high = qc_high && bq_sink_ready() && read_smb5_status(status) &&
			    smb5_qc_ready(status->usbin, status->error, status->command, status->pause,
			    status->temp, status->jeita);
			if (!qc_high) {
				break;
			}
			if (smb5_qc_voltage_held(status->apsd[2], qc_read_vbus("after ICL step", status))) {
				qc_icl_ma = ma;
				continue;
			}
			qc_high = qc_icl_ma != 0 &&
			    write_register(usbin_ch.write, USBIN_ICL_CFG, qc_icl_ma / SMB5_CURRENT_STEP_MA) &&
			    write_register(misc_ch.write, MISC_AICL_CMD, MISC_RESTART_AICL);
			delay_for_interval(300u, NSEC_PER_MSEC);
			qc_high = qc_high && bq_sink_ready() && read_smb5_status(status) &&
			    smb5_qc_voltage_held(status->apsd[2], qc_read_vbus("back one step", status));
			break;
		}
	}
	hakios_say("smb5: QC negotiation %s VBUS=%u mV AICL=%u mA\n",
	    qc_high ? "confirmed 9 V" : "falling back to 5 V", qc_measured_vbus(NULL),
	    status->aicl * SMB5_CURRENT_STEP_MA);
	if (!qc_high) {
		smb5_qc_retry_later(&qc_retry, now_us(), true);
	}
	return qc_high || qc_return_5v(status);
}

#define PD_FIXED_MAX_ATTEMPTS 3u

static bool
pd_negotiate_fixed_step(struct pd_source_state *ps, struct smb5_status *charge,
    bool *fastcharge_active)
{
	if (!pd_active_capable() || !smb5_fastcharge_writable(&smb5_owners) ||
	    !ps->have_caps || ps->fixed_count == 0 ||
	    ps->pps_contract) {
		return false;
	}
	int vbat_mv = 0, soc, temp_c = SMB5_TEMP_UNKNOWN;
	bool fresh_battery = hakios_battery_charge_sample(&vbat_mv, &soc, &temp_c);
	struct pd_pps_apdo apdo;
	bool pps_usable = !ps->pps_failed && ps->spec_rev == PD_REV_3_0 && bq_master.present && bq_master.initialized && fresh_battery &&
	    pd_select_best_pps_apdo(ps->apdos, ps->apdo_count,
	    bq25970_target_vbus_mv((unsigned)vbat_mv, 0u, 0u), BQ25970_MAX_IBUS_MA, &apdo) &&
	    apdo.max_ma >= BQ25970_MIN_IBUS_MA + BQ25970_SMB5_RAMP_ICL_MA;
	bool allow_9v = fresh_battery && bq_charger_ready(charge) &&
	    bq_battery_ready() && !pps_usable && !ps->fixed_9v_failed &&
	    smb5_pd_fixed_plan(PD_SINK_MAX_MV, SMB5_PD_9V_ICL_MAX_MA,
	    charge->temp, charge->jeita, temp_c).voltage_mv >= 9000u;

	struct pd_fixed_pdo pdo;
	if (!pd_select_best_fixed_pdo(ps->fixed, ps->fixed_count,
	    allow_9v ? PD_SINK_MAX_MV : 5000u, PD_SINK_MAX_MA, &pdo)) {
		return false;
	}
	unsigned req_ma = pdo.current_ma;
	if (pdo.voltage_mv >= 9000u && req_ma > SMB5_PD_9V_ICL_MAX_MA) {
		req_ma = SMB5_PD_9V_ICL_MAX_MA;
	}

	bool hv_contract = ps->fixed_contract && ps->negotiated_mv > 5000u;
	bool need_negotiate = !ps->fixed_contract ||
	    (hv_contract && (pdo.voltage_mv < 9000u || ps->fixed_caps_gen != ps->caps_gen)) ||
	    (!hv_contract && (pdo.voltage_mv >= 9000u || req_ma != ps->negotiated_ma));
	if (need_negotiate && (hv_contract || ps->fixed_attempts < PD_FIXED_MAX_ATTEMPTS)) {
		if (charge->icl > SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA &&
		    !write_register(usbin_ch.write, USBIN_ICL_CFG, SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA)) {
			bq_abort_to_normal(ps, charge, true, "PD pre-request input limit failed");
			return true;
		}
		uint8_t rev = ps->spec_rev ? ps->spec_rev : PD_REV_3_0;
		if (!hv_contract) {
			ps->fixed_attempts++;
		}
		struct pd_frame req;
		if (hv_contract) {
			if (!pd_fallback_5v(ps) ||
			    !smb5_reset_fastcharge(&smb5_owners, charge->options, write_smb5_reg, NULL)) {
				bq_abort_to_normal(ps, charge, true, "fixed PDO 5 V request failed");
				return true;
			}
			hakios_say("usbpd: fixed PDO 1 negotiated 5000 mV / %u mA\n", ps->negotiated_ma);
		} else if (pdo.voltage_mv >= 9000u) {
			if (!smb5_prepare_pd_9v(&smb5_owners, charge->options, write_smb5_reg, NULL)) {
				ps->fixed_9v_failed = true;
				if (!smb5_reset_fastcharge(&smb5_owners, charge->options, write_smb5_reg, NULL)) {
					bq_reset_pending = true;
				}
			} else {
				ps->fixed_contract = true;
				ps->negotiated_mv = pdo.voltage_mv;
				ps->negotiated_ma = req_ma;
				if (!pd_build_request(&req, ps->tx_msg_id, rev, pdo.object_pos, req_ma, req_ma) ||
				    !pd_send_rdo_and_wait(ps, &req)) {
					ps->fixed_9v_failed = true;
					bq_abort_to_normal(ps, charge, true, "fixed PDO 9 V request unconfirmed");
					*fastcharge_active = bq_reset_pending;
					return true;
				}
				ps->fixed_caps_gen = ps->caps_gen;
				hakios_say("usbpd: fixed PDO %u negotiated %u mV / %u mA\n",
				    (unsigned)pdo.object_pos, pdo.voltage_mv, req_ma);
			}
		} else if (pdo.voltage_mv == 5000u && pdo.object_pos == 1 &&
		    pd_build_request(&req, ps->tx_msg_id, rev,
		    pdo.object_pos, req_ma, req_ma) && pd_send_rdo_and_wait(ps, &req)) {
			ps->fixed_contract = true;
			ps->negotiated_mv = pdo.voltage_mv;
			ps->negotiated_ma = req_ma;
			hakios_say("usbpd: fixed PDO %u negotiated %u mV / %u mA\n",
			    (unsigned)pdo.object_pos, pdo.voltage_mv, req_ma);
		}
		if (ps->fixed_contract) {
			ps->fixed_attempts = 0;
		}
		if (ps->fixed_contract && !read_smb5_status(charge)) {
			bq_abort_to_normal(ps, charge, true, "charger status lost");
			return true;
		}
	}

	if (!ps->fixed_contract || !smb5_fastcharge_writable(&smb5_owners)) {
		return false;
	}
	struct smb5_regs regs = {
		.apsd_status = charge->apsd[0],
		.apsd_result = charge->apsd[USBIN_APSD_RESULT - USBIN_APSD_STATUS],
		.typec_sink = 0u,
		.allow = charge->allow,
		.options = charge->options,
		.icl = charge->icl,
		.fcc = charge->fcc,
		.temp_status = charge->temp,
		.jeita_cfg = charge->jeita,
	};
	struct smb5_apply_result res = smb5_apply_pd_fastcharge(&smb5_owners, &regs,
	    ps->negotiated_mv, ps->negotiated_ma, temp_c, write_smb5_reg, NULL);
	if (!res.plan.permit_write || !res.ok || !smb5_icl_mode(true)) {
		bq_abort_to_normal(ps, charge, true, "PD current configuration failed or unsafe");
		*fastcharge_active = bq_reset_pending;
		return true;
	}
	*fastcharge_active = true;
	if (res.changed) {
		(void)write_register(misc_ch.write, MISC_AICL_CMD, MISC_RERUN_AICL);
		hakios_say("smb5: fastcharge %s target=%u mV HVDCP=%u ICL=%u mA FCC=%u mA T=%d C temp_status=0x%02x\n",
		    res.ok ? "applied" : "write failed", res.plan.voltage_mv,
		    (unsigned)res.plan.hvdcp_enable, res.plan.icl_ma, res.plan.fcc_ma,
		    temp_c, (unsigned)charge->temp);
	}
	return true;
}

static void
keep_charging(const struct smb5_status *status, bool high_voltage_active)
{
	if (qc_high || !bq_charger_ready(status)) {
		return;
	}
	if (usbin_ch.write == 0) {
		return;
	}
	if (!high_voltage_active && !forced_5v &&
	    (status->apsd[USBIN_QC_STATUS - USBIN_APSD_STATUS] & USBIN_QC_ABOVE_5V)) {
		forced_5v = true;
		hakios_say("smb5: charger above 5 V, back to 5 V: %s\n",
		    write_register(usbin_ch.write, USBIN_CMD_HVDCP_2, USBIN_FORCE_5V) ? "ok" : "failed");
	}
	if (status->icl * SMB5_CURRENT_STEP_MA >= 2 * SMB5_AICL_STUCK_MA &&
	    status->aicl * SMB5_CURRENT_STEP_MA <= SMB5_AICL_STUCK_MA) {
		if (++aicl_low_polls >= 2 && aicl_reruns < SMB5_AICL_RERUNS) {
			aicl_low_polls = 0;
			aicl_reruns++;
			hakios_say("smb5: input stuck at %u mA of %u, running AICL again (%d): %s\n",
			    status->aicl * SMB5_CURRENT_STEP_MA, status->icl * SMB5_CURRENT_STEP_MA, aicl_reruns,
			    write_register(misc_ch.write, MISC_AICL_CMD, MISC_RERUN_AICL) ? "ok" : "failed");
		}
	} else {
		aicl_low_polls = 0;
	}
}

static const char *
attachment_name(enum typec_attachment attachment)
{
	switch (attachment) {
	case TYPEC_DETACHED:       return "detached";
	case TYPEC_UNSTABLE:       return "CC debounce in progress";
	case TYPEC_FAULT:          return "Type-C fault";
	case TYPEC_PARTNER_SOURCE: return "source partner, tablet is sink";
	case TYPEC_PARTNER_SINK:   return "DFP attach (Rd sink partner)";
	case TYPEC_ACCESSORY:      return "accessory or unknown termination";
	}
	return "unknown";
}

static const char *
vbus_name(enum usbhost_vbus_state state)
{
	switch (state) {
	case USBHOST_VBUS_INACTIVE:   return "no source attach";
	case USBHOST_VBUS_WAITING:    return "source VBUS unsettled";
	case USBHOST_VBUS_SAFE0:      return "source VBUS at vSafe0V";
	case USBHOST_VBUS_SAFE5:      return "source VBUS at vSafe5V";
	case USBHOST_VBUS_UNEXPECTED: return "inconsistent source VBUS readings";
	}
	return "unknown";
}

static const char *
typec_mode_name(uint8_t config)
{
	switch (config & TYPEC_ROLE_MASK) {
	case 0:                   return "hardware DRP";
	case TYPEC_ROLE_SOURCE:   return "source-only";
	case TYPEC_ROLE_SINK:     return "sink-only";
	case TYPEC_ROLE_DISABLED: return "disabled";
	default:                  return "unrecognized";
	}
}

static void
report_pd(const struct pd_frame *frame)
{
	uint16_t header = pd_header(frame);
	if (header & 0x8000u) {
		return;
	}
	if (pd_source_caps(header)) {
		for (unsigned i = 0; i < pd_object_count(header); i++) {
			unsigned mv, ma;
			if (pd_fixed_supply(frame, i, &mv, &ma)) {
				hakios_say("usbpd: source offer PDO %u: %u mV, %u mA\n", i + 1, mv, ma);
			}
		}
	} else if ((header & 0xf100u) == 0x0100u) {
		unsigned type = header & 0x1fu;
		if (type == 3 || type == 6) {
			hakios_say("usbpd: source sent %s; contract voltage and current unavailable\n",
			    type == 3 ? "Accept" : "PS_RDY");
		}
	}
}

static void
usb_wait_typec_attach(uint8_t misc, unsigned interval_ms, bool dark)
{
	unsigned poll_ms = dark ? PD_ATTACH_DARK_MS : PD_ATTACH_POLL_MS;
	for (unsigned elapsed = 0; elapsed < interval_ms; elapsed += poll_ms) {
		uint8_t current;
		if (dark) {
			hakios_display_sleep_ms(poll_ms);
			if (!hakios_display_dark()) {
				break;
			}
		} else {
			delay_for_interval(PD_ATTACH_POLL_MS, NSEC_PER_MSEC);
		}
		if (!read_registers(typec_observer, TYPEC_MISC_STATUS, &current, 1) || current != misc) {
			break;
		}
	}
}

static void
usb_monitor(void *arg __unused, wait_result_t result __unused)
{
	struct pd_frame last_frame = {0};
	struct pd_source_state pd_state = {0};
	struct smb5_status last_charge = {0};
	bool typec_failed = false, pd_failed = false;
	bool have_charge = false, charge_failed = false;
	bool fastcharge_active = false, logged_sdp = false;
	bool otg_boost_active = false, host_engaged = false;
	bool handoff_failed = false, otg_fail_logged = false;
	unsigned source_ready_polls = 0;
	bool data_attach_sent = false, qc_holds_usb0 = false, type_checked = false;
	bool otg_fault_latched = false;
	const unsigned poll_ms = monitor_host || monitor_pd || pd_active_capable() ? USB_POLL_MS : SMB5_POLL_MS;
	unsigned charge_wait_ms = 0, fault_ticks = 0;
	int last_state = -1;
	uint8_t last_misc = 0, last_sm = 0, last_rp = 0;
	bool dark_said = false, have_last_sig = false;
	bool detached_hold_logged = false;
	bool port_detached = false, prior_sink_ready = false, poll_attach = false;
	uint8_t attach_misc = 0;
	uint64_t next_sink_block_log_us = 0, next_link_log_us = 0, next_rp_log_us = 0, ramp_start_us = 0;
	uint32_t last_sig = 0;
	uint64_t next_source_log_us = 0;
	struct typec_link link = {0}, candidate = {0};

	thread_set_thread_name(current_thread(), "nabu USB port monitor");
	for (;;) {
		poll_attach = false;
		struct typec_sample sample = {0};
		bool typec_ok = read_typec(&sample);
		if (!typec_ok && !typec_failed) {
			hakios_say("%s: PM8150B Type-C status read failed\n",
			    monitor_host ? "usbhost" : monitor_pd ? "usbpd" : "smb5");
		}
		typec_failed = !typec_ok;

		uint8_t command = 0, otg_cfg = 0, dcdc_rt = 0;
		bool have_cmd = monitor_host && read_registers(dcdc_observer, DCDC_OTG_COMMAND, &command, 1);
		bool have_cfg = monitor_host && read_registers(dcdc_observer, DCDC_OTG_CONFIG, &otg_cfg, 1);
		bool have_rt = monitor_host && read_registers(dcdc_observer, DCDC_INT_RT_STS, &dcdc_rt, 1);
		bool otg_oc_fault = have_rt && usbhost_otg_fault(dcdc_rt);
		bool otg_inhibited = !usbhost_can_claim_usb0();
		bool cp_busy = bq_cp_in_flight() || bq_stop_pending() || pd_state.pps_contract;

		uint8_t sink = sample.sink, src = sample.source, misc = sample.misc, raw_sm = sample.sm;
		uint8_t sm = raw_sm & (TYPEC_VSAFE0V | TYPEC_VSAFE5V);
		enum typec_attachment attachment = typec_port_attachment(sample);
		uint64_t now = now_us();
		if (usb_typec_software_cc && link.partner == TYPEC_DETACHED &&
		    !typec_cc_debounced(&candidate, attachment, misc, now) && candidate.pending) {
			attachment = TYPEC_UNSTABLE;
		}
		enum typec_attachment partner = TYPEC_DETACHED;
		bool sink_vbus = typec_sink_vbus(attachment, misc, sink);
		const bool sink_fault = typec_sink_fault(misc, sink) || (sink_vbus && (sm & TYPEC_VSAFE0V));
		const bool source_ok = typec_ok && !otg_inhibited && !cp_busy && !otg_fault_latched &&
		    have_cmd && have_cfg && have_rt && !otg_oc_fault &&
		    (!host_engaged || (otg_cfg & DCDC_OTG_HW_ENABLE) || (command & DCDC_OTG_ENABLE));
		if (source_ok && attachment == TYPEC_PARTNER_SINK &&
		    (!host_engaged || usbhost_otg_ramp_ready(attachment, misc, sm, have_rt, dcdc_rt))) {
			partner = TYPEC_PARTNER_SINK;
		} else if (sink_vbus && attachment == TYPEC_PARTNER_SOURCE && !sink_fault) {
			partner = TYPEC_PARTNER_SOURCE;
		}

		enum typec_attachment old_partner = link.partner;
		bool can_hold = false;
		if (old_partner == TYPEC_PARTNER_SINK && partner == TYPEC_DETACHED) {
			can_hold = source_ok && !handoff_failed && typec_source_hold_safe(sample) &&
			    ((otg_boost_active && (command & DCDC_OTG_ENABLE)) ||
			    ((otg_cfg & DCDC_OTG_HW_ENABLE) && (sm & TYPEC_VSAFE5V)));
		} else if (old_partner == TYPEC_PARTNER_SOURCE && partner == TYPEC_DETACHED &&
		    typec_ok && !sink_fault && !(misc & TYPEC_LOCAL_SOURCE) &&
		    !(raw_sm & (TYPEC_VSAFE0V | TYPEC_USBIN_LT_LV))) {
			uint8_t usbin_rt;
			can_hold = read_registers(usbin_observer, USBIN_INT_RT_STS, &usbin_rt, 1) &&
			    (usbin_rt & (USBIN_RT_PLUGIN | USBIN_RT_FAULTS)) == USBIN_RT_PLUGIN &&
			    (!pd_state.rx_enabled ||
			    pd_phy_contract_quiet(read_pd, &pd_ch.observer));
		}

		bool was_pending = link.pending;
		enum typec_link_result link_result = typec_update_link(&link, sample, partner, can_hold, now);
		if ((link_result == TYPEC_LINK_RECOVERED || link_result == TYPEC_LINK_LOST) &&
		    now >= next_link_log_us) {
			struct typec_sample first = was_pending ? link.first_bad : sample;
			uint8_t latched = 0xff;
			if (old_partner == TYPEC_PARTNER_SINK) {
				(void)read_registers(dcdc_observer, DCDC_INT_LATCHED_STS, &latched, 1);
			}
			hakios_say("%s: Type-C %s %s hold_us=%llu fsm=%02x->%02x sm=%02x->%02x misc=%02x->%02x sink=%02x src=%02x cmd=%02x cfg=%02x rt=%02x latched=%02x\n",
			    old_partner == TYPEC_PARTNER_SINK ? "usbhost" : "usbpd",
			    old_partner == TYPEC_PARTNER_SINK ? "source" : "sink",
			    link_result == TYPEC_LINK_RECOVERED ? "debounce recovered" : "link lost",
			    was_pending ? (unsigned long long)(now - link.since_us) : 0ULL,
			    first.fsm, sample.fsm, first.sm, raw_sm, first.misc, misc, sink, src,
			    have_cmd ? command : 0xffu, have_cfg ? otg_cfg : 0xffu, have_rt ? dcdc_rt : 0xffu, latched);
			next_link_log_us = now + 1000000u;
		}
		if (link.partner == TYPEC_PARTNER_SOURCE && link_result != TYPEC_LINK_HOLD) {
			uint8_t rp = sink & TYPEC_SNK_RP_MASK;
			if (old_partner == TYPEC_PARTNER_SOURCE && rp != last_rp && now >= next_rp_log_us) {
				bool contract = pd_state.fixed_contract || pd_state.pps_contract;
				hakios_say("usbpd: Type-C same CC%u Rp=%02x->%02x contract=%u mV/%u mA\n",
				    link.cc2 ? 2u : 1u, last_rp, rp, contract ? pd_state.negotiated_mv : 0u,
				    contract ? pd_state.negotiated_ma : 0u);
				next_rp_log_us = now + 1000000u;
			}
			last_rp = rp;
		}
		port_detached = typec_ok && attachment == TYPEC_DETACHED;
		if (link_result == TYPEC_LINK_HOLD) {
			source_ready_polls = 0;
			goto sleep;
		}
		if (link_result == TYPEC_LINK_LOST) {
			candidate.pending = false;
			if (attachment == TYPEC_PARTNER_SINK || attachment == TYPEC_PARTNER_SOURCE) {
				attachment = TYPEC_UNSTABLE;
			}
			sink_vbus = false;
		}
		poll_attach = typec_ok && pd_active_capable() && (port_detached || attachment == TYPEC_UNSTABLE);
		attach_misc = misc;
		if ((!sink_vbus || attachment != TYPEC_PARTNER_SOURCE || sink_fault) &&
		    (bq_cp_in_flight() || bq_stop_pending() || pd_state.pps_contract ||
		    (pd_state.fixed_contract && pd_state.negotiated_mv > 5000u))) {
			bq_abort_to_normal(&pd_state, &last_charge, !typec_ok,
			    !typec_ok ? "typec read failed" : attachment == TYPEC_PARTNER_SINK ? "otg sink attached" :
			    sink_fault ? "Type-C sink fault" : "sink vbus detached");
		}
		if (!sink_vbus && pd_state.rx_enabled) {
			struct pd_phy_io io = { .observer = pd_ch.observer, .write = pd_ch.write };
			pd_phy_disable(pd_io_write, &io);
		}
		if (!sink_vbus || (pd_state.have_caps && !qc_high && bq_active_source != BQ_SRC_QC3)) {
			if (qc_holds_usb0 && !monitor_host) {
				usbhost_release_usb0();
			}
			qc_holds_usb0 = false;
		}

		if (monitor_host) {
			if (link_result == TYPEC_LINK_LOST || attachment == TYPEC_DETACHED ||
			    attachment == TYPEC_PARTNER_SINK) data_attach_sent = false;
			otg_inhibited = otg_inhibited ||
			    (typec_ok && attachment == TYPEC_PARTNER_SINK && !usbhost_acquire_usb0());
			if (otg_oc_fault && !otg_fault_latched &&
			    (attachment == TYPEC_PARTNER_SINK || old_partner == TYPEC_PARTNER_SINK ||
			    host_engaged || otg_boost_active)) {
				otg_fault_latched = true;
				hakios_say("smb5: OTG overcurrent/fault (rt=0x%02x); stopping host\n",
				    (unsigned)dcdc_rt);
			}
			if ((port_detached || (attachment == TYPEC_PARTNER_SOURCE && sink_vbus && !sink_fault)) &&
			    have_rt && !otg_oc_fault) {
				otg_fault_latched = false;
			}
			if (attachment != TYPEC_PARTNER_SINK) {
				ramp_start_us = 0;
				handoff_failed = false;
				if (!otg_boost_active) {
					otg_fail_logged = false;
				}
			}

			bool source_starting = source_ok && attachment == TYPEC_PARTNER_SINK &&
			    !host_engaged && !handoff_failed && !otg_inhibited && !dwc3_host_configured;
			bool vbus_up = usbhost_otg_ramp_ready(attachment, misc, sm, have_rt, dcdc_rt) &&
			    ((otg_cfg & DCDC_OTG_HW_ENABLE) || (command & DCDC_OTG_ENABLE));
			if (source_starting && !vbus_up) {
				if (ramp_start_us == 0) {
					ramp_start_us = now;
				}
				uint64_t ramp_us = now - ramp_start_us;
				if (ramp_us >= 220000u) {
					handoff_failed = true;
					hakios_say("usbhost: OTG VBUS ramp timed out fsm=%02x sm=%02x misc=%02x\n",
					    sample.fsm, raw_sm, misc);
				} else if (ramp_us >= 100000u && !usb_otg_hw_overridden &&
				    (otg_cfg & DCDC_OTG_HW_ENABLE) && !(command & DCDC_OTG_ENABLE) &&
				    usbhost_vbus_state(attachment, misc, sm) == USBHOST_VBUS_SAFE0 &&
				    usbhost_otg_writable(&smb5_owners)) {
					usb_otg_saved_cfg = otg_cfg;
					if (write_register(dcdc_ch.write, DCDC_OTG_CONFIG,
					    (uint8_t)(otg_cfg & ~DCDC_OTG_HW_ENABLE))) {
						usb_otg_hw_overridden = true;
					}
				}
			}

			int boost = have_cmd ? !!(command & DCDC_OTG_ENABLE) : -1;
			cp_busy = bq_cp_in_flight() || bq_stop_pending() || pd_state.pps_contract;
			if (have_cmd && have_cfg) {
				struct smb5_otg_context otg_ctx = {
					.attachment = otg_fault_latched || handoff_failed || !have_rt || !typec_ok ?
					    TYPEC_FAULT : attachment,
					.typec_misc = misc,
					.typec_sm = sm,
					.otg_cmd = command,
					.otg_cfg = otg_cfg,
					.dcdc_rt_sts = have_rt ? dcdc_rt : 0u,
					.host_requested = monitor_host,
					.usbnet_active = otg_inhibited,
					.boost_active = otg_boost_active,
					.cp_active = cp_busy,
				};
				struct smb5_otg_result otg_res = smb5_apply_otg_vbus(&smb5_owners,
				    &otg_ctx, write_smb5_reg, NULL);
				if (otg_res.changed) {
					otg_boost_active = otg_res.enabled;
					usb_otg_boost_live = otg_boost_active;
					boost = otg_res.enabled ? 1 : 0;
					if (otg_res.ok || !otg_fail_logged) {
						hakios_say("smb5: OTG VBUS %s (%s)\n",
						    otg_res.desired ? (otg_res.ok ? "enabled" : "enable failed") :
							(otg_res.ok ? "disabled" : "disable failed"),
						    attachment_name(attachment));
					}
					otg_fail_logged = !otg_res.ok;
				}
			}
			if ((!have_cmd || !have_cfg) && otg_boost_active) {
				bool off = write_smb5_reg(NULL, SMB5_TARGET_DCDC, DCDC_OTG_COMMAND,
				    (uint8_t)(command & ~DCDC_OTG_ENABLE));
				otg_boost_active = !off;
				usb_otg_boost_live = !off;
				if (off || !otg_fail_logged) {
					hakios_say("smb5: OTG VBUS %s (status unavailable)\n",
					    off ? "disabled" : "disable failed");
				}
				otg_fail_logged = !off;
			}
			if (host_engaged && (attachment != TYPEC_PARTNER_SINK || !source_ok)) {
				usbhost_stop_session();
				host_engaged = false;
			}

			if (!usb_otg_software_policy && !cp_busy && !otg_boost_active && usb_otg_hw_overridden &&
			    (attachment != TYPEC_PARTNER_SINK || otg_fault_latched) &&
			    usbhost_otg_writable(&smb5_owners)) {
				if (write_register(dcdc_ch.write, DCDC_OTG_CONFIG, usb_otg_saved_cfg)) {
					usb_otg_hw_overridden = false;
					otg_cfg = usb_otg_saved_cfg;
				}
			}

			bool gadget_safe = typec_ok && !host_engaged && !qc_holds_usb0 &&
			    !otg_fault_latched && sink_vbus && !sink_fault &&
			    have_cmd && have_cfg && boost == 0 && !otg_boost_active && have_rt && !otg_oc_fault &&
			    (!usb_otg_hw_overridden || usb_otg_software_policy) && !dwc3_host_configured;
			if (usbhost_return_to_loader(attachment, gadget_safe, &source_ready_polls)) {
				usbhost_release_usb0();
				detached_hold_logged = false;
				if (!data_attach_sent && usb_handoff != NULL &&
				    usb_handoff->version == HK_USBHOST_VERSION && usb_handoff->loader_usb.value != 0 &&
				    usb_handoff->loader_ack.value == HK_USB0_OWNER_LOADER) {
					uint8_t apsd[2];
					if (read_registers(usbin_observer, USBIN_APSD_STATUS, apsd, sizeof(apsd)) &&
					    usbhost_data_attach_ready(&data_attach_sent, apsd[0], apsd[1])) {
						usb_handoff->data_attach.value++;
						__asm__ volatile("dsb sy" ::: "memory");
						hakios_say("usbhost: requested gadget reconnect for data attach\n");
					}
				}
			} else if (!host_engaged && !qc_holds_usb0 && usb0_owned_by_kernel && !detached_hold_logged) {
				detached_hold_logged = true;
				hakios_say("usbhost: holding USB0 after detach or fault\n");
			}

			if (source_starting && vbus_up && !handoff_failed &&
			    usbhost_source_powered(misc & TYPEC_CC2)) {
				host_engaged = true;
				usbhost_start_session();
			}

			if (attachment == TYPEC_FAULT) {
				fault_ticks++;
			} else {
				fault_ticks = 0;
			}
			if (attachment != TYPEC_UNSTABLE &&
			    (attachment != TYPEC_FAULT || fault_ticks >= 2u)) {
				int log_boost = boost;
				if (log_boost == 0 && have_cfg && (otg_cfg & DCDC_OTG_HW_ENABLE) != 0 &&
				    attachment == TYPEC_PARTNER_SINK && (sm & TYPEC_VSAFE5V) != 0) {
					log_boost = 2;
				}
				uint32_t sig = usbhost_log_signature(attachment, misc, sm, log_boost);
				if (!have_last_sig && attachment == TYPEC_DETACHED && log_boost <= 0) {
					last_sig = sig;
					have_last_sig = true;
				} else if ((!have_last_sig || sig != last_sig) &&
				    (attachment != TYPEC_PARTNER_SOURCE || !have_last_sig ||
				    (last_sig >> 16) != TYPEC_PARTNER_SOURCE || now >= next_source_log_us)) {
					hakios_say("usbhost: %s; CC2=%u VBUS=%u vSafe0V=%u vSafe5V=%u boost=%s; %s (sink=0x%02x src=0x%02x misc=0x%02x fsm=0x%02x sm=0x%02x)\n",
					    attachment_name(attachment),
					    attachment == TYPEC_DETACHED ? 0u : (unsigned)!!(misc & TYPEC_CC2),
					    attachment == TYPEC_DETACHED ? 0u : (unsigned)!!(misc & TYPEC_VBUS_PRESENT),
					    attachment == TYPEC_DETACHED ? 0u : (unsigned)!!(sm & TYPEC_VSAFE0V),
					    attachment == TYPEC_DETACHED ? 0u : (unsigned)!!(sm & TYPEC_VSAFE5V),
					    log_boost < 0 ? "unavailable" : log_boost == 2 ? "hw" : log_boost ? "on" : "off",
					    vbus_name(usbhost_vbus_state(attachment, misc, sm)),
					    (unsigned)sink, (unsigned)src, (unsigned)misc, (unsigned)sample.fsm, (unsigned)raw_sm);
					last_sig = sig;
					have_last_sig = true;
					next_source_log_us = now + 15000000ULL;
				}
			}
		}

		if (!monitor_host && (last_state != (int)attachment || last_misc != misc || last_sm != sm) &&
		    (attachment != TYPEC_PARTNER_SOURCE || last_state != (int)attachment || now >= next_source_log_us)) {
			hakios_say("smb5: port %s; sink=0x%02x source=0x%02x misc=0x%02x sm=0x%02x\n",
			    attachment_name(attachment), (unsigned)sink, (unsigned)src, (unsigned)misc, (unsigned)raw_sm);
			last_state = attachment;
			last_misc = misc;
			last_sm = sm;
			next_source_log_us = now + 15000000ULL;
		}
		if (bq_active_source == BQ_SRC_QC3 && bq_cp_in_flight() && pd_state.rx_enabled &&
		    bq_sink_ready() && pd_drain_rx(&pd_state)) {
			bq_abort_to_normal(&pd_state, &last_charge, true, "PD source detected during QC3");
		}
		if ((pd_state.pps_contract || (pd_state.fixed_contract && pd_state.negotiated_mv > 5000u)) &&
		    !pd_phy_contract_quiet(read_pd, &pd_ch.observer)) {
			bq_abort_to_normal(&pd_state, &last_charge, true, "PD contract interrupted");
		}
		if (monitor_pd && !pd_active_capable() && sink_vbus) {
			struct pd_frame frame;
			enum pd_capture capture = pd_peek(read_pd, &pd_ch.observer, &frame);
			if (capture == PD_READ_ERROR && !pd_failed) {
				hakios_say("usbpd: PM8150B PD PHY read failed\n");
			}
			pd_failed = capture == PD_READ_ERROR;
			if (capture == PD_FRAME && (frame.length != last_frame.length ||
			    memcmp(frame.bytes, last_frame.bytes, frame.length) != 0)) {
				report_pd(&frame);
				memcpy(last_frame.bytes, frame.bytes, frame.length);
				last_frame.length = frame.length;
			}
		} else {
			last_frame.length = 0;
		}
		if (!sink_vbus) {
			memset(&pd_state, 0, sizeof(pd_state));
			memset(&bq_qc3_tracker, 0, sizeof(bq_qc3_tracker));
			bq_qc3_ceiling_vbat_mv = 0u;
			bq_active_source = BQ_SRC_NONE;
			if (fastcharge_active || qc_config_saved) {
				bool ok = smb5_force_5v_and_reset(&smb5_owners, last_charge.options,
				    write_smb5_reg, NULL);
				ok = smb5_icl_mode(false) && ok;
				ok = qc_restore_config() && ok;
				hakios_say("smb5: sink VBUS unavailable; fastcharge reset %s (5000 mV ICL=%u mA)\n",
				    ok ? "ok" : "failed", SMB5_SAFE_ICL_MA);
				fastcharge_active = !ok;
			} else if (have_charge || charge_failed) {
				hakios_say("smb5: sink VBUS unavailable\n");
			}
			have_charge = charge_failed = logged_sdp = false;
			aicl_reruns = aicl_low_polls = 0;
			forced_5v = qc_tried = qc_high = type_checked = false;
			memset(&qc_retry, 0, sizeof(qc_retry));
			next_sink_block_log_us = 0;
			prior_sink_ready = false;
			charge_wait_ms = 0;
		} else {
			bool discover = pd_active_capable() && !bq_cp_in_flight() && !bq_stop_pending() &&
			    !otg_boost_active && !usb_otg_boost_live && !host_engaged;
			struct typec_sample ready_sample = {0};
			bool sink_ready = bq_read_ready_sink(&ready_sample) &&
			    (ready_sample.misc & TYPEC_CC2) == (misc & TYPEC_CC2);
			if (sink_ready && !prior_sink_ready) {
				charge_wait_ms = 0;
			}
			prior_sink_ready = sink_ready;
			if (discover && sink_ready) {
				uint8_t phy_status;
				if (pd_state.rx_enabled && pd_phy_tx_status(read_pd, &pd_ch.observer, &phy_status) &&
				    (phy_status & PDPHY_INT_SIG_RX)) {
					if (pd_state.fixed_contract) {
						bq_abort_to_normal(&pd_state, &last_charge, false, "PD hard reset");
						fastcharge_active = bq_reset_pending;
					} else {
						uint8_t attempts = pd_state.caps_attempts;
						memset(&pd_state, 0, sizeof(pd_state));
						pd_state.caps_attempts = attempts;
					}
				}
				bool received = pd_state.rx_enabled && pd_drain_rx(&pd_state);
				if (received) {
					charge_wait_ms = 0;
				}
				if (!qc_tried && !bq_stop_pending() && pd_caps_pending(true, pd_state.have_caps, pd_state.caps_attempts)) {
					received = pd_request_caps(&pd_state, ready_sample.misc, ready_sample.sink);
					charge_wait_ms = 0;
				}
				if (received && !qc_high && !pd_state.fixed_contract && !pd_state.pps_contract) {
					(void)pd_start_sink_contract(&pd_state);
				}
			} else if (!sink_ready && now_us() >= next_sink_block_log_us) {
				uint8_t command = 0xff;
				(void)read_registers(dcdc_observer, DCDC_OTG_COMMAND, &command, 1);
				hakios_say("usbpd: sink blocked misc=0x%02x sink=0x%02x fsm=0x%02x sm=0x%02x otg=0x%02x fault=%u\n",
				    (unsigned)ready_sample.misc, (unsigned)ready_sample.sink, (unsigned)ready_sample.fsm,
				    (unsigned)ready_sample.sm, (unsigned)command,
				    (unsigned)typec_sink_fault(ready_sample.misc, ready_sample.sink));
				next_sink_block_log_us = now_us() + 15000000ULL;
			}
			pd_report_caps(&pd_state);
			if (usbin_observer && charge_wait_ms == 0) {
				struct smb5_status charge;
				if (read_smb5_status(&charge)) {
					if (!have_charge || memcmp(&charge, &last_charge, sizeof(charge)) != 0) {
						report_smb5(&charge);
						last_charge = charge;
					}
					bool otg_active = otg_boost_active || usb_otg_boost_live ||
					    host_engaged || attachment == TYPEC_PARTNER_SINK;
					bool proprietary = !pd_state.have_caps &&
					    !pd_caps_pending(pd_active_capable(), pd_state.have_caps, pd_state.caps_attempts);
					bool qc_source = smb5_qc_eligible(charge.apsd[0], charge.apsd[1]);
					bool look_again = false;
					if (proprietary && !type_checked && sink_ready && !otg_active && !bq_cp_in_flight() &&
					    !bq_stop_pending() && smb5_type_doubtful(charge.apsd[0], charge.apsd[1]) &&
					    usbin_ch.write != 0 && usb_handoff != NULL && usb_handoff->loader_usb.value != 0) {
						if (!qc_holds_usb0 && (charge.apsd[1] & SMB5_APSD_FLOAT) && hakios_mtp_host_present()) {
							type_checked = true;
						} else {
							qc_holds_usb0 = true;
							look_again = !usbhost_acquire_usb0();
							if (!look_again) {
								type_checked = true;
								charger_type_again(&charge);
								qc_source = smb5_qc_eligible(charge.apsd[0], charge.apsd[1]);
							}
						}
					}
					if (!look_again && qc_holds_usb0 && !qc_high && !bq_cp_in_flight() &&
					    (charge.apsd[0] & SMB5_APSD_DONE) && !qc_source) {
						qc_holds_usb0 = false;
						if (!monitor_host) {
							usbhost_release_usb0();
						}
					}
					bool qc_lines_ready = (qc_holds_usb0 && usb0_owned_by_kernel) ||
					    (!usbnet_active && !usb_handoff_present);
					if (proprietary && qc_source && !qc_lines_ready && !otg_active && sink_ready &&
					    smb5_fastcharge_writable(&smb5_owners) &&
					    usb_handoff != NULL) {
						if (usb_handoff->loader_usb.value != 0) {
							qc_holds_usb0 = true;
							qc_lines_ready = usbhost_acquire_usb0();
						} else {
							qc_lines_ready = true;
						}
					}
					if (!proprietary && qc_high && !qc_return_5v(&charge)) {
						bq_reset_pending = true;
					}
					if ((pd_state.apdo_count && !pd_state.pps_failed) || bq_cp_in_flight() || bq_stop_pending() ||
					    (proprietary && qc_lines_ready && !qc_tried && !qc_high &&
					    (charge.apsd[0] & USBIN_QC_AUTH_DONE) &&
					    (charge.apsd[1] & SMB5_APSD_QC3))) {
						bq_charge_pump_step(&pd_state, &charge, sink_vbus, otg_active);
					}
					if (bq_phase == BQ_PHASE_COOLDOWN && !bq_stop_pending() && now >= bq_cooldown_until_us) {
						bq_phase = BQ_PHASE_IDLE;
					}
					if (proprietary && qc_lines_ready && !bq_cp_in_flight() && !bq_stop_pending()) {
						if (!otg_active && bq_sink_ready() && smb5_fastcharge_writable(&smb5_owners) &&
						    bq_phase != BQ_PHASE_COOLDOWN && !qc_negotiate(&charge)) {
							bq_reset_pending = true;
						}
						fastcharge_active |= qc_high;
						last_charge = charge;
					}
					if (!bq_cp_in_flight() && !bq_stop_pending() && !otg_active && !(charge.error & 2u) &&
					    (charge.usbin & 0x3eu) == 0x10u &&
					    bq_phase != BQ_PHASE_COOLDOWN && bq_sink_ready()) {
						if (!pd_negotiate_fixed_step(&pd_state, &charge, &fastcharge_active) &&
						    !pd_state.have_caps && !pd_caps_pending(pd_active_capable(), pd_state.have_caps, pd_state.caps_attempts)) {
							apply_fastcharge_plan(&charge, sink, &fastcharge_active, &logged_sdp);
						}
						if (!pd_caps_pending(pd_active_capable(), pd_state.have_caps, pd_state.caps_attempts)) {
							keep_charging(&charge,
							    qc_high || (pd_state.fixed_contract && pd_state.negotiated_mv > 5000u));
						}
					} else if (pd_state.fixed_contract &&
					    (pd_state.negotiated_mv > 5000u || (fastcharge_active && bq_phase != BQ_PHASE_COOLDOWN)) &&
					    !bq_cp_in_flight() && !bq_stop_pending()) {
						bq_abort_to_normal(&pd_state, &charge, true, "fixed PDO conditions lost");
						fastcharge_active = bq_reset_pending;
					}
					have_charge = true;
					charge_failed = false;
				} else {
					if (qc_high || bq_cp_in_flight() || bq_stop_pending() || pd_state.pps_contract ||
					    (pd_state.fixed_contract && pd_state.negotiated_mv > 5000u)) {
						bq_abort_to_normal(&pd_state, &last_charge, true, "smb5 read failed");
						qc_high = bq_reset_pending && qc_high;
					}
					if (!charge_failed) {
						hakios_say("smb5: charger status read failed\n");
					}
					have_charge = false;
					charge_failed = true;
				}
				charge_wait_ms = (qc_holds_usb0 && !usb0_owned_by_kernel) ? USB_POLL_MS :
				    bq_phase == BQ_PHASE_QC3_RAMPING ? BQ_QC3_RAMP_POLL_MS :
				    (bq_cp_in_flight() || bq_stop_pending()) ? BQ_ACTIVE_POLL_MS : SMB5_POLL_MS;
			}
		}
sleep:
		{
			bool cp_active = bq_cp_in_flight() || bq_stop_pending();
			unsigned target_step = bq_phase == BQ_PHASE_QC3_RAMPING ? BQ_QC3_RAMP_POLL_MS :
			    cp_active ? BQ_ACTIVE_POLL_MS : poll_ms;
			unsigned step_ms = target_step < poll_ms ? target_step : poll_ms;
			if (candidate.pending || link.partner != TYPEC_DETACHED || link_result == TYPEC_LINK_LOST ||
			    otg_boost_active || otg_fault_latched) {
				step_ms = TYPEC_ACTIVE_POLL_MS;
			}
			bool dark = !usb_xhci_running && !host_engaged && !candidate.pending && !link.pending &&
			    !cp_active && !pd_state.rx_enabled && !otg_boost_active && !otg_fault_latched &&
			    link.partner == TYPEC_DETACHED && port_detached && hakios_display_dark();
			if (dark) {
				if (!dark_said) {
					dark_said = true;
					hakios_say("sleep_key: usb port monitor every %u ms while dark and idle (attach check %u ms)\n",
					    USB_POLL_DARK_MS, PD_ATTACH_DARK_MS);
				}
				step_ms = USB_POLL_DARK_MS;
			} else {
				dark_said = false;
			}
			uint64_t wait_start = now_us();
			if (poll_attach && !cp_active && step_ms >= PD_ATTACH_POLL_MS) {
				usb_wait_typec_attach(attach_misc, step_ms, dark);
			} else if (dark) {
				hakios_display_sleep_ms(step_ms);
			} else {
				delay_for_interval(step_ms, NSEC_PER_MSEC);
			}
			uint64_t elapsed_ms = (now_us() - wait_start) / 1000;
			charge_wait_ms = charge_wait_ms > elapsed_ms ? charge_wait_ms - (unsigned)elapsed_ms : 0;
		}
	}
}

/*
 * Called from arch/arm64/kernel/loader_return.c on shutdown/reboot/panic (interrupts off,
 * secondary cores stopped). Halts xHCI, drops OTG 5 V VBUS boost, restores DWC3 Device mode,
 * and signals the loader to reclaim USB0.
 */
void
hakios_usbhost_quiesce(void)
{
	bq_disable_all();
	if ((qc_high || qc_config_saved || bq_cp_in_flight() || bq_reset_pending) && usbin_ch.write != 0) {
		(void)hakios_spmi_write(usbin_ch.write, USBIN_ADAPTER_ALLOW, SMB5_ADAPTER_ALLOW_5V);
	}
	if ((qc_high || qc_config_saved || bq_active_source == BQ_SRC_QC3 || bq_reset_pending) && usbin_ch.write != 0) {
		(void)hakios_spmi_write(usbin_ch.write, USBIN_CMD_HVDCP_2, USBIN_FORCE_5V);
	}
	if (qc_config_saved) {
		(void)hakios_spmi_write(usbin_ch.write, USBIN_ICL_CFG, SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA);
		(void)hakios_spmi_write(usbin_ch.write, USBIN_AICL_OPTIONS, qc_saved_aicl);
		(void)hakios_spmi_write(usbin_ch.write, USBIN_AICL_CONT, qc_saved_threshold);
		(void)hakios_spmi_write(dcdc_ch.write, DCDC_FSW_SELECT, qc_saved_fsw);
	}
	bool halted = !dwc3_host_configured;
	if (dwc3_host_configured && usb0_base != 0) {
		uint32_t op = rd(usb0_base) & 0xffu;
		if (op >= 0x20u && op != 0xffu) {
			wr(usb0_base + op + XHCI_OP_USBCMD, 0u);
			for (unsigned us = 0; us < 20000u; us += 10u) {
				uint32_t status = rd(usb0_base + op + XHCI_OP_USBSTS);
				if (status != UINT32_MAX && (status & XHCI_STS_HCH) != 0) {
					halted = true;
					break;
				}
				delay(10);
			}
		}
		usb_xhci_running = false;
		sysctl_usbhost_active = 0u;
	}
	if (usb_otg_boost_live && dcdc_ch.write != 0) {
		(void)hakios_spmi_write(dcdc_ch.write, DCDC_OTG_COMMAND, 0u);
		usb_otg_boost_live = false;
	}
	if (usb_otg_hw_overridden && dcdc_ch.write != 0) {
		(void)hakios_spmi_write(dcdc_ch.write, DCDC_OTG_CONFIG, usb_otg_saved_cfg);
		usb_otg_hw_overridden = false;
	}
	if (halted) {
		if (usb0_owned_by_kernel && usb0_base != 0) usbhost_restore_dwc3(false);
		if (dwc3_host_configured) return;
		if (usb_handoff != NULL) {
			usb_handoff->kernel_req.value = HK_USB0_OWNER_LOADER;
			__asm__ volatile("dsb sy" ::: "memory");
		}
		usb0_owned_by_kernel = false;
	} else {
		hakios_say("usbhost: xHCI halt failed; USB0 release withheld\n");
	}
}

static void
usbhost_map_loader_handoff(void)
{
	DTEntry chosen;
	const void *value;
	unsigned int size;
	uint64_t pa = 0;

	if (SecureDTLookupEntry(NULL, "/chosen", &chosen) != kSuccess ||
	    SecureDTGetProperty(chosen, "usbhost-handoff-pa", &value, &size) != kSuccess) {
		return;
	}
	usb_handoff_present = true;
	if (size != sizeof(pa)) {
		return;
	}
	memcpy(&pa, value, sizeof(pa));
	if (pa == 0 || (pa % HK_USBHOST_PAGE) != 0 || pa > UINT64_MAX - HK_USBHOST_MAP_SIZE) {
		return;
	}
	struct hk_usbhost_handoff *h = (struct hk_usbhost_handoff *)ml_io_map_unmappable(
	    (vm_offset_t)pa, HK_USBHOST_MAP_SIZE, VM_WIMG_WCOMB);
	if (h == NULL || h->magic != HK_USBHOST_MAGIC || (h->version != HK_USBHOST_VERSION && h->version != 2u)) {
		if (h != NULL) {
			ml_io_unmap((vm_offset_t)h, HK_USBHOST_MAP_SIZE);
		}
		return;
	}
	usb_handoff = h;
	hakios_say("usbhost: loader handoff ready at 0x%llx (loader_usb=%u)\n",
	    (unsigned long long)pa, h->loader_usb.value);
}

void
hakios_usbhost_init(void)
{
	uint32_t host = 0, pd = 0, net = 0;
	monitor_host = PE_parse_boot_argn("usbhost", &host, sizeof(host)) && host == 1;
	monitor_pd = PE_parse_boot_argn("usbpd", &pd, sizeof(pd)) && pd == 1;
	usbnet_active = PE_parse_boot_argn("usbnet", &net, sizeof(net)) && net == 1;
	const char *prefix = monitor_host ? "usbhost" : monitor_pd ? "usbpd" : "smb5";
	const struct hakios_board *board = hakios_board();
	if (board == NULL || strcmp(board->name, "nabu") != 0) {
		if (monitor_host || monitor_pd) {
			hakios_say("%s: PM8150B monitor requires nabu\n", prefix);
		}
		return;
	}
	if (!hakios_spmi_map(&arb) || !find_channel(&typec_ch, PM8150B_TYPEC)) {
		hakios_say("%s: PM8150B Type-C channel unavailable\n", prefix);
		return;
	}
	typec_observer = typec_ch.observer;
	find_channel(&dcdc_ch, PM8150B_DCDC);
	find_channel(&chgr_ch, PM8150B_CHGR);
	find_channel(&batif_ch, PM8150B_BATIF);
	find_channel(&misc_ch, PM8150B_MISC);
	find_channel(&adc_ch, PM8150B_ADC);
	find_channel(&usbin_ch, PM8150B_USBIN);
	find_channel(&pd_ch, PM8150B_PDPHY);
	uint32_t pd_apid = UINT32_MAX;
	if (hakios_spmi_irq_apid(&arb, PM8150B_PDPHY, &pd_apid)) {
		pd_irq_channel = pd_ch.index == pd_apid ? pd_ch.write : hakios_spmi_map_write(pd_apid);
		if (pd_irq_channel && !pd_ch.write) {
			pd_ch = (struct pm8150b_chan){
				.index = pd_apid,
				.owner = arb.system,
				.observer = hakios_spmi_observer(&arb, pd_apid),
				.write = pd_irq_channel,
				.found = true,
			};
		}
	}
	if (pd_ch.found) {
		hakios_say("usbpd: IRQ APID %d polling %s\n",
		    pd_apid == UINT32_MAX ? -1 : (int)pd_apid, pd_active_capable() ? "ready" : "unavailable");
	}
	for (uint32_t n = 0; pd_ch.write && n < arb.channels; n++) {
		if (SPMI_ID_OF(hakios_spmi_channel_map(&arb, n)) == PM8150_LDO2) {
			pd_supply_observer = hakios_spmi_observer(&arb, n);
			break;
		}
	}
	dcdc_observer = dcdc_ch.observer;
	chgr_observer = chgr_ch.observer;
	usbin_observer = usbin_ch.observer;
	smb5_owners = (struct smb5_spmi_owners){
		.system_ee = arb.system,
		.chgr_found = chgr_ch.found,
		.dcdc_found = dcdc_ch.found,
		.usbin_found = usbin_ch.found,
		.chgr_owner = chgr_ch.owner,
		.dcdc_owner = dcdc_ch.owner,
		.usbin_owner = usbin_ch.owner,
		.chgr_writable = chgr_ch.write != 0,
		.dcdc_writable = dcdc_ch.write != 0,
		.usbin_writable = usbin_ch.write != 0,
	};
	hakios_say("smb5: SPMI owners (EE=%u): CHGR=%d DCDC=%d USBIN=%d TYPEC=%d PDPHY=%d MISC=%d ADC=%d\n",
	    arb.system,
	    chgr_ch.found ? (int)chgr_ch.owner : -1,
	    dcdc_ch.found ? (int)dcdc_ch.owner : -1,
	    usbin_ch.found ? (int)usbin_ch.owner : -1,
	    typec_ch.found ? (int)typec_ch.owner : -1,
	    pd_ch.found ? (int)pd_ch.owner : -1,
	    misc_ch.found ? (int)misc_ch.owner : -1,
	    adc_ch.found ? (int)adc_ch.owner : -1);
	hakios_say("smb5: fastcharge %s\n",
	    smb5_fastcharge_writable(&smb5_owners) ? "enabled" : "read-only");
	if (!dcdc_observer || !chgr_observer || !usbin_observer) {
		hakios_say("smb5: PM8150B charger channels unavailable\n");
		usbin_observer = 0;
	}

	usb_typec_configure_debounce(prefix);

	if (monitor_host) {
		usbhost_map_loader_handoff();

		uint8_t mode = 0;
		uint8_t otg[DCDC_OTG_CONFIG - DCDC_OTG_LIMIT + 1] = {0};
		bool have_otg = read_registers(dcdc_observer, DCDC_OTG_LIMIT, otg, sizeof(otg));
		if (have_otg) {
			unsigned limit_ma = usbhost_otg_limit_ma(otg[0]);
			hakios_say("usbhost: initial PM8150B OTG enable=%s limit=%u mA writable=%u\n",
			    otg[DCDC_OTG_CONFIG - DCDC_OTG_LIMIT] & DCDC_OTG_HW_ENABLE ? "hardware" : "software",
			    limit_ma, (unsigned)usbhost_otg_writable(&smb5_owners));
			if (usbhost_otg_writable(&smb5_owners)) {
				uint8_t next_lim = usbhost_otg_limit_config(otg[0]);
				uint8_t actual = otg[0];
				bool ok = next_lim == actual ||
				    (write_register(dcdc_ch.write, DCDC_OTG_LIMIT, next_lim) &&
				    read_registers(dcdc_observer, DCDC_OTG_LIMIT, &actual, 1) && actual == next_lim);
				hakios_say("usbhost: PM8150B OTG current limit %s raw=0x%02x (%u mA)\n",
				    ok ? "configured" : "unverified", actual, usbhost_otg_limit_ma(actual));
			}
		} else {
			hakios_say("usbhost: initial PM8150B OTG configuration unavailable\n");
		}

		if (read_registers(typec_observer, TYPEC_MODE_CFG, &mode, 1)) {
			hakios_say("usbhost: initial PM8150B Type-C policy %s (0x%02x)\n",
			    typec_mode_name(mode), (unsigned)mode);
			if (usbhost_typec_needs_drp(mode)) {
				if (have_otg) {
					usbhost_prepare_otg(mode, otg[DCDC_OTG_CONFIG - DCDC_OTG_LIMIT]);
				}
				uint8_t next_mode = mode;
				bool drp_ok = smb5_ensure_typec_drp(mode, typec_ch.write != 0,
				    write_smb5_reg, NULL, &next_mode);
				hakios_say("usbhost: switch Type-C policy to hardware DRP %s (0x%02x)\n",
				    drp_ok ? "ok" : "failed", (unsigned)next_mode);
			}
		} else {
			hakios_say("usbhost: initial PM8150B Type-C policy unavailable\n");
		}

		if (!usbhost_handoff_available() && usbnet_active) {
			hakios_say("smb5: OTG VBUS inhibited while usbnet=1 owns DWC3 (no loader handoff)\n");
		} else {
			gcc_base = ml_io_map(SM8150_GCC_BASE, SM8150_GCC_SIZE);
			phy0_base = ml_io_map(SM8150_QUSB2_PHY_BASE, SM8150_QUSB2_PHY_SIZE);
			usb0_base = ml_io_map(SM8150_USB0_BASE, SM8150_USB0_SIZE);
			if (phy0_base != 0) {
				vm_offset_t rcal = ml_io_map(SM8150_USB0_PHY_RCAL, sizeof(uint32_t));
				if (rcal != 0) {
					phy0_rcal = rd(rcal);
				}
			}
			if (gcc_base != 0) {
				struct dwc3_mmio gcc_io = { .read32 = mmio_read32, .write32 = NULL, .ctx = &gcc_base };
				uint32_t gdscr = 0, master = 0;
				bool powered = gcc_usb30_prim_powered(&gcc_io, &gdscr, &master);
				hakios_say("usbhost: GCC USB30_PRIM gdscr=0x%08x master=0x%08x (%s)\n",
				    gdscr, master, powered ? "powered" : "off");
			}
			usb_msc_bmajor = bdevsw_add(-1, &usb_msc_bdevsw);
			usb_msc_cmajor = usb_msc_bmajor < 0 ? -1 :
			    cdevsw_add_with_bdev(-1, &usb_msc_cdevsw, usb_msc_bmajor);
			if (usb_msc_cmajor < 0) {
				hakios_say("usbhost: could not register USB MSC bdevsw/cdevsw\n");
			}
			thread_t wthread;
			if (kernel_thread_start(usbhost_worker, NULL, &wthread) == KERN_SUCCESS) {
				thread_deallocate(wthread);
				usb_worker_started = true;
			} else {
				hakios_say("usbhost: could not start xHCI worker thread\n");
			}
		}
	}

	if (monitor_pd) {
		pd_observer = pd_ch.observer;
		if (pd_observer == 0) {
			hakios_say("usbpd: PM8150B PD PHY channel unavailable\n");
			monitor_pd = false;
		} else {
			hakios_say("usbpd: monitoring pending RX; 9 V requires authorization from firmware charger policy\n");
		}
	}
	bq_probe_bus();
	if (monitor_host || monitor_pd || usbin_observer) {
		thread_t thread;
		if (kernel_thread_start(usb_monitor, NULL, &thread) == KERN_SUCCESS) {
			thread_deallocate(thread);
		} else {
			hakios_say("%s: could not start USB monitor\n", prefix);
		}
	}
}
