# MTP over the resident loader's USB

The loader's USB configuration has two interfaces: interface 0 is the fastboot
channel, interface 1 is an MTP interface (class 6/1/1, string "MTP") with bulk
endpoints 0x82/0x02 and an event endpoint 0x83. Fastboot clients and MTP clients
can use the device at the same time.

The loader only moves bytes. It hands the MTP interface's bulk OUT data to XNU
through a byte ring and sends what XNU queues for bulk IN, adding a zero-length
packet when a transfer ends on a packet boundary. The shared memory is in the
loader's resident image and reaches XNU as `/chosen/mtp-shared-pa`. It exists
whenever XNU runs on another core with the loader's USB service, and needs no
boot-arg. The ABI is `include/board/mtp.h`.

`drivers/board/mtp.c` exposes it to root as the opaque sysctl `kern.hakios.mtp`.
`/hakios/bin/hakios-mtp --daemon`, started by the launchd job `com.hakios.mtp`,
is the MTP responder. It shares one storage, `/private/var/mobile/Media`, and
gives created files and folders to `mobile`.

Supported operations: device info, sessions, storage IDs and info, object
handles and info, get object, get partial object, delete (recursive), send
object info and send object (files under 4 GiB), move, and the object
properties storage ID, format, size, file name (writable, for rename) and
parent. Events and class requests on endpoint 0 (cancel, reset, status) are not
implemented; after an aborted transfer, unplug or reset the device.

On Linux, file managers that use libmtp (GNOME Files, Dolphin) show the tablet
as "iPad"; `mtp-detect` and `jmtpfs` work as well.

## Offline test

```sh
python3 workbench/mtp_test.py
```

It builds the real responder for the host and drives it through `--stdio ROOT`
as an MTP host would: listings, downloads across transfer boundaries, partial
reads, uploads, folders, rename, move, delete and refused names.
