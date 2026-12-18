# Покрокове встановлення iPadOS 27.2

[← Статус заліза](status.md) · [Головна](README.md) · [Оновлення →](update.md) · [Видалення →](uninstall.md) · [Проблеми →](troubleshooting.md)

> [!WARNING]
> **Лише Xiaomi Pad 5 (`nabu`).** Перевірте командою `adb shell getprop ro.product.device` (має бути `nabu`). Pad 5 Pro (`elish`) та інші планшети відхиляються і застосунком, і TWRP ZIP. Перед початком зробіть резервну копію даних.

---

## Який спосіб обрати?

| Спосіб | Android лишається? | Потрібен ПК? | Як запускається HakiOS | Після перезавантаження |
|---|:-:|:-:|---|---|
| **A. Dual-Boot через HakiOS Installer APK** *(рекомендовано)* | Так | Ні | Кнопка **Boot HakiOS (No PC)** у застосунку, щоразу | Android, автоматично |
| **B. Dual-Boot з ПК** (`fastboot boot`) | Так | Так | `fastboot boot boot.img`, щоразу (запуск із RAM, нічого не прошивається) | Android, автоматично |
| **C. Dual-Boot через TWRP / OrangeFox ZIP** (`Vol+`) | Так | Ні | При кожному увімкненні (`boot.img` замінює активний слот `boot`) | HakiOS: спершу поверніть образ `boot` Android |
| **D. Standalone через TWRP / OrangeFox ZIP** (`Vol-`) | **Ні, Android стирається** | Ні | При кожному увімкненні | Android лише після перепрошивки ROM |

Усі варіанти Dual-Boot використовують **Dynamic System Updates (DSU)** Android: образ системи iPadOS лежить у розділі `system_gsi`, а `/private/var` HakiOS тримає на `userdata_gsi` як том HFS+. Система й дані Android не змінюються. Standalone записує образ системи в `super` і віддає під iPadOS увесь розділ `userdata`.

