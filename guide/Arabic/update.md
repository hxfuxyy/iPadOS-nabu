# 🔄 التحديث

[⬅️ الرئيسية](README.md)

> [!TIP]
> **تفضل عدم الكتابة يدوياً؟** ضع الجهاز اللوحي في وضع fastboot (للأقسام الخاصة) أو في Android (لـ DSU) وشغّل السكربت:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
> ```

الأوامر مخصصة لـ `bash`، كتلة تلو الأخرى في نفس الطرفية (terminal). ابدأها أولاً:

```sh
bash
```

## 1. بناء الإصدار الجديد

قم بعمل نسخة احتياطية لملفات iPadOS المهمة أولاً. في `~/hakios`، اجلب التغييرات وكرر الخطوات 4 و 5 و 7 و 8 و 9 من [**`🛠️ البناء`**](building.md):

```sh
cd ~/hakios
git pull
```

## 2. الأقسام الخاصة به

تبقى تطبيقاتك وبياناتك كما هي. اضغط مطولاً على **Power + Volume Down** حتى يظهر fastboot، ووصّل الجهاز اللوحي وشغّل:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
SIZE=$(stat -c %s out/system27-ipad.apfs)
[ ! -f $B/flashed-slot ] || { fastboot set_active $(cat $B/slot); fastboot reboot bootloader; sleep 5; }
fastboot boot $REC
adb wait-for-recovery
```

انتظر حتى تظهر قائمة الريكفري على الجهاز اللوحي، ثم حرّر قسم البيانات:

```sh
adb shell "while umount /sdcard 2>/dev/null; do :; done"
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

إذا قال أحد الأوامر إن شيئاً ما غير مثبّت (not mounted) أو غير موجود، فأكمل.

تحقق من الأسماء. أكمل فقط إذا رأيت `hakios_system`، وتذكر رقمه:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

> [!WARNING]
> إذا قمت بتثبيت iPadOS بدلاً من Android، فسيكون `hakios_system` هو `sda31`، لذا اكتب `sda31` بدلاً من `sda32` أدناه.

يتم نقل الصورة على أجزاء بحجم 1 GB:

```sh
split -b 1G -d out/system27-ipad.apfs out/part-
i=0
for part in out/part-*; do
  adb push $part /tmp/part
  adb shell "dd if=/tmp/part of=/dev/block/sda32 bs=1M seek=$((i*1024)) conv=notrunc,fsync"
  i=$((i+1))
done
adb shell rm /tmp/part
rm out/part-*
```

قارن. يجب أن يبدأ السطران بنفس الرقم الطويل:

```sh
adb shell "head -c $SIZE /dev/block/sda32 | sha256sum"
sha256sum out/system27-ipad.apfs
```

شغّل iPadOS:

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

إذا كنت قد كتبت صورة الإقلاع في خانة (slot)، فشغّل هذا بدلاً من الكتلة الأخيرة:

```sh
adb reboot bootloader
OTHER=$(cat $B/flashed-slot)
fastboot flash boot_$OTHER out/hakios.img
fastboot set_active $OTHER
fastboot reboot
```

## 3. بجانب Android (DSU)

تبقى تطبيقاتك وبياناتك كما هي إذا لم تكن الصورة الجديدة أكبر من القديمة. مع تشغيل الجهاز اللوحي على نظام Android:

```sh
bash scripts/install-dsu.sh --update out/system27-ipad.apfs
```

> [!WARNING]
> لا تكرر عملية التثبيت بالكامل: فذلك يمسح بيانات iPadOS.

بعد ذلك أنشئ صورة الإقلاع مرة أخرى كما في الخطوة 5 من [التثبيت](install-next-to-android.md) وشغّل `out/hakios.img` وليس `hakios-wipe.img`.
