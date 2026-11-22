# Bluetooth on Nabu

Bluetooth is off by default. Pass `bluetooth=1` to enable the Cherokee/WCN3990 UART path or `bt=-1` to inspect the wiring and command database without enabling the controller. `bluetooth=0` disables the driver. The legacy `bt=1`, `bt=2` and `bt_fw=0` modes still apply to the other Qualcomm board fixtures.

## Wiring and firmware

The board table uses GENI SE13 (`0xc8c000`) in QUP wrapper 2 (`0xcc0000`), with GPIOs 43–46 for CTS, RTS, TX and RX and active-high BT_EN on GPIO172. SM8150 GCC wrapper 2 S3 uses CBCR `0x1e4d4`, CMD_RCGR `0x1e4d8` and vote bit 7 in `0x52014`. The driver uses 115200 baud, supports a compatible inherited DFS level 0 and tests for an idle UART before programming it.

The Nabu device tree names `bt_wcn3990` and the vendor image sets `vendor.bluetooth.soc=cherokee`. The driver votes for `ldoa7` at 1800 mV, `ldoc2` at 1304 mV and `ldoc11` at 3312 mV, then releases BT_EN. It sends the Cherokee UART power-off pulse at 2400 baud and the power-on pulse at 115200 baud with CTS bypassed. It restores CTS/RTS and sends EDL_PATCH_GETVER after the boot delay.

Nabu's private `crbtfw*.tlv` and `crnv*.bin` files stage from `firmware/nabu/fw/` to `/fw/` in the resident APFS image. The controller's version selects the firmware pair. The rampatch product and ROM fields must match the reply. The driver updates the wire NVM copy to keep 115200 baud and disable sleep, and uses the loader's Bluetooth address when the address tag is present. A successful HCI Reset precedes transport publication. A failure lowers BT_EN and releases the GPIO configuration and enable votes.

## Darwin H4 transport

The kernel publishes the `bluetooth` IORegistry service with H4BC encoding and exposes `com.apple.uart.sk.bluetooth`, a Skywalk pipe and the `btwake`, `btreset` and `btpoweroff` compatibility nodes. The nodes acknowledge Bluetooth daemon requests while the kernel owns power sequencing. This reuses the Redwood-derived transport and its HCI compatibility responses from local Git history (`aed987e8`). `bt_quirks=BITS` selects those responses. The default is `0x1f`. The system image's own bluetoothd uses the service's transport encoding. This port supplies the controller firmware in the kernel, with BlueTool compatibility still to be verified on iPadOS.

Look for these markers in order.

```text
bt-uart: Cherokee UART power pulses (2400 then 115200 baud)
bt-uart: product id 0xa, patch version ..., ROM version ..., SoC id ...
bt-uart: /fw/crbtfwNN.tlv taken
bt-uart: /fw/crnvNN.bin taken
bt-uart: identification complete; the firmware taken
bt: service "bluetooth" registered (..., transport H4BC)
bt: com.apple.uart.sk.bluetooth connected by bluetoothd
bt: the channel opened by pid ... (0)
bt: scan result from controller queued for bluetoothd
```

The markers through the control connection establish controller bring-up and daemon attachment. The channel marker and a visible nearby peripheral in Settings establish the end-to-end scan. The driver logs the first scan result it queues.

The workbench exercises Nabu's opt-in gate, modeled GPIO and regulator sequence, EDL traffic and rollback with synthetic firmware. The remaining tablet checks are physical power and UART behavior, attachment by iPadOS and discovery in Settings.
