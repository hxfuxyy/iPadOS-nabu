# Встановлення HakiOS

[README](../../README.md) · [Прочитайте спершу](important.md) · [Оновлення](update.md) · [Видалення](uninstall.md) · [Проблеми](troubleshooting.md)

> [!WARNING]
> Лише Xiaomi Pad 5 (`nabu`). Перевірте командою `adb shell getprop ro.product.device`: вона має вивести `nabu`. Застосунок-інсталятор і TWRP ZIP відмовляються працювати на Pad 5 Pro (`elish`) та інших планшетах. Перед початком зробіть резервну копію даних.

## Який спосіб обрати

| Спосіб | Android лишається | Потрібен ПК | Як запускається HakiOS | Android після перезавантаження |
|---|:-:|:-:|---|---|
| A. Dual-Boot через HakiOS Installer APK (рекомендовано) | Так | Ні | Boot HakiOS (No PC) у застосунку, щоразу | Так, автоматично |
| B. Dual-Boot з ПК (`fastboot boot`) | Так | Так | `fastboot boot boot.img` щоразу (запуск із RAM, нічого не прошивається) | Так, автоматично |
| C. Dual-Boot через TWRP / OrangeFox ZIP (`Vol+`) | Так | Ні | При кожному увімкненні (`boot.img` замінює активний слот boot) | Ні: спершу поверніть образ boot Android |
| D. Standalone через TWRP / OrangeFox ZIP (`Vol-`) | Ні, Android стирається | Ні | При кожному увімкненні | Лише після перепрошивки Android ROM |

Усі способи Dual-Boot використовують Dynamic System Updates (DSU) Android. Образ системи iPadOS лягає в розділ `system_gsi`, а `/private/var` HakiOS тримає на `userdata_gsi` як том HFS+. Система й дані Android не змінюються. Standalone записує образ системи в `super` і віддає під iPadOS увесь розділ `userdata`.

