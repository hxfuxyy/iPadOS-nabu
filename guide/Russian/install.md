[`⬅️ На главную`](README.md) &nbsp; [`📋 Требования`](important.md) &nbsp; [`🔄 Обновление`](update.md) &nbsp; [`🗑️ Удаление`](uninstall.md)

# Установка iPadOS 18.6.2 на Xiaomi Pad 5

Выберите один из трёх способов установки в зависимости от того, хотите ли вы сохранить Android, есть ли под рукой компьютер и установлено ли кастомное рекавери.

| Способ | Кому подходит | Трогает Android? |
|---|---|:---:|
| **Вариант A — HakiOS Installer APK (Dual-Boot DSU)** | Повседневный дуалбут прямо с планшета без ПК *(рекомендуется)* | Нет (одноразовый A/B) |
| **Вариант B — 2-в-1 TWRP / OrangeFox ZIP** | Постоянный Dual-Boot (`Vol+`) или Standalone iPadOS на всю память (`Vol-`) | `Vol+`: только `boot` · `Vol-`: заменяет Android |
| **Вариант C — Через ПК (`adb` / `fastboot`)** | Быстрый тест в RAM (`fastboot boot`) или постоянная прошивка `boot` с ПК | `fastboot boot`: нет · `flash boot`: слот `boot` |

---

## Шаг 0. Скачивание, проверка хэшей и распаковка

