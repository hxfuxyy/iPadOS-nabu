# Запуск iPadOS 27.2 на Xiaomi Pad 5

<img align="right" src="../../Documentation/assets/nabu-home-screen.png" width="440" alt="HakiOS iPadOS 27.2 на Xiaomi Pad 5">

**HakiOS** · `nabu` · Snapdragon 860 (SM8150) · Adreno 640 · 120 Гц

[![Release 27.2](https://img.shields.io/badge/Release-iPadOS%2027.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest)
[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram Community](https://img.shields.io/badge/Telegram-Спільнота-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](../../NOTICE.md)

**Мова:** [`English`](../../README.md) | **`Українська`** | [`Русский`](../Russian/README.md)

**Гілка:** **`27.2`** *(поточна / основна — iPadOS 27.2 `24B119`)* | [`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2) *(рекомендована — iPadOS 18.6.2 `22G100`)*

**HakiOS** — це експериментальний порт відкритого ядра Apple XNU, який запускає **iPadOS 27.2** (збірка `24B119` на базі IPSW для iPad 9 `iPad12,1`) нативно на **Xiaomi Pad 5 (`nabu`)** із плавними 120 Гц Metal, звуком із 4 динаміків, камерами, Wi-Fi та чистим Dual-Boot поруч із Android через DSU — або в режимі Standalone на всю пам’ять планшета.

<br clear="right">

> [!WARNING]
> **Тільки Xiaomi Pad 5 (`nabu`)!** Xiaomi Pad 5 Pro (`elish`) та будь-які інші пристрої **не підтримуються**. Перед початком обов’язково зробіть резервну копію важливих даних — розблокування завантажувача, перезапис DSU або встановлення в режимі Standalone стирає дані.

> [!IMPORTANT]
> **Не користуйтеся сторонніми чи застарілими відеогайдами.** Проєкт активно оновлюється, а старі інструкції можуть містити неактуальні команди або неправильні файли. Дотримуйтеся лише цього офіційного посібника та завантажуйте файли з [релізу `latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest).

---

## З чого почати

Ознайомтеся з вимогами та статусом заліза, після чого переходьте до встановлення:

<p>
  <a href="important.md"><img alt="Важливе та вимоги" src="https://img.shields.io/badge/1.%20Важливе%20та%20вимоги-D97706?style=for-the-badge"></a>
  <a href="status.md"><img alt="Статус заліза та софту" src="https://img.shields.io/badge/2.%20Статус%20заліза%20та%20софту-2563EB?style=for-the-badge"></a>
  <a href="install.md"><img alt="Встановлення" src="https://img.shields.io/badge/3.%20Встановлення-16A34A?style=for-the-badge"></a>
  <a href="update.md"><img alt="Оновлення" src="https://img.shields.io/badge/4.%20Оновлення-0891B2?style=for-the-badge"></a>
  <a href="uninstall.md"><img alt="Видалення" src="https://img.shields.io/badge/5.%20Видалення%20та%20відкат-DC2626?style=for-the-badge"></a>
</p>

- **[Важливе та вимоги](important.md)** — сумісність (`nabu`), вимоги до Android/TWRP/пам’яті, порівняння `18.6.2` vs `27.2` та Dual-Boot DSU vs Standalone.
- **[Статус заліза та софту](status.md)** — що працює на 100%, що в розробці, а що не підтримується.
- **[Покрокове встановлення](install.md)** — усі 3 способи: HakiOS Installer APK (без ПК), 2-в-1 TWRP / OrangeFox ZIP (`Vol+` / `Vol-`) та через ПК (`adb` / `fastboot`).
- **[Оновлення iPadOS](update.md)** — як оновити систему без втрати програм, фото та налаштувань (для Dual-Boot і Standalone).
- **[Видалення та повернення на Android](uninstall.md)** — чистий відкат із Dual-Boot, відновлення в 1 дотик через TWRP і повернення зі Standalone.

---

## Гайди та довідка

<p>
  <a href="../../Documentation/twrp-flashing.md"><img alt="TWRP / OrangeFox (EN)" src="https://img.shields.io/badge/TWRP%20%2F%20OrangeFox%20Guide-4F46E5?style=for-the-badge"></a>
  <a href="troubleshooting.md"><img alt="Вирішення проблем і FAQ" src="https://img.shields.io/badge/Вирішення%20проблем%20і%20FAQ-7C3AED?style=for-the-badge"></a>
  <a href="building.md"><img alt="Збірка з вихідного коду" src="https://img.shields.io/badge/Збірка%20з%20вихідного%20коду-334155?style=for-the-badge"></a>
  <a href="../../Documentation/README.md"><img alt="Технічна документація" src="https://img.shields.io/badge/Технічна%20документація-0F172A?style=for-the-badge"></a>
</p>

- **[Прошивка через TWRP / OrangeFox (EN)](../../Documentation/twrp-flashing.md)** — детальна технічна довідка щодо 2-в-1 ZIP та механізмів захисту.
- **[Вирішення проблем та FAQ](troubleshooting.md)** — часті запитання, типові помилки та зняття логів через `scripts/logs.sh --log`.
- **[Збірка з вихідного коду](building.md)** — локальна збірка XNU, образу системи, TWRP ZIP (`tools/mk-twrp-zip.sh`) і запуск тестів.
- **[Технічна документація](../../Documentation/README.md)** — повний індекс документації щодо драйверів, Adreno 640, завантажувача та параметрів ядра.

---

## Огляд статусу функцій

Чесний огляд підтримки заліза та системи **HakiOS (iPadOS 27.2 `24B119`)** на **Xiaomi Pad 5 (`nabu`)** — **78 функцій у 9 категоріях** (**55 ✅ працює** · **13 ⚠️ частково / у розробці** · **10 ❌ не працює**). Повна сторінка з поясненнями та примітками: **[Статус заліза та софту](status.md)**.

> *Примітка: функції, апаратно відсутні в Xiaomi Pad 5 (Face ID / Touch ID, GPS, SIM, бездротова зарядка, USB-C DisplayPort, 4K / Slow-Mo / ProRAW), не включені до таблиці.*

| Категорія | ✅ | ⚠️ | ❌ | Короткий підсумок |
|---|---:|---:|---:|---|
| **1. Завантаження, пам’ять і розділи** | 9 | 2 | 2 | UEFI, меню завантаження, офлайн-зарядка, Dual-Boot DSU, Standalone, автономний бут, HFS+ з лагодженням після брудного перезавантаження, оновлення без втрати даних; збереження логів і запуск із rEFInd у розробці |
| **2. Процесор, живлення й охолодження** | 6 | 1 | 1 | Snapdragon 860, `cpufreq`, TSENS 75/68/86°C, PM8150B, зарядка 5 В / 3 А, сон 2 Гц / -64% / 95 мс; 33 Вт поки немає |
| **3. Дисплей і графіка** | 7 | 1 | 1 | 11" 1600×2560 @ 120 Гц, автояскравість ALS, апаратний Night Shift (DPU PCC), Adreno 640 Metal, UBWC, скріншоти, автоповорот; Liquid Glass плавніший, але ще без стабільних 120 Гц |
| **4. Сенсор, стилус і кнопки** | 5 | 1 | 1 | 10-точковий мультитач NT36523, кнопки, Smart Cover, екранна клавіатура та клавіатура Pogo-pin |
| **5. Аудіо та відео** | 4 | 3 | 1 | 4 динаміки CS35L41, 2 мікрофони, медіа, BT A2DP навушники; декодування Venus (відкат у ПЗ через регресію), кодування Venus (звук спотворюється й зникає) та USB-C аудіо (чекає живого тесту) частково |
| **6. Камери** | 4 | 0 | 0 | Основна 13 МП і фронтальна 8 МП, фото, відео 1080p H.264, LED-спалах / ліхтарик |
| **7. Мережа та зв’язок** | 7 | 3 | 1 | Wi-Fi 2,4/5 ГГц (~400 Мбіт/с) + DFS/CSA + WPA3-SAE, USB Ethernet, MTP, Bluetooth (парування та A2DP); автопідключення Wi-Fi частково (не перепідключається після перезавантаження), 802.1X Enterprise та USB OTG чекають живого тесту; без AirDrop / AWDL |
| **8. Датчики** | 5 | 0 | 0 | Акселерометр, гіроскоп, компас, датчик освітлення, датчик Холла |
| **9. Система iPadOS, додатки та сервіси** | 8 | 2 | 3 | SpringBoard, багатозадачність, Файли, Фото, Sileo + ElleKit, TrollStore, сторонні `.ipa`; Safari (гальмує, особливо YouTube) і iPhone-додатки на весь екран частково |

<details>
<summary><strong>Повна матриця статусу функцій (78 пунктів)</strong> — натисніть, щоб розгорнути</summary>

### 1. Завантаження, пам’ять і розділи

| Функція | Статус |
|---|:---:|
| Завантаження через UEFI | ✅ |
| Меню завантаження | ✅ |
| Екран офлайн-зарядки | ✅ |
| Dual-Boot DSU (APK без ПК / TWRP ZIP / `fastboot boot`) | ✅ |
| Standalone (`super` + `userdata` на всю пам’ять) | ✅ |
| Автономний бут без USB | ✅ |
| Постійний HFS+ `/private/var` (порожній том даних DSU форматується під час першого завантаження з `hfs_wipe_damaged=1`) | ✅ |
| Збереження логів завантаження (чекає перевірки на пристрої) | ⚠️ |
| Запуск із rEFInd (`hakios.efi` + `hakios.xnup` зібрано й перевірено на хості; чекає перевірки на пристрої) | ⚠️ |
| Чисте вимкнення в Android | ✅ |
| Оновлення без втрати даних | ✅ |
| Шифрування APFS / SEP | ❌ |
| Apple OTA | ❌ |

### 2. Процесор, живлення й охолодження

| Функція | Статус |
|---|:---:|
| 8-ядерний Snapdragon 860 (SM8150) | ✅ |
| Динамічний `cpufreq` + Prime/Gold UI | ✅ |
| Термоконтроль (TSENS моніторинг і тротлінг 75/68/86°C) | ✅ |
| Телеметрія батареї PM8150B | ✅ |
| Зарядка QC/DCP/CDP + JEITA (5 В до 3 А) | ✅ |
| Швидка зарядка 33 Вт | ❌ |
| Енергоощадний сон (2 Гц VSync, 300 МГц standby, -64% фонових пробуджень, 95 мс вихід) | ✅ |
| Глибокий сон S3 | ⚠️ |

### 3. Дисплей і графіка

| Функція | Статус |
|---|:---:|
| Дисплей 11" 1600×2560 @ 120 Гц | ✅ |
| Керування яскравістю | ✅ |
| Автояскравість (`SLPI tcs3701 ALS → hw.backlight.auto`, перевірено!) | ✅ |
| Adreno 640 Metal / UBWC / 352 MiB пул / кеш шейдерів | ✅ |
| Плавність Liquid Glass (помітно плавніше завдяки GPU DCVS, GMEM, UBWC, але ще без стабільних 120 Гц) | ⚠️ |
| Нативні скріншоти | ✅ |
| Автоповорот 0 / 90 / 180 / 270° | ✅ |
| Night Shift (апаратний DPU PCC, без True Tone) | ✅ |
| AirPlay / Sidecar | ❌ |

### 4. Сенсор, стилус і кнопки

| Функція | Статус |
|---|:---:|
| 10-точковий мультитач NT36523 | ✅ |
| Кнопки живлення й гучності | ✅ |
| Магнітна обкладинка Smart Cover / Hall | ✅ |
| Екранна клавіатура iPadOS | ✅ |
| Зовнішні BT / USB клавіатури та миші (парсинг HID-звітів, consumer keys, відновлення після перепідключення — чекає живого тесту) | ⚠️ |
| Xiaomi Smart Pen / Apple Pencil | ❌ |
| Клавіатура Pogo-pin (індикатор Caps Lock чекає перевірки) | ✅ |

### 5. Аудіо та відео

| Функція | Статус |
|---|:---:|
| 4 динаміки CS35L41 з поворотним стерео | ✅ |
| Верхній та основний мікрофони | ✅ |
| Відтворення медіа | ✅ |
| Апаратне декодування відео Venus 4xx H.264/HEVC (регресія: прошивка падає на першому кадрі у двосесійній збірці, відкат на програмне декодування; YouTube вантажиться повільно або не вантажиться) | ⚠️ |
| Апаратне кодування відео Venus 4xx (записане відео без артефактів; звук спотворюється ~3 с, потім тиша) | ⚠️ |
| Bluetooth A2DP аудіо (`BTAudioHALPlugin`, перевірено в навушниках!) | ✅ |
| USB-C аудіо (UAC1/UAC2 — ізохронний OUT через xHCI, гаряче перемикання, чекає живого тесту) | ⚠️ |
| Dolby Atmos / Spatial Audio | ❌ |

### 6. Камери

| Функція | Статус |
|---|:---:|
| Основна OV13B10 13 МП: 30 fps, фокус, фото | ✅ |
| Фронтальна OV8856 8 МП: 1×, фото | ✅ |
| Запис відео 1080p H.264 | ✅ |
| LED-спалах / ліхтарик (PM8150L flash LED v2 @ 0x5d3, ліміт 150 мА, перевірено!) | ✅ |

### 7. Мережа та зв’язок

| Функція | Статус |
|---|:---:|
| Wi-Fi 2,4 ГГц HT20 2×2 Open/WPA2 | ✅ |
| Wi-Fi 5 ГГц (WCN3990 VHT80 2×2 MIMO, 32-слотовий TX, ~400 Мбіт/с, Open/WPA2) | ✅ |
| Wi-Fi 5 ГГц DFS 52–64 та 100–144 + CSA | ✅ |
| Автопідключення до Wi-Fi (підключається, але не під’єднується автоматично після перезавантаження; значок у рядку стану сірий, хоча Wi-Fi працює) | ⚠️ |
| USB Ethernet (`usbnet`) | ✅ |
| Передавання файлів через MTP | ✅ |
| Bluetooth: пошук, парування, A2DP аудіо та співіснування з Wi-Fi | ✅ |
| USB Host / OTG (xHCI енумерація, HID, автомонтування накопичувачів у «Файлах» — чекає живого тесту) | ⚠️ |
| Wi-Fi WPA3-SAE | ✅ |
| WPA2/WPA3-Enterprise 802.1X (без WPA3-Enterprise з обов’язковим PMF, Suite-B, 802.11r — чекає живого тесту) | ⚠️ |
| Точка доступу / AirDrop / AWDL | ❌ |

### 8. Датчики

| Функція | Статус |
|---|:---:|
| Акселерометр | ✅ |
| Гіроскоп | ✅ |
| Магнітометр / Компас | ✅ |
| Датчик освітлення | ✅ |
| Датчик Холла (Smart Cover) | ✅ |

### 9. Система iPadOS, додатки та сервіси

| Функція | Статус |
|---|:---:|
| SpringBoard, Dock, Пункт керування, Spotlight | ✅ |
| Багатозадачність Split View / Slide Over | ✅ |
| Safari з WebGL/Metal і локальними завантаженнями у Файли (гальмує, особливо YouTube) | ⚠️ |
| Додаток «Файли» (локальне сховище, папки, файлпікер, Зберегти у Файли) | ✅ |
| Додаток «Фото» | ✅ |
| Стандартні додатки iPadOS | ✅ |
| Sileo + Procursus + ElleKit | ✅ |
| TrollStore + файлпікер IPA | ✅ |
| Сторонні `.ipa` додатки й ігри | ✅ |
| iPhone-додатки та старі iPad-додатки на весь екран (чекає перевірки) | ⚠️ |
| Apple Account / iCloud / App Store / iMessage / FaceTime / Локатор / Handoff | ❌ |
| Push-сповіщення APNs | ❌ |
| Siri / Диктування / Екранний час | ❌ |

Детальний опис кожного пункту дивіться на сторінці **[Статус заліза та софту](status.md)**.

</details>

---

## Яку версію обрати: `18.6.2` чи `27.2`?

| Параметр | **[`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2)** *(рекомендована)* | **`27.2`** *(поточна / основна гілка)* |
|---|---|---|
| **Збірка iPadOS** | iPadOS 18.6.2 (`22G100`) | iPadOS 27.2 (`24B119`) |
| **Інтерфейс і візуал** | Класичний інтерфейс iPadOS 18 (менше навантаження на GPU) | Найновіший інтерфейс із Liquid Glass |
| **Продуктивність 120 Гц** | Нижче навантаження композитора, прохолодніші стабільні 120 Гц | Плавні 120 Гц із прискоренням Metal |
| **Програми та твіки** | Найширша сумісність із iOS 18, TrollStore та ElleKit | Новіша екосистема SDK |
| **Реліз для завантаження** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

> [!TIP]
> Обидві гілки використовують однакові драйвери ядра XNU для Xiaomi Pad 5 (`nabu`), стек Adreno 640 Metal, пряме виведення 120 Гц та застосунок **HakiOS Installer**.

---

## Спільнота та ліцензія

- **Чат спільноти:** [Telegram — HakiOS Nabu](https://t.me/ipadosnabu)
- **Повідомити про помилку:** [GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues/new/choose)
- **Ліцензія та атрибуція:** [APSL-2.0](../../LICENSES/other/APSL-2.0) / [MIT](../../LICENSES/preferred/MIT) · [NOTICE.md](../../NOTICE.md)
