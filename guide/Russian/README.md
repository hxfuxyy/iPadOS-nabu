<img align="right" src="../../Documentation/assets/nabu-home-screen.png" width="440" alt="HakiOS iPadOS 18.6.2 на Xiaomi Pad 5">

# Запуск iPadOS 18.6.2 на Xiaomi Pad 5

[![Release 18.6.2](https://img.shields.io/badge/Release-iPadOS%2018.6.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)
[![CI Check](https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/check.yml?branch=18.6.2&style=flat-square&label=CI)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/build-apk.yml?branch=18.6.2&style=flat-square&label=APK)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram Community](https://img.shields.io/badge/Telegram-Community-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](../../NOTICE.md)

**Язык:** [`English`](../../README.md) | [`Українська`](../Ukrainian/README.md) | **`Русский`**

**Ветка:** **`18.6.2`** *(текущая — iPadOS 18.6.2 `22G100`)* | [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) *(основная — iPadOS 27.2 `24B119`)*

**HakiOS** — это экспериментальный порт ядра Apple XNU, запускающий **iPadOS 18.6.2** (сборка `22G100` на базе iPad 9 `iPad12,1`) нативно на **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / Adreno 640 / 120 Гц)**. Кастомный загрузчик UEFI запускает iPadOS рядом с Android через DSU (безопасный дуалбут без ПК) или в автономном режиме Standalone с полным объёмом памяти.

<br clear="right"/>

> [!WARNING]
> **Только для Xiaomi Pad 5 (`nabu`)!**
> Планшет **Xiaomi Pad 5 Pro (`elish`)** и любые другие устройства **не поддерживаются**. Обязательно сделайте резервную копию важных данных перед разблокировкой загрузчика, переустановкой DSU или прошивкой в режиме Standalone.

> [!IMPORTANT]
> **Не используйте устаревшие видеогайды и сторонние инструкции.** Проект активно развивается, а актуальные шаги установки, ссылки на релизы и способы восстановления всегда находятся в этом руководстве.

---

## С чего начать

[`📋 Важная информация и требования`](important.md) &nbsp; [`📊 Статус железа и софта`](status.md) &nbsp; [`🚀 Установка iPadOS`](install.md) &nbsp; [`🔄 Обновление без потери данных`](update.md) &nbsp; [`🗑️ Удаление и возврат на Android`](uninstall.md)

## Гайды и справочник

[`📦 Прошивка через TWRP / OrangeFox`](../../Documentation/twrp-flashing.md) &nbsp; [`🛠️ Решение проблем и FAQ`](troubleshooting.md) &nbsp; [`⚙️ Сборка из исходников`](building.md) &nbsp; [`📚 Техническая документация`](../../Documentation/README.md)

---

## Какую версию выбрать: `18.6.2` или `27.2`?

Обе ветки используют единые драйверы XNU для Xiaomi Pad 5 (`nabu`), графический стек Adreno 640 Metal, прямой вывод 120 Гц и приложение **HakiOS Installer**.

| Параметр | **`18.6.2`** *(текущая ветка)* | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** *(основная ветка)* |
|---|---|---|
| **Сборка iPadOS** | iPadOS 18.6.2 (`22G100`) | iPadOS 27.2 (`24B119`) |
| **Интерфейс и графика** | Классический интерфейс iPadOS 18 (ниже нагрузка на GPU) | Новейший интерфейс с эффектами Liquid Glass |
| **Плавность 120 Гц** | Меньше нагрузка на композитор, меньше нагрев при 120 Гц | Плавные 120 Гц с ускорением Metal |
| **Приложения и твики** | Максимальная совместимость с iOS 18, TrollStore и ElleKit | Более новая экосистема SDK и твиков |
| **Скачать релиз** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

---

## Главные возможности

- **Безопасный дуалбут без ПК:** запуск iPadOS прямо из Android через **HakiOS Installer** с одноразовым переключением слота A/B (`tries=1` + UFS `bBootLunEn`). Ранний UEFI сам возвращает слот Android при старте — обычное выключение или перезагрузка всегда вернут вас в Android.
- **2-в-1 прошивка через TWRP / OrangeFox:** один архив `hakios-nabu-twrp.zip` позволяет выбрать кнопками громкости **Dual-Boot (`Vol+`)** или **Standalone (`Vol-`)** с автоматическим бэкапом Android `boot` и проверкой SHA-256.
- **Честные 120 Гц и Metal:** прямой вывод 1600×2560 @ 120 Гц, драйвер Adreno 640 Metal (`-O2`, RGBA16Float UBWC, пул 352 MiB, предкомпилированный кэш шейдеров).
- **Обновление без потери данных:** заменяйте `system.img` в один клик с сохранением приложений, фото и настроек iPadOS — как в Dual-Boot, так и в Standalone.
- **Мультимедиа и связь:** 4 динамика с автоповоротом стерео, обе камеры (фото и видео 1080p), Wi-Fi 2.4/5 ГГц с DFS, быстрая зарядка с защитой JEITA, Sileo и TrollStore из коробки.

---

## Сообщество и лицензия

- **Чат сообщества в Telegram:** [HakiOS Telegram](https://t.me/ipadosnabu)
- **Баг-трекер:** [GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues)
- **Сопровождающий:** [hxfuxyy](https://github.com/hxfuxyy)

HakiOS — независимый проект, не распространяющий ПО Apple или проприетарные прошивки устройств. Подробнее о лицензиях и благодарностях см. в [NOTICE.md](../../NOTICE.md).
