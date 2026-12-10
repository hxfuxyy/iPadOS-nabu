<div align="center">

# HakiOS — iPadOS 18.6.2 на Xiaomi Pad 5

<img src="../../Documentation/assets/nabu-home-screen.png" width="420" alt="HakiOS iPadOS 18.6.2 на Xiaomi Pad 5">

**Нативная iPadOS на `nabu`** · Snapdragon 860 · Adreno 640 · 120 Гц

[![Release 18.6.2](https://img.shields.io/badge/Release-iPadOS%2018.6.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)
[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=18.6.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=18.6.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram](https://img.shields.io/badge/Telegram-Сообщество-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](../../NOTICE.md)

[English](../../README.md) · [Українська](../Ukrainian/README.md) · **Русский**

**`18.6.2`** *(эта ветка, `22G100`)* · [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) *(основная, `24B119`)*

</div>

iPadOS 18.6.2 (IPSW iPad 9 `iPad12,1`) на открытом ядре Apple XNU через собственный UEFI-загрузчик. Устанавливается как **Dual-Boot** рядом с Android (DSU, без ПК) или как **Standalone** iPadOS на всю внутреннюю память.

> [!WARNING]
> **Только Xiaomi Pad 5 (`nabu`).** На Pad 5 Pro (`elish`) и других планшетах установка не сработает или сломает устройство. Сначала сделайте резервную копию данных и следуйте этому гайду, а не видеоинструкциям — они обычно устарели.

---

## 🚀 С чего начать

| | Гайд | Что внутри |
|:-:|---|---|
| 1 | [**Важная информация**](important.md) | Проверка устройства, требования, Dual-Boot или Standalone |
| 2 | [**Установка**](install.md) | APK без ПК, TWRP / OrangeFox ZIP или ПК `adb` / `fastboot` |
| 3 | [**Обновление**](update.md) | Новый `system.img` / `boot.img` без потери данных |
| 4 | [**Удаление**](uninstall.md) | Возврат на Android из любого режима |

[TWRP / OrangeFox (EN)](../../Documentation/twrp-flashing.md) · [Решение проблем и FAQ](troubleshooting.md) · [Сборка из исходников](building.md) · [Техническая документация](../../Documentation/README.md) · [Статус и планы](status.md)

---

## 📋 Матрица функций

**72 функции: 54 ✅ работает · 8 ⚠️ частично · 10 ❌ не поддерживается**

| Категория | ✅ | ⚠️ | ❌ |
|---|:-:|:-:|:-:|
| [Загрузка и хранилище](#-загрузка-и-хранилище) | 7 | 0 | 2 |
| [Процессор, нагрев и питание](#-процессор-нагрев-и-питание) | 6 | 1 | 0 |
| [Дисплей и графика](#-дисплей-и-графика) | 7 | 0 | 1 |
| [Сенсор и кнопки](#-сенсор-и-кнопки) | 4 | 1 | 2 |
| [Аудио и видео](#-аудио-и-видео) | 7 | 0 | 1 |
| [Камеры](#-камеры) | 3 | 2 | 0 |
| [Сеть](#-сеть) | 7 | 1 | 1 |
| [Датчики](#-датчики) | 5 | 0 | 0 |
| [Система и приложения](#-система-и-приложения) | 8 | 3 | 3 |

### 💾 Загрузка и хранилище
| Функция | | Примечания |
|---|:-:|---|
| UEFI-загрузчик | ✅ | Цепочка Project Silicium |
| Dual-Boot DSU (APK / TWRP) | ✅ | Одноразовый запуск рядом с Android |
| Standalone (`super` + вся `userdata`) | ✅ | TWRP / OrangeFox ZIP |
| Запуск без USB | ✅ | Загружается от батареи |
| Постоянный HFS+ `/private/var` | ✅ | `userdata_gsi` или вся `userdata` |
| Чистое выключение обратно в Android | ✅ | |
| Обновления без потери данных | ✅ | Приложения и файлы сохраняются |
| Шифрование APFS / SEP | ❌ | Нет Apple SEP |
| Обновления Apple OTA | ❌ | Обновления выходят как релизы HakiOS |

### ⚡ Процессор, нагрев и питание
| Функция | | Примечания |
|---|:-:|---|
| 8-ядерный Snapdragon 860 | ✅ | Полный SMP |
| `cpufreq` и привязка UI к ядрам | ✅ | Композитор на Prime/Gold |
| Термоконтроль | ✅ | TSENS, лимиты 75/68/86 °C |
| Телеметрия батареи (`PM8150B`) | ✅ | |
| Быстрая зарядка QC / DCP / CDP + JEITA | ✅ | |
| Сон с выключенным экраном (Tier-1 / Tier-2) | ✅ | Silver-ядра, −43…−70 mA, выход 95 мс |
| Глубокий сон S3 | ⚠️ | Ночью разряжает больше, чем Android |

### 🖥️ Дисплей и графика
| Функция | | Примечания |
|---|:-:|---|
| 1600×2560 @ 120 Гц | ✅ | Прямой вывод DPU |
| Яркость | ✅ | Пункт управления и Настройки |
| Автояркость | ✅ | ALS `tcs3701` |
| Adreno 640 Metal (`HakiosMetal`) | ✅ | UBWC, кэш шейдеров |
| Скриншоты | ✅ | Сохраняются в Фото |
| Автоповорот | ✅ | Все 4 ориентации |
| Night Shift | ✅ | Аппаратный DSPP PCC |
| AirPlay / Sidecar | ❌ | Нужны AWDL / Continuity |

### ✋ Сенсор и кнопки
| Функция | | Примечания |
|---|:-:|---|
| 10-точечный сенсор (`NT36523`) | ✅ | |
| Кнопки питания и громкости | ✅ | |
| Smart Cover (датчик Холла) | ✅ | |
| Экранная клавиатура | ✅ | |
| Внешние BT / USB клавиатуры и мыши | ⚠️ | Реализовано, не проверено вживую |
| Smart Pen / Apple Pencil | ❌ | |
| Клавиатура-чехол Pogo-pin | ❌ | |

### 🔊 Аудио и видео
| Функция | | Примечания |
|---|:-:|---|
| 4 динамика (`4× CS35L41`) | ✅ | Стерео по ориентации, автовосстановление |
| Микрофоны | ✅ | |
| Воспроизведение медиа и громкость | ✅ | |
| Аппаратное декодирование Venus (H.264 / HEVC) | ✅ | |
| Аппаратное кодирование Venus (H.264) | ✅ | |
| Bluetooth A2DP | ✅ | |
| USB-C аудио (UAC1 / UAC2) | ✅ | Горячая замена |
| Dolby Atmos / Spatial Audio | ❌ | |

### 📷 Камеры
| Функция | | Примечания |
|---|:-:|---|
| Основная 13 МП (`OV13B10`) | ⚠️ | Превью работает, сохранение фото исследуется |
| Фронтальная 8 МП (`OV8856`) | ✅ | |
| Видео 1080p H.264 | ✅ | Обе камеры |
| Фонарик (Пункт управления) | ✅ | |
| LED-вспышка для фото | ⚠️ | В разработке |

### 📶 Сеть
| Функция | | Примечания |
|---|:-:|---|
| Wi-Fi 2,4 ГГц (`WCN3990`) | ✅ | |
| Wi-Fi 5 ГГц | ✅ | VHT80 2×2, ~400 Мбит/с |
| 5 ГГц DFS и CSA | ✅ | |
| WPA3-SAE | ✅ | |
| USB Ethernet (`usbnet`) | ✅ | |
| Bluetooth | ✅ | Сопряжение, A2DP |
| USB OTG накопители | ✅ | Автомонтирование в «Файлах» при подключении |
| WPA2 / WPA3-Enterprise (802.1X) | ⚠️ | Не проверено вживую |
| Точка доступа / AirDrop / AWDL | ❌ | |

### 🧭 Датчики
| Функция | | Примечания |
|---|:-:|---|
| Акселерометр | ✅ | |
| Гироскоп | ✅ | |
| Магнитометр | ✅ | |
| Датчик освещённости | ✅ | |
| Датчик Холла | ✅ | |

### 📱 Система и приложения
| Функция | | Примечания |
|---|:-:|---|
| SpringBoard, Dock, Пункт управления, виджеты | ✅ | |
| Многозадачность | ✅ | Split View, Slide Over |
| Safari | ✅ | Metal, локальные загрузки |
| Файлы | ✅ | Папки, «Сохранить в Файлы» |
| Переименование в «Файлах» | ✅ | |
| Фото | ✅ | |
| Стандартные приложения | ✅ | |
| Sileo + ElleKit | ✅ | |
| TrollStore | ⚠️ | Файлпикер исследуется |
| Службы геолокации | ⚠️ | Нужен новый системный образ |
| Сторонние `.ipa` приложения и игры | ⚠️ | Большинство работает; DRM может не работать |
| Apple Account / iCloud / App Store / iMessage / FaceTime | ❌ | Нужны SEP / FairPlay |
| Push-уведомления (APNs) | ❌ | Нужны SEP / FairPlay |
| Siri / Диктовка / Экранное время | ❌ | |

<sub>Железо, которого у планшета нет (Face ID, Touch ID, GPS, сотовая связь, беспроводная зарядка, DisplayPort, 4K / Slow-Mo), не указано.</sub>

---

## 🔀 `18.6.2` или `27.2`

| | **[`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2)** | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** |
|---|---|---|
| **Сборка** | iPadOS 18.6.2 `22G100` | iPadOS 27.2 `24B119` |
| **Интерфейс** | Классическая iPadOS 18 | Liquid Glass |
| **Плавность** | Плавнее, меньше нагрузка на GPU | Более тяжёлые визуальные эффекты |
| **Батарея** | Держит дольше | Садится быстрее |
| **Нагрев** | Холоднее | Теплее под нагрузкой |
| **Приложения и твики** | Самая широкая поддержка TrollStore / ElleKit | Приложения на более новом SDK |
| **Для кого** | Повседневное использование и автономность | Самый новый внешний вид |
| **Релиз** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

---

## ❤️ Благодарности

Построено на открытых **XNU** и **HFS+** от Apple, UEFI [**Project Silicium**](https://github.com/Project-Silicium/Mu-Silicium), `libdeflate`, `libzbitmap` и документации драйверов Qualcomm для Linux. Все, кто работал над HakiOS, перечислены на странице [**Contributors**](https://github.com/hxfuxyy/iPadOS-nabu/graphs/contributors).

💬 [Telegram](https://t.me/ipadosnabu) · 🐞 [Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues) · 📜 Ядро, загрузчик и userland: [APSL-2.0](../../LICENSES/other/APSL-2.0) · инструменты, тесты и документация: [MIT](../../LICENSES/preferred/MIT) · [NOTICE.md](../../NOTICE.md)

<sub>HakiOS — независимый проект и не распространяет программное обеспечение Apple или проприетарные прошивки. Apple, iPad, iPadOS и Metal — товарные знаки Apple Inc. Xiaomi — товарный знак Xiaomi Inc.</sub>
