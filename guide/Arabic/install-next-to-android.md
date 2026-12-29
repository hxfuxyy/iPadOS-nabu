# بجانب Android

[⬅️ اختر طريقة أخرى](install.md)

> [!TIP]
> **تفضل عدم الكتابة يدوياً؟** يقوم هذا السكربت بتنفيذ كل الخطوات أدناه نيابةً عنك ويسألك عما يحتاجه:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
> ```

## ما تحتاجه

- الجهاز اللوحي: bootloader مفتوح، root عبر Magisk أو KernelSU، تفعيل USB debugging
- كمبيوتر Linux مع `adb` و `fastboot` وحوالي 50 GB مساحة فارغة، أو [Windows 10/11](windows.md)، أو [macOS](macos.md)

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
SIZE=$(stat -c %s out/system27-ipad.apfs)
```

تحقق من الجهاز اللوحي:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

يجب أن تكون الإجابة الأولى `nabu`، ويجب أن تبدأ الثانية بـ `uid=0(root)`. إذا طلب Magisk الإذن، فاسمح بصلاحية root. في KernelSU، اسمح بها لـ **Shell** داخل التطبيق.

## 3. نسخ iPadOS إلى الجهاز اللوحي

```sh
adb push out/system27-ipad.apfs /data/local/tmp/hakios.img
```

## 4. تثبيته

هنا يحصل iPadOS على 24 GB للبيانات. غيّر `24` إذا كنت تريد حجماً آخر، لكن اترك على الأقل 5 GB فارغة لنظام Android.

> [!WARNING]
> يؤدي هذا إلى مسح نظام iPadOS المثبت مسبقاً بهذه الطريقة.

```sh
adb shell "su -c 'gsi_tool wipe'"
adb shell "su -c 'cat /data/local/tmp/hakios.img | gsi_tool install --no-reboot --gsi-size $SIZE --userdata-size $((24*1024*1024*1024))'"
```

نظّف وتحقق. يجب أن تكون نتيجة الأمر الأخير `installed`:

```sh
adb shell "su -c 'rm /data/local/tmp/hakios.img'"
adb shell "su -c 'gsi_tool disable'"
adb shell "su -c 'gsi_tool status'"
```

## 5. إنشاء صور الإقلاع (boot images)

إنها تناسب هذا التثبيت فقط، لذا قم بإنشائها مرة أخرى إذا أعدت التثبيت:

```sh
adb exec-out "su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata'" > .hakios/lp_metadata
ID=$(python3 tools/dsudata-lp-id.py .hakios/lp_metadata | grep -m1 dsudata_id)
PACK="python3 darwin/tools/mk-hakios-img.py --identity $(cat build/nabu-identity) --kernel .hakios/xnu/BUILD/obj/mach.development.bcm2837 --root .hakios/ios/root26-dsu.apfs --boot-arg dsudata=1 --boot-arg $ID --boot-arg venus=2"
$PACK -o out/hakios.img
$PACK --boot-arg hfs_wipe_damaged=1 -o out/hakios-wipe.img
```

## 6. تشغيل iPadOS

يستخدم التشغيل الأول ملف `hakios-wipe.img`، والذي يقوم بتجهيز وحدة بيانات فارغة:

```sh
adb reboot bootloader
fastboot boot out/hakios-wipe.img
```

> [!IMPORTANT]
> يستغرق التشغيل الأول من 2 إلى 3 دقائق. قد تبقى الشاشة سوداء أو متجمدة لحوالي دقيقة: لا توقف تشغيل الجهاز اللوحي. [ماذا تفعل إذا لم يتجاوز ذلك](troubleshooting.md#the-wallpaper-stays-black-and-everything-is-very-slow).

> [!NOTE]
> استخدم `hakios-wipe.img` مرة واحدة فقط: فهو يمسح بيانات iPadOS عندما تكون تالفة.

## تشغيل iPadOS في المرة القادمة

إعادة التشغيل العادية تفتح Android. لتشغيل iPadOS، أوقف تشغيل الجهاز اللوحي، واضغط مطولاً على **Power + Volume Down** حتى يظهر fastboot، ثم شغّل:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> أوقف تشغيل iPadOS دائماً باستخدام شريط الإيقاف الخاص به. قطع الطاقة المتكرر قد يتلف بياناتك.

## التالي

- [**`🔄 التحديث`**](update.md)
- [**`🗑️ إلغاء التثبيت`**](uninstall.md)
- [**`🔧 استكشاف الأخطاء وإصلاحها`**](troubleshooting.md)