Наприкінці для розробників описано [ручне встановлення DSU](#для-розробників-ручне-встановлення-dsu) через `gsi_tool`.

## Вимоги

| | Dual-Boot (A, B, C) | Standalone (D) |
|---|---|---|
| Бутлоадер | Розблокований (розблокування стирає планшет) | Розблокований |
| Android | Android 11 або новіший із робочим DSU (`gsi_tool`) | Після встановлення не потрібен |
| Root | Так: `su` від Magisk, KernelSU тощо (застосунок виконує `su -c id` і без root зупиняється) | Ні |
| Recovery | Лише для C: TWRP або OrangeFox для `nabu` | TWRP або OrangeFox для `nabu` |
| Вільне місце в Android | Розпакований образ системи (застосунок показує розмір), плюс обраний розмір даних iPadOS (2–512 GiB, типово 16 GiB), плюс резерв Android щонайменше 5 GiB | Увесь `super` і `userdata` |
| Інструменти ПК (необов’язково) | [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb`, `fastboot`), `zstd`, `sha256sum` | Те саме, лише для завантаження на ПК |

Якщо підключено кілька Android-пристроїв, додавайте серійний номер до кожної команди: `adb -s <serial> ...` і `fastboot -s <serial> ...`. Номери показують `adb devices` і `fastboot devices`.

## Крок 0: завантаження, перевірка, розпакування

Завантажте файли зі [сторінки релізів](https://github.com/hxfuxyy/iPadOS-nabu/releases) (`latest` — поточна збірка 27.2). Беріть усі файли з одного релізу.

| Файл | Для чого |
|---|---|
| `system.img.zst` або `system.img.zst.part00`, `.part01`, … | Усі способи. Образ системи iPadOS 27.2 (APFS), стиснутий `zstd`; ділиться на частини по 1950 MiB, якщо більший за ліміт GitHub у 2 GiB |
| `boot.img` | A, B (і всередині TWRP ZIP для C, D). Образ boot Android з прошивкою UEFI, завантажувачем, ядром XNU і малим кореневим образом |
| `hakios-installer.apk` | A (а також для створення DSU перед C) |
| `hakios-nabu-twrp.zip` | C, D. Прошивальник 2-в-1 для recovery (`boot.img` усередині) |
| `hakios-restore-android-twrp.zip` | C. Повертає збережений образ boot Android |
| `SHA256SUMS.txt` | Контрольні суми всіх файлів |

Інші файли (`root26-dsu.apfs`, `hakios.xnup`, `hakios.efi`) — побічні продукти збірки. `root26-dsu.apfs` уже є всередині `boot.img`. Вони вам не потрібні.

Перевірка, на ПК, у теці із завантаженнями:

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
```

Кожен завантажений файл має показати `OK`.

Розпакування. Потрібне для способів A і B; TWRP ZIP читає `.zst` і `.zst.part*` напряму.

```sh
# один архів
zstd -d system.img.zst -o system.img
# частини, з'єднані по порядку
cat system.img.zst.part* | zstd -d -o system.img
```

На самому планшеті те саме можна зробити в Termux (`pkg install zstd`). HakiOS Installer не приймає файли `.zst`.

## A. Dual-Boot через HakiOS Installer APK (без ПК)

### Встановлення

1. Скопіюйте `hakios-installer.apk`, розпакований `system.img` і `boot.img` на планшет, наприклад у `Download`.
2. Встановіть HakiOS Installer і відкрийте його. Дайте доступ root. Застосунок перевіряє root і те, що пристрій — `nabu`.
3. Натисніть **Choose image** і виберіть `system.img`. Застосунок один раз читає весь файл, щоб перевірити розмір і формат.
4. Повзунком задайте розмір даних iPadOS (типово 16 GiB; показаний діапазон уже лишає резерв Android).
5. Натисніть **Install iPadOS** і підтвердьте. Застосунок видаляє наявний DSU разом із його даними iPadOS і передає образ у `gsi_tool install`. Якщо Android не може виділити обраний розмір, застосунок пробує менший, аж до 2 GiB. Не закривайте застосунок, доки він не повідомить, що iPadOS встановлено.

### Запуск HakiOS

1. У картці **Start iPadOS** натисніть **Boot HakiOS (No PC)** і виберіть `boot.img`.
2. Прочитайте підтвердження і натисніть **Flash & Reboot**. Застосунок:
   - перевіряє заголовок `ANDROID!` і розмір `boot.img`;
   - записує його лише в неактивний слот boot (`boot_b`, якщо Android працює з `_a`, і навпаки); ваш активний слот Android не змінюється;
   - позначає цей слот як одноразовий запуск (`tries=1`, `successful=0`) у GPT, перемикає завантажувальний LUN UFS і перезавантажує планшет.
3. Одразу після старту прошивки UEFI завантажувач HakiOS повертає слот Android і завантажувальний LUN. Тож будь-яке наступне перезавантаження, збій або утримання Power 10 секунд повертає Android.

Повторюйте кроки 1–2 щоразу, коли хочете запустити HakiOS.

У застосунку також є **Reboot to fastboot** (для способу B), **Check tablet-only boot** (звіт лише для читання про слоти й розділи) і **Remove iPadOS**.

## B. Dual-Boot з ПК (`fastboot boot`)

Так `boot.img` запускається з RAM. Нічого не прошивається, Android лишається типовою системою.

### Встановлення образу системи в DSU

Скористайтеся HakiOS Installer (спосіб A, кроки 1–5) або виконайте з ПК, коли планшет у Android з root і ввімкненим налагодженням USB:

```sh
bash scripts/install-dsu.sh path/to/system.img        # або path/to/system.img.zst
```

Запускайте з копії цього репозиторію. Скрипт копіює образ у `/data/local/tmp`, стирає наявний DSU, виконує `cat image | gsi_tool install ...` від root, а потім `gsi_tool disable`, щоб Android сам не завантажував DSU. Він завжди створює розділ даних на 2 GiB; якщо потрібно більше місця для iPadOS, використовуйте застосунок.

Передавайте файл образу. `scripts/install-dsu.sh` приймає також тег релізу або теку, але тоді шукає в `SHA256SUMS.txt` файли `system27-ipad.apfs.zst*`, а релізи CI називають їх `system.img.zst*`. Такий виклик зараз завершується помилкою "no system image entries".

### Запуск

```sh
adb reboot bootloader          # або "Reboot to fastboot" у застосунку, або Гучність вниз + Живлення
fastboot boot boot.img
```

`bash scripts/boot.sh boot.img` робить обидва кроки.

### Необов’язково: HakiOS при кожному увімкненні

Можна записати `boot.img` в активний слот. Це замінює образ boot Android, тому спершу збережіть його:

```sh
adb shell getprop ro.boot.slot_suffix                     # _a або _b
adb shell su -c 'dd if=/dev/block/by-name/boot_a of=/sdcard/android-boot_a.img'
adb pull /sdcard/android-boot_a.img
adb reboot bootloader
fastboot flash boot_a boot.img                            # boot_b, якщо суфікс _b
fastboot reboot
```

Щоб повернутися, прошийте збережений образ: `fastboot flash boot_a android-boot_a.img`.

## C. Dual-Boot через TWRP / OrangeFox ZIP (`Vol+`)

`boot.img` записується в активний слот boot, тож планшет запускає HakiOS при кожному увімкненні. Образ boot Android спершу зберігається.

1. DSU має вже існувати. Створіть його один раз з Android застосунком (спосіб A) або `scripts/install-dsu.sh` (спосіб B). ZIP може створити новий DSU сам лише тоді, коли в recovery є робочий `gsi_tool`; інакше він лише оновлює наявний на місці.
2. Скопіюйте `hakios-nabu-twrp.zip`, `hakios-restore-android-twrp.zip` і образ системи (`system.img.zst.part*`, `system.img.zst` або `system.img`) у `Download` на планшеті.
3. Перезавантажтеся в TWRP / OrangeFox і розшифруйте `/data`, коли попросить. Це потрібно для DSU і для резервної копії boot.
4. **Install** → `hakios-nabu-twrp.zip` → свайп. Коли спитає, натисніть `Vol+` (Dual-Boot). Без натискання ZIP обирає Dual-Boot.
5. ZIP перевіряє пристрій, перевіряє `boot.img`, знаходить образ системи і перевіряє його заголовок APFS, оновлює образ системи DSU, якщо новий вміщується (дані iPadOS у `userdata_gsi` лишаються). Він зберігає образ boot Android у `/data/media/0/hakios-android-boot<slot>-backup.img` (наявна копія ніколи не перезаписується), записує `boot.img` і зчитує його назад, щоб порівняти SHA-256.
6. **Reboot System**.

Якщо DSU немає або `/data` зашифровано, ZIP пропонує прошити лише `boot.img` (коли DSU вже є) або зупиняється, нічого не записавши.

Щоб повернути Android, прошийте в recovery `hakios-restore-android-twrp.zip`; див. [Видалення](uninstall.md).

## D. Standalone через TWRP / OrangeFox ZIP (`Vol-`)

> [!CAUTION]
> Це стирає Android і все на внутрішній пам’яті, включно зі скопійованими туди файлами. Повернення до Android потребує повної прошивки ROM. Спершу зробіть резервну копію.

1. Покладіть `hakios-nabu-twrp.zip` і образ системи (`system.img.zst.part*`, `system.img.zst` або `system.img`) на планшет: у `Download`, на SD-карту (`/external_sd`) або USB-накопичувач (`/usb_otg`).
2. Перезавантажтеся в TWRP / OrangeFox. Розшифруйте `/data`, якщо файли на внутрішній пам’яті.
3. **Install** → `hakios-nabu-twrp.zip` → свайп. Натисніть `Vol-` (Standalone).
4. ZIP знаходить образ, перевіряє його заголовок APFS і те, що він вміщується в `super`. Натисніть `Vol-` ще раз для підтвердження або `Vol+` для скасування. До цього моменту нічого не записується.
5. Він записує образ у `super`. При новому встановленні потім обнуляє перші 16 MiB `userdata`; на наявному Standalone питає (`Vol+` зберігає дані iPadOS, `Vol-` стирає їх). Записує `boot.img` в активний слот і перевіряє його.
6. **Reboot System**. При першому запуску завантажувач знаходить систему APFS у `super` і форматує весь розділ `userdata` як том даних HFS+.

## Перший запуск

Завантажувач показує знак HakiOS і меню на 3 секунди. `Vol-` переміщує, `Vol+` обирає. Без натискання запускається HakiOS.

| Пункт | Дія |
|---|---|
| HAKIOS | Звичайний запуск |
| RESET DATA | Питає підтвердження (`Vol+` стирає, `Vol-` повертає назад), форматує том даних порожнім і запускає |
| CHARGING | Екран заряджання |
| FASTBOOT | Лишається у fastboot завантажувача (`xnuloader`) |
| POWER OFF | Вимикає |
| ANDROID | Видно лише тоді, коли в іншому слоті boot є образ Android, а в `super` — розділи Android: перемикає на цей слот і перезапускає |

- З релізним `boot.img` (`dsudata=auto ufs_write=1 hfs=1`) завантажувач при першому запуску форматує порожній `userdata_gsi` як HFS+. Вручну нічого задавати не треба.
- Нижче 15 % заряду, або коли планшет увімкнув зарядний пристрій, завантажувач показує екран заряджання. `Vol+` запускає HakiOS.
- Вимикайте планшет повзунком вимкнення iPadOS. Часті жорсткі вимкнення можуть пошкодити том даних.

## Оновлення і видалення

- Новий реліз зі збереженням даних iPadOS: [Оновлення](update.md).
- Повернення до Android або видалення HakiOS: [Видалення](uninstall.md).

## Проблеми під час встановлення

| Ознака | Причина і що робити |
|---|---|
| Застосунок: "Root is needed", або `gsi_tool` каже, що потрібен root | Дайте root застосунку HakiOS Installer у Magisk / KernelSU. З ПК запускайте `gsi_tool` через `su -c`. |
| Застосунок не приймає образ | Виберіть розпакований `system.img`, а не `.zst`. Розмір має бути кратним 4096 байтам. |
| Не вистачає місця | Зменште розмір даних або звільніть місце в Android. Мають вміститися образ, щонайменше 2 GiB даних і резерв Android. |
| `gsi_tool install` не працює зі шляхом до файлу | Через SELinux gsid не може відкрити ваш файл. Передайте його через pipe з root-оболонки: `cat image \| gsi_tool install ...`, як роблять застосунок і `scripts/install-dsu.sh`. |
| Чорний екран або зависання після Boot HakiOS / `fastboot boot` | Утримуйте Power близько 10 с, щоб повернутися в Android. Перевірте, що `boot.img` і образ системи з одного релізу, зніміть лог (`fastboot oem lastlog` при наступному запуску HakiOS або `bash scripts/logs.sh --log`) і повідомте про проблему. |
| Циклічне перезавантаження після TWRP ZIP (`Vol+`) | Завантажтеся в recovery (Гучність вгору + Живлення) і прошийте `hakios-restore-android-twrp.zip`. |
| Зупиняється в меню або зависає без тому даних | Виберіть у меню RESET DATA. Стираються лише дані iPadOS. |
| Неправильний `dsudata_id` (лише з власним `boot.img` у явному режимі) | Лог завантажувача показує `writable=0`. Id змінюється щоразу, коли DSU стирають, перевстановлюють або змінюють його розмір; обчисліть його знову (див. нижче). Релізний `boot.img` використовує `dsudata=auto` і id не потребує. |
| TWRP: "system image not found" / "invalid APFS magic" | Розшифруйте `/data`, покладіть частини в `Download` поруч із ZIP і перевірте, що всі файли `.part` повні (`SHA256SUMS.txt`). |
| TWRP: "zstd is required" | У recovery немає `zstd`. Розпакуйте в `system.img` на ПК і скопіюйте його. |

Більше в розділі [Проблеми](troubleshooting.md).

## Для розробників: ручне встановлення DSU

Це те, що роблять застосунок і `scripts/install-dsu.sh`, у вигляді команд для root-оболонки на планшеті.

> [!WARNING]
> Це замінює наявний DSU і видаляє його дані iPadOS.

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

`--userdata-size` — розмір тому даних iPadOS у байтах (тут 24 GiB). `gsi_tool disable` не дає Android самому завантажувати DSU.

Явний режим даних. Релізний `boot.img` використовує `dsudata=auto`. Власний `boot.img` може натомість прив’язати том даних до однієї інсталяції DSU через `dsudata=1 ufs_write=1 dsudata_id=HASH`. `HASH` обчислюється з метаданих LP активного слота (назва слота в `/metadata/gsi/dsu/active`, зазвичай `dsu`):

```sh
adb exec-out su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata' > lp_metadata
python3 tools/dsudata-lp-id.py lp_metadata          # виводить dsudata_id=...
```

У цьому режимі завантажувач не форматує том. Перший запуск нового DSU потребує ще `hfs_wipe_damaged=1`, щоб ядро створило порожній том HFS+. Потім зберіть образ знову без цього аргументу, бо він також замінив би пошкоджений том. Аргументи завантаження додаються через `darwin/tools/mk-hakios-img.py --boot-arg ...`. Див. [Збірка з вихідного коду](building.md), [Том даних DSU](../../Documentation/dsudata.md) і [Аргументи завантаження](../../Documentation/boot-args.md).

`darwin/tools/darwin-write.py` пише в окремий для кожного пристрою розділ `darwin`, опис якого зберігається поза репозиторієм. Це інструмент розробника, а не спосіб встановлення.
