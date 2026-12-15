#!/usr/bin/env bash
set -euo pipefail

# ==========================================
# Настройки сборки (можно переопределить через env)
# ==========================================
export BOARD="${BOARD:-nabu}"
export TOOLCHAIN="${TOOLCHAIN:-cctools}"
export WALLPAPER="${WALLPAPER:-os}"          # os, yellow, green, orange, red, purple, blue, black, default
export JB="${JB:-1}"                         # 1 = включить Procursus, Sileo, ElleKit, TrollStore; 0 = нет
export IDENTITY_SEED="${IDENTITY_SEED:-}"    # Опционально: 16 hex-символов для boot.img
export INPUTS_TAG="${INPUTS_TAG:-build-inputs}"
export INPUTS_ARCHIVE="${INPUTS_ARCHIVE:-}"  # Путь к локальному nabu-system-inputs.tar.gz (если уже скачан)

# Рабочие директории
REPO_ROOT="$(pwd)"
WORK_BASE="${WORK_BASE:-$REPO_ROOT/build-work}"
export NABU_INPUTS="$WORK_BASE/inputs"
export NABU_OUTPUT="${NABU_OUTPUT:-$REPO_ROOT/build-out}"
export IOS="$WORK_BASE/work/ios"
export XNU_SRC="$WORK_BASE/work/xnu"
export THEOS="$WORK_BASE/theos"
export XNU_CLANG_DIR="/usr/local/bin"

export GIT_AUTHOR_NAME="${GIT_AUTHOR_NAME:-hxfuxyy}"
export GIT_AUTHOR_EMAIL="${GIT_AUTHOR_EMAIL:-190541853+hxfuxyy@users.noreply.github.com}"
export GIT_COMMITTER_NAME="${GIT_COMMITTER_NAME:-$GIT_AUTHOR_NAME}"
export GIT_COMMITTER_EMAIL="${GIT_COMMITTER_EMAIL:-$GIT_AUTHOR_EMAIL}"

mkdir -p "$WORK_BASE" "$NABU_INPUTS" "$WORK_BASE/work" "$NABU_OUTPUT" firmware/nabu

# ==========================================
# 1. Установка зависимостей и тулчейнов
# ==========================================
echo ">>> [1/8] Установка зависимостей и Darwin toolchains..."
sudo apt-get update -q
sudo apt-get install -y -q build-essential clang-19 lld-19 llvm-19 flex bison m4 gawk \
  autoconf automake texinfo libssl-dev zlib1g-dev uuid-dev meson ninja-build cmake unzip \
  python3 python3-venv python3-pip zstd curl git xz-utils device-tree-compiler gnupg

for tool in clang clang++ lld ld.lld ld64.lld lld-link llvm-ar llvm-as llvm-ranlib llvm-strip llvm-nm llvm-objdump; do
  if [ -x "/usr/bin/${tool}-19" ]; then
    sudo ln -sf "/usr/bin/${tool}-19" "/usr/local/bin/${tool}"
  fi
done

if ! command -v 7zz >/dev/null 2>&1; then
  echo "Установка 7-Zip..."
  curl -fsSL "https://github.com/ip7z/7zip/releases/download/26.06/7z2606-linux-x64.tar.xz" -o "$WORK_BASE/7z.tar.xz"
  mkdir -p "$WORK_BASE/7z"
  tar -xJf "$WORK_BASE/7z.tar.xz" -C "$WORK_BASE/7z"
  sudo install -m 755 "$WORK_BASE/7z/7zz" /usr/local/bin/7zz
  sudo ln -sf /usr/local/bin/7zz /usr/local/bin/7z
  rm -rf "$WORK_BASE/7z" "$WORK_BASE/7z.tar.xz"
fi

if ! command -v ipsw >/dev/null 2>&1; then
  echo "Установка ipsw..."
  curl -fsSL --retry 3 https://github.com/blacktop/ipsw/releases/download/v3.1.752/ipsw_3.1.752_linux_x86_64.tar.gz -o "$WORK_BASE/ipsw.tar.gz"
  printf '%s  %s\n' aba04831dec476a08354fb317946e8f002d8d05e50eecbfa3a29a146ff34b3de "$WORK_BASE/ipsw.tar.gz" | sha256sum -c --quiet
  tar -xzf "$WORK_BASE/ipsw.tar.gz" -C "$WORK_BASE" ipsw
  sudo install -m 755 "$WORK_BASE/ipsw" /usr/local/bin/ipsw
  rm -f "$WORK_BASE/ipsw" "$WORK_BASE/ipsw.tar.gz"
fi

