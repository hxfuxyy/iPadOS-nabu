static void
usb_worker_poll(void)
{
	if (!usbhost_handoff_poll()) usb_poll_command();
}
