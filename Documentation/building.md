# Build iPadOS for Nabu

The [building guide](../guide/English/building.md) covers the whole build command by command, and `get-hakios.sh` runs it for you. This page is for people who change the code.

## Rebuilding one part

Set up the terminal as in [step 4 of the guide](../guide/English/building.md#4-set-up-the-terminal), then rebuild only what you changed:

| Changed | Command | Result |
| --- | --- | --- |
| `kernel/`, `drivers/`, `arch/arm64/kernel/`, `fs/` | `bash scripts/build-all.sh --kernel --boot-img` | `build/hakios.img` |
| `arch/arm64/boot/` | `bash scripts/build-all.sh --boot-img` | `build/hakios.img` |
| `darwin/`, `userland/`, `components/` | `bash scripts/build-all.sh --apfs --boot-img` | `build/system27-ipad.apfs`, `build/hakios.img` |
| `tools/android/hakios-installer/` | `bash scripts/build-all.sh --apk` | `hakios-installer.apk` in the installer's `out/` |

`bash scripts/build-all.sh --help` lists every step and the environment variables it reads. A kernel or loader change needs only a new boot image: start it with `fastboot boot build/hakios.img`, the installed system stays as it is.

## Step-by-step build

### Kernel

Generate the touch firmware header before compiling XNU.

```bash
export XNU_SRC="$PWD/../xnu-nabu"
export TOOLCHAIN=cctools
export TOUCH_FW=$PWD/firmware/nabu/novatek_nt36523_k82_fw01.bin
kernel/assemble.sh "$XNU_SRC"
python3 tools/mk-nt36523-fw.py "$TOUCH_FW" "$XNU_SRC/bsd/dev/board/nt36523_fw.h"
kernel/build.sh
```

Run `kernel/assemble.sh` once. Re-run `kernel/build.sh` for later builds.

### iPadOS system image and boot image

```bash
export IOS="$PWD/../ios27-nabu"
export BOARD=nabu
darwin/tools/unpack.sh --fetch "$IOS"

cc -O2 -o arch/arm64/tools/pacstrip arch/arm64/tools/pacstrip.c -lcrypto
arch/arm64/tools/pacstrip cache "$IOS/dyld-strip" "$IOS"/dyld/dyld_shared_cache_arm64e{,.[0-9]*}
python3 darwin/tools/fips26.py "$IOS/dyld-strip" \
  E05C14D4745AA088DBEEEC3C37C0934872C3FC2B009D9856816B3F624CAB637C \
  55F9D1DDDC388A35EEED07734F6BD0310D23E34119D9815DB0CC8F61A08ABABA

BUILD=24B119 PRODUCT=iPad12,1 bash darwin/userland/inj26.sh
bash darwin/userland/metal.sh
bash darwin/userland/root26-darwin.sh
LAUNCHDAEMONS="$IOS/jobs26" WORK="$IOS/image-tree-ipad" \
  python3 darwin/tools/mkimage26.py --prune --metal "$PWD/build/system27-ipad.apfs"

IDENTITY="$IOS/DeviceTree.bin" arch/arm64/boot/build.sh
mkdir -p build
if [ ! -s build/nabu-identity ]; then openssl rand -hex 8 > build/nabu-identity; fi
python3 darwin/tools/mk-hakios-img.py \
  --identity "$(cat build/nabu-identity)" \
  --kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837" \
  --root "$IOS/root26-dsu.apfs" -o build/hakios.img
```

Reuse the same identity seed for that tablet on subsequent builds. Install the generated `build/system27-ipad.apfs` as DSU via `bash scripts/install-dsu.sh`, then boot `build/hakios.img` with `bash scripts/boot.sh` (see [Booting HakiOS on Nabu](booting-nabu.md)). The `WALLPAPER` variable selects the [first-boot wallpaper](ipados27-wallpaper.md).
