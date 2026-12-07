# Видалення HakiOS та повернення на Android

[← Оновлення](update.md) · [Головна](README.md) · [Вирішення проблем →](troubleshooting.md)

Порядок дій залежить від того, яким способом ви встановлювали HakiOS.

---

## 1. Повернення в Android із Dual-Boot (одноразовий запуск APK або `fastboot boot`)

Якщо ви запускали HakiOS через **HakiOS Installer APK** або `fastboot boot`, ваш Android залишився повністю недоторканим:

- **З інтерфейсу iPadOS:** просто вимкніть планшет стандартним повзунком вимкнення iPadOS. HakiOS коректно синхронізує файлову систему, вимкне планшет за ~15 секунд, і наступне увімкнення завантажить Android.
- **З комп’ютера (по USB):**
  ```sh
  bash scripts/logs.sh --reboot
  ```
- **Якщо планшет завис:** затисніть кнопку **Живлення на ~10 секунд** для примусового перезавантаження — завантажувач UEFI вже повернув активний слот Android на старті, тому планшет одразу завантажиться в Android.

### Повне видалення файлів iPadOS (DSU) в Android

Щоб звільнити пам’ять, яку займають `system_gsi` та `userdata_gsi`:

1. Завантажтеся в Android.
2. Відкрийте **HakiOS Installer**.
3. Натисніть **Remove iPadOS** *(Видалити iPadOS)*.

Програма повністю видалить системний образ DSU та розділ даних iPadOS і поверне весь простір Android.

---

## 2. Повернення в Android із Dual-Boot TWRP (`Vol+`) — через `hakios-restore-android-twrp.zip`

Якщо ви прошивали `hakios-nabu-twrp.zip` у режимі **Dual-Boot (`Vol+`)**, інсталятор автоматично створив резервну копію вашого Android `boot` за шляхом `/data/media/0/hakios-android-boot<slot>-backup.img`.

### Варіант A: Відновлення в 1 дотик у TWRP / OrangeFox (без ПК)

1. Перезавантажтеся у **TWRP / OrangeFox** (затисніть **Гучність Вгору + Живлення**) та розшифруйте `/data`, якщо рекавері запросить PIN/пароль.
2. Натисніть **Install**, оберіть **`hakios-restore-android-twrp.zip`** і зробіть свайп для підтвердження.
   - Скрипт перевірить, що це `nabu`, звірить SHA-256 резервної копії, відновить оригінальний `boot<slot>` і виконає перевірку записаних даних.
3. Натисніть **Reboot System** — планшет завантажиться в Android.
4. За бажанням відкрийте **HakiOS Installer** в Android і натисніть **Remove iPadOS**, щоб видалити DSU і звільнити місце.

### Варіант B: Відновлення через `fastboot` (з ПК)

Якщо у вас немає `hakios-restore-android-twrp.zip` або ви прошивали `boot_a` вручну через `fastboot`:

1. Переведіть планшет у режим **Fastboot** (затисніть **Гучність Вниз + Живлення**).
2. Дізнайтеся поточний активний слот і прошийте ваш стоковий або Magisk-патчений `boot.img` від Android:
   ```sh
   fastboot getvar current-slot
   fastboot flash boot_a android-boot.img   # використовуйте boot_b, якщо current-slot = b
   fastboot reboot
   ```

---

## 3. Повернення на Android із режиму Standalone (`Vol-`)

> [!WARNING]
> У режимі **Standalone** розділ `super` перезаписано образом iPadOS, а `userdata` відформатовано в HFS+. Тому для повернення на Android необхідно прошити Android ROM заново.

### Варіант A: Стокова прошивка MIUI / HyperOS (через Fastboot)

1. Завантажте офіційну **Fastboot-прошивку** для **Xiaomi Pad 5 (`nabu`)**.
2. Переведіть планшет у режим **Fastboot** (затисніть **Гучність Вниз + Живлення**).
3. Прошийте її за допомогою **MiFlash** (на Windows, обравши **clean all** — **НЕ обирайте clean all and lock**, якщо хочете залишити завантажувач розблокованим!) або запустіть скрипт `flash_all.sh` / `flash_all.bat` із теки прошивки.

### Варіант B: Кастомний Android ROM (LineageOS тощо) через TWRP / OrangeFox

1. Завантажтеся у **TWRP / OrangeFox** (затисніть **Гучність Вгору + Живлення**).
2. Перейдіть у **Wipe → Format Data**, введіть `yes` і підтвердіть (це поверне `userdata` з HFS+ назад у `ext4`/`f2fs`).
3. Прошийте ZIP вашого Android ROM та відповідний Android `boot.img`.
4. Натисніть **Reboot System**.
