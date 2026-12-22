# Удаление HakiOS

[README](../../README.md) · [Установка](install.md) · [Обновление](update.md)

Как вернуться в Android или удалить HakiOS в зависимости от способа установки.

## 1. Временно обратно в Android (одноразовый запуск из приложения или `fastboot boot`)

Если вы запустили HakiOS через HakiOS Installer APK (одноразовый запуск A/B) или через `fastboot boot` с ПК:

- Из iPadOS: выключите обычным способом. HakiOS синхронизирует накопитель и выключается примерно за 15 секунд. Следующее включение запускает Android.
- По USB с ПК: `bash scripts/logs.sh --reboot` синхронизирует накопитель и перезагружает в Android.
- Если зависло: удерживайте Power около 10 секунд. Загрузчик уже вернул слот boot Android при старте, поэтому планшет вернётся в Android.
- Из меню загрузчика: пункт ANDROID (`Vol-` перемещает, `Vol+` выбирает) переключает на другой слот boot, если в нём есть образ Android, а в `super` ещё есть Android.

## 2. Полностью удалить Dual-Boot HakiOS и освободить место

> [!WARNING]
> Это удаляет все данные iPadOS.

1. Загрузитесь в Android.
2. Откройте HakiOS Installer.
3. Нажмите **Remove iPadOS**. Это удаляет разделы DSU `system_gsi` и `userdata_gsi` и возвращает место Android.
4. Удалите HakiOS Installer, если он больше не нужен.

То же с ПК:

```sh
adb shell su -c 'gsi_tool wipe'
adb shell su -c 'gsi_tool status'
```

## 3. Убрать свои разделы

> [!WARNING]
> Это удаляет все данные iPadOS и форматирует `userdata` Android.

При установке скрипт сохранил на ПК исходную таблицу разделов. Переведите планшет в fastboot (питание + громкость вниз) и выполните из папки HakiOS:

```sh
bash scripts/hakios-restore.sh --serial SERIAL --backup .hakios/partition-backups/SERIAL --recovery /path/to/recovery.img
```

Скрипт запустит recovery из памяти, вернёт исходную таблицу разделов, сверит её с копией и отформатирует `userdata`. После этого Android запустится с начальной настройкой. На планшете восстановление ещё не проверено.

## 4. Вернуть Android после TWRP ZIP в режиме Dual-Boot (`Vol+`)

Если вы прошили `hakios-nabu-twrp.zip` в режиме Dual-Boot (`Vol+`), образ boot Android сохранён в `/data/media/0/hakios-android-boot<slot>-backup.img`.

### Вариант A: восстановление в TWRP / OrangeFox (без ПК)

1. Перезагрузитесь в TWRP / OrangeFox (удерживайте Громкость вверх + Питание) и расшифруйте `/data`, если попросит.
2. **Install** → `hakios-restore-android-twrp.zip` → свайп. Скрипт проверяет, что устройство — `nabu`, проверяет SHA-256 копии, прошивает её обратно в `boot<slot>` и проверяет записанные байты.
3. Нажмите **Reboot System**, чтобы запустить Android.
4. Необязательно: откройте HakiOS Installer в Android и нажмите **Remove iPadOS**, чтобы освободить место DSU.

### Вариант B: восстановление через `fastboot` с ПК

Перезагрузитесь в fastboot (Громкость вниз + Питание) и прошейте стоковый или пропатченный Magisk образ `boot.img` Android:

```sh
fastboot getvar current-slot
fastboot flash boot_a android-boot.img   # boot_b, если current-slot — b
fastboot reboot
```

## 5. Вернуть Android после Standalone (`Vol-`)

Standalone перезаписал `super` образом `system.img` и отформатировал `userdata` как HFS+. Чтобы вернуть Android, нужно прошить Android ROM.

> [!WARNING]
> Прошивка ROM стирает HakiOS и все данные iPadOS.

- Стоковая MIUI / HyperOS:
  1. Загрузитесь в fastboot (Громкость вниз + Питание).
  2. Прошейте официальную fastboot-прошивку Xiaomi Pad 5 (`nabu`) через MiFlash или скрипт прошивки `flash_all.sh` / `flash_all.bat`.
- Кастомная Android ROM (LineageOS и другие):
  1. Загрузитесь в TWRP / OrangeFox (Громкость вверх + Питание).
  2. Отформатируйте Data (`ext4`/`f2fs`).
  3. Прошейте ZIP вашей Android ROM и `boot.img` Android, затем перезагрузитесь.

## См. также

- [Проблемы](troubleshooting.md)
- [Прошивка через TWRP / OrangeFox](../../Documentation/twrp-flashing.md)
