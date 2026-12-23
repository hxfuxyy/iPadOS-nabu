# На своих разделах

[⬅️ Выбрать другой способ](install.md)

> [!CAUTION]
> Все данные в Android будут один раз стёрты. Android потом включится с начальной настройкой и без Magisk.

> [!TIP]
> **Не хотите вводить всё руками?** Этот скрипт сам сделает все шаги ниже и спросит, что нужно:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

## Что нужно

- Планшет: разблокированный загрузчик, root через Magisk или KernelSU, включённая отладка по USB
- ПК с Linux, `adb` и `fastboot`, около 50 ГБ свободного места, или [Windows 10/11](windows.md)
- Образ recovery [`V4-MODDED-TWRP-WINDOWS.img`](https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/tag/mod-win) в папке `~/Downloads`

## 1. Соберите файлы

Пройдите инструкцию [**`🛠️ Сборка`**](building.md). В конце в `~/hakios/out` будут два файла:

- `system18-ipad.apfs` — сама iPadOS
- `hakios.img` — то, что её запускает

## 2. Подготовьте терминал

Команды рассчитаны на `bash`. Выполняйте блоки по очереди в одном терминале. Сначала запустите его:

```sh
bash
```

Включите планшет в Android, подключите и выполните:

```sh
cd ~/hakios
SERIAL=$(adb get-serialno)
B=.hakios/partition-backups/$SERIAL
SIZE=$(stat -c %s out/system18-ipad.apfs)
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

Проверьте планшет:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

Первый ответ должен быть `nabu`, второй должен начинаться с `uid=0(root)`. Если Magisk спросит, разрешите root. В KernelSU разрешите его для **Shell** в приложении.

## 3. Сохраните копию разделов

Не пропускайте этот шаг. Иначе не вернуть исходную разметку.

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

Проверьте копию:

```sh
python3 tools/nabu-gpt.py check $B/primary.gpt --backup $B/backup.gpt
```

Ответ должен быть `stock` и число. Если нет, остановитесь: разделы на вашем планшете не такие, для которых писалась эта инструкция.

> [!IMPORTANT]
> **Скопируйте папку `~/hakios/.hakios/partition-backups` в надёжное место.**

## 4. Запустите recovery

Оно работает из памяти и никуда не прошивается:

```sh
adb reboot bootloader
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

## 5. Измените разделы

Здесь iPadOS получает 24 ГБ под данные, а остальное остаётся Android. Замените `24` на своё число:

```sh
PLAN=$(python3 tools/nabu-gpt.py plan $B/primary.gpt --backup $B/backup.gpt --mode dual --system-bytes $SIZE --data-gib 24)
```

Эта команда только составляет план и показывает его. Посмотрите на размеры:

```text
   31  userdata              2654272   23163135    78.24
   32  hakios_system        23163136   24379135     4.64
   33  hakios_data          24379136   30670591    24.00
```

Если всё верно, примените план. **С этого момента данных в Android уже не будет:**

```sh
adb shell "$PLAN"
```

Проверьте, что остальные 30 разделов не изменились. Должно появиться `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt && echo OK
```

> [!WARNING]
> Если `OK` не появилось, не перезагружайте планшет. Спросите в [Telegram](https://t.me/ipadosnabu).

## 6. Запустите recovery ещё раз

Планшет увидит новые разделы только после перезапуска:

```sh
adb reboot bootloader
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

Прежде чем что-то записывать, проверьте названия:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

`sda31` должен быть `userdata`, `sda32` — `hakios_system`, а `sda33` — `hakios_data`.

## 7. Запишите iPadOS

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

## 8. Подготовьте данные

Очистите начало раздела данных iPadOS:

```sh
adb shell "dd if=/dev/zero of=/dev/block/sda33 bs=4096 count=4096 conv=fsync"
```

Отформатируйте раздел данных Android:

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
```

## 9. Запустите iPadOS

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

> [!IMPORTANT]
> Первый запуск занимает 2–3 минуты. Около минуты экран может быть чёрным или замереть: не выключайте планшет. [Что делать, если не проходит](troubleshooting.md#обои-остаются-чёрными-и-всё-очень-тормозит).

Чтобы скрипт потом мог обновить эту установку, поставьте отметку:

```sh
touch $B/prepared-dual
```

## Как запускать iPadOS дальше

Обычная перезагрузка открывает Android. Чтобы запустить iPadOS, выключите планшет, держите **питание + громкость вниз**, пока не появится fastboot, и выполните:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> Выключайте iPadOS только её собственным ползунком. Частые принудительные выключения могут повредить данные.

## Запуск без ПК

Если хотите, чтобы iPadOS сама стартовала при включении планшета, зажмите **Питание + Громкость вниз**, пока не появится fastboot, и запишите boot-образ в свободный слот:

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

Чтобы открыть Android, при запуске удерживайте **Громкость вверх** и выберите в меню **ANDROID**.

## Дальше

- [**`🔄 Обновление`**](update.md)
- [**`🗑️ Удаление`**](uninstall.md)
- [**`🔧 Проблемы`**](troubleshooting.md)
