# Установка HakiOS

[README](../../README.md) · [Прочтите сначала](important.md) · [Обновление](update.md) · [Удаление](uninstall.md) · [Проблемы](troubleshooting.md)

> [!WARNING]
> Только Xiaomi Pad 5 (`nabu`). Проверьте командой `adb shell getprop ro.product.device`: она должна вывести `nabu`. Приложение-установщик и TWRP ZIP отказываются работать на Pad 5 Pro (`elish`) и других планшетах. Перед началом сделайте резервную копию данных.

## Какой способ выбрать

| Способ | Android остаётся | Нужен ПК | Как запускается HakiOS | Android после перезагрузки |
|---|:-:|:-:|---|---|
| A. Dual-Boot через HakiOS Installer APK (рекомендуется) | Да | Нет | Boot HakiOS (No PC) в приложении, каждый раз | Да, автоматически |
| B. Dual-Boot с ПК (`fastboot boot`) | Да | Да | `fastboot boot boot.img` каждый раз (запуск из RAM, ничего не прошивается) | Да, автоматически |
| C. Dual-Boot через TWRP / OrangeFox ZIP (`Vol+`) | Да | Нет | При каждом включении (`boot.img` заменяет активный слот boot) | Нет: сначала верните образ boot Android |
| D. Standalone через TWRP / OrangeFox ZIP (`Vol-`) | Нет, Android стирается | Нет | При каждом включении | Только после перепрошивки Android ROM |

Все способы Dual-Boot используют Dynamic System Updates (DSU) Android. Образ системы iPadOS ложится в раздел `system_gsi`, а `/private/var` HakiOS держит на `userdata_gsi` как том HFS+. Система и данные Android не меняются. Standalone записывает образ системы в `super` и отдаёт под iPadOS весь раздел `userdata`.

