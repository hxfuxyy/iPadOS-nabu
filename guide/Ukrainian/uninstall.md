# Видалення HakiOS

[README](../../README.md) · [Встановлення](install.md) · [Оновлення](update.md)

Як повернутися в Android або видалити HakiOS залежно від способу встановлення.

## 1. Тимчасово назад в Android (одноразовий запуск із застосунку або `fastboot boot`)

Якщо ви запустили HakiOS через HakiOS Installer APK (одноразовий запуск A/B) або через `fastboot boot` з ПК:

- З iPadOS: вимкніть звичайним способом. HakiOS синхронізує накопичувач і вимикається приблизно за 15 секунд. Наступне увімкнення запускає Android.
- Через USB з ПК: `bash scripts/logs.sh --reboot` синхронізує накопичувач і перезавантажує в Android.
- Якщо зависло: утримуйте Power близько 10 секунд. Завантажувач уже повернув слот boot Android під час старту, тож планшет повернеться в Android.
- З меню завантажувача: пункт ANDROID (`Vol-` переміщує, `Vol+` обирає) перемикає на інший слот boot, якщо в ньому є образ Android, а в `super` ще є Android.

## 2. Повністю видалити Dual-Boot HakiOS і звільнити місце

> [!WARNING]
> Це видаляє всі дані iPadOS.

1. Завантажтеся в Android.
2. Відкрийте HakiOS Installer.
3. Натисніть **Remove iPadOS**. Це видаляє розділи DSU `system_gsi` і `userdata_gsi` і повертає місце Android.
4. Видаліть HakiOS Installer, якщо він більше не потрібен.

Те саме з ПК:

```sh
adb shell su -c 'gsi_tool wipe'
adb shell su -c 'gsi_tool status'
```

## 3. Прибрати власні розділи

> [!WARNING]
> Це видаляє всі дані iPadOS і форматує `userdata` Android.

Під час встановлення скрипт зберіг на ПК початкову таблицю розділів. Переведіть планшет у fastboot (живлення + гучність вниз) і виконайте з теки HakiOS:

```sh
bash scripts/hakios-restore.sh --serial SERIAL --backup .hakios/partition-backups/SERIAL --recovery /path/to/recovery.img
```

Скрипт запустить recovery з пам'яті, поверне початкову таблицю розділів, звірить її з копією і відформатує `userdata`. Після цього Android запуститься з початковим налаштуванням. На планшеті відновлення ще не перевірено.

## 4. Повернути Android після TWRP ZIP у режимі Dual-Boot (`Vol+`)

Якщо ви прошили `hakios-nabu-twrp.zip` у режимі Dual-Boot (`Vol+`), образ boot Android збережено в `/data/media/0/hakios-android-boot<slot>-backup.img`.

### Варіант A: відновлення в TWRP / OrangeFox (без ПК)

1. Перезавантажтеся в TWRP / OrangeFox (утримуйте Гучність вгору + Живлення) і розшифруйте `/data`, якщо попросить.
2. **Install** → `hakios-restore-android-twrp.zip` → свайп. Скрипт перевіряє, що пристрій — `nabu`, перевіряє SHA-256 копії, прошиває її назад у `boot<slot>` і перевіряє записані байти.
3. Натисніть **Reboot System**, щоб запустити Android.
4. Необов’язково: відкрийте HakiOS Installer в Android і натисніть **Remove iPadOS**, щоб звільнити місце DSU.

### Варіант B: відновлення через `fastboot` з ПК

Перезавантажтеся у fastboot (Гучність вниз + Живлення) і прошийте стоковий або пропатчений Magisk образ `boot.img` Android:

```sh
fastboot getvar current-slot
fastboot flash boot_a android-boot.img   # boot_b, якщо current-slot — b
fastboot reboot
```

## 5. Повернути Android після Standalone (`Vol-`)

Standalone перезаписав `super` образом `system.img` і відформатував `userdata` як HFS+. Щоб повернути Android, треба прошити Android ROM.

> [!WARNING]
> Прошивка ROM стирає HakiOS і всі дані iPadOS.

- Стокова MIUI / HyperOS:
  1. Завантажтеся у fastboot (Гучність вниз + Живлення).
  2. Прошийте офіційну fastboot-прошивку Xiaomi Pad 5 (`nabu`) через MiFlash або скрипт прошивки `flash_all.sh` / `flash_all.bat`.
- Кастомна Android ROM (LineageOS тощо):
  1. Завантажтеся в TWRP / OrangeFox (Гучність вгору + Живлення).
  2. Відформатуйте Data (`ext4`/`f2fs`).
  3. Прошийте ZIP вашої Android ROM і `boot.img` Android, потім перезавантажтеся.

## Див. також

- [Проблеми](troubleshooting.md)
- [Прошивка через TWRP / OrangeFox](../../Documentation/twrp-flashing.md)
