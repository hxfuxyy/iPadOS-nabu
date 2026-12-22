#include <assert.h>
#include <stdio.h>

#include "../drivers/board/usb_msc.h"
#include "../drivers/board/usb_dma_layout.h"

struct reset_trace {
	uint64_t requests[3];
	unsigned sent;
	unsigned fail_at;
};

static unsigned settles;

static bool
record_reset_request(void *ctx, struct xhci_trb trb, uint64_t deadline)
{
	struct reset_trace *trace = ctx;
	assert(deadline == 8000000 && trace->sent < 3);
	assert(xhci_trb_type(&trb) == XHCI_TRB_TYPE_SETUP_STAGE);
	assert(settles == (trace->sent != 0));
	trace->requests[trace->sent++] = trb.param;
	return trace->sent != trace->fail_at;
}

static void
record_settle(void)
{
	settles++;
}

static void
test_bot_reset_requests(void)
{
	const uint64_t sequence[] = {0x000000030000ff21, 0x0000008100000102, 0x0000000200000102};
	for (unsigned fail = 0; fail <= 3; fail++) {
		struct reset_trace trace = {.fail_at = fail};
		settles = 0;
		assert(usb_msc_reset_requests(3, 0x81, 2, 8000000, record_reset_request,
		    record_settle, &trace) == (fail == 0));
		assert(trace.sent == (fail ? fail : 3));
		assert(settles == (fail != 1));
		assert(memcmp(trace.requests, sequence, trace.sent * sizeof(sequence[0])) == 0);
	}
}

static void
test_bot_retry_budget(void)
{
	uint64_t start = 1000;
	const uint8_t probe_ops[] = {SCSI_OP_INQUIRY, SCSI_OP_TEST_UNIT_READY,
	    SCSI_OP_READ_CAP10, SCSI_OP_SERVICE_ACT16};
	for (size_t i = 0; i < sizeof(probe_ops); i++) {
		struct usb_msc_timeout probe = usb_msc_timeout_start(start, probe_ops[i]);
		assert(probe.deadline == start + 16000000);
		uint64_t first_timeout = usb_msc_phase_deadline(start, probe.deadline, probe.phase_ms);
		assert(first_timeout == start + 6000000);
		assert(usb_msc_bot_next(0, true, false, start, probe.deadline) == USB_MSC_BOT_COMMAND);
		assert(usb_msc_bot_next(1, true, true, first_timeout, probe.deadline) == USB_MSC_BOT_RESET);
		assert(usb_msc_bot_next(2, true, true, first_timeout + 1000000, probe.deadline) ==
		    USB_MSC_BOT_RESET);
		assert(usb_msc_bot_next(3, true, true, first_timeout + 1000000, probe.deadline) ==
		    USB_MSC_BOT_DONE);
	}

	struct usb_msc_timeout io = usb_msc_timeout_start(start, SCSI_OP_READ10);
	assert(io.deadline == start + 10000000);
	uint64_t first_timeout = usb_msc_phase_deadline(start, io.deadline, io.phase_ms);
	assert(first_timeout == start + 5000000);
	assert(usb_msc_phase_deadline(first_timeout + 50000, io.deadline, io.phase_ms) == io.deadline);
	assert(usb_msc_bot_next(1, false, true, first_timeout, io.deadline) == USB_MSC_BOT_DONE);
	assert(usb_msc_bot_next(1, true, true, io.deadline, io.deadline) == USB_MSC_BOT_DONE);
	io = usb_msc_timeout_start(io.deadline, SCSI_OP_READ10);
	assert(usb_msc_bot_next(0, true, true, io.deadline - 10000000, io.deadline) == USB_MSC_BOT_RESET);
}

static void
test_bulk_in_and_stale_events(void)
{
	uint64_t addr = 0x100000 + usb_msc_data_offset(0x100000);
	struct xhci_trb trb = xhci_trb_bulk(addr, 512, true);
	assert(trb.param == addr && trb.status == 512);
	assert((trb.control & (XHCI_TRB_IOC | XHCI_TRB_ISP)) == (XHCI_TRB_IOC | XHCI_TRB_ISP));
	assert(xhci_trb_bulk(addr, 31, false).control == (trb.control & ~XHCI_TRB_ISP));
	assert(xhci_bulk_single_trb_fits(addr, USB_MSC_IO_BUF_SIZE));
	uint32_t actual = 0;
	assert(xhci_bulk_result(XHCI_TRB_COMP_SUCCESS, 512, 0, true, &actual) && actual == 512);
	assert(!xhci_bulk_result(XHCI_TRB_COMP_SUCCESS, 512, 512, true, &actual));
	assert(xhci_bulk_result(XHCI_TRB_COMP_SHORT_PACKET, 512, 499, true, &actual) && actual == 13);
	assert(!xhci_bulk_result(XHCI_TRB_COMP_SHORT_PACKET, 512, 499, false, &actual));
	assert(!xhci_bulk_result(XHCI_TRB_COMP_USB_XACT_ERR, 512, 512, true, &actual));

	struct xhci_trb ev = {.param = 0x8010, .status = XHCI_TRB_COMP_SHORT_PACKET << 24};
	assert(xhci_sync_event_matches(&ev, 0x8010, 0, 0));
	assert(xhci_sync_event_matches(&ev, 0x8020, 0x8000, 0x8010));
	assert(!xhci_sync_event_matches(&ev, 0x8020, 0, 0));
	ev.status = XHCI_TRB_COMP_STOPPED << 24;
	assert(!xhci_sync_event_matches(&ev, 0x8010, 0, 0));
	ev.status = XHCI_TRB_COMP_STOPPED_SHORT_PACKET << 24;
	assert(!xhci_sync_event_matches(&ev, 0x8010, 0, 0));
	ev.status = XHCI_TRB_COMP_STALL_ERR << 24;
	assert(xhci_sync_event_matches(&ev, 0x8010, 0, 0));
	ev.control = XHCI_TRB_EVENT_DATA;
	assert(!xhci_sync_event_matches(&ev, 0x8010, 0, 0));
}

int
main(void)
{
	test_bot_reset_requests();
	test_bot_retry_budget();
	test_bulk_in_and_stale_events();
	puts("usb_msc_recovery_test: all tests passed");
	return 0;
}
