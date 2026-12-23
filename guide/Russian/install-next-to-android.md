# Рядом с Android

[⬅️ Выбрать другой способ](install.md)

> [!TIP]
> **Не хотите вводить всё руками?** Этот скрипт сам сделает все шаги ниже и спросит, что нужно:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

## Что нужно

- Планшет: разблокированный загрузчик, root через Magisk или KernelSU, включённая отладка по USB
- ПК с Linux, `adb` и `fastboot`, около 50 ГБ свободного места, или [Windows 10/11](windows.md)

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
SIZE=$(stat -c %s out/system18-ipad.apfs)
```

Проверьте планшет:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

Первый ответ должен быть `nabu`, второй должен начинаться с `uid=0(root)`. Если Magisk спросит, разрешите root. В KernelSU разрешите его для **Shell** в приложении.

## 3. Скопируйте iPadOS на планшет

```sh
adb push out/system18-ipad.apfs /data/local/tmp/hakios.img
```

## 4. Установите её

Здесь iPadOS получает 24 ГБ под данные. Замените `24`, если хотите другой размер, но оставьте для Android хотя бы 5 ГБ.

> [!WARNING]
> Это стирает iPadOS, установленную этим способом раньше.

```sh
adb shell "su -c 'gsi_tool wipe'"
adb shell "su -c 'cat /data/local/tmp/hakios.img | gsi_tool install --no-reboot --gsi-size $SIZE --userdata-size $((24*1024*1024*1024))'"
```

Уберите лишнее и проверьте. Последняя команда должна вывести `installed`:

```sh
adb shell "su -c 'rm /data/local/tmp/hakios.img'"
adb shell "su -c 'gsi_tool disable'"
adb shell "su -c 'gsi_tool status'"
```

## 5. Сделайте boot-образы

Они подходят только к этой установке, поэтому после переустановки сделайте их снова:

```sh
adb exec-out "su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata'" > .hakios/lp_metadata
ID=$(python3 tools/dsudata-lp-id.py .hakios/lp_metadata | grep -m1 dsudata_id)
PACK="python3 darwin/tools/mk-hakios-img.py --identity $(cat build/nabu-identity) --kernel .hakios/xnu/BUILD/obj/mach.development.bcm2837 --root .hakios/ios/root26-dsu.apfs --boot-arg dsudata=1 --boot-arg $ID --boot-arg venus=2"
$PACK -o out/hakios.img
$PACK --boot-arg hfs_wipe_damaged=1 -o out/hakios-wipe.img
```

## 6. Запустите iPadOS

Первый запуск идёт с `hakios-wipe.img`: он готовит пустой том данных.

```sh
adb reboot bootloader
fastboot boot out/hakios-wipe.img
```

> [!IMPORTANT]
> Первый запуск занимает 2–3 минуты. Около минуты экран может быть чёрным или замереть: не выключайте планшет. [Что делать, если не проходит](troubleshooting.md#обои-остаются-чёрными-и-всё-очень-тормозит).

> [!NOTE]
> `hakios-wipe.img` нужен только один раз: если данные iPadOS повреждены, он их стирает.

## Как запускать iPadOS дальше

Обычная перезагрузка открывает Android. Чтобы запустить iPadOS, выключите планшет, держите **питание + громкость вниз**, пока не появится fastboot, и выполните:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> Выключайте iPadOS только её собственным ползунком. Частые принудительные выключения могут повредить данные.

## Дальше

- [**`🔄 Обновление`**](update.md)
- [**`🗑️ Удаление`**](uninstall.md)
- [**`🔧 Проблемы`**](troubleshooting.md)
