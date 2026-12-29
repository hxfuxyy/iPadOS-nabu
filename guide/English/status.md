# 📊 Project status

[⬅️ Home](../../README.md) · [📥 Installation](install.md)

iPadOS 18.6.2 (`22G100`) on the Xiaomi Pad 5. ✅ works · ⚠️ works in part · ❌ does not work.

> [!WARNING]
> The drivers were just brought over from 27.2 and 18.6.2 starts and shows its interface with them on a tablet. The rest has not been checked one by one: the marks below are the 27.2 results.

**70 features: 56 ✅ works · 6 ⚠️ partial · 8 ❌ not working**

| Category | ✅ | ⚠️ | ❌ |
|---|:-:|:-:|:-:|
| [Boot & Storage](#-boot--storage) | 8 | 0 | 1 |
| [CPU, Thermal & Power](#-cpu-thermal--power) | 7 | 2 | 1 |
| [Display & GPU](#-display--gpu) | 7 | 0 | 1 |
| [Touch & Controls](#-touch--controls) | 6 | 0 | 1 |
| [Audio & Video](#-audio--video) | 4 | 1 | 1 |
| [Cameras](#-cameras) | 4 | 0 | 0 |
| [Networking](#-networking) | 8 | 3 | 0 |
| [Sensors](#-sensors) | 4 | 0 | 0 |
| [System & Apps](#-system--apps) | 8 | 0 | 3 |

### 💾 Boot & Storage
| Feature | | Notes |
|---|:-:|---|
| UEFI loader | ✅ | Project Silicium chainloader |
| Boot menu | ✅ | Starts HakiOS straight away; hold Vol+ at the UEFI logo for HakiOS, data reset, charging, fastboot, power off, Android |
| Offline charging screen | ✅ | Select CHARGING from the boot menu. Level, charger type, currents; light off after 5 s, any key wakes it |
| Next to Android (DSU) | ✅ | Installed and started by `get-hakios.sh` |
| Own partitions next to Android | ✅ | iPadOS data survives a restart, Android still starts; [Install methods](install.md) |
| Persistent HFS+ `/private/var` | ✅ | `userdata_gsi` or full `userdata`; repaired after an unclean reset, but repeated hard power-offs have corrupted it beyond repair; a blank DSU data volume is formatted on first boot with `hfs_wipe_damaged=1` |
| Clean shutdown back to Android | ✅ | |
| Non-destructive updates | ✅ | Keeps apps and files |
| APFS encryption / SEP | ❌ | No Apple SEP |

### ⚡ CPU, Thermal & Power
| Feature | | Notes |
|---|:-:|---|
| 8-core Snapdragon 860 | ✅ | Full SMP |
| `cpufreq` & UI core pinning | ✅ | Compositor on Prime/Gold |
| Thermal management | ✅ | TSENS, 83/76/92 °C limits |
| Battery telemetry (`PM8150B`) | ✅ | |
| USB-PD charging | ✅ | 9 V / 2.2 A from PD chargers |
| QC charging | ⚠️ | 9 V / 2 A, back to 5 V when the charger cannot hold it; confirmed with the 67 W Xiaomi charger (QC 3), not with every other |
| 33 W direct charging (`LN8000`) | ❌ | Needs a PPS charger and is untested |
| Screen-off sleep | ✅ | −43…−70 mA, 95 ms wake |
| Low Power Mode | ✅ | Lower CPU and GPU limits, yellow battery |
| Deep S3 suspend | ⚠️ | PSCI standby, DDR floor, paused sensors and Wi-Fi power save while dark; overnight drain not measured yet |

### 🖥️ Display & GPU
| Feature | | Notes |
|---|:-:|---|
| 1600×2560 @ 120 Hz scanout | ✅ | Direct DPU scanout |
| Brightness & auto-brightness | ✅ | `tcs3701` ALS |
| Adreno 640 Metal (`HakiosMetal`) | ✅ | UBWC, shader cache |
| Screenshots | ✅ | Saved to Photos |
| Screen recording | ✅ | Add it in Control Center. H.264 on the hardware encoder, saved to Photos |
| Auto-rotation | ✅ | All 4 orientations |
| Night Shift | ✅ | Hardware DSPP PCC |
| AirPlay / Sidecar | ❌ | Needs AWDL / Continuity |

### ✋ Touch & Controls
| Feature | | Notes |
|---|:-:|---|
| 10-point touch (`NT36523`) | ✅ | |
| Power & volume buttons | ✅ | |
| Smart Cover (Hall sensor) | ✅ | |
| On-screen keyboard | ✅ | Shows whenever no keyboard cover is attached |
| Pogo-pin keyboard cover | ✅ | `xiaomi_kb`; Caps Lock LED awaiting verification |
| External BT / USB keyboards & mice | ✅ | USB keyboards through hubs, consumer keys, re-plug recovery; mice untested |
| Smart Pen as an Apple Pencil | ⚠️ | Pens of the WGP protocol, pressure and tilt; tried with a Dell PN7522W |

### 🔊 Audio & Video
| Feature | | Notes |
|---|:-:|---|
| Quad speakers (`4× CS35L41`) | ✅ | Rotation-aware stereo |
| Microphones | ✅ | |
| Media playback & volume | ✅ | |
| Venus HW decode (H.264 / HEVC) | ✅ | Two hardware sessions, frames in decode order; YouTube plays |
| USB-C audio (UAC1/UAC2) | ⚠️ | USB dongles play; wired USB-C headsets are silent and sound also plays on the speakers |
| Dolby Atmos / Spatial Audio | ❌ | |

### 📷 Cameras
| Feature | | Notes |
|---|:-:|---|
| Rear 13 MP (`OV13B10`) | ✅ | Preview, tap-to-focus, photos |
| Front 8 MP (`OV8856`) | ✅ | |
| 1080p H.264 video | ✅ | Both cameras, recorded with sound |
| LED flash / flashlight | ✅ | Control Center toggle |

### 📶 Networking
| Feature | | Notes |
|---|:-:|---|
| Wi-Fi 2.4 GHz (`WCN3990`) | ✅ | |
| Wi-Fi 5 GHz | ✅ | VHT80 2×2, ~400 Mbps |
| 5 GHz DFS & CSA | ✅ | |
| Wi-Fi auto-join | ✅ | Known networks join by themselves after a restart |
| USB Ethernet (`usbnet`) | ✅ | |
| MTP file transfer | ✅ | Internal storage next to fastboot |
| Bluetooth | ✅ | Pairing, A2DP |
| USB host / OTG | ⚠️ | Hubs, keyboards and USB audio work; the PC sees the tablet again after OTG; flash drives do not show files yet |
| WPA3-SAE | ✅ | |
| WPA2/WPA3-Enterprise 802.1X | ⚠️ | Implemented, awaiting live test (no PMF-required WPA3-Enterprise, Suite-B, 802.11r) |
| Hotspot / AirDrop / AWDL | ⚠️ | Personal Hotspot works (about 30 Mbps on a phone); no AirDrop/AWDL |

### 🧭 Sensors
| Feature | | Notes |
|---|:-:|---|
| Accelerometer | ✅ | |
| Gyroscope | ✅ | |
| Magnetometer | ✅ | |
| Ambient light | ✅ | |

### 📱 System & Apps
| Feature | | Notes |
|---|:-:|---|
| SpringBoard, Dock, Control Center, widgets | ✅ | |
| Multitasking | ✅ | Split View, Slide Over |
| Stock apps | ✅ | |
| Passcode | ✅ | Asked at the lock screen and in Settings; it does not encrypt the data |
| Unlock with Front Camera | ✅ | Settings → Passcode; an ordinary camera, so a good photo may pass; needs a build with `--face-unlock` |
| iPad Storage page in Settings | ✅ | Sizes of apps and their data |
| Sileo + ElleKit | ✅ | |
| TrollStore | ✅ | Permanent IPA sideloading |
| Apple Account / iCloud / App Store / iMessage / FaceTime | ❌ | Needs SEP / FairPlay |
| Push notifications (APNs) | ❌ | Needs SEP / FairPlay |
| Siri / Dictation / Screen Time | ❌ | |
