# 🗑️ Видалення

[⬅️ На головну](README.md)

## Тимчасово назад в Android

Вимкніть iPadOS її повзунком і знову увімкніть планшет: запуститься Android. Якщо iPadOS зависла, тримайте **живлення** приблизно 10 секунд. Якщо ви ставили iPadOS замість Android, його поверне лише відновлення нижче.

## Встановлено поруч з Android (DSU)

> [!WARNING]
> Це видаляє всі дані iPadOS.

В Android:

```sh
adb shell "su -c 'gsi_tool wipe'"
```

## Встановлено на власних розділах або замість Android

> [!CAUTION]
> Це видаляє всі дані iPadOS і всі дані в Android.

Команди призначені для `bash`. Виконуйте блоки по черзі в одному терміналі. Спершу запустіть його:

```sh
bash
```

Потрібна копія розділів, зроблена під час встановлення. Тримайте **живлення + гучність вниз**, доки не з'явиться fastboot, підключіть планшет і виконайте:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

Решту зробить скрипт:

```sh
bash scripts/hakios-restore.sh --serial $SERIAL --backup $B --recovery $REC
```

<details>
<summary><b>Руками, команда за командою</b></summary>

```sh
[ ! -f $B/flashed-slot ] || { fastboot set_active $(cat $B/slot); fastboot reboot bootloader; sleep 5; }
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

Поверніть початкову таблицю розділів:

```sh
SECTORS=$(( $(adb shell blockdev --getsize64 /dev/block/sda) / 4096 ))
dd if=$B/backup.gpt of=/tmp/gpt-end bs=4096 skip=3 count=3
dd if=$B/primary.gpt of=/tmp/gpt-start bs=4096 count=4
adb push /tmp/gpt-end /tmp/gpt-start /tmp/
adb shell "dd if=/tmp/gpt-end of=/dev/block/sda bs=4096 seek=$((SECTORS-3)) conv=notrunc,fsync"
adb shell "dd if=/tmp/gpt-start of=/dev/block/sda bs=4096 seek=0 conv=notrunc,fsync"
```

Перевірте. Має з'явитися `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt --exact && echo OK
```

> [!WARNING]
> Якщо `OK` не з'явилося, не перезавантажуйте планшет. Запитайте в [Telegram](https://t.me/ipadosnabu).

Ще раз запустіть recovery, звільніть розділ даних і відформатуйте його для Android:

```sh
adb reboot bootloader
[ ! -f $B/flashed-slot ] || { fastboot set_active $(cat $B/slot); fastboot reboot bootloader; sleep 5; }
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

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
rm -f $B/prepared-*
```

Якщо ви записували boot-образ iPadOS у слот, поверніть туди початковий:

```sh
adb reboot bootloader
OTHER=$(cat $B/flashed-slot)
fastboot flash boot_$OTHER $B/boot_$OTHER.bin
fastboot set_active $(cat $B/slot)
rm $B/flashed-slot
fastboot reboot
```

Інакше просто перезавантажте планшет:

```sh
adb reboot
```

Android запуститься з початковим налаштуванням.

</details>

## Встановлювали раніше через TWRP ZIP?

Дивіться [прошивку через TWRP / OrangeFox](../../Documentation/twrp-flashing.md#restoring-android-cleanly) (англійською).
