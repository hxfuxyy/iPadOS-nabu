# Drivers

Every driver in the kernel: what it is for, what turns it on, and how much of it belongs to one
phone. Sources are in `kernel/overlay/`; each file starts with a long comment that is the real
documentation. Boot arguments are in [boot-args.md](boot-args.md).

**Portability** in the tables means:

| | |
| --- | --- |
| **any** | No device knowledge in the code. Works on any board. |
| **data** | Device knowledge comes from the phone's device package: its board file and its SoC file. A new phone is a new package. |
| **part** | Written for one part with one wiring. Runs only on a board that lists its feature. A phone with another part needs another driver. |
| **phone** | Addresses of one phone or SoC are in the code. Listed under "still tied" in [porting.md](building.md). |

A driver does nothing until its boot argument asks for it, and a **data** or **part** driver also
needs its feature in the board's `features`.

## Platform

| File | What | Portability |
| --- | --- | --- |
| `osfmk/arm64/gic_v3_irq.c` | Interrupts through a GICv3. | any (addresses from the loader) |
| `osfmk/arm64/psci_smp.c` | The other cores, started through PSCI. `cpus=N`. | any |
| `osfmk/arm64/loader_return.c` | Return to the loader with the log, on exit and on panic. | any |
| `osfmk/arm64/a64emu.c` | The few arm64e instructions an ARMv8.2 core lacks, emulated when they trap. | any |
| `osfmk/arm64/prof.c`, `user_exception_trace.c` | A sampling profiler (`hakios_prof=NAME`) and crash descriptions (`systrace=`). | any |
| `iokit/Kernel/GenericARMPE.cpp` | The platform expert: CPUs, the time of day. | any |
| `bsd/dev/board/board.c` | Which board this is; `hw.board.*`. | data |
| `bsd/dev/board/drivers.c` | The list every driver below is started from, in order. | any |

## Stand-ins for Apple's closed kernel extensions

| File | Stands in for | Portability |
| --- | --- | --- |
| `iokit/Kernel/MiniIOMobileFramebuffer.cpp` | The display driver family: swaps, vsync, scaling to the panel, software dimming, the Metal plug-in gate (`metal=1`). | any; `fb_scan` timing is **data** (`display-scan`, `display { }` intf1) |
| `iokit/Kernel/MiniIOSurface.cpp` | IOSurface. | any |
| `iokit/Kernel/MiniAppleKeyStore.cpp` | AppleKeyStore: a device without a passcode. | any |
| `iokit/Kernel/MiniIONetworkStack.cpp`, `BoardWLAN.cpp` | The registry entries by which Darwin finds network interfaces. | any |
| `iokit/Kernel/BoardBattery.cpp` | The battery as Darwin looks for it (IOPMPowerSource). Fed by `board/battery.c` or the audio DSP. | any |
| `iokit/Kernel/BoardGPU.cpp` | The GPU for user space: the interface of Linux's msm DRM driver, as Mesa's freedreno speaks it. | any Adreno the kernel has started |
| `libkern/amfi/`, `bsd/kern/kern_minimac.c` | AMFI and Sandbox policies. | any |
| `osfmk/minicrypto/` | corecrypto. | any |

## Display, input

| File | Part | Feature / boot argument | Portability |
| --- | --- | --- | --- |
| `bsd/dev/board/backlight.c` | Panel brightness: KTZ8866 I2C backlight, MIPI DCS or software. Automatic brightness. | `backlight { }` / `backlight=` | data |
| `bsd/dev/board/adreno.c` | Adreno 640 bring-up, step by step: clocks, GMU, zap shader, first frame. | `gpu-a640`, `gpu { }` / `gpu=1`, `adreno=` | data (`gpu { }`, `adreno { }`) |
| `bsd/dev/board/input.c` | `/dev/hakios-touch`: the queue of touches and button presses every source feeds. | — | any |
| `bsd/dev/board/nt36523.c` | Flash-less Novatek NT36523 on SPI; private firmware downloaded on every start. | `touch-nt36523` / `touchscreen=1` (`2` looks) | panel supplies power; software reset, bus mux functions and wiring in `touch { }` |
| `bsd/dev/board/buttons.c` | Power and volume keys on the PMIC, through the SPMI arbiter. | `buttons-pmic` / `buttons=1` | data (`spmi { }`, `buttons { }`); arbiter version 5 |

