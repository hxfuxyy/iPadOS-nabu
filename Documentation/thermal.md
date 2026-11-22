# Thermal limiter

The phone heats up: before graphics were removed, a GPU sensor read 69.1 °C (`darwin26-boot.md`, item 14), and
`cpufreq=1` runs every core group at its top row with nothing holding it back. The kernel side is
`drivers/board/thermal.c` (the arithmetic is in
`board/thermal_core.h`). It is device-independent: the sensor and frequency controller addresses come
from the board's files.

## What it does

Once a second (`th_period_ms`), it reads every sensor of both TSENS controllers that has a reading. It never
writes to them, and it ignores implausible readings (below −40 °C or above 150 °C). Then, from the hottest reading:

| Hottest | Processors (each EPSS/OSM group's frequency row) | Panel |
| --- | --- | --- |
| ≥ `th_trip` (70.0 °C) | one row lower each second, down to the group's floor (1.0 GHz for the small cores, 1.1 GHz for the big ones) | capped, linearly down to 60 % |
| between `th_clear` and `th_trip` | stays where it is (hysteresis) | stays |
| ≤ `th_clear` (62.0 °C) | one row back each second | the cap rises with it |
| ≥ `th_critical` (95.0 °C) | the floor at once | 60 % |
| no reading at all | given back as if cool: a silent sensor is no reason to stay slow; the hardware's own reset still guards the critical point | |

The limiter never raises a group above the row it found at start: without `cpufreq=1` the groups stay at their
300 MHz and it never writes. At the end of the run the rows are restored, so the loader is not left slow.

The panel's cap goes to `hakios_backlight_set_cap()` (`Documentation/backlight.md`, `hw.backlight.cap`): an AMOLED
at full white is heat as well, and an iPhone dims when hot. The GPU's speed is not changed here, because it
belongs to its GMU (`adreno_speed`). `hakios_thermal_step()` exposes how far things are held back, for when the
GPU driver wants to follow.

## Boot arguments and sysctl

| Boot argument | Default (`boot26.py`) | |
| --- | --- | --- |
| `thermal=0/1/2` | 1 (board boot arguments may override) | off; read and log the hottest sensor every 10 s; hold back |
| `th_trip=`, `th_clear=`, `th_critical=` | 700, 620, 950 | tenths of a degree; must satisfy clear < trip < critical, otherwise the defaults are used |
| `th_period_ms=` | 1000 | 100 to 10000 |

`sysctl hw.thermal`: `hottest` (tenths of a degree), `step`, `most`, and `trip`/`clear`/`critical`, which root can
change while running, for tuning without a new kernel.

## Device data

The driver reads the board's row (`hakios_board()`): `thermal { }` and `cpufreq { }` of the SoC's file, and
`thermal { }` of the board's. For the SM7350 and SM7325 phones so far, whose board files are their
packages on the `devices` branch:
- TSENS `tsens_tm_physical` at 0x0c263000 and 0x0c265000;
- EPSS at 0x18591000, three groups of 0x1000;
- floors 1000/1100/1100 MHz.

`tools/boards.py new --dts` reads the first two from a device tree. A board without `thermal { }` is
told so and nothing is read. Without a CPU frequency controller or SCMI performance levels the limiter only looks.

## Testing

`workbench/run.sh` runs:
- `thermal_test.c`: the arithmetic (sensor word, hottest reading, steps, hysteresis, rows, panel cap).
- `thermal_driver_test.c`: the driver itself, unchanged, against a model of two TSENS controllers and three EPSS
  groups. Scenarios:
  - off by default
  - looking only
  - heating then cooling, row by row, with the panel cap
  - hysteresis
  - critical, with restore at the run's end
  - never raising when `cpufreq` is off
  - silent sensors
  - tuning at run time
  - an unknown board
  - a contradictory policy

The tests run on the host and under qemu-aarch64.

On the phone:
1. `boot26.py` (`thermal=1`): the log gets `thermal: hottest sensor NN.N C` every ten seconds. These are the first
   numbers to compare with Android's readings for the same sensors.
2. `--boot-arg thermal=2`: under load (`cpuload=1000`), `thermal: ... held back N of M` should appear around
   70 °C, and the temperature should level off.

## Xiaomi Pad 5 (nabu, SM8150)

`cpufreq-osm` (cpufreq-hw v1) uses the same policy and thresholds as EPSS. Nabu's board thermal
floors are 1000/1100/1100 MHz (small/big/prime). Its SoC data supplies TSENS at 0x0c263000/0x0c265000
and the nonuniform OSM domain bases 0x18323000, 0x18325800, 0x18327800. The limiter reads the
frequency LUT at +0x110 with 32-byte rows and writes the requested hardware row at +0x920.
Firmware-disabled domains are left alone. Intermediate core-count-1 turbo entries are skipped;
the original request (including the final boost row) is retained as the ceiling and restored on
cooldown/quiesce. OSM policy row numbers in `thermal:` messages count usable rows.

[Linux sm8150.dtsi](https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/sm8150.dtsi)
assigns TSENS0 sensors 1–4 to CPU0–3, 5/6 to cluster0/cluster1, 7–9 and 11–13 to CPU4–6
(top/bottom), and 10/14 to CPU7 (prime, top/bottom). The driver's existing scan of every valid
sensor includes all of these; log sensor IDs are controller * 16 + sensor.

Use `cpufreq=1 thermal=2` to enable limiting from the raised CPU requests. `thermal=1` only
monitors; `thermal=0` disables all thermal reads/writes. The kernel default is `thermal=1`;
nabu's board boot arguments do not override it. Defaults remain trip 70 °C, clear 62 °C,
critical 95 °C, one usable row per second (critical goes straight to the floors).

The startup `thermal: nabu: trip ...` line reports thresholds and starting/floor rows. When hot,
`thermal: ... held back N of M (rows ...)` reports each policy change; the hottest reading is
logged every ten looks. Each `tl: h ... hottest ... sensor ... limit - asked ... gpu ...` line
reports requested OSM MHz (e.g. 2956 for the prime at its top row). `limit -` means there is no
EPSS DOMAIN_STATE/LMh measurement on OSM; it is not a measured CPU clock.

The host driver tests also model OSM's nonuniform bases, LUT stride, turbo gaps and boost row,
and check heating, hysteresis, cooling, critical fallback, restore, monitoring, never raising
past the initial request, and a firmware-disabled domain. No hardware run is required.
