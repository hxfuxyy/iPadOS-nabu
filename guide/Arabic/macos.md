# 🍎 macOS

[⬅️ التثبيت](install.md)

تعمل عملية البناء على نظام Linux (`x86_64`)، لذا على macOS يقوم `get-hakios.sh` ببناء الصور داخل حاوية Docker أو Podman من نوع `linux/amd64` (في وحدة Linux حساسة لحالة الأحرف) ثم يثبتها على الجهاز اللوحي مباشرة من macOS باستخدام `adb` و `fastboot`. لا حاجة لتمرير USB (USB passthrough).

## ما تحتاجه

- جهاز Mac (بمعالج Apple Silicon أو Intel) مع [Homebrew](https://brew.sh)
- حوالي 80 GB من مساحة القرص الفارغة و 16 GB من الذاكرة العشوائية (موصى به)
- [Docker Desktop](https://www.docker.com/products/docker-desktop/) (أو Podman)

## 1. تثبيت الأدوات

يأتي macOS بإصدارات BSD من `realpath` و `stat` و `sed` و `cmp` و bash 3.2. ثبّت أدوات GNU و bash و `flock` وأدوات Android platform tools باستخدام Homebrew:

```sh
brew install bash coreutils gnu-sed diffutils flock
brew install --cask android-platform-tools
```

## 2. إعداد Docker Desktop

افتح **Docker Desktop → Settings → Resources** وتأكد من وجود مساحة كافية للحاوية للبناء:

- **Virtual disk limit**: على الأقل **80 GB** (يقوم البناء الأول بتنزيل ملف IPSW بحجم ~10 GB وفك ضغطه داخل وحدة Linux)
- **Memory limit**: على الأقل **8 GB** (و 12 GB إن توفرت)
- على أجهزة Apple Silicon، أبقِ خيار **Use Rosetta for x86_64/amd64 emulation** مفعّلاً ضمن **Settings → General**

اضغط على **Apply & Restart**.

## 3. البناء والتثبيت

شغّل المثبت باستخدام bash الخاص بـ Homebrew (ومع `caffeinate -i` حتى لا يدخل جهاز Mac في وضع السكون أثناء البناء أو التفليش):

**Apple Silicon**

```sh
caffeinate -i bash -c 'curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | /opt/homebrew/bin/bash'
```

**Intel Mac**

```sh
caffeinate -i bash -c 'curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | /usr/local/bin/bash'
```

إذا كنت قد استنسخت المستودع مسبقاً، يمكنك تشغيله مباشرة (سيعيد تشغيل نفسه باستخدام bash الخاص بـ Homebrew):

```sh
caffeinate -i bash get-hakios.sh
```

يستغرق البناء الأول من 30 إلى 60 دقيقة. يتم نسخ الصور النهائية إلى `~/hakios/out` والتحقق منها مقابل `SHA256SUMS.txt`، وبعد ذلك يرشدك السكربت خلال التثبيت على الجهاز اللوحي مباشرة من macOS.

> [!CAUTION]
> وصّل الجهاز اللوحي مباشرة بمنفذ على جهاز Mac (وليس عبر موزع USB) وأبقه متصلاً حتى ينتهي التثبيت.

## التحديث أو التثبيت لاحقاً

للتثبيت أو التحديث باستخدام الصور المبنية مسبقاً في `out/`:

```sh
bash ~/hakios/get-hakios.sh --install-only
```

لاستعادة الأقسام الأصلية أو إزالة تثبيت DSU، يعمل `scripts/hakios-restore.sh` مباشرة على macOS أيضاً.

## تنظيف وحدة البناء

بعد التثبيت، يمكن إزالة وحدة Docker التي تحتوي على ملفات البناء المؤقتة (~50 GB) دون التأثير على `~/hakios/out` أو نسخك الاحتياطية للأقسام:

```sh
docker volume rm hakios-build-work
```
