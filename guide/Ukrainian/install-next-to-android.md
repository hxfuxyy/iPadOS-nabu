# Поруч з Android

[⬅️ Вибрати інший спосіб](install.md)

> [!TIP]
> **Не хочете вводити все руками?** Цей скрипт сам зробить усі кроки нижче й спитає, що потрібно:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

## Що потрібно

- Планшет: розблокований бутлоадер, root через Magisk або KernelSU, увімкнене налагодження USB
- ПК з Linux, `adb` і `fastboot`, приблизно 50 ГБ вільного місця, або [Windows 10/11](windows.md)

## 1. Зберіть файли

Пройдіть інструкцію [**`🛠️ Збірка`**](building.md). Наприкінці в `~/hakios/out` будуть два файли:

- `system18-ipad.apfs` — сама iPadOS
- `hakios.img` — те, що її запускає

## 2. Підготуйте термінал

Команди призначені для `bash`. Виконуйте блоки по черзі в одному терміналі. Спершу запустіть його:

```sh
bash
```

Увімкніть планшет в Android, підключіть і виконайте:

```sh
cd ~/hakios
SIZE=$(stat -c %s out/system18-ipad.apfs)
```

Перевірте планшет:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

Перша відповідь має бути `nabu`, друга має починатися з `uid=0(root)`. Якщо Magisk спитає, дозвольте root. У KernelSU дозвольте його для **Shell** у застосунку.

## 3. Скопіюйте iPadOS на планшет

```sh
adb push out/system18-ipad.apfs /data/local/tmp/hakios.img
```

## 4. Встановіть її

Тут iPadOS отримує 24 ГБ під дані. Замініть `24`, якщо хочете інший розмір, але лишіть для Android щонайменше 5 ГБ.

> [!WARNING]
> Це стирає iPadOS, встановлену цим способом раніше.

```sh
adb shell "su -c 'gsi_tool wipe'"
adb shell "su -c 'cat /data/local/tmp/hakios.img | gsi_tool install --no-reboot --gsi-size $SIZE --userdata-size $((24*1024*1024*1024))'"
```

Приберіть зайве й перевірте. Остання команда має вивести `installed`:

```sh
adb shell "su -c 'rm /data/local/tmp/hakios.img'"
adb shell "su -c 'gsi_tool disable'"
adb shell "su -c 'gsi_tool status'"
```

## 5. Зробіть boot-образи

Вони підходять лише до цього встановлення, тож після перевстановлення зробіть їх знову:

```sh
adb exec-out "su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata'" > .hakios/lp_metadata
ID=$(python3 tools/dsudata-lp-id.py .hakios/lp_metadata | grep -m1 dsudata_id)
PACK="python3 darwin/tools/mk-hakios-img.py --identity $(cat build/nabu-identity) --kernel .hakios/xnu/BUILD/obj/mach.development.bcm2837 --root .hakios/ios/root26-dsu.apfs --boot-arg dsudata=1 --boot-arg $ID --boot-arg venus=2"
$PACK -o out/hakios.img
$PACK --boot-arg hfs_wipe_damaged=1 -o out/hakios-wipe.img
```

## 6. Запустіть iPadOS

Перший запуск іде з `hakios-wipe.img`: він готує порожній том даних.

```sh
adb reboot bootloader
fastboot boot out/hakios-wipe.img
```

> [!IMPORTANT]
> Перший запуск триває 2–3 хвилини. Приблизно хвилину екран може бути чорним або завмерти: не вимикайте планшет. [Що робити, якщо не минає](troubleshooting.md#шпалери-лишаються-чорними-і-все-дуже-гальмує).

> [!NOTE]
> `hakios-wipe.img` потрібен лише один раз: якщо дані iPadOS пошкоджені, він їх стирає.

## Як запускати iPadOS надалі

Звичайне перезавантаження відкриває Android. Щоб запустити iPadOS, вимкніть планшет, тримайте **живлення + гучність вниз**, доки не з'явиться fastboot, і виконайте:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> Вимикайте iPadOS лише її власним повзунком. Часті примусові вимкнення можуть пошкодити дані.

## Далі

- [**`🔄 Оновлення`**](update.md)
- [**`🗑️ Видалення`**](uninstall.md)
- [**`🔧 Проблеми`**](troubleshooting.md)
