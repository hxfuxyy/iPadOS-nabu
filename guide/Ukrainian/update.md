# 🔄 Оновлення HakiOS

[⬅️ README](../../README.md) · [Встановлення](install.md) · [Видалення](uninstall.md)

Виконайте ту саму команду, що й для встановлення. Перезбереться лише те, що змінилось.

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

## Власні розділи

Програми й дані iPadOS лишаються.

1. Переведіть планшет у fastboot (живлення + гучність вниз) і підключіть до того ПК, з якого встановлювали HakiOS.
2. Запустіть команду й погодьтеся на встановлення. Скрипт упізнає планшет за копією, яку зробив раніше.
3. Вкажіть той самий образ recovery. Скрипт замінить `hakios_system`, не чіпаючи `hakios_data`, і запустить HakiOS. Android і root для цього не потрібні.

На планшеті цей шлях ще не перевірено. Спершу збережіть важливі файли з iPadOS.

## Поруч з Android (DSU)

> [!WARNING]
> Повторне встановлення DSU стирає дані iPadOS.

Щоб зберегти дані, запустіть Android з root і замініть лише систему:

```sh
cd ~/hakios
bash scripts/install-dsu.sh --update out/system27-ipad.apfs
```

Новий образ не може бути більшим за встановлений. Потім запустіть `out/hakios.img` через `fastboot boot`.