if ! command -v ldid >/dev/null 2>&1; then
  echo "Установка ldid..."
  curl -fsSL --retry 3 https://github.com/ProcursusTeam/ldid/releases/download/v2.1.5-procursus8/ldid_linux_x86_64 -o "$WORK_BASE/ldid"
  printf '%s  %s\n' d7d8c8b06ec913b2778e3e2e0306b5383e83fafe994a3f8acf25f4a525e2a9e9 "$WORK_BASE/ldid" | sha256sum -c --quiet
  sudo install -m 755 "$WORK_BASE/ldid" /usr/local/bin/ldid
  rm -f "$WORK_BASE/ldid"
fi

if [ ! -x "$THEOS/toolchain/linux/iphone/bin/ld" ]; then
  echo "Установка Theos cctools и iPhoneOS16.5 SDK..."
  mkdir -p "$THEOS/toolchain" "$THEOS/sdks"
  curl -fsSL --retry 3 "https://github.com/L1ghtmann/llvm-project/releases/download/test-210562a/iOSToolchain-x86_64.tar.xz" -o "$WORK_BASE/toolchain.tar.xz"
  tar -xJf "$WORK_BASE/toolchain.tar.xz" -C "$THEOS/toolchain"
  test -x "$THEOS/toolchain/linux/iphone/bin/ld"
  rm -f "$WORK_BASE/toolchain.tar.xz"

  curl -fsSL "https://github.com/theos/sdks/archive/refs/heads/master.tar.gz" -o "$WORK_BASE/sdks.tar.gz"
  tar -xzf "$WORK_BASE/sdks.tar.gz" -C "$THEOS/sdks" --strip-components=1 "sdks-master/iPhoneOS16.5.sdk"
  rm -f "$WORK_BASE/sdks.tar.gz"
fi

# ==========================================
# 2. Подготовка board inputs (прошивки)
# ==========================================
echo ">>> [2/8] Подготовка nabu-system-inputs..."
if [ -n "$INPUTS_ARCHIVE" ]; then
  cp "$INPUTS_ARCHIVE" "$NABU_INPUTS/nabu-system-inputs.tar.gz"
else
  if ! command -v gh >/dev/null 2>&1; then
    echo "Ошибка: GitHub CLI (gh) не установлен. Установите gh и выполните 'gh auth login', либо передайте INPUTS_ARCHIVE=/путь/к/nabu-system-inputs.tar.gz"
    exit 1
  fi
  gh release download "$INPUTS_TAG" -p "nabu-system-inputs.tar.gz" -D "$NABU_INPUTS" --clobber
fi

tar -xzf "$NABU_INPUTS/nabu-system-inputs.tar.gz" -C "$NABU_INPUTS"
rm -f "$NABU_INPUTS/nabu-system-inputs.tar.gz"
test -s "$NABU_INPUTS/novatek_nt36523_k82_fw01.bin"
test -d "$NABU_INPUTS/fw"
rm -f "$NABU_INPUTS/fw/network"
ln -sfn "$NABU_INPUTS/fw" firmware/nabu/fw
[ -d "$NABU_INPUTS/sensors" ] && ln -sfn "$NABU_INPUTS/sensors" firmware/nabu/sensors
[ -d "$NABU_INPUTS/uefi" ] && ln -sfn "$NABU_INPUTS/uefi" firmware/nabu/uefi

# ==========================================
# 3. Сборка ядра XNU
# ==========================================
echo ">>> [3/8] Сборка XNU..."
if [ -d "$XNU_SRC" ]; then
  kernel/assemble.sh --update "$XNU_SRC"
else
  kernel/assemble.sh "$XNU_SRC"
fi
python3 tools/mk-nt36523-fw.py "$NABU_INPUTS/novatek_nt36523_k82_fw01.bin" "$XNU_SRC/bsd/dev/board/nt36523_fw.h"
if ! kernel/build.sh; then
  for log in exporthdrs.log build.log stage1/mig-build.log stage1/tcsh-build.log; do
    path="$XNU_SRC-deps/$log"
    if [ -f "$path" ]; then
      echo "=== $log (последние 100 строк) ==="
      tail -100 "$path"
    fi
  done
  exit 1
fi

