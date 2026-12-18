# Оновлення HakiOS

[README](../../README.md) · [Встановлення](install.md) · [Видалення](uninstall.md)

Новіший реліз HakiOS `27.2` можна встановити поверх старого. Програми, фото, твіки й налаштування iPadOS лишаються.

> [!IMPORTANT]
> Беріть `system.img` і `boot.img` (або `hakios-nabu-twrp.zip`) з одного [релізу](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest). Ядро й образ системи з різних релізів можуть не завантажитися.

Спершу перевірте й розпакуйте нові файли:

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
zstd -d system.img.zst -o system.img
# або, якщо образ поділено на частини:
cat system.img.zst.part* | zstd -d -o system.img
```

## Спосіб 1: Dual-Boot (HakiOS Installer APK)

1. Вимкніть iPadOS (або перезавантажте), щоб повернутися в Android.
2. Скопіюйте новий розпакований `system.img` і відповідний `boot.img` на планшет, наприклад у `/sdcard/Download/`.
3. Якщо в релізі є новіший `hakios-installer.apk`, встановіть його поверх старого застосунку.
4. Відкрийте HakiOS Installer, натисніть **Update system (keep data)** і виберіть новий `system.img`. Це замінює `system_gsi` на місці й не чіпає розділ HFS+ `userdata_gsi`.
5. Виберіть новий `boot.img` і натисніть **Boot HakiOS**.

> [!WARNING]
> Не натискайте **Install iPadOS** для оновлення. Ця кнопка видаляє наявний DSU разом із даними iPadOS.

### З ПК

Планшет у Android з root, новий `system.img` (або `system.img.zst`) на ПК:

```sh
bash scripts/install-dsu.sh --update system.img
fastboot boot boot.img     # після adb reboot bootloader, або Boot HakiOS у застосунку
```

`--update` записує новий образ у наявні екстенти `system_gsi` і зберігає `userdata_gsi`. І `--update`, і **Update system (keep data)** вимагають, щоб новий образ був не більшим за поточний `system_gsi`. Якщо він більший, доведеться перевстановлювати, а перевстановлення стирає дані iPadOS.

Якщо ви запускаєте Dual-Boot при кожному увімкненні через TWRP ZIP, а не одноразовим запуском із застосунку: після оновлення `system.img` прошийте новий `hakios-nabu-twrp.zip` у TWRP і натисніть `Vol+` (Dual-Boot). Наявна резервна копія boot Android зберігається й ніколи не перезаписується.

## Спосіб 2: Standalone (TWRP / OrangeFox)

На наявному Standalone (`super` плюс HFS+ `userdata`) `hakios-nabu-twrp.zip` знаходить розділ даних HFS+ і питає, чи зберегти його.

1. Скопіюйте новий `hakios-nabu-twrp.zip` і розпакований `system.img` у `/sdcard/Download/` (або на USB-накопичувач чи SD-карту).
2. Перезавантажтеся в TWRP / OrangeFox (Гучність вгору + Живлення).
3. **Install** → `hakios-nabu-twrp.zip` → свайп.
4. Натисніть `Vol-` для Standalone, потім ще раз `Vol-`, щоб підтвердити запис у `super`.
5. Коли інсталятор знайде наявний HFS+ `userdata` і спитає:
   - натисніть `Vol+`, щоб зберегти програми й дані iPadOS (для оновлення саме так);
   - натискайте `Vol-`, лише якщо хочете стерти `userdata`.

   > [!WARNING]
   > `Vol-` на цьому кроці стирає всі дані iPadOS.
6. Дочекайтеся перевірки SHA-256 записаного `boot.img` і натисніть **Reboot System**.

## Див. також

- [Проблеми](troubleshooting.md)
- [Видалення і повернення Android](uninstall.md)
