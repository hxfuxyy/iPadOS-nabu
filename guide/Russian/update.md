[`⬅️ На главную`](README.md) &nbsp; [`🚀 Установка`](install.md) &nbsp; [`🗑️ Удаление`](uninstall.md) &nbsp; [`🛠️ FAQ`](troubleshooting.md)

# Обновление iPadOS без потери данных

Обновлять HakiOS можно без удаления установленных приложений, фото, файлов и настроек iPadOS — как в режиме **Dual-Boot (DSU)**, так и в режиме **Standalone**.

> [!IMPORTANT]
> **Всегда используйте парные файлы из одного релиза!**
> Новый `system.img` и новый `boot.img` (или `hakios-nabu-twrp.zip`) должны быть скачаны из одного и того же релиза **[`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest)**. Перед обновлением проверьте хэши (`sha256sum --ignore-missing -c SHA256SUMS.txt`) и распакуйте `system.img.zst` в `system.img` (см. [Шаг 0 в инструкции по установке](install.md#шаг-0-скачивание-проверка-хэшей-и-распаковка)).

---

## Обновление в режиме Dual-Boot (DSU)

### Через HakiOS Installer APK (без ПК, рекомендуется)

1. Выключите iPadOS через стандартное меню выключения и загрузитесь обратно в Android.
2. Скопируйте новые `system.img` и `boot.img` (и при необходимости обновите сам `hakios-installer.apk`) на планшет.
3. Откройте **HakiOS Installer** и нажмите **Обновить систему (сохранить данные)** (*Update system (keep data)*).
   - Установщик заменит только образ `system_gsi`, оставив ваш раздел данных `userdata_gsi` полностью нетронутым.
4. Выберите новый `boot.img` и нажмите **Запустить HakiOS** (*Boot HakiOS*).

> [!WARNING]
> Не нажимайте **Установить iPadOS** (*Install iPadOS*) при обновлении, если хотите сохранить данные — эта кнопка пересоздаёт DSU с нуля и стирает `userdata_gsi`.

### Если у вас прошит постоянный `boot` через TWRP / OrangeFox (`Vol+`)

1. Обновите `system.img` в DSU (через **HakiOS Installer → Обновить систему (сохранить данные)** в Android, предварительно временно вернув Android `boot`, если нужно).
2. Перезагрузитесь в **TWRP / OrangeFox** и прошейте свежий `hakios-nabu-twrp.zip`, выбрав **Громкость вверх (`Vol+`)** (Dual-Boot).
   - Скрипт увидит, что бэкап вашего оригинального Android `boot` (`/data/media/0/hakios-android-boot<слот>-backup.img`) уже существует, и **не перезапишет его**.
3. Нажмите **Reboot System** для загрузки обновлённой iPadOS.

### Если вы обновляете постоянный `boot` через `fastboot`

После обновления `system.img` в DSU прошейте новый `boot.img` в активный слот:

```sh
adb reboot bootloader
fastboot flash boot_a boot.img   # или boot_b, если активен слот b
fastboot reboot
```

---

## Обновление в режиме Standalone (`super` + `userdata`)

2-в-1 архив `hakios-nabu-twrp.zip` умеет обновлять Standalone-установку с сохранением всех данных на разделе `userdata`:

1. Скопируйте новый распакованный `system.img` и новый `hakios-nabu-twrp.zip` на планшет или USB OTG (в один из поддерживаемых путей, например `/usb_otg/system.img` или `/external_sd/system.img`).
2. Перезагрузитесь в **TWRP / OrangeFox** (**Громкость вверх + Питание**).
3. Нажмите **Install**, выберите `hakios-nabu-twrp.zip` и проведите ползунок для прошивки.
4. Нажмите **Громкость вниз (`Vol-`)** (режим Standalone), затем ещё раз **Громкость вниз (`Vol-`)** для подтверждения прошивки `super`.
5. После записи нового `system.img` в `super` установщик проверит раздел `userdata` и обнаружит существующую файловую систему **HFS+** (сигнатура `H+` по смещению 1024). На экране появится выбор:
   - Нажмите **Громкость вверх (`Vol+`) — Сохранить существующие приложения и данные iPadOS** *(рекомендуется для обновления)*.
   - *(Нажатие `Vol-` очистит `userdata` для чистой установки.)*
6. Скрипт прошьёт новый `boot.img`, сверит SHA-256 и завершит работу. Нажмите **Reboot System**.

---

Если после обновления возникли проблемы, загляните в [`🛠️ Решение проблем и FAQ`](troubleshooting.md).
