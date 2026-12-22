# 🪟 Windows 10 и 11

[⬅️ Установка](install.md)

Сборка работает только в Linux, поэтому запустить её прямо в Windows не получится. Но Windows умеет запускать Linux внутри себя: это называется WSL, его делает сама Microsoft. Настроите один раз, а дальше идёте по тем же инструкциям, что и все.

> [!IMPORTANT]
> 🧪 Эту страницу ещё не проверяли на настоящем ПК с Windows. Если какой-то шаг не работает, напишите в [Telegram](https://t.me/ipadosnabu).

## Что нужно

- 64-битная Windows 11 или Windows 10 версии 2004 либо новее. Чтобы проверить, нажмите **Win + R** и введите `winver`
- Около 60 ГБ свободного места на диске `C:`
- 16 ГБ оперативной памяти: Linux получает половину
- Включённая виртуализация в BIOS (**Intel VT-x** или **AMD SVM**). В Диспетчере задач это видно на вкладке **Производительность → ЦП**

## 1. Установите Linux

Нажмите правой кнопкой на **Пуск**, откройте **Терминал (администратор)** или **PowerShell (администратор)** и выполните:

```powershell
wsl --install -d Ubuntu-24.04
```

Перезагрузите ПК. Затем откройте **Ubuntu** из меню «Пуск» и придумайте имя пользователя и пароль. Пока вводите пароль, его не видно.

## 2. Установите программу для USB

Она передаёт планшет из Windows в Linux. В PowerShell от администратора:

```powershell
wsl --update
winget install --interactive --exact dorssel.usbipd-win
```

Если `winget` не найден, скачайте файл `.msi` со [страницы usbipd-win](https://github.com/dorssel/usbipd-win/releases/latest). После установки закройте PowerShell.

## 3. Настройте Ubuntu

Выполните это в окне **Ubuntu**. Первый блок не даёт программам из Windows мешать сборке, второй разрешает Ubuntu работать с планшетом:

```sh
printf '\n[interop]\nappendWindowsPath=false\n' | sudo tee -a /etc/wsl.conf
```

```sh
printf 'SUBSYSTEM=="usb", ATTR{idVendor}=="%s", MODE="0666"\n' 18d1 2717 | sudo tee /etc/udev/rules.d/51-android.rules
```

Теперь перезапустите Ubuntu. В PowerShell:

```powershell
wsl --shutdown
```

Снова откройте **Ubuntu**.

## 4. Соберите iPadOS

В окне Ubuntu пройдите инструкцию [**`🛠️ Сборка`**](building.md), команды берите для **Debian, Ubuntu**. Затем вернитесь сюда.

> [!WARNING]
> Держите всё в домашней папке Ubuntu, как в инструкции. Не переносите в `/mnt/c`: там сборка медленная и может сломаться.

## 5. Подключите планшет

Включите планшет в Android с включённой отладкой по USB, подключите его, а окно **Ubuntu** оставьте открытым. В PowerShell от администратора:

```powershell
usbipd list
```

Найдите в списке планшет и запомните его `BUSID`, например `2-3`. Впишите свой в первую строку:

```powershell
$BUSID = "2-3"
usbipd bind --busid $BUSID
usbipd policy add --effect Allow --operation AutoBind --busid $BUSID
usbipd attach --wsl --busid $BUSID --auto-attach
```

Последняя команда работает постоянно. **Не закрывайте это окно** до конца установки: планшет несколько раз перезапускается, и каждый раз его нужно снова передать в Ubuntu.

Проверьте в окне Ubuntu:

```sh
adb devices
```

Разрешите отладку на экране планшета. После этого он должен появиться в списке как `device`.

> [!CAUTION]
> Не переключайте планшет в другой USB-порт. Во время установки не закрывайте ни одно из окон и не давайте ПК заснуть.

## 6. Установите iPadOS

Выберите способ в разделе [**`📥 Установка`**](install.md) и выполняйте его команды в окне Ubuntu. Файлы вы уже собрали, поэтому этот шаг пропустите.

Для способов 2 и 3 нужен образ recovery. Скачайте его сразу в Ubuntu:

```sh
mkdir -p ~/Downloads
curl -fL https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/download/mod-win/V4-MODDED-TWRP-WINDOWS.img -o ~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

## Если Ubuntu не видит планшет

- Посмотрите на окно PowerShell из шага 5. Если команда остановилась, запустите её последнюю строку ещё раз
- Выполните `usbipd list` в PowerShell. Если `BUSID` другой, повторите шаг 5 с новым
- Если видите `no permissions`, повторите шаг 3 и переподключите планшет
- Попробуйте другой кабель или USB-порт на самом ПК, без хаба

## Когда закончите

Нажмите **Ctrl + C** в окне PowerShell и верните планшет в Windows:

```powershell
usbipd detach --busid $BUSID
```

Чтобы снова запустить iPadOS с ПК, повторите шаг 5.
