<div align="center">

# HakiOS — iPadOS 18.6.2 на Xiaomi Pad 5

<img src="../../Documentation/assets/nabu-home-screen.png" width="420" alt="HakiOS iPadOS 18.6.2 на Xiaomi Pad 5">

**Нативна iPadOS на `nabu`** · Snapdragon 860 · Adreno 640 · 120 Гц

[![Release 18.6.2](https://img.shields.io/badge/Release-iPadOS%2018.6.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)
[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=18.6.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=18.6.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram](https://img.shields.io/badge/Telegram-Спільнота-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](../../NOTICE.md)

[English](../../README.md) · **Українська** · [Русский](../Russian/README.md)

**`18.6.2`** *(ця гілка, `22G100`)* · [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) *(основна, `24B119`)*

</div>

iPadOS 18.6.2 (IPSW iPad 9 `iPad12,1`) на відкритому ядрі Apple XNU через власний UEFI-завантажувач. Встановлюється як **Dual-Boot** поруч з Android (DSU, без ПК) або як **Standalone** iPadOS на всю внутрішню пам’ять.

> [!WARNING]
> **Тільки Xiaomi Pad 5 (`nabu`).** На Pad 5 Pro (`elish`) та інших планшетах встановлення не спрацює або зламає пристрій. Спершу зробіть резервну копію даних і дотримуйтеся цього гайду, а не відеоінструкцій — вони зазвичай застарілі.

---

## 🚀 З чого почати

| | Гайд | Що всередині |
|:-:|---|---|
| 1 | [**Важливе та вимоги**](important.md) | Перевірка пристрою, вимоги, Dual-Boot чи Standalone |
| 2 | [**Встановлення**](install.md) | APK без ПК, TWRP / OrangeFox ZIP або ПК `adb` / `fastboot` |
| 3 | [**Оновлення**](update.md) | Новий `system.img` / `boot.img` без втрати даних |
| 4 | [**Видалення**](uninstall.md) | Повернення на Android з будь-якого режиму |

[TWRP / OrangeFox (EN)](../../Documentation/twrp-flashing.md) · [Вирішення проблем і FAQ](troubleshooting.md) · [Збірка з вихідного коду](building.md) · [Технічна документація](../../Documentation/README.md) · [Статус і плани](status.md)

---

## 📋 Матриця функцій

**72 функції: 54 ✅ працює · 8 ⚠️ частково · 10 ❌ не підтримується**

| Категорія | ✅ | ⚠️ | ❌ |
|---|:-:|:-:|:-:|
| [Завантаження та сховище](#-завантаження-та-сховище) | 7 | 0 | 2 |
| [Процесор, нагрів і живлення](#-процесор-нагрів-і-живлення) | 6 | 1 | 0 |
| [Дисплей і графіка](#-дисплей-і-графіка) | 7 | 0 | 1 |
| [Сенсор і кнопки](#-сенсор-і-кнопки) | 4 | 1 | 2 |
| [Аудіо та відео](#-аудіо-та-відео) | 7 | 0 | 1 |
| [Камери](#-камери) | 3 | 2 | 0 |
| [Мережа](#-мережа) | 7 | 1 | 1 |
| [Датчики](#-датчики) | 5 | 0 | 0 |
| [Система та додатки](#-система-та-додатки) | 8 | 3 | 3 |

### 💾 Завантаження та сховище
| Функція | | Примітки |
|---|:-:|---|
| UEFI-завантажувач | ✅ | Ланцюжок Project Silicium |
| Dual-Boot DSU (APK / TWRP) | ✅ | Одноразовий запуск поруч з Android |
| Standalone (`super` + уся `userdata`) | ✅ | TWRP / OrangeFox ZIP |
| Запуск без USB | ✅ | Завантажується від батареї |
| Постійний HFS+ `/private/var` | ✅ | `userdata_gsi` або вся `userdata` |
| Чисте вимкнення назад в Android | ✅ | |
| Оновлення без втрати даних | ✅ | Програми й файли зберігаються |
| Шифрування APFS / SEP | ❌ | Немає Apple SEP |
| Оновлення Apple OTA | ❌ | Оновлення виходять як релізи HakiOS |

### ⚡ Процесор, нагрів і живлення
| Функція | | Примітки |
|---|:-:|---|
| 8-ядерний Snapdragon 860 | ✅ | Повний SMP |
| `cpufreq` і прив’язка UI до ядер | ✅ | Композитор на Prime/Gold |
| Термоконтроль | ✅ | TSENS, ліміти 75/68/86 °C |
| Телеметрія батареї (`PM8150B`) | ✅ | |
| Швидка зарядка QC / DCP / CDP + JEITA | ✅ | |
| Сон із вимкненим екраном (Tier-1 / Tier-2) | ✅ | Silver-ядра, −43…−70 mA, вихід 95 мс |
| Глибокий сон S3 | ⚠️ | Вночі розряджає більше, ніж Android |

### 🖥️ Дисплей і графіка
| Функція | | Примітки |
|---|:-:|---|
| 1600×2560 @ 120 Гц | ✅ | Пряме виведення DPU |
| Яскравість | ✅ | Пункт керування й Параметри |
| Автояскравість | ✅ | ALS `tcs3701` |
| Adreno 640 Metal (`HakiosMetal`) | ✅ | UBWC, кеш шейдерів |
| Скріншоти | ✅ | Зберігаються у Фото |
| Автоповорот | ✅ | Усі 4 орієнтації |
| Night Shift | ✅ | Апаратний DSPP PCC |
| AirPlay / Sidecar | ❌ | Потрібні AWDL / Continuity |

### ✋ Сенсор і кнопки
| Функція | | Примітки |
|---|:-:|---|
| 10-точковий сенсор (`NT36523`) | ✅ | |
| Кнопки живлення й гучності | ✅ | |
| Smart Cover (датчик Холла) | ✅ | |
| Екранна клавіатура | ✅ | |
| Зовнішні BT / USB клавіатури та миші | ⚠️ | Реалізовано, не перевірено наживо |
| Smart Pen / Apple Pencil | ❌ | |
| Клавіатура-чохол Pogo-pin | ❌ | |

### 🔊 Аудіо та відео
| Функція | | Примітки |
|---|:-:|---|
| 4 динаміки (`4× CS35L41`) | ✅ | Стерео за орієнтацією, автовідновлення |
| Мікрофони | ✅ | |
| Відтворення медіа й гучність | ✅ | |
| Апаратне декодування Venus (H.264 / HEVC) | ✅ | |
| Апаратне кодування Venus (H.264) | ✅ | |
| Bluetooth A2DP | ✅ | |
| USB-C аудіо (UAC1 / UAC2) | ✅ | Гаряча заміна |
| Dolby Atmos / Spatial Audio | ❌ | |

### 📷 Камери
| Функція | | Примітки |
|---|:-:|---|
| Основна 13 МП (`OV13B10`) | ⚠️ | Прев’ю працює, збереження фото досліджується |
| Фронтальна 8 МП (`OV8856`) | ✅ | |
| Відео 1080p H.264 | ✅ | Обидві камери |
| Ліхтарик (Пункт керування) | ✅ | |
| LED-спалах для фото | ⚠️ | У розробці |

### 📶 Мережа
| Функція | | Примітки |
|---|:-:|---|
| Wi-Fi 2,4 ГГц (`WCN3990`) | ✅ | |
| Wi-Fi 5 ГГц | ✅ | VHT80 2×2, ~400 Мбіт/с |
| 5 ГГц DFS і CSA | ✅ | |
| WPA3-SAE | ✅ | |
| USB Ethernet (`usbnet`) | ✅ | |
| Bluetooth | ✅ | Парування, A2DP |
| USB OTG накопичувачі | ✅ | Автомонтування у «Файлах» при підключенні |
| WPA2 / WPA3-Enterprise (802.1X) | ⚠️ | Не перевірено наживо |
| Точка доступу / AirDrop / AWDL | ❌ | |

### 🧭 Датчики
| Функція | | Примітки |
|---|:-:|---|
| Акселерометр | ✅ | |
| Гіроскоп | ✅ | |
| Магнітометр | ✅ | |
| Датчик освітлення | ✅ | |
| Датчик Холла | ✅ | |

### 📱 Система та додатки
| Функція | | Примітки |
|---|:-:|---|
| SpringBoard, Dock, Пункт керування, віджети | ✅ | |
| Багатозадачність | ✅ | Split View, Slide Over |
| Safari | ✅ | Metal, локальні завантаження |
| Файли | ✅ | Папки, «Зберегти у Файли» |
| Перейменування у «Файлах» | ✅ | |
| Фото | ✅ | |
| Стандартні додатки | ✅ | |
| Sileo + ElleKit | ✅ | |
| TrollStore | ⚠️ | Файлпікер досліджується |
| Служби геолокації | ⚠️ | Потрібен новий системний образ |
| Сторонні `.ipa` додатки й ігри | ⚠️ | Більшість працює; DRM може не працювати |
| Apple Account / iCloud / App Store / iMessage / FaceTime | ❌ | Потрібні SEP / FairPlay |
| Push-сповіщення (APNs) | ❌ | Потрібні SEP / FairPlay |
| Siri / Диктування / Екранний час | ❌ | |

<sub>Залізо, якого в планшета немає (Face ID, Touch ID, GPS, стільниковий зв’язок, бездротова зарядка, DisplayPort, 4K / Slow-Mo), не наведено.</sub>

---

## 🔀 `18.6.2` чи `27.2`

| | **[`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2)** | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** |
|---|---|---|
| **Збірка** | iPadOS 18.6.2 `22G100` | iPadOS 27.2 `24B119` |
| **Інтерфейс** | Класична iPadOS 18 | Liquid Glass |
| **Плавність** | Плавніше, менше навантаження на GPU | Важчі візуальні ефекти |
| **Батарея** | Тримає довше | Сідає швидше |
| **Нагрів** | Холодніший | Тепліший під навантаженням |
| **Програми й твіки** | Найширша підтримка TrollStore / ElleKit | Програми на новішому SDK |
| **Для кого** | Щоденне використання й автономність | Найновіший вигляд |
| **Реліз** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

---

## ❤️ Подяки

Побудовано на відкритих **XNU** та **HFS+** від Apple, UEFI [**Project Silicium**](https://github.com/Project-Silicium/Mu-Silicium), `libdeflate`, `libzbitmap` і документації драйверів Qualcomm для Linux. Усі, хто працював над HakiOS, є на сторінці [**Contributors**](https://github.com/hxfuxyy/iPadOS-nabu/graphs/contributors).

💬 [Telegram](https://t.me/ipadosnabu) · 🐞 [Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues) · 📜 Ядро, завантажувач і userland: [APSL-2.0](../../LICENSES/other/APSL-2.0) · інструменти, тести й документація: [MIT](../../LICENSES/preferred/MIT) · [NOTICE.md](../../NOTICE.md)

<sub>HakiOS — незалежний проєкт і не поширює програмне забезпечення Apple чи пропрієтарні прошивки. Apple, iPad, iPadOS і Metal — торгові марки Apple Inc. Xiaomi — торгова марка Xiaomi Inc.</sub>
