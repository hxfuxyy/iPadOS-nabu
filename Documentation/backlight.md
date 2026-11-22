# Brightness and Auto-Brightness

The panel's brightness and automatic brightness, for any device. Kernel: `drivers/board/backlight.c`
(`bsd/dev/board/backlight.c`, the arithmetic in `bsd/dev/board/backlight_core.h`). Darwin side:
`components/brightness/inject_brightness.c` (`libhakios-brightness.dylib`).

## How it fits together

```
Control Center / Settings slider ──┐  BrightnessSystemClient -setProperty:forKey:
Auto-Brightness switch ────────────┤  ("DisplayBrightness", "DisplayBrightnessAuto")
                                   ▼
        libhakios-brightness.dylib (SpringBoard, Preferences, backboardd)
                                   │  sysctl hw.backlight.level / hw.backlight.auto
                                   ▼
        kernel: hakios_backlight ── thread "backlight", 20 steps a second while it moves
              │          ▲
              │          └── light readings: hw.backlight.lux (virtual) or hakios_als_report() (a sensor driver)
              ▼
     backend dcs:  MIPI DCS 0x51 through the Qualcomm DSI controller's command FIFO
     backend ktz8866: 11-bit brightness registers over GPIO I2C (nabu LCD)
     backend soft: the display driver darkens each pixel on its way to the panel (QEMU, unknown panels)
```

The display mode follows Darwin too. `libhakios-backlight.dylib` already completes SpringBoard's display-mode
transitions; it now also looks up Darwin's own name for each mode, using the function behind the watchdog's
"ActiveOn":
- a mode with "Off" in its name makes the panel dark once the ramp is over;
- a mode with "Dim" in its name dims it;
- any other mode lights it at once.

So the side button really turns the panel dark (DCS brightness 0 is black on AMOLED; on the `soft` backend
every pixel is black), and a tap or the button lights it again at the slider's level.

CoreBrightness has no panel it recognises here, so the library takes the two properties in `setProperty:forKey:`
and answers them in `copyPropertyForKey:`. The kernel is the single source of truth: every process sees the same
values, and the slider follows the light when brightness is automatic.

## Boot arguments

| Boot argument | Default | Meaning |
| --- | --- | --- |
| `backlight=0/1/2` | 0 (`boot26.py`: 1) | 0 off; 1 inspect DSI or KTZ8866, no control-register writes; 2 control the panel |
| `bl_level=N` | 600; KTZ8866 inherits firmware | Brightness at boot, 0 to 1000 |
| `bl_auto=1` | 0 | Automatic brightness from boot |
| `bl_backend=dcs/soft/ktz8866/none` | per board | Overrides the board profile |
| `bl_dsi=0x...` | per board | Physical address of the DSI controller |
| `bl_min=`, `bl_max=` | per board | Panel values for the lowest and highest brightness |
| `bl_bytes=1/2`, `bl_le=1` | per board | Width of the 0x51 parameter; `bl_le=1` sends the least significant byte first |
| `bl_floor=N` | 24 | `soft` backend: share of each pixel kept at level 0, out of 256 |
| `bl_trace=1` | 0 | The library logs every CoreBrightness key it sees (to find the keys of a newer Darwin) |

## sysctl `hw.backlight`

| Name | Access | |
| --- | --- | --- |
| `level` | any user, rw | Slider position, 0 to 1000. Written while brightness is automatic, it shifts the curve by the difference |
| `auto` | any user, rw | Automatic brightness |
| `power` | any user, rw | Display: 1 on, 0 off (panel dark), 2 dimmed (at most level 150). `inject_backlight.c` sets it from Darwin's display modes |
| `lux` | any user, rw | Ambient light in thousandths of a lux. Writing it feeds the "virtual" sensor |
| `shown` | ro | Level on the panel now (it ramps towards the target) |
| `raw` | ro | Last value sent to the panel (`dcs` or `ktz8866`) |
| `offset` | ro | User's shift of the automatic curve |
| `backend`, `als` | ro | `dcs`/`soft`/`ktz8866`/`none`; source of the light readings |

## Xiaomi Pad 5: firmware handover to KTZ8866

The nabu board now selects `ktz8866` and includes `backlight=2` in its boot arguments.
With no `backlight` argument the kernel defaults to 0 and changes **every** profile, including
`soft`, to `none`. This is why the injected brightness library prints
`the kernel has no backlight (none): CoreBrightness left alone`. For KTZ8866, `backlight=1`
probes the registers, restores the pins, then reports `none`; only `backlight=2` installs control.
The existing brightness injection needs no change: any backend other than `none` enables the
Settings/Control Center and backboardd hooks. `DisplayBrightness` writes `hw.backlight.level`;
the SpringBoard display-mode hook writes `hw.backlight.power`. Hardware brightness also disables
the framebuffer's software dimming through `hakios_backlight_soft()`.

