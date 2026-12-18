[`⬅️ На главную`](README.md) &nbsp; [`📋 Требования`](important.md) &nbsp; [`🔄 Обновление`](update.md) &nbsp; [`🗑️ Удаление`](uninstall.md) &nbsp; [`🔧 Проблемы`](troubleshooting.md)

# Установка iPadOS 27.2 на Xiaomi Pad 5

> [!WARNING]
> **Только Xiaomi Pad 5 (`nabu`).** Проверьте командой `adb shell getprop ro.product.device` (должно быть `nabu`). Pad 5 Pro (`elish`) и другие планшеты отклоняются и приложением, и TWRP ZIP. Перед началом сделайте резервную копию данных.

---

## Какой способ выбрать?

| Способ | Android остаётся? | Нужен ПК? | Как запускается HakiOS | После перезагрузки |
|---|:-:|:-:|---|---|
| **A. Dual-Boot через HakiOS Installer APK** *(рекомендуется)* | Да | Нет | Кнопка **Boot HakiOS (No PC)** в приложении, каждый раз | Android, автоматически |
| **B. Dual-Boot с ПК** (`fastboot boot`) | Да | Да | `fastboot boot boot.img`, каждый раз (запуск из RAM, ничего не прошивается) | Android, автоматически |
| **C. Dual-Boot через TWRP / OrangeFox ZIP** (`Vol+`) | Да | Нет | При каждом включении (`boot.img` заменяет активный слот `boot`) | HakiOS: сначала верните образ `boot` Android |
| **D. Standalone через TWRP / OrangeFox ZIP** (`Vol-`) | **Нет, Android стирается** | Нет | При каждом включении | Android только после перепрошивки ROM |

Все варианты Dual-Boot используют **Dynamic System Updates (DSU)** Android: образ системы iPadOS лежит в разделе `system_gsi`, а `/private/var` HakiOS хранит на `userdata_gsi` как том HFS+. Система и данные Android не меняются. Standalone записывает образ системы в `super` и отдаёт под iPadOS весь раздел `userdata`.

