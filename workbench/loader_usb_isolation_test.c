#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sched.h>

#include "../arch/arm64/boot/efi.h"
#include "../arch/arm64/boot/src/block_page.h"

#define BLOCK_BUFFER_SIZE 4096
#define PSCI_CPU_ON 0xc4000003u
#define START_SECONDS 5
#define NOTE_SECONDS 24
#define SILENCE_SECONDS 50
#define CTX_LOG_PA 0
#define CTX_KSP 7

static struct loader_block block_shared;
static int block_enabled = 1, block_dsu_part = -1, block_data_part = 1, block_write_part = -1;
static int block_data_writable;
static unsigned hc_refused_reads, block_writes_refused;
static uint64_t block_writes, block_write_bytes;
static uint8_t dma[BLOCK_BUFFER_SIZE];
static uint8_t *block_dma_buffer = dma;
static efi_block_io *block_bios[BLOCK_MAX_PARTS];
static int charger_enabled, charger_live_poll, wdt_armed;
static uint64_t other_cpu_stage, other_cpu_done, psci_by_hvc;
static uint64_t other_cpu_probe_key0, other_cpu_probe_key1, other_cpu_probe_autia;
static uint64_t g_probe_keys_pa, secondary_probe[8], loader_ctx[8];
static struct { uint64_t entry, boot_args, probe_keys_pa; } other_cpu_start;
static const struct { int psci_hvc, log_other_cpu; struct { uint64_t write_first; } own; } platform;
#define PLAT (&platform)

struct kernel_live {
	uint64_t heartbeat, stop, log, log_len, log_head, log_ring, crumb, log_ring_at, log_wrapped;
};
static const struct kernel_live *running_live;
static int reboot_after_return;
static uint64_t running_slide;
static uint64_t ticks;
static unsigned silence_reports, reads, usb_stops, usb_starts, stall_reports, served_reports;
static uint64_t usb_worker_mpidr = 0x100;
static uint64_t usb_worker_progress, usb_worker_fault[4];
static unsigned usb_worker_stop;
static uint8_t command_rx[128];
static uint8_t *usb_rx_buf = command_rx;
static unsigned usb_events, uploads_started, log_uploads, short_upload;
static char dma_command[128], received[128];
static char log_buf[32768] = "loader log\n";
static uint32_t log_len = 11;
static char out_buf[65536];
static char kernel_log[64] = "live kernel log";
static uint32_t kernel_log_len = sizeof("live kernel log") - 1;
static uint32_t kernel_ring_at;
static uint8_t kernel_wrapped;
static char expected_log[128] = "loader log\n\n== KERNEL LOG (the kernel is still running) ==\nlive kernel log";
static int screen_quiet;
static pthread_t worker;
static atomic_int worker_stalled, worker_release;
static atomic_int cpu_active;
static int stalled_transfer, stop_fails, start_fails, gadget_configured;
static usb_device_protocol *USB;
static usb_device_descriptor_set usb_set;
static int usbhost_kernel_owns, usb_rx_queued, usb_tx_busy, usb_connected;
static int usb_hw_init, usb_hw_reset_seen;
static uint64_t usb_hw_cfg_since, usb_hw_ep1_missing_since, usb_rx_err_at;

#define CNTVCT_EL0 0
#define CNTFRQ_EL0 1
#define READ_SYSREG(r) ((r) == CNTFRQ_EL0 ? 4ULL : ticks)
static void print(const char *fmt, ...)
{
	if (strstr(fmt, "kernel heartbeat silent")) silence_reports++;
	if (strstr(fmt, "isolated gadget stalled")) stall_reports++;
	if (strstr(fmt, "while gadget stalled")) served_reports++;
}
static void flush_log(void) {}
static void put_char(char c) { (void)c; }
static void other_cpu_entry(void) {}
static void secondary_cpu_entry(void) {}
static void charger_poll(void) {}
static void wdt_pet(void) {}
static int hc_list_is_uefis(void) { return 1; }
static uint64_t seconds_since(uint64_t then) { return ticks - then; }
static void clean_dcache(uint64_t a, uint64_t b) { (void)a; (void)b; }
static void flush_dcache(uint64_t begin, uint64_t end);
static void invalidate_dcache(uint64_t begin, uint64_t end)
{
	assert(begin == (uintptr_t)command_rx);
	memcpy(command_rx, dma_command, end - begin);
}
static efi_status usb_submit(uint8_t endpoint, uint64_t len, uint8_t *buf)
{
	return USB->send(endpoint, len, buf);
}

