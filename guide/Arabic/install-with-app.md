# باستخدام التطبيق على الجهاز اللوحي

[⬅️ اختر طريقة أخرى](install.md)

يتم تثبيت iPadOS بجانب Android، كما في [الطريقة الأولى](install-next-to-android.md). يقوم الكمبيوتر ببنائه مرة واحدة. بعد ذلك يقوم HakiOS Installer على الجهاز اللوحي بتثبيته وتشغيله بدون كمبيوتر وتحديثه.

> [!NOTE]
> 🧪 هذه الطريقة جديدة: تم تشغيل التطبيق على جهاز لوحي، لكن التثبيت بواسطته لم يُجرّب بعد. إذا حدث خطأ ما، افتح **Log** في التطبيق، وانسخه وأرسله في [Telegram](https://t.me/ipadosnabu).

## ما تحتاجه

- الجهاز اللوحي: bootloader مفتوح، root عبر Magisk أو KernelSU
- مساحة فارغة على الجهاز اللوحي: حوالي 4 GB للحزمة، و 4 GB للنظام، و 9 GB محفوظة لـ Android، وما تخصصه لـ iPadOS
- كمبيوتر Linux بحوالي 50 GB مساحة فارغة، أو [Windows 10/11](windows.md)، لبناء الحزمة

## 1. إنشاء الحزمة

مع توصيل الجهاز اللوحي وتفعيل USB debugging، يقوم هذا ببناء iPadOS ووضع الحزمة والتطبيق على الجهاز اللوحي:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash -s -- --method app --apk
```

بدون الجهاز اللوحي، أنشئ الحزمة فقط وانسخ `hakios.zip` و `hakios-installer.apk` من `~/hakios/out` إلى الجهاز اللوحي بنفسك:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash -s -- --package --apk
```

التطبيق هو `~/hakios/out/hakios-installer.apk`. يتطلب بناؤه (`--apk`) وجود Android SDK build-tools 36.0.0 في `~/Android/Sdk` أو `ANDROID_HOME`.

> [!IMPORTANT]
> لا تشارك ملف `hakios.zip`: فهو يحتوي على برنامج Apple. على كل شخص أن ينشئ ملفه الخاص.

## 2. التثبيت

1. افتح **HakiOS Installer** واسمح بصلاحية root.
2. اضغط على **Choose package** واختر `hakios.zip`.
3. اسحب الخط الموجود على رسم الجهاز اللوحي: أعلاه مساحة iPadOS، وأسفله مساحة Android.
4. اضغط على **Install** وأبقِ التطبيق مفتوحاً حتى ينتهي.

يمكنك حذف `hakios.zip` بعد ذلك.

## 3. تشغيل iPadOS

اضغط على **Start iPadOS**. سيعاد تشغيل الجهاز اللوحي للدخول إلى iPadOS.

> [!IMPORTANT]
> يستغرق التشغيل الأول من 2 إلى 3 دقائق. قد تبقى الشاشة سوداء أو متجمدة لحوالي دقيقة: لا توقف تشغيل الجهاز اللوحي. [ماذا تفعل إذا لم يتجاوز ذلك](troubleshooting.md#the-wallpaper-stays-black-and-everything-is-very-slow).

بعد إعادة التشغيل التالية، سيعود الجهاز اللوحي إلى Android. لتشغيل iPadOS مرة أخرى، افتح التطبيق واضغط على الزر.

> [!NOTE]
> يكتب التطبيق صورة إقلاع iPadOS في خانة الإقلاع (boot slot) التي لا يستخدمها Android في الوقت الحالي. لا يتم المساس بخانة Android الخاصة. أنهِ أي تحديث لـ Android ينتظر إعادة التشغيل قبل تشغيل iPadOS.

## التحديث

أنشئ حزمة جديدة، وانسخها إلى الجهاز اللوحي، واضغط في التطبيق على **Update the system**. تبقى التطبيقات والملفات في iPadOS كما هي.

## الإزالة

في التطبيق اضغط على **Remove iPadOS**. يستعيد Android المساحة.

## هل ثبّته من الكمبيوتر مسبقاً؟

يعمل التطبيق أيضاً مع نظام iPadOS مثبت بالطريقة الأولى. في المرة الأولى التي تضغط فيها على **Start iPadOS**، سيطلب ملف `hakios.img` من مجلد `out` على الكمبيوتر.