## Power, CPU, temperature

| File | Part | Feature / boot argument | Portability |
| --- | --- | --- | --- |
| `bsd/dev/board/cpufreq.c` | CPU frequency through EPSS or OSM (v1). | `cpufreq-epss`, `cpufreq-osm` / `cpufreq=1` | data (`cpufreq { }`) |
| `bsd/dev/board/scmi_perf.c` | CPU performance levels and limits through SCMI. | `cpufreq-scmi` / `scmi-perf=1` | data (`scmi-perf { }`) |
| `bsd/dev/board/ddr.c` | Memory bandwidth votes through RPMh. | `ddr-rpmh` / `ddr=` | data (`rpmh { }`), with the slot layout and BCM names of the 7-series |
| `bsd/dev/board/bench.c` | Measurements: how fast the cores get at memory, how busy each core is. | — / `membench=`, `cpuload=` | any |
| `bsd/dev/board/thermal.c` | Reads TSENS; holds CPU groups and the panel back when hot. | `thermal { }` / `thermal=` | data |
| `bsd/dev/board/battery.c` | The battery as the UEFI's charger drivers report it to the loader. | `battery-uefi` / `battery=1` | any phone whose loader provides it |
| `bsd/dev/board/cputop.c` | Which processes use the CPU (`cputop=S`). | — | any |

## Sound, camera

| File | Part | Feature / boot argument | Portability |
| --- | --- | --- | --- |
| `bsd/dev/board/adsp.c` | The audio DSP: started, and spoken to. Also carries the battery manager. | `adsp`, `adsp { }` / `adsp=1` | data (`adsp { }`) |
| `bsd/dev/board/audio.c` | `/dev/hakios-audio`: what Darwin plays, to whichever sink is there. | — | any |
| `bsd/dev/board/sound.c`, `board/guard.c` | nabu QUAT_TDM_RX_0 tone and HAL PCM through the four CS35L41s at low volume; speaker protection. | `speaker-cs35l41` / `sound=1` with `adsp=1` | part; `cs35l41 { }`, `smmu { }` |
| `bsd/dev/board/mic.c` | The microphones on a WCD938x codec, through the DSP. | `mic-wcd938x` / `mic=N` with `adsp=1` | part; `mic { }`, `lpass { }` |
| `bsd/dev/board/speaker.c` | Amplifier I2C/TDM helpers. | `speaker_probe=` | part |
| `bsd/dev/board/camera.c` | Nabu camera power/MCLK/CCI probe and CAMSS bring-up. | `camera=` | part |

## Wi-Fi, Bluetooth, network

The Qualcomm Bluetooth UART driver is opt-in. On Nabu, `bluetooth=1` enables power, firmware download and the
Darwin H4 transport. `bt=-1` inspects wiring. See [Bluetooth on Nabu](bluetooth.md) for the hardware, firmware and expected log markers.

| File | Part | Feature / boot argument | Portability |
| --- | --- | --- | --- |
| `bsd/dev/board/bt_uart.c` | Qualcomm Bluetooth power, EDL firmware, GENI UART and Darwin H4 transport. | `bluetooth-wcn-uart` / `bluetooth=1`, `bt=-1` | Board wiring, TLMM/SPMI BT_EN, and RPMh votes |
| `bsd/dev/board/mpss.c`, `board/qmi.c`, `board/sta.c` | WCN3990 Wi-Fi (MSS PAS, QRTR, WLFW, SNOC CE, HTT, WMI); QMI; the station boundary. | `wifi=1` | nabu SM8150 |
| `bsd/dev/board/apple80211.c` | Apple80211 requests of Darwin's Wi-Fi daemon, answered in the kernel. | — | any |
| `bsd/dev/board/net.c`, `board/usbnet.c` | `en0` (Wi-Fi) and `en1` (USB Ethernet over resident loader). | `usbnet=1` | any |

