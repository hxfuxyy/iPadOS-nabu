# Xiaomi Pad 5 (`nabu`)

HakiOS targets Xiaomi Pad 5 with the Snapdragon 860 (SM8150), Adreno 640 and 1600 × 2560 dual-DSI display. The tested userland is iPadOS 27.2 (24B119) from the iPad 9 (`iPad12,1`).

- [Install and start](../../README.md#quick-start-helper-scripts)
- [Full hardware and software status](../../README.md#status)
- [Build the kernel and images](../../Documentation/building.md)

[`board.dts`](board.dts) supplies hardware details and default boot arguments. [`soc.dtsi`](soc.dtsi) supplies SM8150 definitions. The default image enables the supported display, touch, power, sensors, Bluetooth and USB networking paths. See the [boot argument reference](../../Documentation/boot-args.md).

## Recent device checks

| Feature | Description | State |
|---|---|---|
| Files | Browsed On My iPad and created a folder | ✅ |
| Lock Screen | Date and media controls visible with Liquid Glass | ✅ |
| Speakers | Browser audio and ringtone playback | ✅ |
| Sileo & Tweaks | Bootstrap loads tweaks. LaunchServices rejects NewTerm registration through the legacy `uicache` API. | ⚠️ |
| TrollStore | Opens and extracts the tested IPA. Registering BQTool through `uicache` fails with error 181. | ⚠️ |

## USB networking

With iPadOS running and the tablet attached over USB, find the PC's uplink using `ip route get 1.1.1.1`, then run the Linux host bridge.

```sh
sudo python3 -u darwin/tools/usbnet-host.py --uplink INTERFACE
```

The tablet gets `10.77.0.2` over DHCP. Stop the bridge before sending loader commands, as both use the same USB interface.

## Read the boot log

```sh
fastboot -s xnuloader oem log
fastboot -s xnuloader get_staged nabu-boot.log
```
