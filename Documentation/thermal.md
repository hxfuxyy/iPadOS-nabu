# Thermal limiter

The thermal limiter keeps the SoC below its trip temperature by lowering CPU frequency ceilings and capping
the panel brightness. The driver is `drivers/board/thermal.c`; the arithmetic is in `drivers/board/thermal_core.h`.
It is device-independent: the sensor and frequency-controller addresses and the thresholds come from the board
package.

## What it does

Once a second (`th_period_ms`) it reads every sensor of both TSENS controllers that has a reading. It never
writes to the sensors and ignores implausible readings (below −40 °C or above 150 °C). From the hottest reading:

| Hottest reading | CPU frequency ceiling (per EPSS/OSM group) | Panel |
| --- | --- | --- |
| ≥ trip | one row lower each second, down to the group's floor | capped, linearly down to 60 % |
| between clear and trip | unchanged (hysteresis) | unchanged |
| ≤ clear | one row back each second | the cap rises with it |
| ≥ critical | the floor at once | 60 % |
| no valid reading | holds the last ceiling | unchanged |

With `cpufreq=1 thermal=2` the load governor stays active on clusters whose cores all belong to the kernel and
applies a lowered ceiling on its next 8 ms sample. Load and display sleep can still take a cluster below the
thermal floor, which is the lowest *ceiling* the limiter sets. On clusters outside the governor (the
loader-shared cluster, or all clusters with `cpu_gov=0`) the thermal thread limits requests directly. At the end
of the run each driver restores the CPU requests it owns.

The panel cap goes to `hakios_backlight_set_cap()` (see [Backlight](backlight.md), `hw.backlight.cap`). The
Adreno driver has no thermal hook yet; adding one means mapping `hakios_thermal_step()` to the supported GMU
levels, clamping the DCVS votes, and re-voting under the IOKit GPU lock when the cap changes.

## Boot arguments and sysctl

| Boot argument | Default | Meaning |
| --- | --- | --- |
| `thermal=0/1/2` | 2 on the packaged Nabu image, otherwise 1 | off, monitor only, or apply limits |
| `th_trip=`, `th_clear=`, `th_critical=` | the board's `trip-tenths`, else 700, 620, 950 | tenths of a degree; must satisfy clear < trip < critical |
| `th_period_ms=` | 1000 | 100 to 10000 |

`sysctl hw.thermal` reports `hottest` (tenths of a degree), `step` and `most`. Root can change `trip`, `clear`
and `critical` at run time for tuning without a new kernel.

## Xiaomi Pad 5 (SM8150)

`devices/nabu/board.dts` sets `thermal { floor-mhz = <1000 1100 1100>; trip-tenths = <900 820 1000>; }`:
trip 90 °C, clear 82 °C, critical 100 °C, with floors of 1.0 GHz for the small cores and 1.1 GHz for the big and
prime cores. The big cores' junction sensors read 74–90 °C in ordinary UI use, so a 70 °C trip would pin them at
their floors within seconds; 90 °C is also where Linux's sm8150 thermal zones start passive cooling.

Frequency control uses `cpufreq-osm` (cpufreq-hw v1) with the nonuniform OSM domain bases `0x18323000`,
`0x18325800` and `0x18327800`. The limiter reads the frequency table at +0x110 (32-byte rows) and writes the
requested row at +0x920. Firmware-disabled domains are left alone, intermediate single-core turbo entries are
skipped, and the original request (including the final boost row) is kept as the ceiling and restored on cooldown.

Sensors are TSENS at `0x0c263000` and `0x0c265000`. Following
[Linux sm8150.dtsi](https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/sm8150.dtsi), TSENS0
sensors 1–4 are CPU0–3, 5/6 are cluster 0/1, 7–9 and 11–13 are CPU4–6 and 10/14 are CPU7. Log sensor IDs are
controller × 16 + sensor.

`tools/boards.py new --dts` reads the TSENS and frequency-controller addresses from a device tree. A board without
a `thermal { }` node gets no limiter; without a frequency controller the limiter only monitors.

## Log lines

- `thermal: nabu: trip ...` at start-up: thresholds and the ceiling and floor rows.
- `thermal: ... held back N of M (rows ...)` on each policy change while hot.
- `thermal: hottest sensor NN.N C` every ten readings.
- `tl: h ... hottest ... sensor ... limit ... asked ... gpu ...`: the hardware limit vote and the requested OSM
  frequency in MHz.

## Tests

`workbench/thermal_test.c` covers the arithmetic (sensor words, hottest reading, steps, hysteresis, rows,
panel cap). `workbench/thermal_driver_test.c` runs the driver against a model of two TSENS controllers and three
EPSS groups: monitoring, heating and cooling row by row, hysteresis, critical with restore, never raising when
`cpufreq` is off, silent sensors, run-time tuning, an unknown board and a contradictory policy.

The OSM integration test uses the Nabu board data and the same register model, including the nonuniform bases,
table stride, turbo gaps, boost row and a firmware-disabled domain:

```sh
scratch=$(mktemp -d)
tools/kernel-view.sh "$scratch/view"
tools/boards.py gen --out "$scratch/boards"
clang -DHAKIOS_THERMAL_HOST_TEST -std=gnu11 -O1 -g -pthread \
  -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -Iworkbench -Iworkbench/fakekernel -I"$scratch/view/bsd/dev" \
  -I"$scratch/view/bsd" -I"$scratch/boards" \
  workbench/fakekernel/fakekernel.c drivers/board/thermal_host_test.c -o "$scratch/test"
ASAN_OPTIONS=detect_leaks=0 "$scratch/test"
```

On the tablet, run a sustained load and check that `held back` appears near 90 °C and the temperature levels off.