В конце для разработчиков описана [ручная установка DSU](#для-разработчиков-ручная-установка-dsu) через `gsi_tool`.

## Требования

| | Dual-Boot (A, B, C) | Standalone (D) |
|---|---|---|
| Загрузчик | Разблокирован (разблокировка стирает планшет) | Разблокирован |
| Android | Android 11 или новее с рабочим DSU (`gsi_tool`) | После установки не нужен |
| Root | Да: `su` от Magisk, KernelSU и подобных (приложение выполняет `su -c id` и без root останавливается) | Нет |
| Recovery | Только для C: TWRP или OrangeFox для `nabu` | TWRP или OrangeFox для `nabu` |
| Свободное место в Android | Распакованный образ системы (приложение показывает размер), плюс выбранный размер данных iPadOS (2–512 GiB, по умолчанию 16 GiB), плюс резерв Android не меньше 5 GiB | Весь `super` и `userdata` |
| Инструменты ПК (необязательно) | [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb`, `fastboot`), `zstd`, `sha256sum` | То же, только для загрузки на ПК |

Если подключено несколько Android-устройств, добавляйте серийный номер к каждой команде: `adb -s <serial> ...` и `fastboot -s <serial> ...`. Номера показывают `adb devices` и `fastboot devices`.

## Шаг 0: загрузка, проверка, распаковка

Скачайте файлы со [страницы релизов](https://github.com/hxfuxyy/iPadOS-nabu/releases) (`latest` — текущая сборка 27.2). Берите все файлы из одного релиза.

| Файл | Для чего |
|---|---|
| `system.img.zst` или `system.img.zst.part00`, `.part01`, … | Все способы. Образ системы iPadOS 27.2 (APFS), сжатый `zstd`; делится на части по 1950 MiB, если больше лимита GitHub в 2 GiB |
| `boot.img` | A, B (и внутри TWRP ZIP для C, D). Образ boot Android с прошивкой UEFI, загрузчиком, ядром XNU и малым корневым образом |
| `hakios-installer.apk` | A (а также для создания DSU перед C) |
| `hakios-nabu-twrp.zip` | C, D. Прошивальщик 2-в-1 для recovery (`boot.img` внутри) |
| `hakios-restore-android-twrp.zip` | C. Возвращает сохранённый образ boot Android |
| `SHA256SUMS.txt` | Контрольные суммы всех файлов |

Остальные файлы (`root26-dsu.apfs`, `hakios.xnup`, `hakios.efi`) — побочные продукты сборки. `root26-dsu.apfs` уже есть внутри `boot.img`. Они вам не нужны.

Проверка, на ПК, в папке с загрузками:

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
```

Каждый скачанный файл должен показать `OK`.

Распаковка. Нужна для способов A и B; TWRP ZIP читает `.zst` и `.zst.part*` напрямую.

```sh
# один архив
zstd -d system.img.zst -o system.img
# части, соединённые по порядку
cat system.img.zst.part* | zstd -d -o system.img
```

На самом планшете то же можно сделать в Termux (`pkg install zstd`). HakiOS Installer не принимает файлы `.zst`.

## A. Dual-Boot через HakiOS Installer APK (без ПК)

### Установка

1. Скопируйте `hakios-installer.apk`, распакованный `system.img` и `boot.img` на планшет, например в `Download`.
2. Установите HakiOS Installer и откройте его. Дайте доступ root. Приложение проверяет root и то, что устройство — `nabu`.
3. Нажмите **Choose image** и выберите `system.img`. Приложение один раз читает весь файл, чтобы проверить размер и формат.
4. Ползунком задайте размер данных iPadOS (по умолчанию 16 GiB; показанный диапазон уже оставляет резерв Android).
5. Нажмите **Install iPadOS** и подтвердите. Приложение удаляет существующий DSU вместе с его данными iPadOS и передаёт образ в `gsi_tool install`. Если Android не может выделить выбранный размер, приложение пробует меньший, вплоть до 2 GiB. Не закрывайте приложение, пока оно не сообщит, что iPadOS установлена.

### Запуск HakiOS

1. В карточке **Start iPadOS** нажмите **Boot HakiOS (No PC)** и выберите `boot.img`.
2. Прочтите подтверждение и нажмите **Flash & Reboot**. Приложение:
   - проверяет заголовок `ANDROID!` и размер `boot.img`;
   - записывает его только в неактивный слот boot (`boot_b`, если Android работает из `_a`, и наоборот); ваш активный слот Android не меняется;
   - помечает этот слот как одноразовый запуск (`tries=1`, `successful=0`) в GPT, переключает загрузочный LUN UFS и перезагружает планшет.
3. Сразу после старта прошивки UEFI загрузчик HakiOS возвращает слот Android и загрузочный LUN. Поэтому любая следующая перезагрузка, сбой или удержание Power 10 секунд возвращает Android.

Повторяйте шаги 1–2 каждый раз, когда хотите запустить HakiOS.

В приложении также есть **Reboot to fastboot** (для способа B), **Check tablet-only boot** (отчёт только для чтения о слотах и разделах) и **Remove iPadOS**.

## B. Dual-Boot с ПК (`fastboot boot`)

Так `boot.img` запускается из RAM. Ничего не прошивается, Android остаётся системой по умолчанию.

### Установка образа системы в DSU

Используйте HakiOS Installer (способ A, шаги 1–5) или выполните с ПК, когда планшет в Android с root и включённой отладкой USB:

```sh
bash scripts/install-dsu.sh path/to/system.img        # или path/to/system.img.zst
```

Запускайте из копии этого репозитория. Скрипт копирует образ в `/data/local/tmp`, стирает существующий DSU, выполняет `cat image | gsi_tool install ...` от root, а затем `gsi_tool disable`, чтобы Android сам не загружал DSU. Он всегда создаёт раздел данных на 2 GiB; если нужно больше места для iPadOS, используйте приложение.

Передавайте файл образа. `scripts/install-dsu.sh` принимает также тег релиза или папку, но тогда ищет в `SHA256SUMS.txt` файлы `system27-ipad.apfs.zst*`, а релизы CI называют их `system.img.zst*`. Такой вызов сейчас завершается ошибкой "no system image entries".

### Запуск

```sh
adb reboot bootloader          # или "Reboot to fastboot" в приложении, или Громкость вниз + Питание
fastboot boot boot.img
```

`bash scripts/boot.sh boot.img` делает оба шага.

### Необязательно: HakiOS при каждом включении

Можно записать `boot.img` в активный слот. Это заменяет образ boot Android, поэтому сначала сохраните его:

```sh
adb shell getprop ro.boot.slot_suffix                     # _a или _b
adb shell su -c 'dd if=/dev/block/by-name/boot_a of=/sdcard/android-boot_a.img'
adb pull /sdcard/android-boot_a.img
adb reboot bootloader
fastboot flash boot_a boot.img                            # boot_b, если суффикс _b
fastboot reboot
```

Чтобы вернуться, прошейте сохранённый образ: `fastboot flash boot_a android-boot_a.img`.

## C. Dual-Boot через TWRP / OrangeFox ZIP (`Vol+`)

`boot.img` записывается в активный слот boot, поэтому планшет запускает HakiOS при каждом включении. Образ boot Android сначала сохраняется.

1. DSU должен уже существовать. Создайте его один раз из Android приложением (способ A) или `scripts/install-dsu.sh` (способ B). ZIP может создать новый DSU сам только тогда, когда в recovery есть рабочий `gsi_tool`; иначе он лишь обновляет существующий на месте.
2. Скопируйте `hakios-nabu-twrp.zip`, `hakios-restore-android-twrp.zip` и образ системы (`system.img.zst.part*`, `system.img.zst` или `system.img`) в `Download` на планшете.
3. Перезагрузитесь в TWRP / OrangeFox и расшифруйте `/data`, когда попросит. Это нужно для DSU и для резервной копии boot.
4. **Install** → `hakios-nabu-twrp.zip` → свайп. Когда спросит, нажмите `Vol+` (Dual-Boot). Без нажатия ZIP выбирает Dual-Boot.
5. ZIP проверяет устройство, проверяет `boot.img`, находит образ системы и проверяет его заголовок APFS, обновляет образ системы DSU, если новый помещается (данные iPadOS в `userdata_gsi` остаются). Он сохраняет образ boot Android в `/data/media/0/hakios-android-boot<slot>-backup.img` (существующая копия никогда не перезаписывается), записывает `boot.img` и считывает его обратно, чтобы сравнить SHA-256.
6. **Reboot System**.

Если DSU нет или `/data` зашифрован, ZIP предлагает прошить только `boot.img` (когда DSU уже есть) или останавливается, ничего не записав.

Чтобы вернуть Android, прошейте в recovery `hakios-restore-android-twrp.zip`; см. [Удаление](uninstall.md).

## D. Standalone через TWRP / OrangeFox ZIP (`Vol-`)

> [!CAUTION]
> Это стирает Android и всё во внутренней памяти, включая скопированные туда файлы. Возврат к Android требует полной прошивки ROM. Сначала сделайте резервную копию.

1. Положите `hakios-nabu-twrp.zip` и образ системы (`system.img.zst.part*`, `system.img.zst` или `system.img`) на планшет: в `Download`, на SD-карту (`/external_sd`) или USB-накопитель (`/usb_otg`).
2. Перезагрузитесь в TWRP / OrangeFox. Расшифруйте `/data`, если файлы во внутренней памяти.
3. **Install** → `hakios-nabu-twrp.zip` → свайп. Нажмите `Vol-` (Standalone).
4. ZIP находит образ, проверяет его заголовок APFS и то, что он помещается в `super`. Нажмите `Vol-` ещё раз для подтверждения или `Vol+` для отмены. До этого момента ничего не записывается.
5. Он записывает образ в `super`. При новой установке затем обнуляет первые 16 MiB `userdata`; на существующем Standalone спрашивает (`Vol+` сохраняет данные iPadOS, `Vol-` стирает их). Записывает `boot.img` в активный слот и проверяет его.
6. **Reboot System**. При первом запуске загрузчик находит систему APFS в `super` и форматирует весь раздел `userdata` как том данных HFS+.

## Первый запуск

Загрузчик показывает знак HakiOS и меню на 3 секунды. `Vol-` перемещает, `Vol+` выбирает. Без нажатия запускается HakiOS.

| Пункт | Действие |
|---|---|
| HAKIOS | Обычный запуск |
| RESET DATA | Спрашивает подтверждение (`Vol+` стирает, `Vol-` возвращает назад), форматирует том данных пустым и запускает |
| CHARGING | Экран зарядки |
| FASTBOOT | Остаётся в fastboot загрузчика (`xnuloader`) |
| POWER OFF | Выключает |
| ANDROID | Виден только тогда, когда в другом слоте boot есть образ Android, а в `super` — разделы Android: переключает на этот слот и перезапускает |

- С релизным `boot.img` (`dsudata=auto ufs_write=1 hfs=1`) загрузчик при первом запуске форматирует пустой `userdata_gsi` как HFS+. Вручную ничего задавать не нужно.
- Ниже 15 % заряда, или когда планшет включило зарядное устройство, загрузчик показывает экран зарядки. `Vol+` запускает HakiOS.
- Выключайте планшет ползунком выключения iPadOS. Частые жёсткие выключения могут повредить том данных.

## Обновление и удаление

- Новый релиз с сохранением данных iPadOS: [Обновление](update.md).
- Возврат к Android или удаление HakiOS: [Удаление](uninstall.md).

## Проблемы при установке

| Признак | Причина и что делать |
|---|---|
| Приложение: "Root is needed", или `gsi_tool` пишет, что нужен root | Дайте root приложению HakiOS Installer в Magisk / KernelSU. С ПК запускайте `gsi_tool` через `su -c`. |
| Приложение не принимает образ | Выберите распакованный `system.img`, а не `.zst`. Размер должен быть кратен 4096 байтам. |
| Не хватает места | Уменьшите размер данных или освободите место в Android. Должны поместиться образ, не меньше 2 GiB данных и резерв Android. |
| `gsi_tool install` не работает с путём к файлу | Из-за SELinux gsid не может открыть ваш файл. Передайте его через pipe из root-оболочки: `cat image \| gsi_tool install ...`, как делают приложение и `scripts/install-dsu.sh`. |
| Чёрный экран или зависание после Boot HakiOS / `fastboot boot` | Удерживайте Power около 10 с, чтобы вернуться в Android. Проверьте, что `boot.img` и образ системы из одного релиза, снимите лог (`fastboot oem lastlog` при следующем запуске HakiOS или `bash scripts/logs.sh --log`) и сообщите о проблеме. |
| Циклическая перезагрузка после TWRP ZIP (`Vol+`) | Загрузитесь в recovery (Громкость вверх + Питание) и прошейте `hakios-restore-android-twrp.zip`. |
| Останавливается в меню или зависает без тома данных | Выберите в меню RESET DATA. Стираются только данные iPadOS. |
| Неверный `dsudata_id` (только с собственным `boot.img` в явном режиме) | Лог загрузчика показывает `writable=0`. Id меняется каждый раз, когда DSU стирают, переустанавливают или меняют его размер; вычислите его заново (см. ниже). Релизный `boot.img` использует `dsudata=auto` и id не требует. |
| TWRP: "system image not found" / "invalid APFS magic" | Расшифруйте `/data`, положите части в `Download` рядом с ZIP и проверьте, что все файлы `.part` полные (`SHA256SUMS.txt`). |
| TWRP: "zstd is required" | В recovery нет `zstd`. Распакуйте в `system.img` на ПК и скопируйте его. |

Подробнее в разделе [Проблемы](troubleshooting.md).

## Для разработчиков: ручная установка DSU

Это то, что делают приложение и `scripts/install-dsu.sh`, в виде команд для root-оболочки на планшете.

> [!WARNING]
> Это заменяет существующий DSU и удаляет его данные iPadOS.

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

`--userdata-size` — размер тома данных iPadOS в байтах (здесь 24 GiB). `gsi_tool disable` не даёт Android самому загружать DSU.

Явный режим данных. Релизный `boot.img` использует `dsudata=auto`. Собственный `boot.img` может вместо этого привязать том данных к одной установке DSU через `dsudata=1 ufs_write=1 dsudata_id=HASH`. `HASH` вычисляется из метаданных LP активного слота (имя слота в `/metadata/gsi/dsu/active`, обычно `dsu`):

```sh
adb exec-out su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata' > lp_metadata
python3 tools/dsudata-lp-id.py lp_metadata          # выводит dsudata_id=...
```

В этом режиме загрузчик не форматирует том. Первый запуск нового DSU требует ещё `hfs_wipe_damaged=1`, чтобы ядро создало пустой том HFS+. Затем соберите образ снова без этого аргумента, потому что он также заменил бы повреждённый том. Аргументы загрузки добавляются через `darwin/tools/mk-hakios-img.py --boot-arg ...`. См. [Сборка из исходников](building.md), [Том данных DSU](../../Documentation/dsudata.md) и [Аргументы загрузки](../../Documentation/boot-args.md).

`darwin/tools/darwin-write.py` пишет в отдельный для каждого устройства раздел `darwin`, описание которого хранится вне репозитория. Это инструмент разработчика, а не способ установки.