static void
log_snapshot(const struct kernel_live *live, uint64_t slide)
{
	(void)live;
	(void)slide;
}

static efi_status
stalled_event(uint32_t *event, uint64_t *size, usb_device_event_data *data)
{
	assert(stalled_transfer);
	if (usb_events < 8) {
		if (!usb_rx_queued) {
			*event = UsbDeviceEventNoEvent;
			return 0;
		}
		static const char *const commands[] = { "oem log", "upload", "oem log", "upload", "upload", "oem stop", "oem reboot", "upload" };
		if (usb_events == 2) {
			assert(!strcmp(received, expected_log));
			strcat(kernel_log, " advanced");
			kernel_log_len = strlen(kernel_log);
			strcat(expected_log, " advanced");
			log_uploads = 0;
		}
		const char *command = commands[usb_events++];
		memcpy(dma_command, command, strlen(command));
		*event = UsbDeviceEventTransferNotification;
		*size = sizeof(*data);
		data->transfer.endpoint_index = 1;
		data->transfer.status = UsbDeviceTransferStatusCompleteOK;
		data->transfer.bytes_completed = strlen(command);
		return 0;
	}
	atomic_store(&worker_stalled, 1);
	while (!atomic_load(&worker_release)) sched_yield();
	*event = UsbDeviceEventNoEvent;
	return 0;
}

static int usb_hw_stopped;
static efi_status
stop_gadget(void)
{
	assert(usb_hw_stopped);
	usb_stops++;
	return stop_fails ? EFI_ERROR_BIT | 7 : 0;
}

static efi_status
start_gadget(usb_device_descriptor_set *descriptors)
{
	assert(descriptors == &usb_set);
	
	usb_starts++;
	return start_fails ? EFI_ERROR_BIT | 7 : 0;
}

static efi_status
send_gadget(uint8_t endpoint, uint64_t size, void *buffer)
{
	assert(endpoint == 1 && size == sizeof(command_rx) && buffer == command_rx);
	return 0;
}

static usb_device_protocol gadget = {
	.send = send_gadget,
	.handle_event = stalled_event,
	.stop = stop_gadget,
	.start_ex = start_gadget,
};

static void usbnet_cancel(void) {}
static void usb_drain_aborted(uint8_t endpoint) { (void)endpoint; }
static void mtp_link_changed(void) {}
#define USB_EP_IN 0x81
#define USB_EP_OUT 0x01
#define USB_CHUNK 4
static const char *staged_data;
static uint64_t staged_len;
static unsigned log_replies;
static int starts_with(const char *s, const char *prefix) { return !strncmp(s, prefix, strlen(prefix)); }
#include "../arch/arm64/boot/src/live_log.c"
static void compose_logs(const char *s, uint64_t n) { (void)s; (void)n; assert(0); }
static int fb_reply(const char *status, const char *msg)
{
	assert(!strcmp(status, "OKAY") && !*msg);
	log_replies++;
	return 0;
}
static int fb_reply_data(uint64_t n)
{
	assert(n == strlen(expected_log));
	uploads_started++;
	return 12;
}
static int64_t usb_tx(const uint8_t *data, uint64_t n)
{
	if (uploads_started == 2 && !short_upload) {
		short_upload = 1;
		return 0;
	}
	if (uploads_started == 3 && !log_uploads) n--;
	if (uploads_started == 4) {
		uint32_t event = UsbDeviceEventNoEvent;
		uint64_t size = 0;
		usb_device_event_data transfer;
		USB->handle_event(&event, &size, &transfer);
		return -1;
	}
	memcpy(received + log_uploads, data, n);
	log_uploads += n;
	return (int64_t)n;
}
#include "../arch/arm64/boot/src/log_command.c"
#include "../arch/arm64/boot/src/usbhost_handoff.c"
#define USB_CMD_RX_LEN 128
enum { NET_IDLE };
static int net_phase;
static int mtp_busy(void) { return 0; }
static void mtp_poll(void) {}
static void usbnet_poll_session(void) {}
static int usb_hw_check(void) { return 0; }
static int usb_hw_read(uint32_t *a, uint32_t *b, uint32_t *c)
{
	assert(!usb_hw_stopped);
	*a = gadget_configured ? 7u << 3 : 0;
	*b = 0;
	*c = gadget_configured ? 0xf : 3;
	return 1;
}
static void usb_state_changed(const usb_device_event_data *data) { (void)data; assert(0); }
static int mtp_event(uint32_t msg, const usb_device_event_data *data)
{
	(void)msg; (void)data; return 0;
}
static void queue_kernel_stop(int reboot);
static void fb_command(char *cmd)
{
	assert(running_live != NULL && atomic_load(&cpu_active));
	if (!strcmp(cmd, "oem stop")) queue_kernel_stop(0);
	else if (!strcmp(cmd, "oem reboot")) queue_kernel_stop(1);
	else assert(fb_log_command(cmd, 1));
}
#include "../arch/arm64/boot/src/usb_poll_command.c"
#include "../arch/arm64/boot/src/usb_worker_poll.c"
static void *worker_thread(void *arg)
{
	(void)arg;
	while (!atomic_load(&cpu_active)) sched_yield();
	while (!atomic_load(&worker_release)) usb_worker_poll();
	return NULL;
}
static int usb_worker_start(void)
{
	assert(!pthread_create(&worker, NULL, worker_thread, NULL));
	return 1;
}
static void usb_worker_join(void)
{
	atomic_store(&worker_release, 1);
	assert(!pthread_join(worker, NULL));
}


