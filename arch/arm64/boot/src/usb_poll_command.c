static int
usb_poll_command(void)
{
	uint64_t n;
	char cmd[128];

	if (USB == NULL || usbhost_kernel_owns) {
		return 0;
	}
	mtp_poll();
	if (net_phase != NET_IDLE) {
		usbnet_poll_session();
		return net_phase != NET_IDLE || mtp_busy();
	}
	usb_hw_check();
	for (unsigned i = 0; i < 32; i++) {
		if (usb_worker_yield_requested()) return 0;
		uint32_t msg = UsbDeviceEventNoEvent;
		uint64_t size = 0;
		usb_device_event_data data;

		USB->handle_event(&msg, &size, &data);
		if (msg == UsbDeviceEventNoEvent) {
			break;
		}
		if (msg == UsbDeviceEventDeviceStateChange) {
			usb_state_changed(&data);
			continue;
		}
		if (msg == UsbDeviceEventOemEvent) {
			print("usb: oem event raw0=%x\n", data.raw[0]);
			continue;
		}
		if (mtp_event(msg, &data)) {
			continue;
		}
		if (msg != UsbDeviceEventTransferNotification || data.transfer.endpoint_index != USB_EP_OUT) {
			continue;
		}
		if (!usb_rx_queued || data.transfer.status == UsbDeviceTransferStatusActive) {
			continue;
		}
		usb_rx_queued = 0;
		if (data.transfer.status != UsbDeviceTransferStatusCompleteOK || data.transfer.bytes_completed == 0 ||
		    data.transfer.bytes_completed > USB_CMD_RX_LEN) {
			if (data.transfer.status != UsbDeviceTransferStatusCancelled) {
				print("usb: ep_out xfer status=%d bytes=%d\n",
				    (uint64_t)data.transfer.status, data.transfer.bytes_completed);
			}
			continue;
		}
		n = data.transfer.bytes_completed < sizeof(cmd) - 1 ? data.transfer.bytes_completed : sizeof(cmd) - 1;
		invalidate_dcache((uintptr_t)usb_rx_buf, (uintptr_t)usb_rx_buf + data.transfer.bytes_completed);
		memcpy(cmd, usb_rx_buf, (size_t)n);
		cmd[n] = 0;
		fb_command(cmd);
		if (USB == NULL || usbhost_kernel_owns) {
			return 0;
		}
		if (net_phase != NET_IDLE) {
			return 1;
		}
	}
	if (!usb_rx_queued && usb_connected && net_phase == NET_IDLE) {
		efi_status s = usb_submit(USB_EP_OUT, USB_CMD_RX_LEN, usb_rx_buf);
		if (!EFI_ERROR(s)) {
			usb_rx_queued = 1;
			usb_rx_err_at = 0;
		} else {
			uint64_t now = READ_SYSREG(CNTVCT_EL0), freq = READ_SYSREG(CNTFRQ_EL0);
			if (usb_rx_err_at == 0 || now - usb_rx_err_at >= freq) {
				uint32_t dcfg = 0, dsts = 0, dalepena = 0;
				usb_hw_read(&dcfg, &dsts, &dalepena);
				print("usb: ep_out arm failed %x (dcfg=%x dsts=%x dalepena=%x)\n",
				    (uint64_t)s, (uint64_t)dcfg, (uint64_t)dsts, (uint64_t)dalepena);
				usb_rx_err_at = now;
				USB->abort_xfer(USB_EP_OUT);
				usb_drain_aborted(USB_EP_OUT);
			}
		}
	}
	return net_phase != NET_IDLE || mtp_busy();
}

