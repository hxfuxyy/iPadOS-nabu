# Покрокове встановлення iPadOS 18.6.2

[← Статус заліза](status.md) · [Головна](README.md) · [Оновлення →](update.md)

Оберіть один із трьох способів встановлення:

| Спосіб | Для кого найкраще | Торкається Android? |
|---|---|:---:|
| **Варіант A — HakiOS Installer APK (Dual-Boot DSU)** | Щоденний Dual-Boot **без ПК** *(рекомендовано)* | Ні (одноразовий A/B запуск) |
| **Варіант B — 2-в-1 TWRP / OrangeFox ZIP** | Прямий запуск iPadOS (`Vol+` Dual-Boot) або **Standalone** на всю пам’ять (`Vol-`) | `Vol+`: лише `boot` / `Vol-`: замінює Android |
| **Варіант C — Через ПК (`adb` / `fastboot`)** | Швидкий тест у RAM (`fastboot boot`) або постійне прошивання `boot_a` | Ні (`fastboot boot`) або `boot_a` (`flash`) |

---

## Крок 0: Завантаження, перевірка SHA-256 та розпаковка

Завантажте відповідні файли з офіційного релізу **[`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)**:

| Файл | Призначення |
|---|---|
| `hakios-installer.apk` | Застосунок для Android: встановлює/оновлює DSU та запускає HakiOS без ПК |
| `system.img.zst` *(або `.part00`, `.part01`, ...)* | Стиснутий образ системи iPadOS 18.6.2 APFS (`zstd --ultra -22`) |
| `boot.img` | Завантажувальний образ (UEFI + ядро XNU + кеш шейдерів Metal + `venus=2`) |
| `hakios-nabu-twrp.zip` | 2-в-1 інсталятор для TWRP / OrangeFox (`Vol+` Dual-Boot / `Vol-` Standalone) |
| `hakios-restore-android-twrp.zip` | ZIP для відновлення Android `boot` в 1 дотик у TWRP (для Dual-Boot) |
| `SHA256SUMS.txt` | Контрольні суми SHA-256 для перевірки цілісності файлів |

### 1. Перевірте контрольні суми `SHA256SUMS.txt`

У теці із завантаженими файлами виконайте:

```sh
sha256sum -c SHA256SUMS.txt
```

Усі файли, які ви завантажили, мають показати `OK`.

### 2. Розпакуйте `system.img.zst` у `system.img`

> [!NOTE]
> Через обмеження GitHub Releases у **2,00 GiB** на один файл архів `system.img.zst` може бути як **одним файлом**, так і розбитим на частини `system.img.zst.part00`, `system.img.zst.part01` тощо.

**Якщо файл один (`system.img.zst`):**

```sh
zstd -d system.img.zst -o system.img
```

**Якщо архів розбито на частини (`.part00`, `.part01`, ...):**

```sh
cat system.img.zst.part* | zstd -d -o system.img
```

*(На Windows у PowerShell або через 7-Zip / Zstandard CLI можна спершу склеїти частини командою `cmd /c copy /b system.img.zst.part* system.img.zst`, а потім розпакувати `zstd -d system.img.zst -o system.img`.)*

---

## Варіант A: HakiOS Installer APK (Dual-Boot DSU, без ПК — рекомендовано)

Найзручніший та найбезпечніший спосіб. Android залишається недоторканим, а після вимкнення iPadOS планшет автоматично повертається в Android.

1. Скопіюйте на планшет (наприклад, у `/sdcard/Download/`) три файли:
   - `hakios-installer.apk`
   - розпакований `system.img`
   - `boot.img`
2. Встановіть **HakiOS Installer** в Android, відкрийте його та **надайте root-доступ (Magisk)**.
3. Натисніть **Install iPadOS**, оберіть `system.img`, задайте розмір розділу даних iPadOS (за замовчуванням **16 GiB**; для Android гарантовано лишиться мінімум 5 GiB) і дочекайтеся завершення встановлення.
4. Оберіть `boot.img` і натисніть **Boot HakiOS**.
   - Програма запише `boot.img` у **неактивний** A/B-слот (`boot_b`) як одноразовий запуск (`tries=1`), перемкне UFS `bBootLunEn` і перезавантажить планшет прямо в iPadOS.
5. На самому початку запуску завантажувач UEFI автоматично відновить слот Android і UFS `bBootLunEn`. Завдяки цьому звичайне вимкнення, перезавантаження чи примусовий ресет завжди безпечно повернуть вас в Android.

---

## Варіант B: 2-в-1 TWRP / OrangeFox ZIP (`hakios-nabu-twrp.zip`)

`hakios-nabu-twrp.zip` — це захищений від окирпичування 2-в-1 ZIP для TWRP / OrangeFox на `nabu`. Під час прошивки режим обирається кнопками гучності:

- **`Vol+` — Dual-Boot (DSU)** *(за замовчуванням)*: зберігає Android, робить бекап Android `boot` та прошиває `boot.img` в активний слот для прямого завантаження в iPadOS.
- **`Vol-` — Standalone iPadOS**: записує `system.img` напряму в `super` та готує весь розділ `userdata` під HFS+ (замінює Android).

> [!TIP]
> **Автовибір режиму за назвою файлу:** ви можете перейменувати ZIP, додавши в назву `dualboot` (напр., `hakios-nabu-dualboot.zip`) або `standalone` (напр., `hakios-nabu-standalone.zip`), щоб пропустити вибір режиму. Для Standalone інсталятор усе одно попросить підтвердження натисканням `Vol-`.

### Режим B1: Dual-Boot (`Vol+`) — зі збереженням Android

1. **Спершу встановіть `system.img` у DSU** (якщо ще не робили цього): через **HakiOS Installer** в Android (кнопка **Install iPadOS**) або з ПК командою `bash scripts/install-dsu.sh`.
2. Скопіюйте `hakios-nabu-twrp.zip` та `hakios-restore-android-twrp.zip` у внутрішню пам’ять (наприклад, `/sdcard/Download/`).
3. Перезавантажтеся у **TWRP / OrangeFox** (затисніть **Гучність Вгору + Живлення** або виконайте `adb reboot recovery`) та розшифруйте `/data`, щоб зберігся автоматичний бекап Android `boot`.
4. Натисніть **Install**, оберіть `hakios-nabu-twrp.zip` і зробіть свайп для підтвердження.
5. Коли інсталятор запитає режим, натисніть **Гучність Вгору (`Vol+`)**.
   - Скрипт перевірить, що пристрій — саме `nabu`, звірить SHA-256 образу `boot.img`, автоматично збереже бекап Android `boot` у `/data/media/0/hakios-android-boot<slot>-backup.img`, перевірить наявність DSU, прошьє `boot.img` і виконає повторну перевірку SHA-256 записаних байтів.
6. Натисніть **Reboot System** — планшет завантажиться безпосередньо в iPadOS.

### Режим B2: Standalone iPadOS (`Vol-`) — уся пам’ять, без DSU та без Android

> [!WARNING]
> **Режим Standalone повністю стирає Android і всі дані на планшеті!**
> Обов’язково скопіюйте все важливе на ПК чи флешку перед початком.

1. Розпакуйте `system.img.zst` у `system.img` і покладіть `system.img` в одне з підтримуваних місць (перевіряються в такому порядку):
   - усередині самого ZIP (`system.img`)
   - `/data/media/0/Download/system.img`
   - `/data/media/0/system.img`
   - `/sdcard/Download/system.img`
   - `/sdcard/system.img`
   - `/external_sd/system.img`
   - `/usb_otg/system.img`
2. Скопіюйте `hakios-nabu-twrp.zip` на планшет або USB OTG.
3. Зайдіть у **TWRP / OrangeFox** (розшифруйте `/data`, якщо `system.img` у внутрішній пам’яті).
4. Натисніть **Install**, оберіть `hakios-nabu-twrp.zip` і підтвердіть прошивку.
5. Натисніть **Гучність Вниз (`Vol-`)**, щоб обрати **Standalone**.
   - Скрипт знайде `system.img`, перевірить APFS-сигнатуру (`NXSB` зі зміщенням 32 байти) і переконається, що образ вміщується у `super`. Якщо щось не так — прошивка безпечно перерветься до зміни розділів.
6. Натисніть **Гучність Вниз (`Vol-`)** ще раз для підтвердження стирання (або **`Vol+`** для скасування).
   - Скрипт прошьє `system.img` у `super`, очистить початок `userdata` (1 MiB), щоб UEFI `loader.efi` автоматично створив повнорозмірний том HFS+ при першому запуску, а потім прошьє та перевірить `boot.img`.
7. Натисніть **Reboot System**. При першому завантаженні UEFI автоматично ініціалізує розділ даних HFS+ на всю пам’ять планшета й запустить iPadOS.

Детальніше про TWRP-інсталятор: [Documentation/twrp-flashing.md](../../Documentation/twrp-flashing.md).

---

## Варіант C: Через ПК (`adb` / `fastboot`)

Цей спосіб підійде для швидкого тестування з комп’ютера або постійного прошивання слота `boot`.

### 1. Встановлення `system.img` у DSU через ADB

Підключіть планшет до ПК в Android (із увімкненим налагодженням по USB та root через `adb`):

```sh
bash scripts/install-dsu.sh ./release-files
```

*(Також можна передати напряму розпакований файл `system.img` або тег релізу.)*

### 2. Запуск HakiOS

**Спосіб C1 — Тимчасовий запуск у RAM (не змінює розділи Android):**

```sh
bash scripts/boot.sh boot.img
```

Або вручну з режиму Fastboot (`adb reboot bootloader`):

```sh
fastboot boot boot.img
```

**Спосіб C2 — Постійне прошивання `boot` (запуск в iPadOS без ПК при кожному ввімкненні):**

Спершу перевірте активний слот (`a` або `b`):

```sh
fastboot getvar current-slot
```

Прошийте `boot.img` в активний слот (наприклад, `boot_a`; якщо активний `b` — використовуйте `boot_b`):

```sh
fastboot flash boot_a boot.img
fastboot reboot
```

> [!TIP]
> Щоб повернутися в Android після `fastboot flash boot_a`, просто прошийте назад ваш стоковий або Magisk-патчений `boot.img` від Android (див. [Видалення та повернення на Android](uninstall.md)).

---

## Що далі?

- Як оновлювати систему без втрати даних: **[Оновлення iPadOS](update.md)**
- Як повернутися на Android або видалити HakiOS: **[Видалення та повернення на Android](uninstall.md)**
- Якщо щось пішло не так: **[Вирішення проблем та FAQ](troubleshooting.md)**
