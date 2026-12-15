# Loader

A UEFI application that plays iBoot's part for the kernel: it finds the payload (kernel, images, boot
arguments) in RAM, picks XNU's memory window, builds the Apple-format device tree and `boot_args`,
and jumps to the kernel. It stays resident: when the kernel is done it returns here with its log, and
the loader takes commands over USB (the fastboot protocol) for the next run.

| File | What it is |
| --- | --- |
| `loader.c` | The loader: its entry point, and the list of its parts. One compilation unit. |
| `src/` | The parts, by topic (below). `src/platform.h` has `struct platform`, which says what the loader needs to know of a machine. |
| `platforms.h` | The boards it knows. **Generated** at build time, not in the repository: `build.sh` runs `tools/boards.py gen`, which writes it into `build/boards/` from the device packages that are present (`loader { }` of `devices/NAME/board.dts`, `platform { }` of the `soc.dtsi` beside it). |
| `efi.h` | The parts of UEFI it uses. |
| `identity.h`, `mkidentity.py` | Which iPhone Darwin is told it runs on, taken from that iPhone's own device tree: `build.sh` makes `identity.h` from the `DeviceTree.bin` that `darwin/tools/unpack.sh` leaves beside the IPSW (`IDENTITY=FILE` for another). It is Apple's data and is never in the repository; without it the loader is built with a placeholder, and iOS does not start. |
| `mkpayload.py` | Packs the "XNUP" payload: kernel + images + boot arguments. |
| `mkboot.py` | Packs a phone's UEFI and a payload into the Android boot image `fastboot boot` takes. The board's `[uefi]` section says where the UEFI runs; its build (`SILICIUM_UEFI.fd`, `BootShim.bin`, `device-tree.dtb`) is in `firmware/NAME/uefi/`, which is never published. |
| `build.sh` | Makes `platforms.h`, then builds `loader.efi` with clang and lld. No EDK2. The build is reproducible. |
| `refind/` | Standalone rEFInd UEFI chainloader (`hakios.c`, `hakios_core.h`, `build.sh`, `refind.conf.example`): finds `hakios.xnup` on the ESP, stages it in RAM, patches and starts the embedded `loader.efi`. |

## The parts

`loader.c` includes them in this order; a part may use what the parts before it define. They are not
compiled alone: one unit keeps every function local to it, and the binary is the same byte for byte
as when it was one file.

| Part | What it is |
| --- | --- |
| `src/conventions.h` | What the boot shim, the packer and the kernel agree on with the loader. |
| `src/xnu.h` | The kernel's own structures the loader fills in or reads. |
| `src/base.c` | The loader's globals, memory and strings. |
| `src/console.c` | What the loader says, on the screen and into its log; the caches. |
| `src/ramlog.h` | Persistent RAM boot/panic log layout and serialization shared with XNU. |
| `src/logstore.c` | The log kept across runs: persistent RAM ring and `/pram` recovery with `logdump` fallback (`fastboot oem lastlog`, `fastboot oem lastpanic`, `/chosen/lastlog-pa`, `/chosen/lastpanic-pa`). |
| `src/devicetree.c` | The writer of the Apple-format device tree. |
| `src/platform.h` | `struct platform`: what the loader needs to know of a machine; includes the generated `platforms.h`. |
| `src/return.c` | The reset, the way back from the kernel, the jump into it. |
| `src/othercore.c` | The kernel on another core: the stub it starts in, its log read while it runs. |
| `src/charger.c` | The battery, read through the firmware's charger protocols. |
| `src/ufs_survey.c` | `ufs=1`: what the phone's storage holds, read only. |
| `src/ab_slot.h` | Early UEFI A/B one-shot slot restore definitions. |
| `src/ab_slot.c` | Early UEFI A/B one-shot slot restore via `EFI_BLOCK_IO_PROTOCOL`. |
| `src/block_page.h` | The page through which the kernel asks for the storage's blocks, as both sides lay it out. |
| `src/ufs_block.c` | `ufs=2`: the kernel reads the phone's storage through the loader: the page's place, the controller, the firmware's tables. |
| `src/own_partition.c` | The one partition a write may reach: is this it? |
| `src/partition_named.c` | A partition of the phone's storage, by its name. |
| `src/dsu_extents.c` | Where the DSU image lies in userdata: Android's `lp_metadata`, read. |
| `src/dsu_place.c` | The DSU image found on the phone, and read through its extents. |
| `src/ufs_service.c` | `ufs=2`, the service itself: the storage's units and partitions listed, the kernel's requests answered. |
| `src/charger_start.c` | The firmware's charger protocols found, the first reading (`charger.c` reads). |
| `src/othercore_start.c` | The kernel on another core: started through the firmware's power interface, watched. |
| `src/watchdog.c` | The hypervisor's watchdog. |
| `src/exception.c` | A fault of the loader into the log instead of onto the screen. |
| `src/payload.c` | The payload: kernel, images and boot arguments, found and taken apart. |
| `src/esp_payload.c` | Fallback when `loader.efi` is started directly without a payload in RAM: locates and loads `hakios.xnup` (and optional `cmdline.txt`) from its own volume or ESP. |
| `src/nvram.c` | The NVRAM image the kernel is given. |
| `src/unit.c` | This unit's identity: serial number, MLB serial, ECID, the Wi-Fi and Bluetooth addresses, the boot manifest's hash, all from one seed (`identity=` among the boot arguments, which `tools/identity.py` keeps per phone; a random one without it). |
| `src/window.c` | The kernel's memory: the firmware's map and the block chosen from it. |
| `src/pac.c` | Pointer authentication of the kernel image: keys, and the image's pointers signed. |
| `src/run.c` | The kernel loaded, given its device tree and boot arguments, and run. |
| `src/usb.c` | The USB command channel: a small server of the fastboot protocol. Fastboot alone at start; the MTP interface is added once the system's MTP daemon attaches. |
| `src/mtp.c` | The MTP interface's bulk streams, carried to `hakios-mtp` in the system through shared memory. |
| `src/dsu_write.c` | The system image written through its extents, and nowhere else. |
| `src/dsu.c` | The Darwin system image as an Android DSU image ("oem dsu"). |
| `src/download.c` | Where a download over USB goes, and how much of it fits. |
| `src/commands.c` | The commands taken over USB. |
| `src/smb5.c` | The PM8150B charger over SPMI, without the firmware: charging switched on, charger type detection (APSD), 5 V input up to 3 A, AICL reruns. |
| `src/offmode.c` | The charging screen while the system is off: battery level, speed indicator, charger type and currents, estimated mAh. |
| `src/bootmenu.c` | The boot menu: HakiOS, data reset, charging, fastboot, power off, and Android when the other slot holds it. |

