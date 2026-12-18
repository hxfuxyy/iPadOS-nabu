# 📖 IMPORTANT: Read First

[⬅️ Back to README](../../README.md) · [📊 Project Status](../../README.md#feature-matrix) · [📥 Installation](install.md)

Read this page before downloading or flashing anything. It takes two minutes and prevents the most common mistakes.

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) ONLY.** Xiaomi Pad 5 Pro (`elish`), Xiaomi Pad 5 Pro 5G (`enuma`), and Xiaomi Pad 6 (`pipa`) are **not supported**.

---

## 1. Verify Your Device Is `nabu`

Make sure your tablet is the **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150)** before proceeding:

```sh
adb shell getprop ro.product.device
```

The output **must** be:

```text
nabu
```

If it prints `elish`, `enuma`, or anything else, **stop here**. Both HakiOS Installer APK and the TWRP flasher check the device codename automatically and refuse to run on non-`nabu` tablets.

---

## 2. Requirements

| Requirement | Details |
|---|---|
| **Device** | Xiaomi Pad 5 (**`nabu`**) |
| **Bootloader** | Unlocked bootloader |
| **Android / Recovery** | **Dual-Boot (APK):** Rooted Android 11+ (**Magisk**) with DSU support<br>**TWRP / OrangeFox:** Custom recovery installed for `nabu` (required for the 2-in-1 flasher or Standalone mode) |
| **Free Storage** | **Dual-Boot (DSU):** ~3.2 GiB for `system.img` + your chosen iPadOS data size (16 GiB default; at least 5 GiB remains free for Android)<br>**Standalone:** Uses the entire `super` + `userdata` partitions |
| **PC Tools *(optional)*** | [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb` & `fastboot`), `zstd`, and `sha256sum` for checksum verification, decompressing `system.img.zst`, or USB booting/logging |

> [!CAUTION]
> **Back up your data first.**
> - Unlocking the bootloader wipes your tablet.
> - Replacing an existing DSU erases its iPadOS data unless you use **Update system (keep data)**.
> - Flashing in **Standalone mode** erases Android and formats `userdata` as HFS+.

---

## 3. Which Version Should I Choose? (`18.6.2` vs `27.2`)

| | **[`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2)** *(recommended)* | **`27.2`** *(this / default branch)* |
|---|---|---|
| **iPadOS Build** | iPadOS 18.6.2 (`22G100`) | iPadOS 27.2 (`24B119`) |
| **UI & Visuals** | Classic iPadOS 18 UI (lighter GPU load) | Latest UI with Liquid Glass |
| **120 Hz Performance** | Lower compositor overhead, cooler sustained 120 Hz | Smooth 120 Hz Metal |
| **Apps & Tweaks** | Broadest iOS 18 TrollStore & ElleKit compatibility | Newer SDK ecosystem |
| **Release** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

Both branches share the same Xiaomi Pad 5 (`nabu`) XNU kernel drivers, Adreno 640 Metal stack, 120 Hz direct DPU scanout, and HakiOS Installer APK.

---

## 4. Dual-Boot (DSU) vs. Standalone (`super` + `userdata`)

HakiOS supports two storage layouts. Pick the one that fits how you want to use your tablet:

| | **Dual-Boot (DSU)** *(Recommended)* | **Standalone iPadOS** |
|---|---|---|
| **Keeps Android?** | **Yes** — Android stays intact | **No** — replaces Android |
| **Storage Layout** | Android DSU container (`system_gsi` + `userdata_gsi`) | Dedicated `super` (`system.img`) + full-size HFS+ `userdata` |
| **How to Install** | **HakiOS Installer APK** (no PC), **TWRP `Vol+`**, or PC `adb`/`fastboot` | **2-in-1 TWRP / OrangeFox ZIP (`Vol-`)** |
| **How to Switch Back** | Shut down from iPadOS UI (one-shot APK) or flash `hakios-restore-android-twrp.zip` (TWRP) | Reflash stock MIUI/HyperOS fastboot ROM or a custom Android ROM |
| **Best For** | Everyday dual-boot, safe testing, keeping Android apps | Dedicated iPadOS tablet with maximum internal storage |

---

## Next Step

Check what works on your hardware, then head straight to installation:

- [**`📊 Check Project Status & Hardware`**](../../README.md#feature-matrix)
- [**`📥 Proceed to Installation`**](install.md)
