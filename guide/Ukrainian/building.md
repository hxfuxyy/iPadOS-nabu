# Збірка з вихідного коду та тестування

[← Вирішення проблем](troubleshooting.md) · [Головна](../../README.md) · [Технічна документація →](../../Documentation/README.md)

У цьому розділі описано, як зібрати **HakiOS (iPadOS 27.2)** локально на Linux, запакувати 2-в-1 TWRP ZIP та запустити тести перевірки на хості.

---

## Необхідні інструменти та прошивки

1. **Операційна система:** Linux (x86_64).
2. **Інструментарій:**
   - Python 3.11+
   - Стандартні засоби збірки C, `clang` 19+, GNU `awk`
   - **Theos** із Linux `cctools` та **iPhoneOS 16.5 SDK**
   - `ldid`, заголовки OpenSSL (`libssl-dev`), `meson`, `ninja`, `7z` (7-Zip 23+), `ipsw`, `zstd`
3. **Пропрієтарні файли (не входять до Git):**
   - **IPSW Apple:** офіційний `iPad12,1` (збірка `24B119`) завантажується автоматично з CDN Apple під час збірки.
   - **Прошивка тачскріну** з вашого власного `nabu`: `novatek_nt36523_k82_fw01.bin` (шлях передається через змінну `TOUCH_FW`).
   - **UEFI-файли** у `firmware/nabu/uefi/` (див. [arch/arm64/boot/uefi/README.md](../../arch/arm64/boot/uefi/README.md)).
   - **Прошивки GPU та DSP** у `firmware/nabu/fw/` (див. [darwin/README.md](../../darwin/README.md)).

---

## Повна локальна збірка (`scripts/build-all.sh`)

Виконуйте команди з кореня репозиторію:

```sh
export TOUCH_FW=/шлях/до/novatek_nt36523_k82_fw01.bin
bash scripts/build-all.sh --all
```

Щоб переглянути всі доступні кроки та змінні середовища (наприклад, `--fetch-ipsw`, `--kernel`, `--apfs`, `--boot-img`, `--apk`, `--uefi`, `--with-jb` для Procursus/Sileo/TrollStore):

```sh
bash scripts/build-all.sh --help
```

Готові артефакти збірки зберігаються в теці `build/`.

Детальна покрокова інструкція з ручної збірки ядра, `dyld_shared_cache` та образів наведена в [Documentation/building.md](../../Documentation/building.md), а опис GitHub Actions CI/CD — у [Documentation/build-workflows.md](../../Documentation/build-workflows.md).

---

## Збірка TWRP / OrangeFox ZIP (`tools/mk-twrp-zip.sh`)

Ви можете запакувати будь-який локально зібраний `boot.img` у 2-в-1 TWRP ZIP (`Vol+` Dual-Boot / `Vol-` Standalone) або згенерувати ZIP для відновлення Android `boot` в 1 дотик (працює на Linux і macOS):

```sh
# Запакувати 2-в-1 HakiOS TWRP ZIP із локального boot.img
bash tools/mk-twrp-zip.sh build/boot.img build/hakios-nabu-twrp.zip

# Згенерувати 1-дотик ZIP для відновлення Android boot (для Dual-Boot)
bash tools/mk-twrp-zip.sh --restore build/hakios-restore-android-twrp.zip
```

Скрипт автоматично:
- перевіряє заголовок `ANDROID!` у переданому `boot.img`;
- вбудовує контрольну суму `boot.img.sha256`;
- генерує чистий POSIX `sh` `META-INF/com/google/android/update-binary`, який працює в TWRP та OrangeFox без залежності від `bash`.

---

## Запуск тестів (без підключеного планшета)

Перед надсиланням змін або після модифікації драйверів запустіть хостові модульні тести та перевірки:

```sh
# Основні тести проєкту та лінтери
make check

# Тести плагіна Metal (Adreno 640)
make -C components/metal/plugin test
```

> [!TIP]
> Якщо ви розробляєте драйвери або досліджуєте архітектуру завантаження, загляньте до повної технічної документації: [Documentation/README.md](../../Documentation/README.md).