The supplied `nabu.dts` declares exactly one `ktz8866@11`, under `i2c@880000` (QUP SE0),
with `hwen-gpio=27`, `enp-gpio=114`, `enn-gpio=115`. It declares no second KTZ8866 on another
bus/address. The two-chip assumption must not be used to probe or write other addresses.
The nabu support proposal in [U-Boot's patch archive](https://lists.u-boot-project.org/pipermail/u-boot/2026-April/614008.html)
also describes one device at `0x11`. The upstream Linux tree consulted does not contain
`sm8150-xiaomi-nabu.dts`; the Pad 5 series KTZ8866 driver is nevertheless upstream.

Register addresses and the brightness write order follow
[Linux's KTZ8866 driver](https://github.com/torvalds/linux/blob/master/drivers/video/backlight/ktz8866.c):
ID `0x01`; configuration `0x02`/`0x03`; brightness LSB `0x04` (bits 2:0), then MSB `0x05`
(bits 10:3); LED enable `0x08` bit 6 and current sinks bits 5:0; enable ramp `0x14`.
The backend reads ID, configuration, enable, ramp and brightness, logs them, and requires a lit
firmware backlight. It preserves the enable, current sinks, ramps, PWM configuration and LCD bias.
It never touches GPIO27/114/115 or any chip register except the brightness pair. The ID is logged,
not matched against an invented revision constant (Linux defines no expected ID).

Board schema example (nabu's TLMM tile offsets come from its `soc.dtsi`):

```dts
backlight {
    type = "ktz8866";
    i2c = <0x00880000>; // identifies SE0; GPIO transport does not program this engine
    address = <0x11>;
    sda = <0>;
    scl = <1>;
    min = <24>;
    max = <2047>;
};
```

The existing `i2c_gpio.h` helper borrows GPIO0 SDA and GPIO1 SCL for each transaction,
uses open-drain GPIO function 0 at at most 100 kHz, issues STOP and restores the saved mux and
output latches (normally qup0). Keeping GPIO mode permanently would change the firmware handover;
a new GENI clock/FIFO driver is unnecessary for these short transactions. No other active master
or kernel driver may use SE0 concurrently. This borrowing is not arbitration against a running
firmware master. Inspection necessarily writes TLMM pin configuration and sends I2C register-pointer
bytes, but does not write KTZ8866 control or brightness registers.

The first frame keeps the exact inherited 11-bit value. The slider is initialized from the nearest
inverse of the existing perceptual curve. An explicit `bl_level` ramps from the inherited value;
without one there is no startup brightness write. Quiesce restores firmware brightness, subject to
the safety clamp. NACK/busy probe leaves the backend `none`; a write failure stops further writes
and logs that the pair might be partially updated. Two separate byte writes are not atomic.
The GPIO helper now records a sticky clock-stretch timeout, preventing a held-low SDA from
being mistaken for an ACK; the backend treats this as a failed transfer. The transport has no
multi-master support.

Safety: all writes are clamped to 24..2047 on nabu, even slider zero, thermal zero and display Off.
Consequently sleep leaves the LCD dimly lit, rather than truly dark. This is intentional for bring-up:
zero brightness can leave a black screen. The floor's physical readability still needs hardware
validation. A lower floor can be tested with `bl_min=N` (1..2046); zero and invalid ranges are rejected.
Firmware brightness below the floor is preserved at startup, until a request changes it.

Boot arguments for a later manual hardware check (no hardware is exercised by the host tests):

- `backlight=1`: inspect only; expect the register log, with `hw.backlight.backend=none` afterwards.
- `backlight=2 bl_trace=1`: control, inherit brightness; nabu's generated defaults already set `backlight=2`.
- `backlight=2 bl_level=600 bl_trace=1`: explicitly ramp to level 600.
- `backlight=0`: no backlight accesses or brightness hooks.

Replace an existing backlight argument rather than appending a conflicting duplicate.
A successful control log includes:

```text
backlight: ktz8866: SE 0x880000 address 0x11 SDA 0 SCL 1: id ..., BL_EN ..., cfg1 ..., ramp .../..., raw ...
backlight: ktz8866: brightness is ours: 24 to 2047, inherited raw ... (level ...); bias/sinks/ramps preserved
```

`hw.backlight.backend` then reads `ktz8866`, `hw.backlight.raw` follows the slider,
and `bl_trace=1` shows `hakios-brightness: ... set DisplayBrightness = ...` in the injected
process logs. A `probe failed` or `writes stopped` message indicates failure, not working control.

## Automatic brightness

The curve maps log2(1 + lux) to a level: 0 lux → 60, 10 → 220, 100 → 410, 300 (an office) → 530,
1000 → 670, 10 000 → 930, 30 000 lux and above → 1000. Changes of less than about a fifth (a quarter
of a stop) are ignored. The light brightens within about a second and darkens within about four. If the user
moves the slider while brightness is automatic, the curve keeps that offset, as on an iPhone. Turning automatic
brightness off resets it.

Light readings: until a sensor driver reports through `hakios_als_report(millilux, "name")`, the light comes from
`hw.backlight.lux` (default 300 lux). On the phones so far the ambient light sensor sits behind the sensor DSP
(SSC, QMI), so it needs a QMI sensor client. That driver feeds this path when it lands, and nothing else changes.

## Device data

The driver has no table of its own. It reads the board's row (`hakios_board()`), which comes from
`backlight { }` in the board file of the phone's device package (`devices/NAME/board.dts` once
`tools/device.py add NAME` has brought it in) and `clocks { }` and `display { }` in the SoC's file:

| Board | Panel | Backend | DSI | Range | Order | Mode |
| --- | --- | --- | --- | --- | --- | --- |
| a phone's package | its panel | dcs or soft | its SoC's | its panel's | its panel's | command or video |
| `qemu-virt` | framebuffer | soft | — | — | — | — |
| anything else | — | soft | — | — | — | — |

Each phone's row is its package's, kept on the `devices` branch, whose README says which panel it has. A
kernel has a phone's row only when it was built with the package present.

Adding a device is a `backlight { }` section in its board file. `tools/boards.py new --dts` fills it in
from the Android device tree:
- `mdss_dsi0` `reg` "dsi_ctrl" gives the DSI address (the SoC file's `display { }`).
- The panel node gives `qcom,mdss-dsi-bl-min-level` and `-max-level`.
- `qcom,mdss-dsi-bl-inverted-dbv` present means MSB first.
- `qcom,mdss-brightness-init-level` is the level left for the loader.

The display clock controller's MDSS GDSC and `mdss_ahb` offsets are not in a device tree. They come from
Linux `dispcc-*.c` and go in the SoC file's `clocks { }`.

To try values before writing them down, pass the `bl_*` boot arguments. A board with no description at
all gets the `soft` backend.

### The DCS path, step by step

This mirrors Linux's SDE driver in its secure-session mode, which cannot use memory:

1. Clock chain, as for the display scan: GCC `disp_ahb`, MDSS GDSC on, `mdss_ahb` on.
2. Wait for the right moment: video mode waits for `VIDEO_DONE`; command mode waits until `DSI_STATUS` shows the MDP idle.
3. Enable the command engine (`DSI_CTRL` bit 2) if it is off.
4. Load the command: `TEST_PATTERN_GEN_CTRL` = TPG + DMA FIFO, the packet words into `CMD_DMA_INIT_VAL` (an even count), embedded mode in `DMA_CTRL`, the length, `SW_TRIGGER`.
5. Wait up to 20 ms for `CMD_MODE_DMA_DONE`. If it does not arrive, stop using DCS for the rest of the run.
6. Clean up: TPG off, FIFO reset, `DMA_CTRL` and `DSI_CTRL` restored.

When the kernel returns to the loader, the panel goes back to the profile's init level.

## Testing

`workbench/run.sh` covers the arithmetic and hardware models:
- `backlight_test.c`: the arithmetic (10k checks).
- `backlight_driver_test.c`: the driver itself, unchanged, on stubs of the kernel interfaces (`workbench/fakekernel`), against a model of the DSI controller and the display clocks. The model rejects anything outside the protocol: a trigger without the command engine, the FIFO written with the TPG off, a length that does not match the words, an access to a register the driver has no business with.
- `ktz8866_driver_test.c`: the real driver against a KTZ8866 on the GPIO wire model, including tiled
  TLMM addresses, inherited brightness, slider/power sysctls, explicit boot level, diagnostic/off modes,
  absent/busy/unlit devices, NACK during a partial pair, safety range and mux/enable/bias preservation.
- The DCS/soft scenarios:
  - a command-mode and a video-mode panel, on two of the tests' stand-in phones (`workbench/devices/`)
  - `backlight=1` reads only
  - off by default
  - an unpowered display block
  - a controller that never reports done
  - the `soft` backend on an unknown board
  - automatic brightness: dark room, sun, ignored flicker, office, user offset, back to manual
  - display power: dark, slider moved while dark, lit at the new level, dimmed, the loader gets a lit panel; the same on `soft`

The driver test runs twice: built for the host, and for aarch64 under `qemu-aarch64`, so the arm64 code runs
with its barriers. The kernel sources were also checked with clang against xnu-12377's headers: no errors, no new
warnings.

On the phone, in order:
1. `boot26.py` as usual (`backlight=1`). The loader log should have a line like
   `backlight: dcs: DSI controller at 0xae94000: version 2.5 ... (on, command)`.
2. `--boot-arg backlight=2`. Move the Control Center slider: the panel should follow, and
   `backlight: dcs: ... NOT SENT` must not appear.
3. Press the side button: the panel should go dark, and light again on wake (`--boot-arg bl_trace=1` logs the
   mode names).
4. To check on the first phone boot with `bl_trace=1`: whether backboardd's own CoreBrightness calls
   `setProperty:DisplayBrightness` by itself (for example, a stored value at start). Such a call is passed to the
   kernel like the slider's, and with Auto-Brightness on it would move the curve. If the log shows it, drop the
   server-side hook (`SERVER` in `inject_brightness.c`) and keep the client side.
5. `--boot-arg bl_auto=1`, then for example `sysctl hw.backlight.lux=0` and `=30000000` over SSH, to watch the ramps.