Скачайте все нужные файлы из одного и того же релиза **[`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)**:

| Файл | Назначение |
|---|---|
| `hakios-installer.apk` | Android-приложение для установки/обновления DSU и запуска HakiOS без ПК |
| `system.img.zst` *(или `.part00` / `.part01`)* | Сжатый образ системы iPadOS 18.6.2 APFS (`zstd --ultra -22`) |
| `boot.img` | Загрузочный образ (UEFI + ядро XNU + кэш шейдеров Metal + `venus=2`) |
| `hakios-nabu-twrp.zip` | 2-в-1 архив для прошивки через TWRP / OrangeFox *(для Варианта B)* |
| `hakios-restore-android-twrp.zip` | Архив возврата Android `boot` в один тап *(для Варианта B, Dual-Boot)* |
| `SHA256SUMS.txt` | Контрольные суммы SHA-256 для проверки целостности файлов |

### Проверка `SHA256SUMS.txt` и распаковка `system.img.zst`

Перед установкой проверьте контрольные суммы и распакуйте `system.img.zst` в сырой файл `system.img`:

```sh
# 1. Проверить целостность скачанных файлов
sha256sum -c SHA256SUMS.txt

# 2a. Распаковать, если скачан один файл system.img.zst
zstd -d system.img.zst -o system.img

# 2b. Распаковать, если образ разбит на части (.part00, .part01, ...)
cat system.img.zst.part* | zstd -d -o system.img
```

> [!TIP]
> **Почему образ иногда разбит на `.part00` / `.part01`?**
> GitHub Releases ограничивает размер одного файла до **2.00 ГБ**. Если сжатый `system.img.zst` превышает этот лимит, CI автоматически режет его на части по 1950 МиБ. Команда `cat system.img.zst.part* | zstd -d -o system.img` склеивает и распаковывает его за один проход. На Windows можно использовать 7-Zip / `zstd.exe` или WSL.

---

## Вариант A — HakiOS Installer APK (Dual-Boot DSU, без ПК, рекомендуется)

Этот способ не требует компьютера, не трогает системные разделы Android и защищён от «кирпича» благодаря одноразовому переключению A/B слота.

1. Скопируйте `hakios-installer.apk`, распакованный `system.img` и `boot.img` в память планшета (например, в `/sdcard/Download/`).
2. Установите **HakiOS Installer** в Android, откройте приложение и выдайте ему права **root (Magisk)**.
3. Нажмите **Установить iPadOS** (*Install iPadOS*), выберите файл `system.img`, укажите размер раздела данных iPadOS (по умолчанию **16 ГБ**, минимум 5 ГБ остаётся в резерве для Android) и дождитесь завершения установки.
4. Выберите файл `boot.img` и нажмите **Запустить HakiOS** (*Boot HakiOS*).
   - Приложение запишет `boot.img` в **неактивный** слот загрузки (например, `boot_b`, если Android работает на `_a`), пометит его как одноразовый (`tries=1`), переключит UFS `bBootLunEn` и перезагрузит планшет напрямую в iPadOS.
5. В самом начале запуска ранний UEFI-загрузчик автоматически возвращает активный слот Android и UFS LUN обратно. Поэтому любое выключение из меню iPadOS, перезагрузка или зависание всегда безопасно вернут планшет в Android.

Подробнее о цепочке загрузки см. в [Booting HakiOS on Nabu](../../Documentation/booting-nabu.md) и [документации установщика](../../tools/android/hakios-installer/README.md).

---

## Вариант B — 2-в-1 TWRP / OrangeFox ZIP (`hakios-nabu-twrp.zip`)

`hakios-nabu-twrp.zip` — защищённый архив для TWRP и OrangeFox, который проверяет модель `nabu`, сверяет SHA-256 и во время прошивки предлагает выбрать режим кнопками громкости:

- **`Vol+` (Громкость вверх)** — **Dual-Boot (DSU)** *(по умолчанию, сохраняет Android)*
- **`Vol-` (Громкость вниз)** — **Standalone iPadOS** *(записывает `system.img` в `super` и отдаёт весь `userdata` под HFS+, заменяя Android)*

> [!TIP]
> **Выбор режима через имя файла:** вы можете пропустить запрос кнопок громкости, переименовав архив так, чтобы в имени было `dualboot` (например, `hakios-nabu-dualboot.zip`) или `standalone` (например, `hakios-nabu-standalone.zip`). Для Standalone всё равно потребуется подтвердить стирание повторным нажатием `Vol-`.

### Режим B1: Dual-Boot (`Vol+`) — с сохранением Android

1. Сначала установите `system.img` в DSU (через **HakiOS Installer APK** из Варианта A или `bash scripts/install-dsu.sh` с ПК).
2. Скопируйте `hakios-nabu-twrp.zip` и `hakios-restore-android-twrp.zip` в `/sdcard/Download/`.
3. Перезагрузитесь в **TWRP / OrangeFox** (**Громкость вверх + Питание** или `adb reboot recovery`) и при запросе расшифруйте `/data`, чтобы скрипт смог сохранить бэкап Android `boot`.
4. Нажмите **Install**, выберите `hakios-nabu-twrp.zip` и подтвердите прошивку.
5. Когда установщик запросит режим, нажмите **Громкость вверх (`Vol+`)**. Скрипт автоматически:
   - проверит `nabu` и активный слот (`_a` или `_b`);
   - сохранит резервную копию текущего Android `boot` в `/data/media/0/hakios-android-boot<слот>-backup.img` (если бэкапа ещё нет);
   - проверит наличие DSU в `/metadata/gsi/dsu`;
   - прошьёт `boot.img` и проверит записанные байты по SHA-256.
6. Нажмите **Reboot System** — планшет загрузится напрямую в iPadOS.

### Режим B2: Standalone iPadOS (`Vol-`) — вся память, без Android

> [!WARNING]
> **Режим Standalone полностью стирает Android!** `system.img` записывается напрямую в раздел `super`, а раздел `userdata` очищается, чтобы UEFI `loader.efi` создал полноразмерный том HFS+ при первом запуске. **Обязательно перенесите все нужные файлы с планшета перед прошивкой.**

1. Поместите распакованный `system.img` в одно из мест, где установщик ищет его автоматически (в порядке приоритета):
   - `/data/media/0/Download/system.img` или `/data/media/0/system.img`
   - `/sdcard/Download/system.img` или `/sdcard/system.img`
   - `/external_sd/system.img` или `/usb_otg/system.img`
   *(Также `system.img` можно положить внутрь самого ZIP-архива.)*
2. Скопируйте `hakios-nabu-twrp.zip` на планшет (или USB OTG) и перезагрузитесь в **TWRP / OrangeFox**. При необходимости расшифруйте `/data`.
3. Нажмите **Install**, выберите `hakios-nabu-twrp.zip` и проведите ползунок для прошивки.
4. Нажмите **Громкость вниз (`Vol-`)** для выбора режима **Standalone**.
   - Скрипт найдёт `system.img`, проверит сигнатуру APFS (`NXSB` по смещению 32) и убедится, что образ помещается в `super`. Если образ не найден или повреждён, прошивка прервётся **до изменения каких-либо разделов**.
5. Подтвердите стирание Android повторным нажатием **Громкость вниз (`Vol-`)** *(или нажмите `Vol+` для отмены)*.
6. Установщик прошьёт `system.img` в `super`, очистит начало `userdata` (1 МиБ) для автосоздания HFS+ при первом старте, прошьёт `boot.img` и сверит SHA-256.
7. Нажмите **Reboot System**. При первом запуске UEFI автоматически отформатирует весь `userdata` в HFS+ и загрузит iPadOS.

Подробные технические детали и меры безопасности описаны в [`Documentation/twrp-flashing.md`](../../Documentation/twrp-flashing.md).

---

## Вариант C — Через ПК (`adb` / `fastboot`)

Подходит для быстрого запуска с компьютера без установки TWRP или для постоянной прошивки загрузочного слота.

### 1. Установка `system.img` в DSU по ADB

Включите отладку по USB в Android (нужен root через Magisk), подключите планшет к ПК и выполните из корня репозитория:

```sh
bash scripts/install-dsu.sh ./release-files
```

*(Скрипт автоматически проверит хэши, при необходимости распакует `system.img.zst` и установит DSU по ADB.)*

### 2. Временный запуск в RAM (`fastboot boot`, без прошивки)

Планшет загрузит iPadOS прямо из оперативной памяти, не изменяя разделы `boot_a`/`boot_b`:

```sh
# Автоматический скрипт (переведёт планшет в fastboot и загрузит boot.img)
bash scripts/boot.sh boot.img
```

Или вручную:

```sh
adb reboot bootloader
fastboot boot boot.img
```

После перезагрузки планшет автоматически вернётся в Android.

### 3. Постоянная прошивка слота `boot` через `fastboot`

Если вы хотите, чтобы планшет после установки DSU всегда загружался в iPadOS без ПК, узнайте активный слот и прошейте `boot.img`:

```sh
adb reboot bootloader
fastboot getvar current-slot
fastboot flash boot_a boot.img   # укажите boot_b, если current-slot равен b
fastboot reboot
```

> [!IMPORTANT]
> Обязательно сохраните оригинальный (стоковый или пропатченный Magisk) Android `boot.img`, чтобы в любой момент вернуться на Android командой `fastboot flash boot_a android-boot.img`.

---

**Что дальше?** Узнайте, как обновлять систему без потери данных в [`🔄 Обновлении`](update.md), или загляните в [`🛠️ Решение проблем и FAQ`](troubleshooting.md).
