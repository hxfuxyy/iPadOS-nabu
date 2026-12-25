# 🛠️ Збірка iPadOS для Xiaomi Pad 5

[⬅️ Встановлення](install.md)

> [!TIP]
> **Не хочете вводити все руками?** Цей скрипт сам усе збере і може одразу встановити:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

Якщо у вас Windows, почніть з [**`🪟 Windows 10 і 11`**](windows.md).

Потрібен ПК x86_64 з Linux, приблизно 50 ГБ вільного місця і від 8 ГБ оперативної пам'яті. Збірка триває від 25 хвилин до години й довше.

Команди призначені для `bash`. Виконуйте блоки по черзі в одному терміналі. Спершу запустіть його:

```sh
bash
```

## 1. Встановіть програми

Виконайте рядок для своєї системи:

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

## 2. Завантажте HakiOS

```sh
git clone -b 18.6.2 https://github.com/hxfuxyy/iPadOS-nabu.git ~/hakios
cd ~/hakios
mkdir -p .hakios/bin .hakios/ios out
```

## 3. Завантажте інструменти

Спершу `ipsw`, який розпаковує iPadOS:

```sh
curl -fL https://github.com/blacktop/ipsw/releases/download/v3.1.752/ipsw_3.1.752_linux_x86_64.tar.gz -o .hakios/ipsw.tar.gz
tar -xzf .hakios/ipsw.tar.gz -C .hakios/bin ipsw
```

Потім Theos з iPhone SDK:

```sh
git clone --recursive https://github.com/theos/theos.git .hakios/theos
curl -fL https://github.com/L1ghtmann/llvm-project/releases/download/test-210562a/iOSToolchain-x86_64.tar.xz -o .hakios/cctools.tar.xz
mkdir -p .hakios/theos/toolchain .hakios/theos/sdks
tar -xJf .hakios/cctools.tar.xz -C .hakios/theos/toolchain
curl -fL https://github.com/theos/sdks/archive/refs/heads/master.tar.gz -o .hakios/sdks.tar.gz
tar -xzf .hakios/sdks.tar.gz -C .hakios/theos/sdks --strip-components=1 sdks-master/iPhoneOS16.5.sdk
```

## 4. Налаштуйте термінал

Повторюйте це в кожному новому терміналі:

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

## 5. Завантажте iPadOS

Приблизно 8 ГБ, прямо з серверів Apple. Після завантаження файл перевіряється:

```sh
bash scripts/build-all.sh --fetch-ipsw
```

## 6. Додайте Sileo і TrollStore

```sh
bash components/tweaks/tools/mk-jb.sh
mkdir -p components/tweaks/jb/trollstore
curl -fL https://github.com/opa334/TrollStore/releases/latest/download/TrollStore.tar -o components/tweaks/jb/trollstore/TrollStore.tar
```

Якщо вони не потрібні, пропустіть цей крок, а в кроці 4 замість `JB=1` напишіть `JB=0`.

## 7. Зберіть ядро

```sh
bash scripts/build-all.sh --kernel
```

## 8. Зберіть систему

Найдовший крок. Доки розпаковується iPadOS, на екрані 10 хвилин і довше може нічого не з'являтися. Це нормально.

```sh
bash scripts/build-all.sh --apfs
```

## 9. Зберіть boot-образ

```sh
bash scripts/build-all.sh --boot-img
```

Складіть готові файли разом:

```sh
cp build/hakios.img build/system18-ipad.apfs out/
ls -lh out
```

Тепер поверніться до [**`📥 Встановлення`**](install.md).

Тести й внутрішню будову збірки описано в [технічній документації](../../Documentation/building.md) (англійською).