## Storage, file systems

| File | What | Portability |
| --- | --- | --- |
| `bsd/miscfs/apfs/` | APFS: reads the Darwin images in RAM and DSU. | any |
| `bsd/miscfs/ramfs/` | The RAM file system for `/private/var`. | any |
| `components/hfs/` | HFS+ persistent `/private/var` volume. | any |
| `bsd/dev/board/image.c` | A file of one of the RAM disks by path, for drivers that need firmware before there is a root. | any |
| `bsd/dev/board/ufs.c`, `board/ufshc.c` | The tablet's UFS: through the resident UEFI's driver, or the host controller directly. | Through UEFI: any board; directly: SM8150 UFS |

## Which of them run on the host

These drivers are compiled unchanged into a host program and run against a model of their hardware
by `make check`. [workbench/README.md](../workbench/README.md) says what each test covers.

| Driver | Test | The hardware's model |
| --- | --- | --- |
| `board/backlight.c` | `backlight_driver_test.c`, `ktz8866_driver_test.c` | DSI/clock model and KTZ8866 GPIO I2C model |
| `board/thermal.c` | `thermal_driver_test.c` | two TSENS controllers, three frequency domains |
| `board/cpufreq.c` | `cpufreq_driver_test.c` | the frequency block's tables |
| `board/ddr.c` | `ddr_driver_test.c` | RPMh's slot set, a command database |
| `board/buttons.c` | `buttons_driver_test.c` | the PMIC arbiter |
| `board/battery.c` | `battery_driver_test.c` | the page the loader writes the battery's state into |
| `board/speaker.c` | `speaker_driver_test.c` | the pins with amplifiers, a configuration file |
| `board/guard.c` | `guard_test.c` | (none: tones in, samples out) |
| `board/ufs.c` | `ufs_driver_test.c` | the loader on core 0: its page and buffer over a made-up disk |
| `board/ufshc.c` (its whitelist) | `ufs_whitelist_test.c` | (none: commands made up and never sent) |
| `board/audio.c` | `audio_device_test.c` | (none: a program's writes and volume in, a sink out) |
| `board/sta.c` | `station_test.c` | station queue, events and scan/join scenarios |
| `board/apple80211.c` | `apple80211_test.c` | Apple80211 ioctl interface |
| `board/camera.c` | `camera_wiring_test.c` | SPMI/I2C camera wiring |
| `board/sound.c` | `sound_driver_test.c` | pin controller and SMMU models |
| `board/mic.c` | `mic_driver_test.c` | DSP, SoundWire and codec models |
| `board/input.c` | `input_queue_test.c` | (none: the drivers' posts in, reads/writes of `/dev/hakios-touch` out) |
| `board/nt36523.c` | `touch_nt36523_test.c` | NT36523 SPI wiring and reports |
| `board/geni_spi.h` | `geni_spi_test.c` | the serial engine in FIFO mode |
| `board/mpss.c`, `board/sensors_see.c`, `board/usbhost.c`, `board/venus.c` | `wcn3990_*`, `slpi_test.c`, `usbhost_pm8150b_test.c`, `venus_hfi_test.c` | WCN3990 services/scan/shutdown, SLPI SEE, PM8150B Type-C, Venus HFI |

The camera, sound, and microphone drivers also compile into host tests that cover their wiring and protocol framing. The Wi-Fi, DSP, GPU and storage drivers have syntax/type checks (`kernel/syntax-check.sh`) and host service/wire tests.

## Nabu USB OTG

`usbhost=1` samples the firmware's PM8150B Type-C policy, OTG enable source and current-limit selector at startup. It logs debounced CC attachment, VBUS thresholds and the DCDC boost command. An Rd sink partner produces `DFP attach (Rd sink partner)`. Use the vSafe5V indication to check connector power. The monitor remains opt-in because the XNU SPMI lock covers kernel transactions only and the resident UEFI charger stack can access the same PMIC.

The nabu Android device tree describes the external port as a USB 2.0 high-speed OTG port on DWC3 at `0x0a600000`, with GIC SPI `0x85` and SMMU stream ID `0x140`. The resident loader polls the firmware gadget for USB Ethernet and the command channel. Switching DWC3 to host requires a loader handoff that stops event polling and drains gadget DMA before XNU takes control, then returns the controller and restarts the gadget on detach or failure. PM8150B needs a single Type-C and charger policy owner that confirms an Rd attach and safe VBUS before enabling the current-limited boost, then disables sourcing on detach or fault. [DWC3 role transition](https://raw.githubusercontent.com/torvalds/linux/master/drivers/usb/dwc3/core.c), [PM8150B VBUS regulator](https://code.googlesource.com/linux/torvalds/linux/+/7acf90feab8b009fde7def08ff2c622d0f10e99f/drivers/regulator/qcom_usb_vbus-regulator.c).

The stock iPad12,1 iPadOS 27.2 (24B119) kernelcache contains `IOUSBHostFamily`, `AppleUSBXHCI` and `AppleSynopsysUSBXHCI`. The Synopsys driver matches Apple `AppleARMIODevice` providers such as `usb-drd,t8030`. The Mach-O kernel extracted from the current HakiOS boot image has an empty prelink info section and lacks these driver identifiers. Native host support therefore needs both a compatible kernel host stack and SM8150-specific platform glue for clocks, PHY, interrupts and DMA. An initial standalone xHCI test can validate the hardware by fetching an 18-byte USB device descriptor and logging the VID/PID before integrating HID or storage.

For the diagnostic test, boot with the existing `usbhost=1` option and collect kernel logs over Wi-Fi or the console. Connect a PC first and confirm `source partner, tablet is sink`, charging and traffic on `en1`. Unplug the PC, connect an unpowered USB-C OTG adapter with a USB keyboard, and check for the DFP attach message and VBUS readings. Repeat with a flash drive, flip the USB-C plug, then remove the adapter and reconnect the PC. Check for detach, then repeat the charging and `en1` checks. For an active host implementation, also require measured 5 V at the adapter, a VID/PID enumeration log for both devices, keyboard input or a successful read from the drive, and VBUS removal on detach.

## Adding one

[writing-a-driver.md](writing-a-driver.md) is the guide: the rules a driver follows and why, the
headers it has at hand (the board's data, the log, registers, waits, the SoC's pins, the PMICs, RPMh),
and the steps, with an example driver and its host test that `make check` builds and runs.

In short: write the driver in `drivers/board/` from the example, give it a feature and take
its addresses from the board, start it with a level that only reads, test it on the host against a
model of its hardware, add it to `bsd/conf/files` in an assembled tree and export
([kernel/README.md](../kernel/README.md)), and name its boot argument in a comment so that `make docs`
lists it.

The NT36523 driver requires the panel to be powered and its reset sequence complete before
`touchscreen=1`. Generate `bsd/dev/board/nt36523_fw.h` in the assembled XNU tree using
`tools/mk-nt36523-fw.py` with the board's private binary. Never put the binary or generated
header in this repository. Without the header, the build supplies a stub and the driver stops
before touching hardware. `touchscreen=2` describes the wiring without mapping or writing registers.
Firmware information supplies the controller's coordinate range; touch coordinates are normalized
for `/dev/hakios-touch`. The polling thread reads every 8 ms, so a short contact between polls may
be missed. Recovery reloads RAM after ESD or repeated watchdog/error frames, with three retries.

`workbench/touch_nt36523_test.c` compiles the driver against a paged SPI chip model with synthetic
firmware. It checks hardware CRC setup, chunked SRAM writes, cascade completion, retries,
firmware validation, report checksums, contact transitions, recovery markers and tiled pin addresses.

`gpu-a640` selects the Adreno 640 profile for staged GMU/GX and command processor bring-up through `adreno=21`;
see [A640 bring-up](adreno-a640.md) for checks, firmware staging and unverified values.
