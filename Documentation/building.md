# Build iPadOS for Nabu

Build on Linux with Python 3.11+, standard C build tools, clang 19 or newer, GNU awk, Theos with Linux cctools and the iPhoneOS 16.5 SDK. The image build also uses `ldid`, OpenSSL development headers, Meson, Ninja, 7-Zip 23 or newer and `ipsw`.

Work from the repository root. Prepare the [UEFI inputs](../arch/arm64/boot/uefi/README.md) under `firmware/nabu/uefi/` and put your [GPU and DSP firmware](../darwin/README.md) in `firmware/nabu/fw/`.

## Unified build

No Apple files are stored in this repository. `scripts/build-all.sh` downloads the official `iPad12,1` (24B119) IPSW from Apple's CDN and builds everything locally:

```bash
export TOUCH_FW=/path/to/novatek_nt36523_k82_fw01.bin
bash scripts/build-all.sh --all
```

`bash scripts/build-all.sh --help` lists the individual steps (`--fetch-ipsw`, `--kernel`, `--apfs`, `--boot-img`, `--apk`, `--uefi`), `--with-jb` to include Procursus, Sileo and TrollStore, and the environment variables it reads. The outputs are `build/system27-ipad.apfs` and `build/hakios.img`. To download only the IPSW:

```bash
bash darwin/tools/fetch-ipsw.sh ../ios27
```

## Step-by-step build

### Kernel

Set `TOUCH_FW` to the tablet's own `novatek_nt36523_k82_fw01.bin`. Generate the header before compiling XNU.

```bash
export XNU_SRC="$PWD/../xnu-nabu"
export TOOLCHAIN=cctools
export TOUCH_FW=/path/to/novatek_nt36523_k82_fw01.bin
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
