<img align="right" src="../../Documentation/assets/nabu-home-screen.png" width="440" alt="HakiOS iPadOS 18.6.2 на Xiaomi Pad 5">

# Запуск iPadOS 18.6.2 на Xiaomi Pad 5

**HakiOS** · `nabu` · Snapdragon 860 (SM8150) · Adreno 640 · 120 Гц

[![Release 18.6.2](https://img.shields.io/badge/Release-iPadOS%2018.6.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)
[![CI Check](https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/check.yml?branch=18.6.2&style=flat-square&label=CI)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/build-apk.yml?branch=18.6.2&style=flat-square&label=APK)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram Community](https://img.shields.io/badge/Telegram-Спільнота-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](../../NOTICE.md)

**Мова:** [`English`](../../README.md) | **`Українська`** | [`Русский`](../Russian/README.md)

**Гілка:** **`18.6.2`** *(поточна — iPadOS 18.6.2 `22G100`)* | [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) *(основна — iPadOS 27.2 `24B119`)*

**HakiOS** — це експериментальний порт відкритого ядра Apple XNU, який запускає **iPadOS 18.6.2** (збірка `22G100` на базі IPSW для iPad 9 `iPad12,1`) нативно на **Xiaomi Pad 5 (`nabu`)** із плавними 120 Гц Metal, звуком із 4 динаміків, камерами, Wi-Fi та чистим Dual-Boot поруч із Android через DSU — або в режимі Standalone на всю пам’ять планшета.

<br clear="right">

> [!WARNING]
> **Тільки Xiaomi Pad 5 (`nabu`)!** Xiaomi Pad 5 Pro (`elish`) та будь-які інші пристрої **не підтримуються**. Перед початком обов’язково зробіть резервну копію важливих даних — розблокування завантажувача, перезапис DSU або встановлення в режимі Standalone стирає дані.

> [!IMPORTANT]
> **Не користуйтеся сторонніми чи застарілими відеогайдами.** Проєкт активно оновлюється, а старі інструкції можуть містити неактуальні команди або неправильні файли. Дотримуйтеся лише цього офіційного посібника та завантажуйте файли з [релізу `ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2).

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

## Яку версію обрати: `18.6.2` чи `27.2`?

| Параметр | **`18.6.2`** *(поточна гілка)* | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** *(основна гілка)* |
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