Для розробників наприкінці є [ручне встановлення DSU](#для-розробників-ручне-встановлення-dsu) через `gsi_tool`.

---

## Вимоги

| | Dual-Boot (A, B, C) | Standalone (D) |
|---|---|---|
| Бутлоадер | Розблокований (розблокування стирає планшет) | Розблокований |
| Android | Android 11 або новіший із робочим DSU (`gsi_tool`) | Після встановлення не потрібен |
| Root | Так: `su` від Magisk, KernelSU тощо (застосунок виконує `su -c id` і без root не працює) | Ні |
| Recovery | Лише для C: TWRP або OrangeFox для `nabu` | TWRP або OrangeFox для `nabu` |
| Вільне місце в Android | Розпакований образ системи (застосунок показує розмір) **плюс** обраний розмір даних iPadOS (2–512 GiB, типово 16 GiB) **плюс** резерв Android щонайменше 5 GiB | Увесь `super` і `userdata` |
| Інструменти ПК (необов’язково) | [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb`, `fastboot`), `zstd`, `sha256sum` | Те саме, лише для завантаження на ПК |

> [!NOTE]
> Якщо підключено кілька пристроїв, додавайте серійний номер до кожної команди: `adb -s <serial> ...` і `fastboot -s <serial> ...`. Номери показують `adb devices` і `fastboot devices`.

---

## Крок 0: Завантаження, перевірка SHA-256 та розпаковка

Завантажте файли зі **[сторінки Releases](https://github.com/hxfuxyy/iPadOS-nabu/releases)** цього репозиторію (`latest` — поточна збірка 27.2). Усі файли беріть з **одного** релізу.

| Файл | Для чого |
|---|---|
| `system.img.zst` або `system.img.zst.part00`, `.part01`, … | Усі способи: образ системи iPadOS 27.2 (APFS), стиснутий `zstd`; ділиться на частини по 1950 MiB, якщо більший за ліміт GitHub 2 GiB |
| `boot.img` | A, B (і всередині TWRP ZIP для C, D): образ `boot` з UEFI, завантажувачем, ядром XNU і малим кореневим образом |
| `hakios-installer.apk` | A (і для створення DSU перед C) |
| `hakios-nabu-twrp.zip` | C, D: 2-в-1 інсталятор для recovery (`boot.img` усередині) |
| `hakios-restore-android-twrp.zip` | C: повертає збережений образ `boot` Android |
| `SHA256SUMS.txt` | Контрольні суми всіх файлів |

Інші файли (`root26-dsu.apfs`, `hakios.xnup`, `hakios.efi`) — побічні продукти збірки; `root26-dsu.apfs` уже є всередині `boot.img`. Користувачам вони не потрібні.

**Перевірка** (на ПК, у теці із завантаженими файлами):

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
```

Кожен завантажений файл має показати `OK`.

**Розпаковка** (потрібна для A і B; TWRP ZIP читає `.zst` і `.zst.part*` напряму):

```sh
# один архів
zstd -d system.img.zst -o system.img
# частини, з’єднані по порядку
cat system.img.zst.part* | zstd -d -o system.img
```

На самому планшеті те саме можна зробити в Termux (`pkg install zstd`). HakiOS Installer **не** приймає файли `.zst`.

---

## A. Dual-Boot через HakiOS Installer APK (без ПК)

### Встановлення

1. Скопіюйте на планшет `hakios-installer.apk`, розпакований `system.img` і `boot.img` (наприклад, у `Download`).
2. Встановіть і відкрийте **HakiOS Installer**. Надайте root. Застосунок перевіряє root і те, що пристрій — `nabu`.
3. Натисніть **Choose image** і виберіть `system.img`. Застосунок один раз читає весь файл, щоб перевірити розмір і формат.
4. Повзунком оберіть розмір даних iPadOS (типово 16 GiB; показаний діапазон уже залишає резерв для Android).
5. Натисніть **Install iPadOS** і підтвердіть. Застосунок видаляє наявний DSU (разом із даними iPadOS) і передає образ у `gsi_tool install`. Якщо Android не може виділити обраний розмір, застосунок пробує менший, аж до 2 GiB. Не закривайте застосунок, доки він не повідомить про успішне встановлення.

### Запуск HakiOS

1. У картці **Start iPadOS** натисніть **Boot HakiOS (No PC)** і виберіть `boot.img`.
2. Прочитайте підтвердження й натисніть **Flash & Reboot**. Застосунок:
   - перевіряє заголовок `ANDROID!` і розмір `boot.img`;
   - записує його лише в **неактивний** слот (`boot_b`, коли Android працює з `_a`, і навпаки); активний слот Android не змінюється;
   - позначає цей слот як одноразовий (`tries=1`, `successful=0`) у GPT, перемикає завантажувальний LUN UFS і перезавантажує планшет.
3. Одразу після старту UEFI завантажувач HakiOS повертає слот Android і LUN. Тому будь-яке наступне перезавантаження, збій чи утримання Power 10 секунд повертає Android.

Повторюйте кроки 1–2 щоразу, коли хочете запустити HakiOS.

Також у застосунку є **Reboot to fastboot** (для способу B), **Check tablet-only boot** (звіт лише для читання про слоти й розділи) і **Remove iPadOS**.

---

## B. Dual-Boot з ПК (`fastboot boot`)

`boot.img` запускається з RAM. Нічого не прошивається, Android лишається основною системою.

### Встановлення образу системи в DSU

Через **HakiOS Installer** (спосіб A, кроки 1–5) або з ПК, коли планшет в Android із root і ввімкненим налагодженням USB:

```sh
bash scripts/install-dsu.sh path/to/system.img        # або path/to/system.img.zst
```

Скрипт (запускається з копії цього репозиторію) завантажує образ у `/data/local/tmp`, стирає наявний DSU, виконує від root `cat image | gsi_tool install ...`, а потім `gsi_tool disable`, щоб Android не намагався сам завантажити DSU. Він завжди створює розділ даних на **2 GiB**; якщо потрібно більше місця для iPadOS, використовуйте застосунок.

> [!NOTE]
> Передавайте **файл** образу. `scripts/install-dsu.sh` приймає також тег релізу чи теку, але шукає в `SHA256SUMS.txt` файли `system27-ipad.apfs.zst*`, тоді як релізи CI називають їх `system.img.zst*`, тож така форма зараз завершується помилкою «no system image entries».

### Запуск

```sh
adb reboot bootloader          # або «Reboot to fastboot» у застосунку, або Гучність вниз + Живлення
fastboot boot boot.img
```

`bash scripts/boot.sh boot.img` робить обидва кроки.

### Необов’язково: запуск HakiOS при кожному увімкненні

Можна записати `boot.img` в активний слот. Це **замінює образ `boot` Android**, тож спершу збережіть його:

```sh
adb shell getprop ro.boot.slot_suffix                     # _a або _b
adb shell su -c 'dd if=/dev/block/by-name/boot_a of=/sdcard/android-boot_a.img'
adb pull /sdcard/android-boot_a.img
adb reboot bootloader
fastboot flash boot_a boot.img                            # boot_b, якщо суфікс _b
fastboot reboot
```

Щоб повернутися, прошийте збережений образ: `fastboot flash boot_a android-boot_a.img`.

---

## C. Dual-Boot через TWRP / OrangeFox ZIP (`Vol+`)

`boot.img` записується в **активний** слот, тож планшет запускає HakiOS при кожному увімкненні. Образ `boot` Android спершу зберігається.

1. DSU має вже існувати. Створіть його один раз з Android через застосунок (спосіб A) або `scripts/install-dsu.sh` (спосіб B). Сам ZIP може створити новий DSU лише тоді, коли в recovery працює `gsi_tool`; інакше він може тільки оновити наявний на місці.
2. Скопіюйте в `Download` на планшеті `hakios-nabu-twrp.zip`, `hakios-restore-android-twrp.zip` та образ системи (`system.img.zst.part*`, `system.img.zst` або `system.img`).
3. Перезавантажтеся в TWRP / OrangeFox і **розшифруйте `/data`**, коли попросить (потрібно для DSU і для резервної копії `boot`).
4. **Install** → `hakios-nabu-twrp.zip` → свайп. На запит натисніть **`Vol+`** (Dual-Boot). Без натискання клавіш ZIP обирає Dual-Boot.
5. ZIP перевіряє пристрій, контрольну суму `boot.img`, знаходить образ системи й перевіряє його заголовок APFS, оновлює образ системи в DSU, якщо новий поміщається (дані iPadOS у `userdata_gsi` зберігаються), зберігає образ `boot` Android у `/data/media/0/hakios-android-boot<slot>-backup.img` (наявна копія ніколи не перезаписується), записує `boot.img` і перечитує його для порівняння SHA-256.
6. **Reboot System.**

Якщо DSU немає або `/data` зашифровано, ZIP пропонує прошити лише `boot.img` (коли DSU вже існує) або зупиняється, нічого не записавши.

Повернути Android: прошийте `hakios-restore-android-twrp.zip` у recovery, див. [Видалення](uninstall.md).

---

## D. Standalone через TWRP / OrangeFox ZIP (`Vol-`)

> [!CAUTION]
> **Це стирає Android і все у внутрішній пам’яті**, зокрема скопійовані туди файли. Повернення на Android потребує повної прошивки ROM. Спершу зробіть резервну копію.

1. Покладіть `hakios-nabu-twrp.zip` і образ системи (`system.img.zst.part*`, `system.img.zst` або `system.img`) на планшет: у `Download`, на SD-карту (`/external_sd`) або USB-накопичувач (`/usb_otg`).
2. Перезавантажтеся в TWRP / OrangeFox; розшифруйте `/data`, якщо файли у внутрішній пам’яті.
3. **Install** → `hakios-nabu-twrp.zip` → свайп. Натисніть **`Vol-`** (Standalone).
4. ZIP знаходить образ, перевіряє заголовок APFS і те, що образ поміщається в `super`. Натисніть **`Vol-`** ще раз для підтвердження (або `Vol+` для скасування; до цього моменту нічого не записується).
5. Образ записується в `super`; далі для нової інсталяції обнуляються перші 16 MiB `userdata` (для наявної Standalone-інсталяції ZIP питає: `Vol+` зберігає дані iPadOS, `Vol-` стирає), `boot.img` записується в активний слот і перевіряється.
6. **Reboot System.** Під час першого запуску завантажувач знаходить систему APFS у `super` і форматує весь `userdata` як том даних HFS+.

---

## Перший запуск

- Завантажувач показує знак HakiOS і **меню** на 3 секунди. **Vol-** переміщує, **Vol+** обирає; без натискань стартує HakiOS.

  | Пункт | Дія |
  |---|---|
  | HAKIOS | Звичайний запуск |
  | RESET DATA | Після підтвердження (**Vol+** стирає, **Vol-** назад) форматує том даних і запускає систему |
  | CHARGING | Екран зарядки |
  | FASTBOOT | Лишається у fastboot завантажувача (`xnuloader`) |
  | POWER OFF | Вимикає планшет |
  | ANDROID | Лише коли інший слот містить образ `boot` Android, а `super` — розділи Android: перемикає слот і перезапускає |

- З релізним `boot.img` (`dsudata=auto ufs_write=1 hfs=1`) порожній `userdata_gsi` форматує як HFS+ сам завантажувач під час першого запуску; вручну нічого задавати не треба.
- Якщо заряд нижче 15 % або планшет увімкнуто зарядкою, завантажувач показує екран зарядки; **Vol+** запускає HakiOS.
- Вимикайте планшет повзунком вимкнення iPadOS. Повторні жорсткі вимкнення можуть пошкодити том даних.

---

## Оновлення та видалення

- Новий реліз зі збереженням даних iPadOS: [Оновлення](update.md).
- Повернення на Android або видалення HakiOS: [Видалення](uninstall.md). DSU також можна прибрати з ПК: `adb shell su -c 'gsi_tool wipe'`.

---

## Проблеми під час встановлення

| Симптом | Причина та рішення |
|---|---|
| **Застосунок: «Root is needed»** або `gsi_tool` вимагає root | Надайте root HakiOS Installer у Magisk / KernelSU. З ПК запускайте `gsi_tool` через `su -c`. |
| **Застосунок не приймає образ** | Виберіть розпакований `system.img`, а не `.zst`. Розмір має бути кратним 4096 байтам. |
| **Не вистачає місця** | Зменште розмір даних або звільніть місце в Android. Мають поміститися образ, щонайменше 2 GiB даних і резерв Android. |
| **`gsi_tool install` падає, коли йому дають шлях до файлу** | Через SELinux gsid не може відкрити ваш файл. Передавайте його через канал із root-оболонки: `cat image \| gsi_tool install ...`, як роблять застосунок і `scripts/install-dsu.sh`. |
| **Чорний екран або зависання після «Boot HakiOS» / `fastboot boot`** | Утримуйте Power ~10 с — повернетеся в Android. Перевірте, що `boot.img` і образ системи з одного релізу, зберіть лог (`fastboot oem lastlog` під час наступного запуску HakiOS або `bash scripts/logs.sh --log`) і повідомте про проблему. |
| **Циклічне перезавантаження після TWRP ZIP (`Vol+`)** | Увійдіть у recovery (Гучність вгору + Живлення) і прошийте `hakios-restore-android-twrp.zip`. |
| **Зупинка без тому даних** | Оберіть RESET DATA в меню завантажувача (стирає лише дані iPadOS). |
| **Неправильний `dsudata_id`** (лише з власноруч зібраним `boot.img` у явному режимі) | У лозі завантажувача `writable=0`. Ідентифікатор змінюється щоразу, коли DSU стирають, перевстановлюють або змінюють розмір; обчисліть його знову (див. нижче). Релізний `boot.img` використовує `dsudata=auto` і не потребує ідентифікатора. |
| **TWRP: «system image not found» / «invalid APFS magic»** | Розшифруйте `/data`, покладіть частини в `Download` поруч із ZIP і переконайтеся, що всі файли `.part` повні (перевірте `SHA256SUMS.txt`). |
| **TWRP: «zstd is required»** | У recovery немає `zstd`. Розпакуйте `system.img` на ПК і скопіюйте його. |

Більше — у розділі [Проблеми та FAQ](troubleshooting.md).

---

## Для розробників: ручне встановлення DSU

Це те саме, що роблять застосунок і `scripts/install-dsu.sh`, у root-оболонці на планшеті. Наявний DSU і дані iPadOS буде замінено.

```sh
adb push system.img /data/local/tmp/hakios.img
adb shell
su
SIZE=$(stat -c %s /data/local/tmp/hakios.img)
gsi_tool status | grep -q '^installed' && gsi_tool wipe
cat /data/local/tmp/hakios.img | gsi_tool install --no-reboot --gsi-size $SIZE --userdata-size $((24*1024*1024*1024))
gsi_tool disable
gsi_tool status
rm /data/local/tmp/hakios.img
```

`--userdata-size` — розмір тому даних iPadOS у байтах (тут 24 GiB). `gsi_tool disable` не дає Android самому завантажити DSU.

**Явний режим даних.** Релізний `boot.img` використовує `dsudata=auto`. Власноруч зібраний `boot.img` може натомість прив’язати том даних до однієї інсталяції DSU: `dsudata=1 ufs_write=1 dsudata_id=HASH`. `HASH` обчислюється з LP-метаданих активного слота (назва слота — у `/metadata/gsi/dsu/active`, зазвичай `dsu`):

```sh
adb exec-out su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata' > lp_metadata
python3 tools/dsudata-lp-id.py lp_metadata          # виводить dsudata_id=...
```

У цьому режимі завантажувач не форматує том, тому **перший** запуск нового DSU потребує ще й `hfs_wipe_damaged=1`, що дозволяє ядру створити порожній том HFS+; потім зберіть образ без нього, бо він також замінив би пошкоджений том. Аргументи додаються через `darwin/tools/mk-hakios-img.py --boot-arg ...`; див. [Збірка з вихідного коду](building.md), [Том даних DSU](../../Documentation/dsudata.md) і [Аргументи завантаження](../../Documentation/boot-args.md).

`darwin/tools/darwin-write.py` пише в окремий для кожного пристрою розділ `darwin`, опис якого зберігається поза репозиторієм. Це інструмент розробки, а не спосіб встановлення.
