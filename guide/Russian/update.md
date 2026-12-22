# 🔄 Обновление

[⬅️ На главную](README.md)

> [!TIP]
> **Не хотите вводить всё руками?** Переведите планшет в fastboot (свои разделы) или включите в Android (DSU) и запустите скрипт:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2-wip/get-hakios.sh | bash
> ```

Команды рассчитаны на `bash`. Выполняйте блоки по очереди в одном терминале. Сначала запустите его:

```sh
bash
```

## 1. Соберите новую версию

Сначала сохраните важные файлы из iPadOS. В папке `~/hakios` скачайте изменения и повторите шаги 4, 5, 7, 8 и 9 из [**`🛠️ Сборки`**](building.md):

```sh
cd ~/hakios
git pull
```

## 2. Свои разделы

Программы и данные остаются. Держите **питание + громкость вниз**, пока не появится fastboot, подключите планшет и выполните:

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

Дождитесь меню recovery на экране планшета, затем освободите раздел данных:

```sh
adb shell "while umount /sdcard 2>/dev/null; do :; done"
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

Если команда говорит, что что-то не смонтировано или не найдено, продолжайте.

Проверьте названия. Продолжайте, только если видите `hakios_system`, и запомните его номер:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

> [!WARNING]
> Если вы ставили iPadOS вместо Android, `hakios_system` — это `sda31`, поэтому ниже пишите `sda31` вместо `sda32`.

Образ передаётся частями по 1 ГБ:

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

Сравните. Обе строки должны начинаться с одинакового длинного числа:

```sh
adb shell "head -c $SIZE /dev/block/sda32 | sha256sum"
sha256sum out/system18-ipad.apfs
```

Запустите iPadOS:

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

Если вы записывали boot-образ в слот, вместо последнего блока выполните:

```sh
adb reboot bootloader
OTHER=$(cat $B/flashed-slot)
fastboot flash boot_$OTHER out/hakios.img
fastboot set_active $OTHER
fastboot reboot
```

## 3. Рядом с Android (DSU)

Программы и данные остаются, если новый образ не больше старого. Планшет должен быть включён в Android:

```sh
bash scripts/install-dsu.sh --update out/system18-ipad.apfs
```

> [!WARNING]
> Не повторяйте всю установку: она стирает данные iPadOS.

Потом снова сделайте boot-образ, как в шаге 5 [установки](install-next-to-android.md), и запустите `out/hakios.img`, а не `hakios-wipe.img`.
