# 🛠️ Building iPadOS for the Xiaomi Pad 5

[⬅️ Installation](install.md)

> [!TIP]
> **Prefer not to type?** This script builds everything and can also install it:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

On Windows, start with [**`🪟 Windows 10 and 11`**](windows.md). On macOS, start with [**`🍎 macOS`**](macos.md).

You need Linux on an x86_64 PC, about 50 GB of free space and 8 GB of memory or more. It takes from 25 minutes to an hour or more.

The commands are for `bash`, one block after another in the same terminal. Start it first:

```sh
bash
```

## 1. Install the programs

Run the line for your system:

**Arch, CachyOS**

```sh
sudo pacman -S --needed base-devel clang llvm lld python python-pip meson ninja 7zip android-tools openssl git curl unzip zip zstd nasm acpica dtc cmake cpio libplist
```

**Debian, Ubuntu**

```sh
sudo apt update
curl -fsSL https://apt.llvm.org/llvm.sh | sudo bash -s -- 23
sudo apt install build-essential clang-23 llvm-23 lld-23 python3 python3-venv python3-pip meson ninja-build p7zip-full adb fastboot libssl-dev git curl unzip zip zstd nasm acpica-tools device-tree-compiler cmake flex bison gawk autoconf automake texinfo libuuid1 uuid-dev zlib1g-dev cpio
```

**Fedora**

```sh
sudo dnf install gcc gcc-c++ make clang llvm lld python3 python3-pip meson ninja-build 7zip android-tools openssl-devel git curl unzip zip zstd nasm acpica-tools dtc cmake flex bison gawk autoconf automake texinfo libuuid-devel zlib-devel cpio
```

## 2. Download HakiOS

```sh
git clone -b 18.6.2 https://github.com/hxfuxyy/iPadOS-nabu.git ~/hakios
cd ~/hakios
mkdir -p .hakios/bin .hakios/ios out
```

## 3. Download the tools

First `ipsw`, which unpacks iPadOS:

```sh
curl -fL https://github.com/blacktop/ipsw/releases/download/v3.1.752/ipsw_3.1.752_linux_x86_64.tar.gz -o .hakios/ipsw.tar.gz
tar -xzf .hakios/ipsw.tar.gz -C .hakios/bin ipsw
```

Then Theos with the iPhone SDK:

```sh
git clone --recursive https://github.com/theos/theos.git .hakios/theos
curl -fL https://github.com/L1ghtmann/llvm-project/releases/download/test-210562a/iOSToolchain-x86_64.tar.xz -o .hakios/cctools.tar.xz
mkdir -p .hakios/theos/toolchain .hakios/theos/sdks
tar -xJf .hakios/cctools.tar.xz -C .hakios/theos/toolchain
curl -fL https://github.com/theos/sdks/archive/refs/heads/master.tar.gz -o .hakios/sdks.tar.gz
tar -xzf .hakios/sdks.tar.gz -C .hakios/theos/sdks --strip-components=1 sdks-master/iPhoneOS16.5.sdk
```

## 4. Set up the terminal

Do this again in every new terminal:

```sh
cd ~/hakios
export THEOS=$PWD/.hakios/theos
export IOS=$PWD/.hakios/ios
export XNU_SRC=$PWD/.hakios/xnu
export TOUCH_FW=$PWD/firmware/nabu/novatek_nt36523_k82_fw01.bin
export XNU_CLANG_DIR=$(ls -d /usr/lib/llvm-23/bin 2>/dev/null || dirname "$(command -v clang)")
export PATH=$PWD/.hakios/bin:$XNU_CLANG_DIR:$PATH
export TOOLCHAIN=cctools HAKIOS_LOCAL_BUILD=1 JB=1
```

## 5. Download iPadOS

About 8 GB, straight from Apple. The file is checked after the download:

```sh
bash scripts/build-all.sh --fetch-ipsw
```

## 6. Add Sileo and TrollStore

```sh
bash components/tweaks/tools/mk-jb.sh
mkdir -p components/tweaks/jb/trollstore
curl -fL https://github.com/opa334/TrollStore/releases/latest/download/TrollStore.tar -o components/tweaks/jb/trollstore/TrollStore.tar
```

If you do not want them, skip this step and use `JB=0` instead of `JB=1` in step 4.

## 7. Build the kernel

```sh
bash scripts/build-all.sh --kernel
```

## 8. Build the system

The longest step. While iPadOS is being unpacked, nothing may appear on the screen for 10 minutes or more. That is normal.

```sh
bash scripts/build-all.sh --apfs
```

## 9. Build the boot image

```sh
bash scripts/build-all.sh --boot-img
```

Put the finished files together:

```sh
cp build/hakios.img build/system18-ipad.apfs out/
ls -lh out
```

Now go back to [**`📥 Installation`**](install.md).

Tests and the inner workings of the build are described in the [technical documentation](../../Documentation/building.md).
