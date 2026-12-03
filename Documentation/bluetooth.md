# Bluetooth on Nabu

Bluetooth is off by default. Pass `bluetooth=1` to enable the Cherokee/WCN3990 UART path or `bt=-1` to inspect the wiring and command database without enabling the controller. `bluetooth=0` disables the driver. The legacy `bt=1`, `bt=2` and `bt_fw=0` modes still apply to the other Qualcomm board fixtures.

## Wiring and firmware

The board table uses GENI SE13 (`0xc8c000`) in QUP wrapper 2 (`0xcc0000`), with GPIOs 43–46 for CTS, RTS, TX and RX and active-high BT_EN on GPIO172. SM8150 GCC wrapper 2 S3 uses CBCR `0x1e4d4`, CMD_RCGR `0x1e4d8` and vote bit 7 in `0x52014`. The driver starts at 115200 baud after the power pulses, supports a compatible inherited DFS level 0 and tests for an idle UART before programming it.

The Nabu device tree names `bt_wcn3990` and the vendor image sets `vendor.bluetooth.soc=cherokee`. The driver votes for `ldoa7` at 1800 mV, `ldoc2` at 1304 mV and `ldoc11` at 3312 mV, then releases BT_EN. It sends the Cherokee UART power-off pulse at 2400 baud and the power-on pulse at 115200 baud with CTS bypassed. It restores CTS/RTS and sends EDL_PATCH_GETVER after the boot delay.

Nabu's private `crbtfw*.tlv` and `crnv*.bin` files stage from `firmware/nabu/fw/` to `/fw/` in the resident APFS image. The controller's version selects the firmware pair. The rampatch product and ROM fields must match the reply. The driver updates the wire NVM copy to keep 115200 baud during download and disable sleep, and uses the loader's Bluetooth address when the address tag is present. A successful HCI Reset precedes transport publication. Failed bring-up releases the resources acquired by this driver. Nabu's shared enable GPIO stays under firmware ownership.

## Darwin H4 transport

The kernel publishes the `bluetooth` IORegistry service with H4BC encoding and exposes `com.apple.uart.sk.bluetooth`, a Skywalk pipe and the `btwake`, `btreset` and `btpoweroff` compatibility nodes. The nodes acknowledge Bluetooth daemon requests while the kernel owns power sequencing. `bt_quirks=BITS` defaults to `0x5f`, which enables the HCI compatibility responses and split I/O. The system image's own bluetoothd uses the service's transport encoding. This port supplies the controller firmware in the kernel, with BlueTool compatibility on iPadOS.

## Pairing, audio and input

With the programmable GCC clock, Nabu uses a 96 MHz source for 3000000 baud. The driver sends Qualcomm command `0xfc48` at 115200 baud with RTS inactive, applies the new GENI clock and divider, and arms RX. HCI Read Local Version must succeed at the new rate before handoff. `owner-test32.log` verifies this path and discovery.

On an inherited DFS clock the driver defaults to 115200 baud. The existing `0x20` bit enables a trial at the lowest compatible firmware rate up to 96 MHz. If no level qualifies, the driver continues at 115200 baud. The driver checks the active GCC level before releasing RTS. Failure after the controller changes speed aborts Bluetooth bring-up. Enablement by default requires hardware verification of this path and recovery from a failed switch.

Bit `0x40` starts a separate TX worker. RX can drain the FIFO while TX sends data, with a shared UART TX lock for Qualcomm IBS wake acknowledgements. WCN3990 packets with the Qualcomm diagnostic ACL header `0x2edc` are consumed before Skywalk. These packets appear during boot in the owner logs. The driver forwards real ACL traffic and its controller credits. [Linux Qualcomm UART driver](https://github.com/torvalds/linux/blob/master/drivers/bluetooth/hci_qca.c)

A2DP carries host-encoded SBC or AAC over AVDTP/L2CAP and HCI ACL. Hawking is a HAL input and CS35L41 drives the local speakers. SCO voice is a separate transport. Classic HID uses L2CAP and BLE HID uses GATT. The existing logs show discovery and controller diagnostics. Pairing, profile negotiation and audio route selection need a peripheral test. [A2DP specification](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/a2dp_v1-4-1_1752513648/A2DP_v1.4.1/out/en/index-en.html), [HID over GATT specification](https://www.bluetooth.com/specifications/specs/hid-over-gatt-profile/)

1. Boot with the current Bluetooth configuration and confirm `HCI Read Local Version verified 3000000 baud`, `separate UART TX and RX workers active`, and discovery.
2. Pair fresh SBC headphones in Settings. Select them in Control Center and play music for 60 seconds while scanning. Repeat with AAC-capable headphones and confirm the negotiated codec in the daemon or a packet capture. Check reconnect after toggling Bluetooth and rebooting.
3. Pair a Classic HID keyboard and a BLE HID mouse or keyboard. Type in Notes, move and click the pointer, and test controller buttons in a supported app if available. Repeat after reconnect.
4. Record the attempt times and capture the kernel, bluetoothd and audiomxd logs. For pairing, check connection, authentication and encryption status. For profiles, look for L2CAP PSM `0x0019` (AVDTP), `0x0011` and `0x0013` (Classic HID), or BLE ATT on CID `0x0004`. For playback, look for outgoing ACL, controller completions (`04 13`), TX timeouts, RX framing errors and queue drops. If AVDTP opens but the headphones are absent from the output picker, trace route publication in audiomxd, which HakiOS launches with `AudioRoutingEngine=virtualaudio`.

Look for these markers in order.

```text
bt-uart: Cherokee UART power pulses (2400 then 115200 baud)
bt-uart: product id 0xa, patch version ..., ROM version ..., SoC id ...
bt-uart: /fw/crbtfwNN.tlv taken
bt-uart: /fw/crnvNN.bin taken
bt-uart: identification complete; the firmware taken
bt-darwin: the Qualcomm controller on the UART ready at ... baud via com.apple.uart.sk.bluetooth and Skywalk
bt-darwin: kctl connect com.apple.uart.sk.bluetooth pid=... name=bluetoothd ...
bt-darwin: Skywalk channel connected
bt-darwin: scan result from controller queued for bluetoothd
```

The markers through the control connection establish controller bring-up and daemon attachment. The channel marker and a visible nearby peripheral in Settings establish the end-to-end scan. The driver logs the first scan result it queues.

The workbench models Nabu's Bluetooth gate, GPIO and regulator sequence, EDL traffic and rollback with synthetic firmware. Pairing, profile negotiation, audio routing and HID input require the tablet and real peripherals.