static void
flush_dcache(uint64_t begin, uint64_t end)
{
	(void)end;
	if (!cpu_active || begin != (uintptr_t)&other_cpu_done) {
		return;
	}
	ticks++;
	if (ticks == 2 || ticks == 56) {
		block_shared.ask.request++;
		block_shared.ask.part = ticks == 2 ? 0 : 1;
		block_shared.ask.lba = ticks;
		block_shared.ask.count = 1;
		block_shared.ask.op = BLOCK_OP_READ;
	} else if (ticks == 3 || ticks == 57) {
		assert(block_shared.answer.answered == block_shared.ask.request);
		assert(dma[0] == ticks - 1);
	}
	if (ticks == 55) {
		usbhost_handoff->kernel_req.value = HK_USB0_OWNER_KERNEL;
	}
	if (ticks == 58) {
		other_cpu_done = 1;
		cpu_active = 0;
	}
}

static int64_t
psci_call(uint64_t function, uint64_t mpidr, uint64_t entry, uint64_t context)
{
	(void)mpidr;
	(void)entry;
	(void)context;
	assert(function == PSCI_CPU_ON);
	assert(usb_stops == 0 && usb_starts == 0 && !usbhost_kernel_owns);
	atomic_store(&cpu_active, 1);
	other_cpu_stage = 1;
	while (!atomic_load(&worker_stalled)) sched_yield();
	return 0;
}

static efi_status
read_blocks(efi_block_io *bio, uint32_t media_id, uint64_t lba, uint64_t size, void *buffer)
{
	(void)bio;
	(void)media_id;
	assert(cpu_active && stalled_transfer && usb_starts == 0 && atomic_load(&worker_stalled));
	assert(size == BLOCK_BUFFER_SIZE);
	memset(buffer, (int)lba, size);
	reads++;
	return 0;
}

static efi_status
dsu_data_request(efi_block_io *bio, uint32_t op, uint64_t lba, uint64_t count,
    uint8_t *buffer, uint64_t capacity, int writable)
{
	assert(op == BLOCK_OP_READ && count == 1);
	assert(capacity == BLOCK_BUFFER_SIZE && !writable);
	return read_blocks(bio, 0, lba, capacity, buffer);
}

static efi_status
dsu_read(efi_block_io *bio, uint64_t offset, uint64_t size, uint8_t *buffer)
{
	return read_blocks(bio, 0, offset / 4096, size, buffer);
}

static uint32_t
ufs_crc32(const uint8_t *buffer, uint64_t size)
{
	(void)buffer;
	(void)size;
	assert(0);
	return 0;
}

#include "../arch/arm64/boot/src/ufs_poll.c"
#include "../arch/arm64/boot/src/othercore_start.c"

