# USB file pull

Build the loader and kernel with these sources, and rebuild the small root image
with `darwin/userland/root26-darwin.sh`. Its system-volume jobs now include
`com.hakios.pull`, running `/hakios/bin/hakios-pull --daemon` as root.
Boot the payload with **`pull=1`**, with XNU on another core and the loader's USB
service running (the same arrangement used for live logs and screenshots).
The daemon exits when the feature is disabled. No network or tablet shell is needed.

```sh
darwin/tools/pull-dir.sh /private/var/db/hakios-metal-cache ./cache
darwin/tools/metal-cache-pull.sh --usb
```

The second command tries both `/private/var/db/hakios-metal-cache` and
`/private/var/tmp/hakios-metal-cache`, merges only `*.stage` into
`$OBJ/metal-cache-seed`, and keeps existing seeds. The existing root image seed
step installs these into `/hakios/share/hakios-metal-cache` (`HM_CACHE_SEED`).
`FASTBOOT`, `FASTBOOT_SERIAL` (default `xnuloader`) and `PULL_TIMEOUT` (default 120
seconds) configure the host path.

A directory exports its contents, with relative paths, into OUTDIR. Existing
regular files are replaced atomically. Empty directories, permissions, timestamps,
symlinks and special files are omitted. Missing/unreadable files, paths exceeding
511 bytes, excessive depth, detected changes during reading, or an archive above
64 MiB (including framing) fail the entire export. There is no partial successful
archive. A live filesystem is not a snapshot; stop writers for a consistent copy.
The host validates framing before extraction and refuses path traversal and
symlink directories. Standard fastboot limits the request command to 63 bytes,
leaving 46 bytes for the absolute requested path; descendant archive paths can
be longer. Use one host pull client per tablet at a time.

## Manual protocol and root interface

```sh
fastboot -s xnuloader oem 'pull request /private/var/db/hakios-metal-cache'
fastboot -s xnuloader oem 'pull status'   # pending, ready, or error (INFO)
fastboot -s xnuloader oem pull           # stage immutable completed data
fastboot -s xnuloader get_staged files.hkp
python3 darwin/tools/pull-unpack.py files.hkp ./cache
```

`pull stage` is an alias for `pull`. Staging/downloading can be retried until the
next request. A new request invalidates any staged older export and advances the
request id. Pending/writing requests cannot be replaced; errors can be retried
with another request. The host timeout does not cancel the tablet's work. If the
daemon dies during an export, reboot to clear the pending transaction. No automatic
cancellation races a kernel copy. USB failure leaves completed data available for
manual restaging. Logs and screenshots retain their existing staging commands.

The root-only opaque sysctl `kern.hakios.pull` reads `hk_pull_request` and accepts
`hk_pull_packet` plus at most 64 KiB data per write, as defined in
`include/board/pull.h`. BEGIN claims the current request; DATA requires its exact
id and contiguous offset; END publishes READY; ABORT publishes ERROR. Once READY,
no writer can change the buffer until the next loader request. A root shell can
also run `hakios-pull PATH...` before the initial host request (id zero) or to
service an outstanding request manually. Multiple paths share one archive and
use their basenames as prefixes; avoid duplicate names. `--archive PATH...`
writes the same framing to stdout for inspection/tests.

The loader reserves a 64 MiB data area plus a 16 KiB mailbox before selecting the
kernel's memory window, excluding the payload even when firmware calls it free.
Only `pull=1` allocates it or passes `pull_shared_pa`. Disabled boots cannot use
the sysctl or OEM service. The allocation is reused across loader runs. Metadata
writers own separate 128-byte cache lines. XNU uses uncached normal memory and
barriers; the loader cleans request lines and invalidates response/data lines,
following the existing shared UFS/screenshot cache-maintenance pattern.

HKPULL1 framing is little endian: eight-byte `HKPULL1\n`, then records consisting
of a 32-bit path length, 64-bit file length, path bytes without NUL, and file data.
A zero/zero record terminates the stream. No bytes may follow it.

## Offline tests

```sh
python3 darwin/tools/tests/test_pull.py
```

This compiles the real packer and loader allocation/OEM handlers as host programs,
checks buffer boundaries, gating, allocation reuse/failure, payload exclusion,
busy/stale/partial/error states, restaging, archive framing, extraction safety,
and a mocked fastboot round trip. It requires no network, device or kernel link.
