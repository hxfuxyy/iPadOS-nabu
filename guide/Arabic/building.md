# 🛠️ بناء iPadOS لجهاز Xiaomi Pad 5

[⬅️ التثبيت](install.md)

> [!TIP]
> **تفضل عدم الكتابة يدوياً؟** يقوم هذا السكربت ببناء كل شيء ويمكنه أيضاً تثبيته:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
> ```

على Windows، ابدأ بـ [**`🪟 Windows 10 و 11`**](windows.md). على macOS، ابدأ بـ [**`🍎 macOS`**](macos.md).

تحتاج إلى نظام Linux على كمبيوتر x86_64، وحوالي 50 GB من المساحة الفارغة و 8 GB من الذاكرة العشوائية أو أكثر. تستغرق العملية من 25 دقيقة إلى ساعة أو أكثر.

الأوامر مخصصة لـ `bash`، كتلة تلو الأخرى في نفس الطرفية (terminal). ابدأها أولاً:

```sh
bash
```

## 1. تثبيت البرامج

شغّل السطر المخصص لنظامك:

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

## 2. تنزيل HakiOS

```sh
git clone -b 27.2 https://github.com/hxfuxyy/iPadOS-nabu.git ~/hakios
cd ~/hakios
mkdir -p .hakios/bin .hakios/ios out
```

## 3. تنزيل الأدوات

أولاً `ipsw`، التي تقوم بفك ضغط iPadOS:

```sh
curl -fL https://github.com/blacktop/ipsw/releases/download/v3.1.752/ipsw_3.1.752_linux_x86_64.tar.gz -o .hakios/ipsw.tar.gz
tar -xzf .hakios/ipsw.tar.gz -C .hakios/bin ipsw
```

ثم Theos مع iPhone SDK:

```sh
git clone --recursive https://github.com/theos/theos.git .hakios/theos
curl -fL https://github.com/L1ghtmann/llvm-project/releases/download/test-210562a/iOSToolchain-x86_64.tar.xz -o .hakios/cctools.tar.xz
mkdir -p .hakios/theos/toolchain .hakios/theos/sdks
tar -xJf .hakios/cctools.tar.xz -C .hakios/theos/toolchain
curl -fL https://github.com/theos/sdks/archive/refs/heads/master.tar.gz -o .hakios/sdks.tar.gz
tar -xzf .hakios/sdks.tar.gz -C .hakios/theos/sdks --strip-components=1 sdks-master/iPhoneOS16.5.sdk
```

## 4. إعداد الطرفية (terminal)

نفّذ هذا مرة أخرى في كل طرفية جديدة:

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

## 5. تنزيل iPadOS

حوالي 10 GB، مباشرة من Apple. يتم التحقق من الملف بعد التنزيل:

```sh
bash scripts/build-all.sh --fetch-ipsw
```

## 6. إضافة Sileo و TrollStore

```sh
bash components/tweaks/tools/mk-jb.sh
mkdir -p components/tweaks/jb/trollstore
curl -fL https://github.com/opa334/TrollStore/releases/latest/download/TrollStore.tar -o components/tweaks/jb/trollstore/TrollStore.tar
```

إذا كنت لا تريدهما، تخطَّ هذه الخطوة واستخدم `JB=0` بدلاً من `JB=1` في الخطوة 4.

## 7. بناء النواة (kernel)

```sh
bash scripts/build-all.sh --kernel
```

## 8. بناء النظام

أطول خطوة. أثناء فك ضغط iPadOS، قد لا يظهر أي شيء على الشاشة لمدة 10 دقائق أو أكثر. هذا طبيعي.

```sh
bash scripts/build-all.sh --apfs
```

## 9. بناء صورة الإقلاع (boot image)

```sh
bash scripts/build-all.sh --boot-img
```

اجمع الملفات النهائية معاً:

```sh
cp build/hakios.img build/system27-ipad.apfs out/
ls -lh out
```

الآن عُد إلى [**`📥 التثبيت`**](install.md).

الاختبارات والتفاصيل الداخلية لعملية البناء موضحة في [التوثيق التقني](../../Documentation/building.md).