`workbench/loader_test.c` runs the parts that are plain C (`base.c`, `devicetree.c`, `nvram.c`,
`payload.c`, `unit.c`) on the host, and `workbench/loader_window_test.c`, `loader_download_test.c`, `loader_dsu_test.c` and
`loader_own_partition_test.c` the choice of the kernel's memory, the bounds of a download, the finding of the
system image and the one partition a write may reach; the whole loader is compiled without a warning and linked by `make check`
where clang and lld are installed.

Where to look for a change:

- a new board needs none of them: `loader { }` in its board file and `platform { }` in its SoC file;
- something the kernel is to be told of the machine: `src/platform.h` for the value, `src/run.c` where the
  device tree and the boot arguments are made, `tools/boards.py` for the key;
- a new command over USB: `src/commands.c`;
- how the kernel's memory is chosen: `src/window.c`.

## How it knows the board

The loader matches the UEFI framebuffer to Nabu's board entry. It gives the name to XNU as
`/chosen/darwin-board`. For firmware inputs, see the [Nabu UEFI guide](uefi/README.md).

## What it writes to the phone's storage

On a phone as it comes: nothing. The loader has three places where it writes, and each exists only
if you made it:

| Where | When | The code |
| --- | --- | --- |
| A partition named `logdump` | While the kernel runs, its log and the loader's, every 10 s for two minutes and every 30 s after; and after a run. A run that ends in a hang or a reset leaves its log, which the next start keeps for `fastboot oem lastlog` and the system. A phone without such a partition keeps the log in RAM only. | `src/logstore.c`, `src/othercore.c` |
| The data volume's primary HFS+ header | Only when it is lost or damaged and the alternate header is sane: the alternate is copied over it, marked dirty so that fsck-lite checks the volume before the mount. | `src/dsu_hfs_format.c` |
| The whole data volume's metadata | Only after **RESET DATA** is chosen and confirmed in the boot menu: a fresh empty HFS+ volume. | `src/dsu_hfs_format.c` |
| The A/B slot attributes in the GPT | Only after **ANDROID** is chosen in the boot menu: the slot holding Android becomes active. | `src/ab_slot.c` |
| The Darwin system image stored as an Android DSU image (`system_gsi`) | Only on `fastboot oem dsu patch OFFSET` followed by a download: into the image's own extents, read back. | `src/dsu_write.c` |
| The port's own partition `darwin` | Only for a kernel started with `ufs_write=1`, only past what the build wrote there, and only if the partition's GPT entry is in every field the one the board file's `storage { }` gives. A board without `storage { }` has no such partition. | `src/ufs_poll.c`, `src/own_partition.c` |

The boot image uses the Android DSU and its own data volume on Nabu. The quick start leaves the partition table alone.

## Embedded boot with USB diagnostics

`mkpayload.py --usb` selects the resident command loop and waits for `oem run`.
Without it, an embedded kernel runs once and the loader resets when it returns.
`--usb-autoboot` selects both: initialize USB without waiting for a connection,
run the embedded kernel immediately, then enter the resident command loop after
return/failure. `src/start.c` implements this policy. Run on another CPU
(`bootcpu=7` on nabu) so the loader can poll USB and service storage concurrently.
With the system running on another core the loader still writes its periodic snapshots to `logdump`.

`darwin/tools/mk-hakios-img.py` builds nabu's complete image from existing local
inputs; [nabu's startup instructions](../../../devices/nabu/README.md#how-it-starts)
give the command, arguments and size limits. Rebuild the loader before packing:
an older loader ignores the new entry and cannot provide these semantics.
