# على أقسام خاصة به

[⬅️ اختر طريقة أخرى](install.md)

> [!CAUTION]
> يؤدي هذا إلى مسح جميع البيانات في Android مرة واحدة. بعد ذلك سيبدأ Android بإعداد التشغيل الأول، بدون Magisk.

> [!TIP]
> **تفضل عدم الكتابة يدوياً؟** يقوم هذا السكربت بتنفيذ كل الخطوات أدناه نيابةً عنك ويسألك عما يحتاجه:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
> ```

## ما تحتاجه

- الجهاز اللوحي: bootloader مفتوح، root عبر Magisk أو KernelSU، تفعيل USB debugging
- كمبيوتر Linux مع `adb` و `fastboot` وحوالي 50 GB مساحة فارغة، أو [Windows 10/11](windows.md)، أو [macOS](macos.md)
- صورة الريكفري [`V4-MODDED-TWRP-WINDOWS.img`](https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/tag/mod-win) داخل `~/Downloads`

## 1. بناء الملفات

اتبع [**`🛠️ البناء`**](building.md). في النهاية سيكون لديك ملفان في `~/hakios/out`:

- `system27-ipad.apfs`: نظام iPadOS نفسه
- `hakios.img`: ما يقوم بتشغيله

## 2. تجهيز الطرفية (terminal)

الأوامر مخصصة لـ `bash`، كتلة تلو الأخرى في نفس الطرفية. ابدأها أولاً:

```sh
bash
```

شغّل الجهاز اللوحي على نظام Android، ووصّله وشغّل:

```sh
cd ~/hakios
SERIAL=$(adb get-serialno)
B=.hakios/partition-backups/$SERIAL
SIZE=$(stat -c %s out/system27-ipad.apfs)
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

تحقق من الجهاز اللوحي:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

يجب أن تكون الإجابة الأولى `nabu`، ويجب أن تبدأ الثانية بـ `uid=0(root)`. إذا طلب Magisk الإذن، فاسمح بصلاحية root. في KernelSU، اسمح بها لـ **Shell** داخل التطبيق.

## 3. عمل نسخة احتياطية للأقسام

لا تتخطَّ هذه الخطوة. إنها الطريقة الوحيدة للعودة إلى التخطيط الأصلي للأقسام.

```sh
mkdir -p $B
SECTORS=$(( $(adb shell "su -c 'blockdev --getsize64 /dev/block/sda'") / 4096 ))
adb exec-out "su -c 'dd if=/dev/block/sda bs=4096 count=6 2>/dev/null'" > $B/primary.gpt
adb exec-out "su -c 'dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null'" > $B/backup.gpt
for p in devinfo frp misc metadata boot_a boot_b; do
  adb exec-out "su -c 'cat /dev/block/by-name/$p'" > $B/$p.bin
done
adb shell getprop ro.boot.slot_suffix | tr -d '_\r' > $B/slot
(cd $B && sha256sum primary.gpt backup.gpt *.bin slot > SHA256SUMS)
```

تحقق من النسخة الاحتياطية:

```sh
python3 tools/nabu-gpt.py check $B/primary.gpt --backup $B/backup.gpt
```

يجب أن تكون الإجابة `stock` متبوعة برقم. إذا لم يحدث ذلك، فتوقف هنا: الأقسام على جهازك اللوحي ليست هي الأقسام التي أُعدّ هذا الدليل من أجلها.

> [!IMPORTANT]
> **انسخ المجلد `~/hakios/.hakios/partition-backups` إلى مكان آمن.**

## 4. تشغيل الريكفري

يعمل من الذاكرة ولا يتم تفليشه:

```sh
adb reboot bootloader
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

## 5. تغيير الأقسام

هنا يحصل iPadOS على 24 GB للبيانات ويحتفظ Android بالباقي. غيّر `24` إلى ما تريد:

```sh
PLAN=$(python3 tools/nabu-gpt.py plan $B/primary.gpt --backup $B/backup.gpt --mode dual --system-bytes $SIZE --data-gib 24)
```

الأمر يقوم بإنشاء خطة فقط ويطبعها. انظر إلى الأحجام:

```text
   31  userdata              2654272   23163135    78.24
   32  hakios_system        23163136   24379135     4.64
   33  hakios_data          24379136   30670591    24.00
```

إذا كانت صحيحة، طبّق الخطة. **من هنا فصاعداً، تكون البيانات الموجودة في Android قد مُسحت:**

```sh
adb shell "$PLAN"
```

تحقق من أن الأقسام الـ 30 الأخرى لم تتغير. يجب أن يظهر `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt && echo OK
```

> [!WARNING]
> إذا لم يظهر `OK`، لا تُعد تشغيل الجهاز اللوحي. اسأل في [Telegram](https://t.me/ipadosnabu).

## 6. تشغيل الريكفري مرة أخرى

لا يرى الجهاز اللوحي الأقسام الجديدة إلا بعد إعادة التشغيل:

```sh
adb reboot bootloader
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

تحقق من الأسماء قبل كتابة أي شيء:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

يجب أن يكون `sda31` هو `userdata`، و `sda32` هو `hakios_system`، و `sda33` هو `hakios_data`.

## 7. كتابة iPadOS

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

## 8. تجهيز البيانات

أفرغ بداية قسم بيانات iPadOS:

```sh
adb shell "dd if=/dev/zero of=/dev/block/sda33 bs=4096 count=4096 conv=fsync"
```

هيّئ قسم بيانات Android:

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
```

## 9. تشغيل iPadOS

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

> [!IMPORTANT]
> يستغرق التشغيل الأول من 2 إلى 3 دقائق. قد تبقى الشاشة سوداء أو متجمدة لحوالي دقيقة: لا توقف تشغيل الجهاز اللوحي. [ماذا تفعل إذا لم يتجاوز ذلك](troubleshooting.md#the-wallpaper-stays-black-and-everything-is-very-slow).

حتى يتمكن السكربت لاحقاً من تحديث هذا التثبيت، أضف علامة:

```sh
touch $B/prepared-dual
```

## تشغيل iPadOS في المرة القادمة

إعادة التشغيل العادية تفتح Android. لتشغيل iPadOS، أوقف تشغيل الجهاز اللوحي، واضغط مطولاً على **Power + Volume Down** حتى يظهر fastboot، ثم شغّل:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> أوقف تشغيل iPadOS دائماً باستخدام شريط الإيقاف الخاص به. قطع الطاقة المتكرر قد يتلف بياناتك.

## التشغيل بدون كمبيوتر

إذا كنت تريد أن يبدأ iPadOS تلقائياً عند تشغيل الجهاز اللوحي، اضغط مطولاً على **Power + Volume Down** حتى يظهر fastboot واكتب صورة الإقلاع في الخانة (slot) الفارغة:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
OTHER=$([ "$(cat $B/slot)" = a ] && echo b || echo a)
fastboot flash boot_$OTHER out/hakios.img
echo $OTHER > $B/flashed-slot
fastboot set_active $OTHER
fastboot reboot
```

لفتح Android، اضغط مطولاً على **Volume Up** عند التشغيل واختر **ANDROID** من القائمة.

## التالي

- [**`🔄 التحديث`**](update.md)
- [**`🗑️ إلغاء التثبيت`**](uninstall.md)
- [**`🔧 استكشاف الأخطاء وإصلاحها`**](troubleshooting.md)
