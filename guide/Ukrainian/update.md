# 🔄 Оновлення

[⬅️ На головну](README.md)

> [!TIP]
> **Не хочете вводити все руками?** Переведіть планшет у fastboot (власні розділи) або увімкніть в Android (DSU) і запустіть скрипт:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2-wip/get-hakios.sh | bash
> ```

Команди призначені для `bash`. Виконуйте блоки по черзі в одному терміналі. Спершу запустіть його:

```sh
bash
```

## 1. Зберіть нову версію

Спершу збережіть важливі файли з iPadOS. У теці `~/hakios` завантажте зміни й повторіть кроки 4, 5, 7, 8 і 9 зі [**`🛠️ Збірки`**](building.md):

```sh
cd ~/hakios
git pull
```

## 2. Власні розділи

Програми й дані лишаються. Тримайте **живлення + гучність вниз**, доки не з'явиться fastboot, підключіть планшет і виконайте:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
SIZE=$(stat -c %s out/system18-ipad.apfs)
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

Перевірте назви. Продовжуйте, лише якщо бачите `hakios_system`, і запам'ятайте його номер:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

> [!WARNING]
> Якщо ви ставили iPadOS замість Android, `hakios_system` — це `sda31`, тож нижче пишіть `sda31` замість `sda32`.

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

Запустіть iPadOS:

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

Якщо ви записували boot-образ у слот, замість останнього блоку виконайте:

```sh
adb reboot bootloader
OTHER=$(cat $B/flashed-slot)
fastboot flash boot_$OTHER out/hakios.img
fastboot set_active $OTHER
fastboot reboot
```

## 3. Поруч з Android (DSU)

Програми й дані лишаються, якщо новий образ не більший за старий. Планшет має бути увімкнений в Android:

```sh
bash scripts/install-dsu.sh --update out/system18-ipad.apfs
```

> [!WARNING]
> Не повторюйте все встановлення: воно стирає дані iPadOS.

Потім знову зробіть boot-образ, як у кроці 5 [встановлення](install-next-to-android.md), і запустіть `out/hakios.img`, а не `hakios-wipe.img`.
