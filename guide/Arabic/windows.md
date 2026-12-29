# 🪟 ؜Windows 10 و 11

[⬅️ التثبيت](install.md)

تعمل عملية البناء على نظام Linux فقط، لذا لا يمكن تشغيلها على Windows مباشرة. ومع ذلك، يمكن لنظام Windows تشغيل Linux داخله: يُعرف هذا بـ WSL، وهو من تطوير Microsoft. تقوم بإعداده مرة واحدة ثم تتبع نفس الأدلة كالجميع.

> [!IMPORTANT]
> 🧪 لم يتم تجربة هذه الصفحة على كمبيوتر Windows حقيقي بعد. إذا لم تعمل أي خطوة، أخبرنا في [Telegram](https://t.me/ipadosnabu).

## ما تحتاجه

- نظام Windows 11 64-bit، أو Windows 10 إصدار 2004 أو أحدث. للتحقق، اضغط **Win + R** واكتب `winver`
- حوالي 60 GB مساحة فارغة على القرص `C:`
- 16 GB من الذاكرة العشوائية: يحصل Linux على نصفها
- تفعيل المحاكاة الافتراضية (Virtualization) في الـ BIOS (**Intel VT-x** أو **AMD SVM**). يعرضها Task Manager ضمن **Performance → CPU**

## 1. تثبيت Linux

انقر بزر الماوس الأيمن على **Start**، وافتح **Terminal (Admin)** أو **PowerShell (Admin)** وشغّل:

```powershell
wsl --install -d Ubuntu-24.04
```

أعد تشغيل الكمبيوتر. ثم افتح **Ubuntu** من قائمة Start وأنشئ اسم مستخدم وكلمة مرور. لا تظهر كلمة المرور أثناء كتابتها.

## 2. تثبيت برنامج USB

يقوم بتمرير الجهاز اللوحي من Windows إلى Linux. في PowerShell كمسؤول (administrator):

```powershell
wsl --update
winget install --interactive --exact dorssel.usbipd-win
```

إذا لم يتم العثور على `winget`، قم بتنزيل ملف `.msi` من [صفحة usbipd-win](https://github.com/dorssel/usbipd-win/releases/latest) بدلاً من ذلك. بعد ذلك، أغلق PowerShell.

## 3. إعداد Ubuntu

شغّل هذه الأوامر في نافذة **Ubuntu**. الكتلة الأولى تبقي برامج Windows خارج عملية البناء، والثانية تسمح لـ Ubuntu باستخدام الجهاز اللوحي:

```sh
printf '\n[interop]\nappendWindowsPath=false\n' | sudo tee -a /etc/wsl.conf
```

```sh
printf 'SUBSYSTEM=="usb", ATTR{idVendor}=="%s", MODE="0666"\n' 18d1 2717 | sudo tee /etc/udev/rules.d/51-android.rules
```

الآن أعد تشغيل Ubuntu. في PowerShell:

```powershell
wsl --shutdown
```

افتح **Ubuntu** مرة أخرى.

## 4. بناء iPadOS

في نافذة Ubuntu، اتبع [**`🛠️ البناء`**](building.md) واستخدم الأوامر المخصصة لـ **Debian, Ubuntu**. ثم عُد إلى هنا.

> [!WARNING]
> أبقِ كل شيء داخل مجلد المنزل (home folder) في Ubuntu كما يوضح الدليل. لا تنقله إلى `/mnt/c`: البناء بطيء هناك وقد يفشل.

## 5. توصيل الجهاز اللوحي

شغّل الجهاز اللوحي على نظام Android مع تفعيل USB debugging، ووصّله وأبقِ نافذة **Ubuntu** مفتوحة. في PowerShell كمسؤول (administrator):

```powershell
usbipd list
```

ابحث عن الجهاز اللوحي في القائمة وتذكر قيمة `BUSID` الخاصة به، على سبيل المثال `2-3`. ضع القيمة الخاصة بك في السطر الأول:

```powershell
$BUSID = "2-3"
usbipd bind --busid $BUSID
usbipd policy add --effect Allow --operation AutoBind --busid $BUSID
usbipd attach --wsl --busid $BUSID --auto-attach
```

يستمر الأمر الأخير في العمل. **أبقِ هذه النافذة مفتوحة** حتى ينتهي التثبيت: يعيد الجهاز اللوحي التشغيل عدة مرات، وفي كل مرة يجب تمريره إلى Ubuntu مجدداً.

تحقق في نافذة Ubuntu:

```sh
adb devices
```

اسمح بتصحيح الأخطاء (debugging) على شاشة الجهاز اللوحي. يجب أن يظهر بعدها في القائمة باسم `device`.

> [!CAUTION]
> أبقِ الجهاز اللوحي في نفس منفذ USB، ولا تغلق أياً من النافذتين أو تدع الكمبيوتر يدخل وضع السكون أثناء التثبيت.

## 6. تثبيت iPadOS

اختر طريقة من [**`📥 التثبيت`**](install.md) وشغّل أوامرها في نافذة Ubuntu. لقد بنيت الملفات مسبقاً، لذا تخطَّ تلك الخطوة.

الطريقتان 2 و 3 تحتاجان إلى صورة recovery. قم بتنزيلها مباشرة داخل Ubuntu:

```sh
mkdir -p ~/Downloads
curl -fL https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/download/mod-win/V4-MODDED-TWRP-WINDOWS.img -o ~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

## إذا لم يرَ Ubuntu الجهاز اللوحي

- انظر إلى نافذة PowerShell من الخطوة 5. إذا توقف الأمر، فشغّل سطره الأخير مرة أخرى
- شغّل `usbipd list` في PowerShell. إذا تغيرت قيمة `BUSID`، كرر الخطوة 5 بالقيمة الجديدة
- إذا رأيت `no permissions`، كرر الخطوة 3 وأعد توصيل الجهاز اللوحي
- جرّب كابلاً آخر أو منفذ USB متصلاً مباشرة بالكمبيوتر بدون موزع (hub)

## عند الانتهاء

اضغط **Ctrl + C** في نافذة PowerShell وأعد الجهاز اللوحي إلى Windows:

```powershell
usbipd detach --busid $BUSID
```

لتشغيل iPadOS من الكمبيوتر مرة أخرى، كرر الخطوة 5.
