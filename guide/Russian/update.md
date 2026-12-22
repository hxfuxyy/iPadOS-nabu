# 🔄 Обновление HakiOS

[⬅️ README](../../README.md) · [Установка](install.md) · [Удаление](uninstall.md)

Выполните ту же команду, что и для установки. Пересоберётся только то, что изменилось.

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

## Свои разделы

Программы и данные iPadOS остаются.

1. Переведите планшет в fastboot (питание + громкость вниз) и подключите к тому ПК, с которого ставили HakiOS.
2. Запустите команду и согласитесь на установку. Скрипт узнает планшет по копии, которую сделал раньше.
3. Укажите тот же образ recovery. Скрипт заменит `hakios_system`, не трогая `hakios_data`, и запустит HakiOS. Android и root для этого не нужны.

На планшете этот путь ещё не проверен. Сначала сохраните важные файлы из iPadOS.

## Рядом с Android (DSU)

> [!WARNING]
> Повторная установка DSU стирает данные iPadOS.

Чтобы сохранить данные, запустите Android с root и замените только систему:

```sh
cd ~/hakios
bash scripts/install-dsu.sh --update out/system27-ipad.apfs
```

Новый образ не может быть больше установленного. Затем запустите `out/hakios.img` через `fastboot boot`.