Для разработчиков в конце описана [ручная установка DSU](#для-разработчиков-ручная-установка-dsu) через `gsi_tool`.

---

## Требования

| | Dual-Boot (A, B, C) | Standalone (D) |
|---|---|---|
| Загрузчик | Разблокирован (разблокировка стирает планшет) | Разблокирован |
| Android | Android 11 или новее с рабочим DSU (`gsi_tool`) | После установки не нужен |
| Root | Да: `su` от Magisk, KernelSU и т. п. (приложение выполняет `su -c id` и без root не работает) | Нет |
| Recovery | Только для C: TWRP или OrangeFox для `nabu` | TWRP или OrangeFox для `nabu` |
| Свободное место в Android | Распакованный образ системы (приложение показывает размер) **плюс** выбранный размер данных iPadOS (2–512 GiB, по умолчанию 16 GiB) **плюс** резерв Android не меньше 5 GiB | Весь `super` и `userdata` |
| Инструменты ПК (необязательно) | [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb`, `fastboot`), `zstd`, `sha256sum` | То же, только для скачивания на ПК |

> [!NOTE]
> Если подключено несколько устройств, добавляйте серийный номер к каждой команде: `adb -s <serial> ...` и `fastboot -s <serial> ...`. Номера показывают `adb devices` и `fastboot devices`.

---

## Шаг 0. Скачивание, проверка хэшей и распаковка

Скачайте файлы со **[страницы Releases](https://github.com/hxfuxyy/iPadOS-nabu/releases)** этого репозитория (`latest` — текущая сборка 27.2). Все файлы берите из **одного** релиза.

| Файл | Для чего |
|---|---|
| `system.img.zst` или `system.img.zst.part00`, `.part01`, … | Все способы: образ системы iPadOS 27.2 (APFS), сжатый `zstd`; делится на части по 1950 MiB, если больше лимита GitHub 2 GiB |
| `boot.img` | A, B (и внутри TWRP ZIP для C, D): образ `boot` с UEFI, загрузчиком, ядром XNU и малым корневым образом |
| `hakios-installer.apk` | A (и для создания DSU перед C) |
| `hakios-nabu-twrp.zip` | C, D: установщик 2-в-1 для recovery (`boot.img` внутри) |
| `hakios-restore-android-twrp.zip` | C: возвращает сохранённый образ `boot` Android |
| `SHA256SUMS.txt` | Контрольные суммы всех файлов |

Остальные файлы (`root26-dsu.apfs`, `hakios.xnup`, `hakios.efi`) — побочные продукты сборки; `root26-dsu.apfs` уже есть внутри `boot.img`. Пользователям они не нужны.

**Проверка** (на ПК, в папке со скачанными файлами):

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
```

Каждый скачанный файл должен показать `OK`.

**Распаковка** (нужна для A и B; TWRP ZIP читает `.zst` и `.zst.part*` напрямую):

```sh
# один архив
zstd -d system.img.zst -o system.img
# части, склеенные по порядку
cat system.img.zst.part* | zstd -d -o system.img
```

На самом планшете то же можно сделать в Termux (`pkg install zstd`). HakiOS Installer **не** принимает файлы `.zst`.

---

## A. Dual-Boot через HakiOS Installer APK (без ПК)

### Установка

1. Скопируйте на планшет `hakios-installer.apk`, распакованный `system.img` и `boot.img` (например, в `Download`).
2. Установите и откройте **HakiOS Installer**. Выдайте root. Приложение проверяет root и то, что устройство — `nabu`.
3. Нажмите **Choose image** и выберите `system.img`. Приложение один раз читает весь файл, чтобы проверить размер и формат.
4. Ползунком выберите размер данных iPadOS (по умолчанию 16 GiB; показанный диапазон уже оставляет резерв для Android).
5. Нажмите **Install iPadOS** и подтвердите. Приложение удаляет имеющийся DSU (вместе с данными iPadOS) и передаёт образ в `gsi_tool install`. Если Android не может выделить выбранный размер, приложение пробует меньший, вплоть до 2 GiB. Не закрывайте приложение, пока оно не сообщит об успешной установке.

### Запуск HakiOS

1. В карточке **Start iPadOS** нажмите **Boot HakiOS (No PC)** и выберите `boot.img`.
2. Прочитайте подтверждение и нажмите **Flash & Reboot**. Приложение:
   - проверяет заголовок `ANDROID!` и размер `boot.img`;
   - записывает его только в **неактивный** слот (`boot_b`, когда Android работает с `_a`, и наоборот); активный слот Android не меняется;
   - помечает этот слот как одноразовый (`tries=1`, `successful=0`) в GPT, переключает загрузочный LUN UFS и перезагружает планшет.
3. Сразу после старта UEFI загрузчик HakiOS возвращает слот Android и LUN. Поэтому любая следующая перезагрузка, сбой или удержание Power 10 секунд возвращает Android.

Повторяйте шаги 1–2 каждый раз, когда хотите запустить HakiOS.

Также в приложении есть **Reboot to fastboot** (для способа B), **Check tablet-only boot** (отчёт только для чтения о слотах и разделах) и **Remove iPadOS**.

---

## B. Dual-Boot с ПК (`fastboot boot`)

`boot.img` запускается из RAM. Ничего не прошивается, Android остаётся основной системой.

### Установка образа системы в DSU

Через **HakiOS Installer** (способ A, шаги 1–5) или с ПК, когда планшет в Android с root и включённой отладкой по USB:

```sh
bash scripts/install-dsu.sh path/to/system.img        # или path/to/system.img.zst
```

Скрипт (запускается из копии этого репозитория) загружает образ в `/data/local/tmp`, стирает имеющийся DSU, выполняет от root `cat image | gsi_tool install ...`, а затем `gsi_tool disable`, чтобы Android не пытался сам загрузить DSU. Он всегда создаёт раздел данных на **2 GiB**; если нужно больше места для iPadOS, используйте приложение.

> [!NOTE]
> Передавайте **файл** образа. `scripts/install-dsu.sh` принимает также тег релиза или папку, но ищет в `SHA256SUMS.txt` файлы `system27-ipad.apfs.zst*`, а релизы CI называют их `system.img.zst*`, поэтому такая форма сейчас завершается ошибкой «no system image entries».

### Запуск

```sh
adb reboot bootloader          # или «Reboot to fastboot» в приложении, или Громкость вниз + Питание
fastboot boot boot.img
```

`bash scripts/boot.sh boot.img` делает оба шага.

### Необязательно: запуск HakiOS при каждом включении

Можно записать `boot.img` в активный слот. Это **заменяет образ `boot` Android**, поэтому сначала сохраните его:

```sh
adb shell getprop ro.boot.slot_suffix                     # _a или _b
adb shell su -c 'dd if=/dev/block/by-name/boot_a of=/sdcard/android-boot_a.img'
adb pull /sdcard/android-boot_a.img
adb reboot bootloader
fastboot flash boot_a boot.img                            # boot_b, если суффикс _b
fastboot reboot
```

Чтобы вернуться, прошейте сохранённый образ: `fastboot flash boot_a android-boot_a.img`.

---

## C. Dual-Boot через TWRP / OrangeFox ZIP (`Vol+`)

`boot.img` записывается в **активный** слот, так что планшет запускает HakiOS при каждом включении. Образ `boot` Android сначала сохраняется.

1. DSU уже должен существовать. Создайте его один раз из Android через приложение (способ A) или `scripts/install-dsu.sh` (способ B). Сам ZIP может создать новый DSU, только если в recovery работает `gsi_tool`; иначе он может лишь обновить имеющийся на месте.
2. Скопируйте в `Download` на планшете `hakios-nabu-twrp.zip`, `hakios-restore-android-twrp.zip` и образ системы (`system.img.zst.part*`, `system.img.zst` или `system.img`).
3. Перезагрузитесь в TWRP / OrangeFox и **расшифруйте `/data`**, когда попросит (нужно для DSU и резервной копии `boot`).
4. **Install** → `hakios-nabu-twrp.zip` → свайп. На запрос нажмите **`Vol+`** (Dual-Boot). Без нажатия клавиш ZIP выбирает Dual-Boot.
5. ZIP проверяет устройство, контрольную сумму `boot.img`, находит образ системы и проверяет его заголовок APFS, обновляет образ системы в DSU, если новый помещается (данные iPadOS в `userdata_gsi` сохраняются), сохраняет образ `boot` Android в `/data/media/0/hakios-android-boot<slot>-backup.img` (имеющаяся копия никогда не перезаписывается), записывает `boot.img` и перечитывает его для сравнения SHA-256.
6. **Reboot System.**

Если DSU нет или `/data` зашифрован, ZIP предлагает прошить только `boot.img` (когда DSU уже есть) или останавливается, ничего не записав.

Вернуть Android: прошейте `hakios-restore-android-twrp.zip` в recovery, см. [Удаление](uninstall.md).

---

## D. Standalone через TWRP / OrangeFox ZIP (`Vol-`)

> [!CAUTION]
> **Это стирает Android и всё во внутренней памяти**, включая скопированные туда файлы. Возврат на Android требует полной прошивки ROM. Сначала сделайте резервную копию.

1. Положите `hakios-nabu-twrp.zip` и образ системы (`system.img.zst.part*`, `system.img.zst` или `system.img`) на планшет: в `Download`, на SD-карту (`/external_sd`) или USB-накопитель (`/usb_otg`).
2. Перезагрузитесь в TWRP / OrangeFox; расшифруйте `/data`, если файлы во внутренней памяти.
3. **Install** → `hakios-nabu-twrp.zip` → свайп. Нажмите **`Vol-`** (Standalone).
4. ZIP находит образ, проверяет заголовок APFS и то, что образ помещается в `super`. Нажмите **`Vol-`** ещё раз для подтверждения (или `Vol+` для отмены; до этого момента ничего не записывается).
5. Образ записывается в `super`; затем для новой установки обнуляются первые 16 MiB `userdata` (для имеющейся Standalone-установки ZIP спрашивает: `Vol+` сохраняет данные iPadOS, `Vol-` стирает), `boot.img` записывается в активный слот и проверяется.
6. **Reboot System.** При первом запуске загрузчик находит систему APFS в `super` и форматирует весь `userdata` как том данных HFS+.

---

## Первый запуск

- Загрузчик показывает знак HakiOS и **меню** на 3 секунды. **Vol-** перемещает, **Vol+** выбирает; без нажатий стартует HakiOS.

  | Пункт | Действие |
  |---|---|
  | HAKIOS | Обычный запуск |
  | RESET DATA | После подтверждения (**Vol+** стирает, **Vol-** назад) форматирует том данных и запускает систему |
  | CHARGING | Экран зарядки |
  | FASTBOOT | Остаётся в fastboot загрузчика (`xnuloader`) |
  | POWER OFF | Выключает планшет |
  | ANDROID | Только когда другой слот содержит образ `boot` Android, а `super` — разделы Android: переключает слот и перезапускает |

- С релизным `boot.img` (`dsudata=auto ufs_write=1 hfs=1`) пустой `userdata_gsi` форматирует как HFS+ сам загрузчик при первом запуске; вручную ничего задавать не нужно.
- Если заряд ниже 15 % или планшет включён зарядкой, загрузчик показывает экран зарядки; **Vol+** запускает HakiOS.
- Выключайте планшет ползунком выключения iPadOS. Повторные жёсткие выключения могут повредить том данных.

---

## Обновление и удаление

- Новый релиз с сохранением данных iPadOS: [Обновление](update.md).
- Возврат на Android или удаление HakiOS: [Удаление](uninstall.md). DSU можно убрать и с ПК: `adb shell su -c 'gsi_tool wipe'`.

---

## Проблемы при установке

| Симптом | Причина и решение |
|---|---|
| **Приложение: «Root is needed»** или `gsi_tool` требует root | Выдайте root HakiOS Installer в Magisk / KernelSU. С ПК запускайте `gsi_tool` через `su -c`. |
| **Приложение не принимает образ** | Выберите распакованный `system.img`, а не `.zst`. Размер должен быть кратен 4096 байтам. |
| **Не хватает места** | Уменьшите размер данных или освободите место в Android. Должны поместиться образ, не меньше 2 GiB данных и резерв Android. |
| **`gsi_tool install` падает, когда ему дают путь к файлу** | Из-за SELinux gsid не может открыть ваш файл. Передавайте его через канал из root-оболочки: `cat image \| gsi_tool install ...`, как делают приложение и `scripts/install-dsu.sh`. |
| **Чёрный экран или зависание после «Boot HakiOS» / `fastboot boot`** | Удерживайте Power ~10 с — вернётесь в Android. Проверьте, что `boot.img` и образ системы из одного релиза, снимите лог (`fastboot oem lastlog` при следующем запуске HakiOS или `bash scripts/logs.sh --log`) и сообщите о проблеме. |
| **Циклическая перезагрузка после TWRP ZIP (`Vol+`)** | Войдите в recovery (Громкость вверх + Питание) и прошейте `hakios-restore-android-twrp.zip`. |
| **Остановка без тома данных** | Выберите RESET DATA в меню загрузчика (стирает только данные iPadOS). |
| **Неверный `dsudata_id`** (только с самостоятельно собранным `boot.img` в явном режиме) | В логе загрузчика `writable=0`. Идентификатор меняется каждый раз, когда DSU стирают, переустанавливают или меняют размер; вычислите его заново (см. ниже). Релизный `boot.img` использует `dsudata=auto` и идентификатор не требует. |
| **TWRP: «system image not found» / «invalid APFS magic»** | Расшифруйте `/data`, положите части в `Download` рядом с ZIP и убедитесь, что все файлы `.part` целы (проверьте `SHA256SUMS.txt`). |
| **TWRP: «zstd is required»** | В recovery нет `zstd`. Распакуйте `system.img` на ПК и скопируйте его. |

Подробнее — в разделе [Проблемы и FAQ](troubleshooting.md).

---

## Для разработчиков: ручная установка DSU

Это то же, что делают приложение и `scripts/install-dsu.sh`, в root-оболочке на планшете. Имеющийся DSU и данные iPadOS будут заменены.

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

`--userdata-size` — размер тома данных iPadOS в байтах (здесь 24 GiB). `gsi_tool disable` не даёт Android самому загрузить DSU.

**Явный режим данных.** Релизный `boot.img` использует `dsudata=auto`. Самостоятельно собранный `boot.img` может вместо этого привязать том данных к одной установке DSU: `dsudata=1 ufs_write=1 dsudata_id=HASH`. `HASH` вычисляется из LP-метаданных активного слота (имя слота — в `/metadata/gsi/dsu/active`, обычно `dsu`):

```sh
adb exec-out su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata' > lp_metadata
python3 tools/dsudata-lp-id.py lp_metadata          # выводит dsudata_id=...
```

В этом режиме загрузчик не форматирует том, поэтому **первый** запуск нового DSU требует ещё и `hfs_wipe_damaged=1`, что позволяет ядру создать пустой том HFS+; затем соберите образ без него, так как он заменил бы и повреждённый том. Аргументы добавляются через `darwin/tools/mk-hakios-img.py --boot-arg ...`; см. [Сборка из исходников](building.md), [Том данных DSU](../../Documentation/dsudata.md) и [Аргументы загрузки](../../Documentation/boot-args.md).

`darwin/tools/darwin-write.py` пишет в отдельный для каждого устройства раздел `darwin`, описание которого хранится вне репозитория. Это инструмент разработки, а не способ установки.
