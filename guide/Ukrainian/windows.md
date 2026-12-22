# 🪟 Windows 10 і 11

[⬅️ Встановлення](install.md)

Збірка працює лише в Linux, тому запустити її прямо у Windows не вийде. Але Windows уміє запускати Linux усередині себе: це називається WSL, його робить сама Microsoft. Налаштуєте один раз, а далі йдете за тими самими інструкціями, що й усі.

> [!IMPORTANT]
> 🧪 Цю сторінку ще не перевіряли на справжньому ПК з Windows. Якщо якийсь крок не працює, напишіть у [Telegram](https://t.me/ipadosnabu).

## Що потрібно

- 64-бітна Windows 11 або Windows 10 версії 2004 чи новішої. Щоб перевірити, натисніть **Win + R** і введіть `winver`
- Приблизно 60 ГБ вільного місця на диску `C:`
- 16 ГБ оперативної пам'яті: Linux отримує половину
- Увімкнена віртуалізація в BIOS (**Intel VT-x** або **AMD SVM**). У Диспетчері завдань це видно на вкладці **Продуктивність → ЦП**

## 1. Встановіть Linux

Натисніть правою кнопкою на **Пуск**, відкрийте **Термінал (адміністратор)** або **PowerShell (адміністратор)** і виконайте:

```powershell
wsl --install -d Ubuntu-24.04
```

Перезавантажте ПК. Потім відкрийте **Ubuntu** з меню «Пуск» і придумайте ім'я користувача та пароль. Поки вводите пароль, його не видно.

## 2. Встановіть програму для USB

Вона передає планшет з Windows у Linux. У PowerShell від адміністратора:

```powershell
wsl --update
winget install --interactive --exact dorssel.usbipd-win
```

Якщо `winget` не знайдено, завантажте файл `.msi` зі [сторінки usbipd-win](https://github.com/dorssel/usbipd-win/releases/latest). Після встановлення закрийте PowerShell.

## 3. Налаштуйте Ubuntu

Виконайте це у вікні **Ubuntu**. Перший блок не дає програмам з Windows заважати збірці, другий дозволяє Ubuntu працювати з планшетом:

```sh
printf '\n[interop]\nappendWindowsPath=false\n' | sudo tee -a /etc/wsl.conf
```

```sh
printf 'SUBSYSTEM=="usb", ATTR{idVendor}=="%s", MODE="0666"\n' 18d1 2717 | sudo tee /etc/udev/rules.d/51-android.rules
```

Тепер перезапустіть Ubuntu. У PowerShell:

```powershell
wsl --shutdown
```

Знову відкрийте **Ubuntu**.

## 4. Зберіть iPadOS

У вікні Ubuntu пройдіть інструкцію [**`🛠️ Збірка`**](building.md), команди беріть для **Debian, Ubuntu**. Потім поверніться сюди.

> [!WARNING]
> Тримайте все в домашній теці Ubuntu, як в інструкції. Не переносьте в `/mnt/c`: там збірка повільна й може зламатися.

## 5. Підключіть планшет

Увімкніть планшет в Android з увімкненим налагодженням USB, підключіть його, а вікно **Ubuntu** лишіть відкритим. У PowerShell від адміністратора:

```powershell
usbipd list
```

Знайдіть у списку планшет і запам'ятайте його `BUSID`, наприклад `2-3`. Впишіть свій у перший рядок:

```powershell
$BUSID = "2-3"
usbipd bind --busid $BUSID
usbipd policy add --effect Allow --operation AutoBind --busid $BUSID
usbipd attach --wsl --busid $BUSID --auto-attach
```

Остання команда працює постійно. **Не закривайте це вікно** до кінця встановлення: планшет кілька разів перезапускається, і щоразу його треба знову передати в Ubuntu.

Перевірте у вікні Ubuntu:

```sh
adb devices
```

Дозвольте налагодження на екрані планшета. Після цього він має з'явитися у списку як `device`.

> [!CAUTION]
> Не перемикайте планшет в інший USB-порт. Під час встановлення не закривайте жодне з вікон і не давайте ПК заснути.

## 6. Встановіть iPadOS

Виберіть спосіб у розділі [**`📥 Встановлення`**](install.md) і виконуйте його команди у вікні Ubuntu. Файли ви вже зібрали, тому цей крок пропустіть.

Для способів 2 і 3 потрібен образ recovery. Завантажте його одразу в Ubuntu:

```sh
mkdir -p ~/Downloads
curl -fL https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/download/mod-win/V4-MODDED-TWRP-WINDOWS.img -o ~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

## Якщо Ubuntu не бачить планшет

- Подивіться на вікно PowerShell з кроку 5. Якщо команда зупинилася, запустіть її останній рядок ще раз
- Виконайте `usbipd list` у PowerShell. Якщо `BUSID` інший, повторіть крок 5 з новим
- Якщо бачите `no permissions`, повторіть крок 3 і перепідключіть планшет
- Спробуйте інший кабель або USB-порт на самому ПК, без хаба

## Коли закінчите

Натисніть **Ctrl + C** у вікні PowerShell і поверніть планшет у Windows:

```powershell
usbipd detach --busid $BUSID
```

Щоб знову запустити iPadOS з ПК, повторіть крок 5.
