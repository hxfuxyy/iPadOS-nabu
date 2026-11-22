# Power-key display sleep (experimental)

`sleep_key=1` opts into display power handling. Leave it absent for existing behavior.
Use `buttons=1 backlight=2 cpufreq=1 cpu_gov=1 thermal=1 autounlock=0` on nabu.
The small boot image must contain the rebuilt HID injector, not just the new kernel.

The current button path is PM8150 PON → `buttons.c` → `/dev/hakios-touch` →
`inject.c` in backboardd → IOHIDVirtualServiceClient keyboard events, Consumer page
0x0c, usage 0x30, both edges. There is no native IOHIDEventService implementation
in this tree. With this gate, the virtual buttons service advertises Telephony / Phone
as its primary collection and both Telephony / Phone and Consumer Control usage
pairs. This matching change needs tablet verification. Volume events keep their
Consumer usages. The long-press notification and timing are unchanged.

SpringBoard must perform the lock. Raw button edges do not directly toggle light
or claim the session is locked. Its existing `inject_backlight.c` display-mode hook
writes `hw.backlight.power` after the off ramp. That sysctl, IOMFB selector 12 (one
scalar, 0 off / 1 on / 2 dim), and the new two-state IOService `setPowerState` path
feed the same kernel display intent. Unknown selector-12 payloads are logged and
rejected with the gate enabled; the iPadOS 27 payload has not been captured.
No new AppleARMBacklight ABI or IOMFB brightness selector is guessed: brightness
still uses the existing CoreBrightness injection and `hw.backlight.level`.

Before physically blanking, the backlight worker waits for current scanout and
async GPU copies. While dark, new swaps are discarded, queued surfaces are released,
and IOMFB refresh notifications stop. A 100 ms policy timer remains for subscribed
clients to resume; this is not SoC suspend. CoreAnimation's independent rendering
clock is userspace policy, not controlled by the framebuffer callback.

KTZ8866 brightness registers 0x04/0x05 become zero, preserving enable/sinks/bias/ramps
and GPIO rails. Wake restores the exact prior raw brightness, then follows any slider
change made while dark. Slider zero while lit still uses the normal minimum.
The hardware's interpretation of raw zero needs tablet confirmation.

The input queue drops touch down/move while dark (including queued samples and
injected samples), always permits contact release and hardware keys, and suppresses
a dark contact until its lift. The backboardd injector no longer synthesizes a power
press from its touch-wake mode. Touch remains usable on a lit lock screen.

With the existing load governor active, its domains use their lowest OPP while dark
and resume load control when lit. The loader's shared domain is excluded as before.
`thermal=2`, `cpu_gov=0`, and `cpufreq=0` do not gain another owner of clock registers.
There is no CPU power collapse, panel sleep command, DSI shutdown, or GPU rail shutdown.

Offline checks: `workbench/sleepwake_check.sh` accepts existing `XNU_SRC` and
`DRIVERKIT` header paths; optional `XNU_CLANG` and `IOS_SDK` check both injector
sources. It runs production C drivers with host hardware models and sanitizers,
the production IOMFB display-link callback across lit/dark/wake/close, and ARM64
kernel syntax/format checks. It neither assembles nor links XNU and uses no network.