# ==========================================
# 4. Установка Clang 23 для библиотек iPadOS
# ==========================================
echo ">>> [4/8] Установка Clang 23..."
if [ ! -x /usr/lib/llvm-23/bin/clang ]; then
  key="$WORK_BASE/llvm-archive.asc"
  curl -fsSL --retry 3 https://apt.llvm.org/llvm-snapshot.gpg.key -o "$key"
  fingerprint=$(gpg --batch --show-keys --with-colons "$key" | awk -F: '$1 == "fpr" {print $10; exit}')
  test "$fingerprint" = 6084F3CF814B57C1CF12EFD515CF4D18AF4F7421
  sudo install -m 644 "$key" /etc/apt/keyrings/hakios-llvm.asc
  echo 'deb [signed-by=/etc/apt/keyrings/hakios-llvm.asc] https://apt.llvm.org/noble/ llvm-toolchain-noble-23 main' |
    sudo tee /etc/apt/sources.list.d/hakios-llvm.list >/dev/null
  sudo apt-get update -q
  sudo apt-get install -y -q --no-install-recommends clang-23
  rm -f "$key"
fi
/usr/lib/llvm-23/bin/clang --version

# ==========================================
# 5. Скачивание и распаковка iPadOS IPSW
# ==========================================
echo ">>> [5/8] Скачивание и распаковка iPadOS IPSW..."
NABU_IPSW=$(bash darwin/tools/fetch-ipsw.sh "$(dirname "$IOS")" | tail -n 1)
export NABU_IPSW
darwin/tools/unpack.sh --consume "$NABU_IPSW" "$IOS"

# ==========================================
# 6. Подготовка dyld cache
# ==========================================
echo ">>> [6/8] Подготовка dyld cache..."
cc -O2 -o arch/arm64/tools/pacstrip arch/arm64/tools/pacstrip.c -lcrypto
mkdir -p "$IOS/dyld-strip"
arch/arm64/tools/pacstrip cache "$IOS/dyld-strip" "$IOS"/dyld/dyld_shared_cache_arm64e{,.[0-9]*}
python3 darwin/tools/fips26.py "$IOS/dyld-strip" \
  E05C14D4745AA088DBEEEC3C37C0934872C3FC2B009D9856816B3F624CAB637C \
  55F9D1DDDC388A35EEED07734F6BD0310D23E34119D9815DB0CC8F61A08ABABA

# ==========================================
# 7. Сборка APFS-образов
# ==========================================
echo ">>> [7/8] Сборка APFS-образов..."
(
  export XNU_CLANG_DIR=/usr/lib/llvm-23/bin

  if [ "$JB" = "1" ]; then
    bash components/tweaks/tools/mk-jb.sh
    archive=components/tweaks/jb/trollstore/TrollStore.tar
    mkdir -p "$(dirname "$archive")"
    curl -fsSL --retry 3 https://github.com/opa334/TrollStore/releases/download/2.1.1/TrollStore.tar -o "$archive"
    printf '%s  %s\n' 144dc741d1b74d582c861e6ed504ddced3745724e216e3de79ab7d37b27d0551 "$archive" | sha256sum -c --quiet
    bash components/tweaks/tools/build-trollinstall.sh
  fi

  BUILD=24B119 PRODUCT=iPad12,1 bash darwin/userland/inj26.sh

  python3 - "$IOS/obj" <<'PY'
import struct
import sys
from pathlib import Path

for name in ("libhakios-backlight.dylib", "libhakios-sb.dylib"):
    path = Path(sys.argv[1]) / name
    with path.open("rb") as stream:
        magic, cpu, subtype = struct.unpack("<III", stream.read(12))
    if (magic, cpu, subtype) != (0xFEEDFACF, 0x0100000C, 0x80000002):
        raise SystemExit(f"{path}: expected versioned arm64e ABI v0, got subtype {subtype:#010x}")
    print(f"{name}: verified versioned arm64e ABI v0")
PY

  bash darwin/userland/metal.sh
  bash darwin/userland/root26-darwin.sh
  LAUNCHDAEMONS="$IOS/jobs26" WORK="$IOS/image-tree-ipad" \
    python3 darwin/tools/mkimage26.py --prune --metal "$NABU_OUTPUT/system.img"
  test -s "$NABU_OUTPUT/system.img"

  if [ "$JB" = "1" ]; then
    for path in /Applications/Sileo.app/Info.plist /Applications/TrollStore.app/TrollStore /jb/usr/lib/libellekit.dylib; do
      python3 tools/apfs/apfs.py stat "$NABU_OUTPUT/system.img" "$path"
    done
  fi

  install -m 644 "$IOS/root26-dsu.apfs" "$NABU_OUTPUT/root26-dsu.apfs"
  for path in /fw/a640_gmu.bin /fw/camera-ov13b10.isp /fw/camera-ov8856.isp /fw/sensors; do
    python3 tools/apfs/apfs.py stat "$NABU_OUTPUT/root26-dsu.apfs" "$path"
  done
)

