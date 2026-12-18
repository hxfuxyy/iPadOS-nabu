# Обновление HakiOS

[README](../../README.md) · [Установка](install.md) · [Удаление](uninstall.md)

Более новый релиз HakiOS `27.2` можно установить поверх старого. Программы, фото, твики и настройки iPadOS остаются.

> [!IMPORTANT]
> Берите `system.img` и `boot.img` (или `hakios-nabu-twrp.zip`) из одного [релиза](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest). Ядро и образ системы из разных релизов могут не загрузиться.

Сначала проверьте и распакуйте новые файлы:

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
zstd -d system.img.zst -o system.img
# или, если образ разбит на части:
cat system.img.zst.part* | zstd -d -o system.img
```

## Способ 1: Dual-Boot (HakiOS Installer APK)

1. Выключите iPadOS (или перезагрузите), чтобы вернуться в Android.
2. Скопируйте новый распакованный `system.img` и соответствующий `boot.img` на планшет, например в `/sdcard/Download/`.
3. Если в релизе есть более новый `hakios-installer.apk`, установите его поверх старого приложения.
4. Откройте HakiOS Installer, нажмите **Update system (keep data)** и выберите новый `system.img`. Это заменяет `system_gsi` на месте и не трогает раздел HFS+ `userdata_gsi`.
5. Выберите новый `boot.img` и нажмите **Boot HakiOS**.

> [!WARNING]
> Не нажимайте **Install iPadOS** для обновления. Эта кнопка удаляет существующий DSU вместе с данными iPadOS.

### С ПК

Планшет в Android с root, новый `system.img` (или `system.img.zst`) на ПК:

```sh
bash scripts/install-dsu.sh --update system.img
fastboot boot boot.img     # после adb reboot bootloader, или Boot HakiOS в приложении
```

`--update` записывает новый образ в существующие экстенты `system_gsi` и сохраняет `userdata_gsi`. И `--update`, и **Update system (keep data)** требуют, чтобы новый образ был не больше текущего `system_gsi`. Если он больше, придётся переустанавливать, а переустановка стирает данные iPadOS.

Если вы запускаете Dual-Boot при каждом включении через TWRP ZIP, а не одноразовым запуском из приложения: после обновления `system.img` прошейте новый `hakios-nabu-twrp.zip` в TWRP и нажмите `Vol+` (Dual-Boot). Существующая резервная копия boot Android сохраняется и никогда не перезаписывается.

## Способ 2: Standalone (TWRP / OrangeFox)

На существующем Standalone (`super` плюс HFS+ `userdata`) `hakios-nabu-twrp.zip` находит раздел данных HFS+ и спрашивает, сохранить ли его.

1. Скопируйте новый `hakios-nabu-twrp.zip` и распакованный `system.img` в `/sdcard/Download/` (или на USB-накопитель либо SD-карту).
2. Перезагрузитесь в TWRP / OrangeFox (Громкость вверх + Питание).
3. **Install** → `hakios-nabu-twrp.zip` → свайп.
4. Нажмите `Vol-` для Standalone, затем ещё раз `Vol-`, чтобы подтвердить запись в `super`.
5. Когда установщик найдёт существующий HFS+ `userdata` и спросит:
   - нажмите `Vol+`, чтобы сохранить программы и данные iPadOS (для обновления именно так);
   - нажимайте `Vol-`, только если хотите стереть `userdata`.

   > [!WARNING]
   > `Vol-` на этом шаге стирает все данные iPadOS.
6. Дождитесь проверки SHA-256 записанного `boot.img` и нажмите **Reboot System**.

## См. также

- [Проблемы](troubleshooting.md)
- [Удаление и возврат Android](uninstall.md)
