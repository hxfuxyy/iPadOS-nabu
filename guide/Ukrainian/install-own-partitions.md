# На власних розділах

[⬅️ Вибрати інший спосіб](install.md)

> [!CAUTION]
> Усі дані в Android буде один раз стерто. Android потім увімкнеться з початковим налаштуванням і без Magisk.

> [!TIP]
> **Не хочете вводити все руками?** Цей скрипт сам зробить усі кроки нижче й спитає, що потрібно:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

## Що потрібно

- Планшет: розблокований бутлоадер, root через Magisk або KernelSU, увімкнене налагодження USB
- ПК з Linux, `adb` і `fastboot`, приблизно 50 ГБ вільного місця, або [Windows 10/11](windows.md)
- Образ recovery [`V4-MODDED-TWRP-WINDOWS.img`](https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/tag/mod-win) у теці `~/Downloads`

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
SERIAL=$(adb get-serialno)
B=.hakios/partition-backups/$SERIAL
SIZE=$(stat -c %s out/system18-ipad.apfs)
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

Перевірте планшет:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

Перша відповідь має бути `nabu`, друга має починатися з `uid=0(root)`. Якщо Magisk спитає, дозвольте root. У KernelSU дозвольте його для **Shell** у застосунку.

## 3. Збережіть копію розділів

Не пропускайте цей крок. Інакше не повернути початкову розмітку.

```sh
mkdir -p $B
SECTORS=$(( $(adb shell "su -c 'blockdev --getsize64 /dev/block/sda'") / 4096 ))
adb exec-out "su -c 'dd if=/dev/block/sda bs=4096 count=6 2>/dev/null'" > $B/primary.gpt
adb exec-out "su -c 'dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null'" > $B/backup.gpt
for p in devinfo frp misc metadata boot_a boot_b; do
  adb exec-out "su -c 'cat /dev/block/by-name/$p'" > $B/$p.bin
done
adb shell getprop ro.boot.slot_suffix | tr -d '_\r' > $B/slot
(cd $B && sha256sum primary.gpt backup.gpt *.bin slot > SHA256SUMS)
```

Перевірте копію:

```sh
python3 tools/nabu-gpt.py check $B/primary.gpt --backup $B/backup.gpt
```

Відповідь має бути `stock` і число. Якщо ні, зупиніться: розділи на вашому планшеті не такі, для яких писалась ця інструкція.

> [!IMPORTANT]
> **Скопіюйте теку `~/hakios/.hakios/partition-backups` у надійне місце.**

## 4. Запустіть recovery

Воно працює з пам'яті й нікуди не прошивається:

```sh
adb reboot bootloader
fastboot boot $REC
adb wait-for-recovery
```

Дочекайтеся меню recovery на екрані планшета, потім звільніть розділ даних:

```sh
adb shell "while umount /sdcard 2>/dev/null; do :; done"
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

Якщо команда каже, що чогось не змонтовано або не знайдено, продовжуйте.

## 5. Змініть розділи

Тут iPadOS отримує 24 ГБ під дані, а решта лишається Android. Замініть `24` на своє число:

```sh
PLAN=$(python3 tools/nabu-gpt.py plan $B/primary.gpt --backup $B/backup.gpt --mode dual --system-bytes $SIZE --data-gib 24)
```

Ця команда лише складає план і показує його. Перегляньте розміри:

```text
   31  userdata              2654272   23163135    78.24
   32  hakios_system        23163136   24379135     4.64
   33  hakios_data          24379136   30670591    24.00
```

Якщо все правильно, застосуйте план. **Із цього моменту даних в Android уже не буде:**

```sh
adb shell "$PLAN"
```

Перевірте, що решта 30 розділів не змінилися. Має з'явитися `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt && echo OK
```

> [!WARNING]
> Якщо `OK` не з'явилося, не перезавантажуйте планшет. Запитайте в [Telegram](https://t.me/ipadosnabu).

## 6. Запустіть recovery ще раз

Планшет побачить нові розділи лише після перезапуску:

```sh
adb reboot bootloader
fastboot boot $REC
adb wait-for-recovery
```

Дочекайтеся меню recovery на екрані планшета, потім звільніть розділ даних:

```sh
adb shell "while umount /sdcard 2>/dev/null; do :; done"
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

Перш ніж щось записувати, перевірте назви:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

`sda31` має бути `userdata`, `sda32` — `hakios_system`, а `sda33` — `hakios_data`.

## 7. Запишіть iPadOS

Образ передається частинами по 1 ГБ:

```sh
split -b 1G -d out/system18-ipad.apfs out/part-
i=0
for part in out/part-*; do
  adb push $part /tmp/part
  adb shell "dd if=/tmp/part of=/dev/block/sda32 bs=1M seek=$((i*1024)) conv=notrunc,fsync"
  i=$((i+1))
done
adb shell rm /tmp/part
rm out/part-*
```

Порівняйте. Обидва рядки мають починатися з однакового довгого числа:

```sh
adb shell "head -c $SIZE /dev/block/sda32 | sha256sum"
sha256sum out/system18-ipad.apfs
```

## 8. Підготуйте дані

Очистьте початок розділу даних iPadOS:

```sh
adb shell "dd if=/dev/zero of=/dev/block/sda33 bs=4096 count=4096 conv=fsync"
```

Відформатуйте розділ даних Android:

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
```

## 9. Запустіть iPadOS

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

> [!IMPORTANT]
> Перший запуск триває 2–3 хвилини. Приблизно хвилину екран може бути чорним або завмерти: не вимикайте планшет. [Що робити, якщо не минає](troubleshooting.md#шпалери-лишаються-чорними-і-все-дуже-гальмує).

Щоб скрипт потім міг оновити це встановлення, поставте позначку:

```sh
touch $B/prepared-dual
```

## Як запускати iPadOS надалі

Звичайне перезавантаження відкриває Android. Щоб запустити iPadOS, вимкніть планшет, тримайте **живлення + гучність вниз**, доки не з'явиться fastboot, і виконайте:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> Вимикайте iPadOS лише її власним повзунком. Часті примусові вимкнення можуть пошкодити дані.

## Запуск без ПК

Якщо хочете, щоб iPadOS сама стартувала при ввімкненні планшета, затисніть **Живлення + Гучність вниз**, доки не з'явиться fastboot, і запишіть boot-образ у вільний слот:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
OTHER=$([ "$(cat $B/slot)" = a ] && echo b || echo a)
fastboot flash boot_$OTHER out/hakios.img
echo $OTHER > $B/flashed-slot
fastboot set_active $OTHER
fastboot reboot
```

Щоб відкрити Android, під час запуску тримайте **Гучність вгору** і виберіть у меню **ANDROID**.

## Далі

- [**`🔄 Оновлення`**](update.md)
- [**`🗑️ Видалення`**](uninstall.md)
- [**`🔧 Проблеми`**](troubleshooting.md)
