# 🗑️ إلغاء التثبيت

[⬅️ الرئيسية](README.md)

## العودة إلى Android مؤقتاً

أوقف تشغيل iPadOS باستخدام شريط الإيقاف الخاص به وأعد تشغيل الجهاز اللوحي: سيبدأ Android. إذا توقف iPadOS عن الاستجابة، اضغط مطولاً على **Power** لمدة 10 ثوانٍ تقريباً. إذا كنت قد استبدلت Android، فلن تعيده إلا عملية الاستعادة أدناه.

## مثبت بجانب Android (DSU)

> [!WARNING]
> يؤدي هذا إلى حذف جميع بيانات iPadOS.

في Android:

```sh
adb shell "su -c 'gsi_tool wipe'"
```

## مثبت على أقسام خاصة به أو بدلاً من Android

> [!CAUTION]
> يؤدي هذا إلى حذف جميع بيانات iPadOS وجميع البيانات في Android.

الأوامر مخصصة لـ `bash`، كتلة تلو الأخرى في نفس الطرفية (terminal). ابدأها أولاً:

```sh
bash
```

تحتاج إلى النسخة الاحتياطية من عملية التثبيت. اضغط مطولاً على **Power + Volume Down** حتى يظهر fastboot، ووصّل الجهاز اللوحي وشغّل:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

ثم يقوم السكربت بالباقي:

```sh
bash scripts/hakios-restore.sh --serial $SERIAL --backup $B --recovery $REC
```

<details>
<summary><b>يدوياً، أمر تلو الآخر</b></summary>

```sh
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

أعد كتابة جدول الأقسام الأصلي:

```sh
SECTORS=$(( $(adb shell blockdev --getsize64 /dev/block/sda) / 4096 ))
dd if=$B/backup.gpt of=/tmp/gpt-end bs=4096 skip=3 count=3
dd if=$B/primary.gpt of=/tmp/gpt-start bs=4096 count=4
adb push /tmp/gpt-end /tmp/gpt-start /tmp/
adb shell "dd if=/tmp/gpt-end of=/dev/block/sda bs=4096 seek=$((SECTORS-3)) conv=notrunc,fsync"
adb shell "dd if=/tmp/gpt-start of=/dev/block/sda bs=4096 seek=0 conv=notrunc,fsync"
```

تحقق. يجب أن يظهر `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt --exact && echo OK
```

> [!WARNING]
> إذا لم يظهر `OK`، لا تُعد تشغيل الجهاز اللوحي. اسأل في [Telegram](https://t.me/ipadosnabu).

شغّل الريكفري مرة أخرى، وحرّر قسم البيانات وهيّئه لـ Android:

```sh
adb reboot bootloader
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

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
rm -f $B/prepared-*
```

إذا كنت قد كتبت صورة إقلاع iPadOS في خانة (slot)، فأعد الصورة الأصلية:

```sh
adb reboot bootloader
OTHER=$(cat $B/flashed-slot)
fastboot flash boot_$OTHER $B/boot_$OTHER.bin
fastboot set_active $(cat $B/slot)
rm $B/flashed-slot
fastboot reboot
```

وإلا، فأعد تشغيل الجهاز اللوحي فقط:

```sh
adb reboot
```

سيبدأ Android بإعداد التشغيل الأول.

</details>

## هل ثبّته مسبقاً من ملف TWRP ZIP؟

راجع [تفليش TWRP / OrangeFox](../../Documentation/twrp-flashing.md#restoring-android-cleanly).
