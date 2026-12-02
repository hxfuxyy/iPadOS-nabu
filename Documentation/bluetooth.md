# Bluetooth on Nabu

Bluetooth is off by default. Pass `bluetooth=1` to enable the Cherokee/WCN3990 UART path or `bt=-1` to inspect the wiring and command database without enabling the controller. `bluetooth=0` disables the driver. The legacy `bt=1`, `bt=2` and `bt_fw=0` modes still apply to the other Qualcomm board fixtures.

## Wiring and firmware

The board table uses GENI SE13 (`0xc8c000`) in QUP wrapper 2 (`0xcc0000`), with GPIOs 43–46 for CTS, RTS, TX and RX and active-high BT_EN on GPIO172. SM8150 GCC wrapper 2 S3 uses CBCR `0x1e4d4`, CMD_RCGR `0x1e4d8` and vote bit 7 in `0x52014`. The driver starts at 115200 baud after the power pulses, supports a compatible inherited DFS level 0 and tests for an idle UART before programming it.

The Nabu device tree names `bt_wcn3990` and the vendor image sets `vendor.bluetooth.soc=cherokee`. The driver votes for `ldoa7` at 1800 mV, `ldoc2` at 1304 mV and `ldoc11` at 3312 mV, then releases BT_EN. It sends the Cherokee UART power-off pulse at 2400 baud and the power-on pulse at 115200 baud with CTS bypassed. It restores CTS/RTS and sends EDL_PATCH_GETVER after the boot delay.

Nabu's private `crbtfw*.tlv` and `crnv*.bin` files stage from `firmware/nabu/fw/` to `/fw/` in the resident APFS image. The controller's version selects the firmware pair. The rampatch product and ROM fields must match the reply. The driver updates the wire NVM copy to keep 115200 baud and disable sleep, and uses the loader's Bluetooth address when the address tag is present. A successful HCI Reset precedes transport publication. A failure lowers BT_EN and releases the GPIO configuration and enable votes.

## Darwin H4 transport

The kernel publishes the `bluetooth` IORegistry service with H4BC encoding and exposes `com.apple.uart.sk.bluetooth`, a Skywalk pipe and the `btwake`, `btreset` and `btpoweroff` compatibility nodes. The nodes acknowledge Bluetooth daemon requests while the kernel owns power sequencing. `bt_quirks=BITS` selects HCI compatibility responses. The default is `0x1f`. The system image's own bluetoothd uses the service's transport encoding. This port supplies the controller firmware in the kernel, with BlueTool compatibility on iPadOS.

## A2DP transport testing

With the programmable GCC clock, Nabu uses a 96 MHz source for 3000000 baud. For an inherited DFS clock, add bit `0x20` to `bt_quirks` to select the lowest firmware clock rate up to 96 MHz that divides exactly to 3000000 baud at the UART's sampling rate. If no level qualifies, the driver continues at 115200 baud. It sends Qualcomm command `0xfc48` at 115200 baud with RTS inactive, applies the new GENI clock and divider, and arms RX. On the DFS path it checks the active GCC level before releasing RTS. A successful HCI Read Local Version at the new rate is required for handoff. If the switch fails after the command, bring-up stops and powers down the controller.

Add bit `0x40` to wake a separate TX worker from the Skywalk and kernel-control queues while RX continues polling. Qualcomm IBS wake acknowledgements share the UART TX lock with H4 packets. Both bits default to off. With `bluetooth=1`, use `bt_quirks=0x5f` to test split I/O alone or `bt_quirks=0x7f` to test both changes while retaining the default HCI compatibility bits.

`owner-test12.log` recorded the programmable GCC clock, successful HCI traffic with `physical=3000000`, and a scan result delivered to bluetoothd. On the next boot, look for `selected DFS level` if DFS is enabled, `HCI Read Local Version verified 3000000 baud`, `physical=3000000`, `separate UART TX and RX workers active`, and `scan result from controller queued for bluetoothd`. Pair headphones and check for audio dropouts during playback while scanning. Look for outgoing H4 ACL packets (`Darwin->controller type=0x2`), incoming HCI Number Of Completed Packets events (`04 13`), and any TX timeouts or RX framing errors. The transport socket logs `tx_bytes_dropped` and `rx_packets_dropped` at disconnect.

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

The workbench exercises Nabu's opt-in gate, modeled GPIO and regulator sequence, EDL traffic and rollback with synthetic firmware. The remaining tablet checks are physical power and UART behavior, attachment by iPadOS and discovery in Settings.
