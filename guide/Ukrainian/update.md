# Оновлення iPadOS без втрати даних

[← Встановлення](install.md) · [Головна](README.md) · [Видалення та відкат →](uninstall.md)

Ви можете оновити **HakiOS (iPadOS 18.6.2)** до новішого релізу, зберігши всі встановлені програми, фотографії, файли та налаштування.

> [!IMPORTANT]
> **Завжди оновлюйте пару файлів з одного й того самого релізу!**
> Новий `system.img` має використовувати відповідний йому `boot.img` (або `hakios-nabu-twrp.zip`) із того самого релізу [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2). Змішування старого ядра з новим образом системи може спричинити збої завантаження.

---

## Підготовка файлів

Завантажте оновлені файли з релізу, перевірте SHA-256 і розпакуйте `system.img.zst`:

```sh
sha256sum -c SHA256SUMS.txt

# Якщо один файл:
zstd -d system.img.zst -o system.img

# Якщо розбито на .part00, .part01, ...:
cat system.img.zst.part* | zstd -d -o system.img
```

---

## Оновлення в режимі Dual-Boot (DSU)

### Спосіб 1: Через HakiOS Installer APK (без ПК — рекомендовано)

1. Перезавантажтеся в Android (вимкніть планшет через інтерфейс iPadOS і увімкніть знову).
2. Скопіюйте нові `system.img`, `boot.img` (та оновлений `hakios-installer.apk`, якщо він змінився) на планшет.
3. Відкрийте **HakiOS Installer** в Android.
4. Натисніть **Update system (keep data)** *(Оновити систему зі збереженням даних)* і оберіть новий `system.img`.
   - Установник замінить лише системний образ `system_gsi`, не торкаючись вашого розділу даних `userdata_gsi`.
5. Оберіть новий `boot.img` і натисніть **Boot HakiOS**.

> [!WARNING]
> **Не натискайте «Install iPadOS»** для оновлення! Кнопка **Install iPadOS** створює DSU наново та стирає наявний розділ даних `userdata_gsi`. Використовуйте саме **Update system (keep data)**.

### Спосіб 2: Через ПК (`adb`)

Якщо ви оновлюєте DSU з комп’ютера, передайте прапорець `--update`, щоб оновити `system_gsi` на місці без очищення `userdata_gsi`:

```sh
bash scripts/install-dsu.sh --update ./release-files
bash scripts/boot.sh boot.img
```

### Спосіб 3: Якщо у вас прошит постійний `boot` через TWRP (`Vol+`)

1. Оновіть `system.img` у DSU через **HakiOS Installer** (кнопка **Update system (keep data)**) або `scripts/install-dsu.sh --update`.
2. Завантажтеся у **TWRP / OrangeFox** та прошийте новий `hakios-nabu-twrp.zip`, обравши **`Vol+` (Dual-Boot)**.
   - Існуючий бекап Android `boot` у `/data/media/0/hakios-android-boot<slot>-backup.img` **не буде перезаписано** — скрипт виявить його та залишить недоторканим.
3. Натисніть **Reboot System**.

---

## Оновлення в режимі Standalone (`Vol-`)

2-в-1 інсталятор TWRP вміє автоматично розпізнавати вже встановлений HFS+ розділ даних `userdata` і зберігати ваші дані під час оновлення!

1. Покладіть новий розпакований `system.img` та новий `hakios-nabu-twrp.zip` на USB OTG, SD-карту або в `/sdcard/Download/` (якщо доступно з TWRP).
2. Завантажтеся у **TWRP / OrangeFox** (затисніть **Гучність Вгору + Живлення**).
3. Натисніть **Install**, оберіть `hakios-nabu-twrp.zip` і підтвердіть прошивку.
4. Оберіть режим **Standalone (`Vol-`)** і підтвердіть ще раз натисканням **`Vol-`**.
5. Після прошивки `system.img` у `super` скрипт перевірить `userdata`, знайде наявний том **HFS+** (`H+` за зміщенням 1024) і запитає, що робити з даними:
   - Натисніть **`Vol+`** — **зберегти існуючі програми, фото та дані iPadOS** *(рекомендовано для оновлення)*.
   - *(Натискання `Vol-` зітре `userdata` для чистої інсталяції.)*
6. Скрипт прошьє новий `boot.img`, перевірить SHA-256 і завершить оновлення.
7. Натисніть **Reboot System**.
