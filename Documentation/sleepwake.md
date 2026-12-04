# Sleep and wake

The power key and the Smart Cover turn the display off and on. The packaged Nabu image enables this with
`sleep_key=1` (the Hall sensor driver, `hall=1`, requires it). Without `sleep_key=1` the power key only reaches
iPadOS as a key event and the panel is never darkened.

This is display sleep, not SoC suspend: there is no CPU power collapse, panel sleep command, DSI shutdown or GPU
rail shutdown.

## Button path

PM8150 PON → `drivers/board/buttons.c` → `/dev/hakios-touch` → the HID injector in backboardd → virtual
keyboard events through `IOHIDVirtualServiceClient` (Consumer page `0x0c`, usage `0x30`, both edges). There is no
native `IOHIDEventService` in this tree. With `sleep_key=1` the virtual buttons service advertises Telephony /
Phone as its primary collection and both the Telephony and Consumer Control usage pairs, so SpringBoard treats
the key as the lock button. Volume keys keep their Consumer usages; the long-press behaviour is unchanged.

The small boot image must contain the matching HID injector, so update `hakios.img` together with the kernel.

## Display power

SpringBoard performs the lock. Raw button edges never toggle the light directly or mark the session as locked.
Three inputs feed the same kernel display intent:

- the display-mode hook in `components/brightness/inject_backlight.c`, which writes `hw.backlight.power` after
  the off ramp;
- IOMobileFramebuffer selector 12 (one scalar: 0 off, 1 on, 2 dim); unknown payloads are logged and rejected;
- the IOService `setPowerState` path (two states).

Brightness itself still goes through the CoreBrightness injection and `hw.backlight.level`
(see [Backlight](backlight.md)).

Before blanking, the backlight worker waits for the current scanout and asynchronous GPU copies. While dark, new
swaps are discarded, queued surfaces are released and IOMFB refresh notifications stop. A 100 ms policy timer
keeps running so subscribed clients can resume.

The KTZ8866 brightness registers `0x04`/`0x05` are set to zero; enable, sinks, bias, ramps and the GPIO rails
are preserved. Wake restores the previous raw brightness, then applies any slider change made while dark.

## Touch and CPU while dark

The input queue drops touch-down and move events while dark (queued and injected samples included), always lets
contact release and hardware keys through, and suppresses a contact that began in the dark until it lifts. Touch
stays usable on a lit Lock Screen.

With the load governor active, its CPU domains drop to their lowest operating point while dark and resume load
control when lit. The loader's shared domain is excluded. `thermal=2`, `cpu_gov=0` and `cpufreq=0` keep a single
owner of the clock registers.

## Host checks

`workbench/sleepwake_check.sh` takes `XNU_SRC` and `DRIVERKIT` header paths (optionally `XNU_CLANG` and `IOS_SDK`
to check the injector sources too). It runs the C drivers against host hardware models with sanitizers, drives
the IOMFB display-link callback through lit, dark, wake and close, and checks the kernel sources for ARM64 syntax
and formats. It does not link XNU and uses no network.
