# 🗑️ Удаление

[⬅️ На главную](README.md)

## Временно обратно в Android

Выключите iPadOS её ползунком и снова включите планшет: запустится Android. Если iPadOS зависла, держите **питание** около 10 секунд. Если вы ставили iPadOS вместо Android, его вернёт только восстановление ниже.

## Установлено рядом с Android (DSU)

> [!WARNING]
> Это удаляет все данные iPadOS.

В Android:

```sh
adb shell "su -c 'gsi_tool wipe'"
```

## Установлено на своих разделах или вместо Android

> [!CAUTION]
> Это удаляет все данные iPadOS и все данные в Android.

> [!NOTE]
> На планшете восстановление ещё не проверено.

Команды рассчитаны на `bash`. Выполняйте блоки по очереди в одном терминале. Сначала запустите его:

```sh
bash
```

Нужна копия разделов, сделанная при установке. Держите **питание + громкость вниз**, пока не появится fastboot, подключите планшет и выполните:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

Остальное сделает скрипт:

```sh
bash scripts/hakios-restore.sh --serial $SERIAL --backup $B --recovery $REC
```

<details>
<summary><b>Руками, команда за командой</b></summary>

```sh
fastboot boot $REC
adb wait-for-recovery
```

Освободите раздел данных:

```sh
adb shell umount /sdcard
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

Если команда говорит, что что-то не смонтировано или не найдено, продолжайте.

Верните исходную таблицу разделов:

```sh
SECTORS=$(( $(adb shell blockdev --getsize64 /dev/block/sda) / 4096 ))
dd if=$B/backup.gpt of=/tmp/gpt-end bs=4096 skip=3 count=3
dd if=$B/primary.gpt of=/tmp/gpt-start bs=4096 count=4
adb push /tmp/gpt-end /tmp/gpt-start /tmp/
adb shell "dd if=/tmp/gpt-end of=/dev/block/sda bs=4096 seek=$((SECTORS-3)) conv=notrunc,fsync"
adb shell "dd if=/tmp/gpt-start of=/dev/block/sda bs=4096 seek=0 conv=notrunc,fsync"
```

Проверьте. Должно появиться `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt --exact && echo OK
```

> [!WARNING]
> Если `OK` не появилось, не перезагружайте планшет. Спросите в [Telegram](https://t.me/ipadosnabu).

Ещё раз запустите recovery, освободите раздел данных и отформатируйте его для Android:

```sh
adb reboot bootloader
fastboot boot $REC
adb wait-for-recovery
```

```sh
adb shell umount /sdcard
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
rm -f $B/prepared-*
adb reboot
```

Android запустится с начальной настройкой.

</details>

## Устанавливали раньше через TWRP ZIP?

Смотрите [прошивку через TWRP / OrangeFox](../../Documentation/twrp-flashing.md#restoring-android-cleanly) (на английском).