int
main(void)
{
	static struct kernel_live live;
	live.log = (uintptr_t)kernel_log;
	live.log_len = (uintptr_t)&kernel_log_len;
	live.log_ring_at = (uintptr_t)&kernel_ring_at;
	live.log_wrapped = (uintptr_t)&kernel_wrapped;
	live.log_head = sizeof(kernel_log);
	static efi_block_media media;
	static efi_block_io bio = { .media = &media, .read_blocks = read_blocks };

	alarm(5);
	USB = &gadget;
	usb_set.device_descriptor = (void *)&gadget;
	stalled_transfer = usb_rx_queued = usb_connected = 1;
	block_shared.parts = 2;
	for (unsigned i = 0; i < block_shared.parts; i++) {
		block_bios[i] = &bio;
		block_shared.part[i].block_size = BLOCK_BUFFER_SIZE;
		block_shared.part[i].blocks = 100;
	}
	usbhost_handoff_prepare(1);
	assert(!usb_worker_yield_requested());
	assert(run_on_other_cpu(0x700, 0, 0, &live, 0, 0, 0) == 0);
	assert(reads == 2 && silence_reports == 1 && usb_starts == 0);
	assert(stall_reports == 1 && served_reports == 1);
	assert(log_replies == 4 && uploads_started == 4 && !strcmp(received, expected_log));
	assert(!block_writes && !block_write_bytes && running_live == NULL && !running_slide && reboot_after_return);
	assert(live.stop == 1 && kernel_stop_at == 0);
	char snapshot[65536];
	strcpy(kernel_log, "headCDAB");
	live.log_head = 4;
	live.log_ring = 4;
	kernel_ring_at = 2;
	kernel_wrapped = 1;
	kernel_log_len = 8;
	uint64_t snapshot_len = compose_live_log_into(&live, 0, snapshot, sizeof(snapshot));
	assert(snapshot_len >= 8 && !memcmp(snapshot + snapshot_len - 8, "headABCD", 8));
	assert(staged_len == strlen(expected_log) && !memcmp(staged_data, expected_log, staged_len));
	usb_rx_queued = 0;
	stop_fails = 1;
	assert(usbhost_handoff_poll());
	assert(usbhost_handoff->loader_ack.value == HK_USB0_OWNER_LOADER);
	stop_fails = 0;
	ticks++;
	assert(usbhost_handoff_poll());
	assert(usbhost_kernel_owns && usbhost_handoff->loader_ack.value == HK_USB0_OWNER_KERNEL);
	usbhost_handoff->kernel_req.value = HK_USB0_OWNER_LOADER;
	start_fails = 1;
	assert(usbhost_handoff_poll());
	assert(usbhost_handoff->loader_ack.value == HK_USB0_OWNER_KERNEL);
	start_fails = 0;
	ticks++;
	assert(!usbhost_handoff_poll());
	assert(!usbhost_kernel_owns && usbhost_handoff->loader_ack.value == HK_USB0_OWNER_LOADER);
	assert(screen_quiet && !usb_connected && !usb_hw_init && !usb_hw_reset_seen &&
	    !usb_hw_cfg_since && !usb_hw_ep1_missing_since && !usb_rx_err_at);
	unsigned starts = usb_starts, stops = usb_stops;
	assert(!usbhost_handoff_poll());
	assert(usb_starts == starts && usb_stops == stops);
	usbhost_handoff->data_attach.value++;
	assert(!usbhost_handoff_poll());
	assert(usb_starts == ++starts && usb_stops == ++stops && !usb_hw_stopped);
	assert(!usbhost_handoff_poll());
	assert(usb_starts == starts && usb_stops == stops);
	gadget_configured = 1;
	usbhost_handoff->data_attach.value++;
	assert(!usbhost_handoff_poll());
	assert(usb_starts == starts && usb_stops == stops);
	gadget_configured = 0;
	usbhost_handoff->data_attach.value++;
	start_fails = 1;
	assert(usbhost_handoff_poll());
	assert(usb_starts == ++starts && usb_stops == ++stops && usb_hw_stopped);
	assert(usbhost_handoff_poll());
	assert(usb_starts == starts && usb_stops == stops);
	start_fails = 0;
	ticks++;
	assert(!usbhost_handoff_poll());
	assert(usb_starts == ++starts && usb_stops == stops && !usb_hw_stopped);
	assert(usbhost_handoff->loader_ack.value == HK_USB0_OWNER_LOADER);
	puts("loader USB isolation: live fastboot log, blocked gadget, UFS reads and ownership passed");
	return 0;
}