# ==========================================
# 8. Упаковка boot.img и сжатие system.img
# ==========================================
echo ">>> [8/8] Упаковка boot.img, TWRP ZIP и сжатие system.img..."
export LC_ALL=C

if [ -f firmware/nabu/uefi/SILICIUM_UEFI.fd ]; then
  IDENTITY="$IOS/DeviceTree.bin" arch/arm64/boot/build.sh
  bash arch/arm64/boot/refind/build.sh "$NABU_OUTPUT/hakios.efi"
  seed="$IDENTITY_SEED"
  if [ -z "$seed" ]; then
    seed=$(openssl rand -hex 8)
  fi
  python3 darwin/tools/mk-hakios-img.py \
    --identity "$seed" \
    --kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837" \
    --root "$IOS/root26-dsu.apfs" \
    --boot-arg venus=2 \
    --xnup "$NABU_OUTPUT/hakios.xnup" \
    -o "$NABU_OUTPUT/boot.img"

  ZSTD_ARM64_ARGS=()
  if sudo apt-get install -y -q --no-install-recommends gcc-aarch64-linux-gnu libc6-dev-arm64-cross 2>/dev/null; then
    if curl -fsSL --retry 3 "https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz" -o "$WORK_BASE/zstd.tar.gz"; then
      mkdir -p "$WORK_BASE/zstd-src"
      tar -xzf "$WORK_BASE/zstd.tar.gz" -C "$WORK_BASE/zstd-src" --strip-components=1
      if make -C "$WORK_BASE/zstd-src/programs" -j"$(nproc)" \
          CC=aarch64-linux-gnu-gcc CFLAGS="-O2" LDFLAGS="-static" \
          ZSTD_LEGACY_SUPPORT=0 HAVE_ZLIB=0 HAVE_LZMA=0 HAVE_LZ4=0 zstd; then
        aarch64-linux-gnu-strip "$WORK_BASE/zstd-src/programs/zstd" || true
        cp "$WORK_BASE/zstd-src/programs/zstd" "$WORK_BASE/zstd-arm64"
        ZSTD_ARM64_ARGS=(--zstd "$WORK_BASE/zstd-arm64")
      fi
      rm -rf "$WORK_BASE/zstd-src" "$WORK_BASE/zstd.tar.gz"
    fi
  fi

  if [ "${#ZSTD_ARM64_ARGS[@]}" -eq 0 ]; then
    echo "WARNING: Не удалось собрать статический aarch64 zstd; hakios-nabu-twrp.zip будет использовать встроенный zstd из recovery"
  fi

  bash tools/mk-twrp-zip.sh "${ZSTD_ARM64_ARGS[@]}" "$NABU_OUTPUT/boot.img" "$NABU_OUTPUT/hakios-nabu-twrp.zip"
  rm -f "$WORK_BASE/zstd-arm64"
  bash tools/mk-twrp-zip.sh --restore "$NABU_OUTPUT/hakios-restore-android-twrp.zip"
else
  echo "WARNING: firmware/nabu/uefi/SILICIUM_UEFI.fd не найден; пропуск сборки boot.img"
fi

zstd --ultra -22 --long=27 -T0 --rm "$NABU_OUTPUT/system.img" -o "$NABU_OUTPUT/system.img.zst"
zst_size=$(stat -c %s "$NABU_OUTPUT/system.img.zst")
printf 'system.img.zst size: %s bytes (%s GiB)\n' "$zst_size" "$(awk -v s="$zst_size" 'BEGIN { printf "%.2f", s / 1073741824 }')"

if [ "$zst_size" -ge 2147483648 ]; then
  echo "Размер system.img.zst >= 2 GiB; разбиваем на части по 1950 MiB..."
  split -b 1950M -d "$NABU_OUTPUT/system.img.zst" "$NABU_OUTPUT/system.img.zst.part"
  rm -f "$NABU_OUTPUT/system.img.zst"
fi

(
  cd "$NABU_OUTPUT"
  if [ -f system.img.zst ]; then
    sha256sum system.img.zst > SHA256SUMS.txt
  else
    sha256sum system.img.zst.part* > SHA256SUMS.txt
  fi
  for asset in boot.img hakios-nabu-twrp.zip hakios-restore-android-twrp.zip root26-dsu.apfs hakios.xnup hakios.efi; do
    [ -f "$asset" ] && sha256sum "$asset" >> SHA256SUMS.txt
  done
)

echo ">>> Сборка завершена! Готовые файлы находятся в $NABU_OUTPUT:"
ls -lh "$NABU_OUTPUT"
