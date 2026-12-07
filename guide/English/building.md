# 🛠️ Building from Source

[⬅️ Back to README](../../README.md) · [📚 Technical Documentation](../../Documentation/README.md)

HakiOS distributes no Apple software or proprietary device firmware. Everything can be built locally on Linux from this repository.

---

## Prerequisites

- **OS:** Linux (`x86_64` or `arm64`)
- **Toolchain:** Python 3.11+, standard C build tools, `clang` 19+, GNU `awk`, Theos with Linux `cctools` and the iPhoneOS 16.5 SDK, `ldid`, OpenSSL dev headers, Meson, Ninja, 7-Zip 23+, and `ipsw`.
- **Device Firmware (extracted from your own `nabu`):**
  - Touch firmware: `novatek_nt36523_k82_fw01.bin` (passed via `TOUCH_FW`)
  - UEFI inputs under `firmware/nabu/uefi/` (see [UEFI Inputs](../../arch/arm64/boot/uefi/README.md))
  - GPU & DSP firmware under `firmware/nabu/fw/` (see [Darwin README](../../darwin/README.md))
- **IPSW:** Automatically downloaded from Apple's CDN (`iPad12,1`, build `22G100` on branch `18.6.2`).

---

## 1. Full Local Build (`scripts/build-all.sh`)

Run from the repository root:

```sh
export TOUCH_FW=/path/to/novatek_nt36523_k82_fw01.bin
bash scripts/build-all.sh --all
```

Use `bash scripts/build-all.sh --help` to list individual build stages (`--fetch-ipsw`, `--kernel`, `--apfs`, `--boot-img`, `--apk`, `--uefi`), `--with-jb` (Procursus + Sileo + TrollStore), and supported environment variables.

---

## 2. Building the 2-in-1 TWRP / OrangeFox ZIP (`tools/mk-twrp-zip.sh`)

Pack any locally built HakiOS boot image into a brick-safe 2-in-1 TWRP / OrangeFox flashable ZIP (or build the 1-tap Android restore ZIP) on Linux or macOS:

```sh
# Pack a 2-in-1 flashable HakiOS TWRP ZIP
bash tools/mk-twrp-zip.sh build/boot.img build/hakios-nabu-twrp.zip

# Generate the 1-tap Android boot restore ZIP (for Dual-Boot)
bash tools/mk-twrp-zip.sh --restore build/hakios-restore-android-twrp.zip
```

See [Flashing via TWRP / OrangeFox](../../Documentation/twrp-flashing.md) for how the generated `update-binary` works.

---

## 3. Running Host Tests (No Tablet Required)

Verify the repository, kernel/loader unit tests, and Adreno 640 Metal driver tests on your host machine:

```sh
make check
make -C components/metal/plugin test
```

---

## Further Reading

- [Detailed Build Guide](../../Documentation/building.md) — step-by-step manual kernel, userland, APFS, and boot image build commands
- [Build Workflows](../../Documentation/build-workflows.md) — GitHub Actions CI/CD and release asset pipeline
- [Host Tests](../../workbench/README.md) — workbench test suite overview
- [Writing a Driver](../../Documentation/writing-a-driver.md) & [Drivers Reference](../../Documentation/drivers.md)
