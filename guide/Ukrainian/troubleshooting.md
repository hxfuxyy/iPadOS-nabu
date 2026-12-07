# Вирішення проблем, FAQ та зняття логів

[← Видалення та відкат](uninstall.md) · [Головна](README.md) · [Збірка з вихідного коду →](building.md)

---

## Часті запитання (FAQ)

<details>
<summary><b>Чи стирає HakiOS мої дані в Android?</b></summary>

- У режимі **Dual-Boot (DSU)** — **ні**. HakiOS встановлюється в контейнер Android DSU і запускається через одноразовий A/B-механізм (`tries=1`). Завантажувач UEFI автоматично повертає слот Android на початку запуску, тож вимкнення чи перезавантаження завжди повертає вас у ваш Android.
- У режимі **Standalone (`Vol-` у TWRP)** — **так**, цей режим повністю замінює Android та форматує `userdata` під HFS+.
</details>

<details>
<summary><b>Чи працюватиме це на Xiaomi Pad 5 Pro (<code>elish</code>)?</b></summary>

Ні. Підтримується **виключно Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150)**. Перевірте модель командою `adb shell getprop ro.product.device`.
</details>

<details>
<summary><b>Чи можна запускати iPadOS напряму без Android і без ПК?</b></summary>

Так. Є два варіанти:
1. **Dual-Boot із постійним `boot`:** після встановлення `system.img` у DSU прошийте `hakios-nabu-twrp.zip` у TWRP з вибором **`Vol+`** (або виконайте `fastboot flash boot_a boot.img`).
2. **Standalone iPadOS:** прошийте `hakios-nabu-twrp.zip` у TWRP з вибором **`Vol-`**, щоб віддати всю пам’ять планшета під iPadOS без Android.
</details>

<details>
<summary><b>Чому <code>system.img.zst</code> інколи поділено на <code>.part00</code> / <code>.part01</code>?</b></summary>

GitHub Releases має ліміт **2,00 GiB** на один файл. Якщо стиснутий образ `zstd --ultra -22 --long=27` перевищує 2 GiB, CI автоматично розбиває його на частини по 1950 MiB. Зберіть і розпакуйте їх однією командою:
```sh
cat system.img.zst.part* | zstd -d -o system.img
```
</details>

<details>
<summary><b>Чому не працюють Apple Account, App Store та iCloud?</b></summary>

Хмарні сервіси й DRM від Apple вимагають апаратної атестації FairPlay / Secure Enclave (SEP), якої немає поза чіпами Apple Silicon. Для встановлення застосунків і твіків використовуйте вбудовані **TrollStore** та **Sileo** (Procursus + ElleKit).
</details>

---

## Типові проблеми та їх вирішення

| Симптом | Причина та рішення |
|---|---|
| **HakiOS Installer не відкриває образ системи** | Програмі потрібен **розпакований** `system.img` (отриманий із `system.img.zst`) або [підтримуваний ZIP](../../tools/android/hakios-installer/README.md). Не обирайте стиснутий `.zst` напряму. |
| **Помилка нестачі місця (Insufficient storage)** | Зменште розмір розділу даних iPadOS у налаштуваннях інсталятора так, щоб для Android залишалося щонайменше **5 GiB** вільного простору. |
| **Планшет не завантажується або зависає на тексті** | Затисніть **Живлення на ~10 секунд** для примусового перезавантаження — при одноразовому A/B планшет сам повернеться в Android. Переконайтеся, що `system.img` і `boot.img` з **одного й того самого релізу**, та зніміть лог (інструкція нижче). |
| **Після прошивки TWRP (`Vol+`) система не знаходить DSU** | У режимі Dual-Boot `system.img` потрібно встановити в DSU до прошивки `boot`. Затисніть **Гучність Вгору + Живлення**, зайдіть у TWRP, прошийте `hakios-restore-android-twrp.zip`, завантажтеся в Android, встановіть `system.img` через HakiOS Installer і повторіть прошивку. |
| **TWRP Standalone (`Vol-`) перериває прошивку з помилкою `system.img`** | Перевірте, що ви розпакували `system.img.zst` у сирий APFS-образ `system.img` (перевірка `NXSB`), поклали його в один із підтримуваних шляхів (напр. `/sdcard/Download/system.img` або `/usb_otg/system.img`) та розшифрували `/data` у TWRP. |
| **Комп’ютер не бачить планшет** | Перевірте `adb devices` в Android або `fastboot devices` у бутлоадері. Спробуйте інший USB-кабель із підтримкою передачі даних та інший USB-порт (бажано USB 2.0/3.0 напряму в материнську плату). |
| **Не працює вхід у Apple Account / App Store** | Це очікувано — сервіси Apple не підтримуються. Користуйтеся **TrollStore** та **Sileo**. |

---

## Зняття логів для звіту про помилку

Якщо iPadOS запустилася або зупинилася на етапі завантаження ядра, підключіть планшет по USB до комп’ютера та виконайте команду з кореня репозиторію:

```sh
bash scripts/logs.sh --log
```

Скрипт звернеться до каналу `xnuloader` (`fastboot -s xnuloader oem log`) і збереже повний лог завантажувача та ядра в теку `logs/boot-TIMESTAMP.log`.

Інші корисні команди `scripts/logs.sh`:

```sh
# Зняти сирий скріншот фреймбуфера (BGRA 1600x2560)
bash scripts/logs.sh --screenshot

# Коректно синхронізувати HFS+ і перезавантажитися в Android
bash scripts/logs.sh --reboot

# Синхронізувати HFS+ і повернутися в завантажувач
bash scripts/logs.sh --stop
```

> [!TIP]
> **Як правильно створити звіт про помилку (Issue):**
> Відкрийте [GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues/new/choose) і вкажіть:
> 1. Гілку та тег релізу (наприклад, `18.6.2` / `ipados-18.6.2`).
> 2. Вашу версію Android ROM або режим встановлення (Dual-Boot / Standalone).
> 3. Кроки для відтворення проблеми.
> 4. Релевантний фрагмент логу (попередньо видаливши особисті дані чи ідентифікатори пристрою).

Додаткові відповіді дивіться в англомовному [Documentation/faq.md](../../Documentation/faq.md) або запитуйте в [Telegram-спільноті](https://t.me/ipadosnabu).
