[`⬅️ На главную`](../../README.md) &nbsp; [`📚 Техническая документация`](../../Documentation/README.md) &nbsp; [`📦 Гайд по TWRP`](../../Documentation/twrp-flashing.md)

# Сборка из исходников, TWRP ZIP и тесты

Репозиторий не содержит проприетарных файлов Apple или прошивок Xiaomi: все необходимые компоненты Apple загружаются автоматически с CDN Apple при сборке, а прошивки устройства извлекаются с вашего собственного **Xiaomi Pad 5 (`nabu`)**.

---

## Требования к окружению (Linux)

- **ОС:** Linux (x86_64)
- **Инструменты сборки:** Python 3.11+, стандартный набор C-компиляторов, `clang` 19+, GNU `awk`, Theos с Linux `cctools` и SDK `iPhoneOS 16.5`
- **Сборка образов:** `ldid`, заголовочные файлы OpenSSL (`libssl-dev`), `meson`, `ninja`, `7z` (7-Zip 23+), `ipsw`, `zstd`
- **Сборка APK (опционально):** JDK 11+, `zip`, Android SDK (`build-tools` 36.0.0 и `android-35`)

### Подготовка прошивок `nabu`

Выполняйте все команды из корня репозитория:

1. Подготовьте входные файлы UEFI в `firmware/nabu/uefi/` (см. [`arch/arm64/boot/uefi/README.md`](../../arch/arm64/boot/uefi/README.md)).
2. Поместите прошивки GPU и DSP с вашего `nabu` в `firmware/nabu/fw/` (см. [`darwin/README.md`](../../darwin/README.md)).
3. Укажите путь к прошивке тачскрина (`novatek_nt36523_k82_fw01.bin`) в переменной `TOUCH_FW`.

---

## Единая сборка (`scripts/build-all.sh`)

Скрипт `scripts/build-all.sh` автоматически скачивает официальный IPSW `iPad12,1` (`24B119` для ветки `27.2`) и собирает ядро XNU, системный образ APFS и загрузочный `boot.img`:

```sh
export TOUCH_FW=/path/to/novatek_nt36523_k82_fw01.bin
bash scripts/build-all.sh --all
```

Полезные флаги:

- `bash scripts/build-all.sh --help` — полный список шагов и переменных окружения (`--fetch-ipsw`, `--kernel`, `--apfs`, `--boot-img`, `--apk`, `--uefi`).
- `--with-jb` — включить Procursus, Sileo (ElleKit) и TrollStore в системный образ.

Подробные пошаговые команды для ручной сборки ядра, `dyld_shared_cache` и образов описаны в [`Documentation/building.md`](../../Documentation/building.md), а устройство GitHub Actions CI/CD — в [`Documentation/build-workflows.md`](../../Documentation/build-workflows.md).

---

## Сборка 2-в-1 TWRP / OrangeFox ZIP (`tools/mk-twrp-zip.sh`)

С помощью скрипта [`tools/mk-twrp-zip.sh`](../../tools/mk-twrp-zip.sh) можно упаковать любой локально собранный `boot.img` в 2-в-1 архив для TWRP / OrangeFox (работает на Linux и macOS):

```sh
# Собрать 2-в-1 прошиваемый архив HakiOS из локального boot.img
bash tools/mk-twrp-zip.sh build/boot.img build/hakios-nabu-twrp.zip

# Сгенерировать архив для 1-tap восстановления Android boot (для Dual-Boot)
bash tools/mk-twrp-zip.sh --restore build/hakios-restore-android-twrp.zip
```

Скрипт проверяет заголовок `ANDROID!` у `boot.img`, встраивает `boot.img.sha256` и генерирует POSIX-совместимый `META-INF/com/google/android/update-binary`, который работает в TWRP и OrangeFox без зависимости от `bash`.

---

## Сборка HakiOS Installer APK

Приложение собирается без Gradle и сторонних зависимостей:

```sh
ANDROID_HOME="$HOME/Android/Sdk" tools/android/hakios-installer/build.sh
```

Готовый подписанный (debug) APK появится в `out/hakios-installer.apk`.

---

## Запуск тестов на хосте

Для проверки кода планшет не требуется — хостовые тесты запускаются напрямую на Linux:

```sh
# Основные юнит-тесты и проверки репозитория
make check

# Тесты плагина Metal для Adreno 640
make -C components/metal/plugin test
```

---

## Вспомогательные скрипты

| Скрипт | Описание |
|---|---|
| `scripts/build-all.sh` | Полная или пошаговая локальная сборка из исходников |
| `scripts/install-dsu.sh` | Проверка хэшей, распаковка и установка `system.img` по ADB |
| `scripts/boot.sh` | Перевод планшета в fastboot и запуск `boot.img` в RAM |
| `scripts/logs.sh` | Снятие логов (`--log`), скриншотов (`--screenshot`) и безопасная перезагрузка (`--reboot`) |
| `scripts/usb-internet.sh` | Раздача интернета с Linux-хоста на планшет по USB (`sudo`) |
| `tools/mk-twrp-zip.sh` | Упаковка `hakios-nabu-twrp.zip` и `hakios-restore-android-twrp.zip` |
