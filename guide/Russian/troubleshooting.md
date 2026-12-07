[`⬅️ На главную`](README.md) &nbsp; [`🚀 Установка`](install.md) &nbsp; [`🔄 Обновление`](update.md) &nbsp; [`🗑️ Удаление`](uninstall.md)

# Решение проблем и FAQ

Ответы на самые частые вопросы, способы исправления ошибок и инструкция по снятию логов для баг-репортов.

---

## Частые вопросы (FAQ)

<details>
<summary><b>Стирает ли Dual-Boot (HakiOS Installer) мои данные Android?</b></summary>
<p>Нет. В режиме Dual-Boot HakiOS устанавливается внутрь контейнера <b>Android DSU</b> и использует одноразовое переключение слота A/B (<code>tries=1</code>). Ранний загрузчик UEFI сам возвращает слот Android при каждом старте, поэтому выключение или перезагрузка всегда безопасно возвращают планшет в Android.</p>
</details>

<details>
<summary><b>Поддерживается ли Xiaomi Pad 5 Pro (<code>elish</code>)?</b></summary>
<p>Нет. Поддерживается исключительно <b>Xiaomi Pad 5 (<code>nabu</code>, Snapdragon 860 / SM8150)</b>. Проверить модель можно командой <code>adb shell getprop ro.product.device</code>.</p>
</details>

<details>
<summary><b>Можно ли загружаться сразу в iPadOS без Android и без ПК?</b></summary>
<p>Да. Прошейте <code>hakios-nabu-twrp.zip</code> через TWRP / OrangeFox — выберите <b>Vol+</b> для постоянного Dual-Boot (с 1-tap возвратом через <code>hakios-restore-android-twrp.zip</code>) или <b>Vol-</b> для режима Standalone (вся память под iPadOS). Также можно прошить <code>fastboot flash boot_a boot.img</code> с ПК.</p>
</details>

<details>
<summary><b>Почему <code>system.img.zst</code> иногда разделён на <code>.part00</code> / <code>.part01</code>?</b></summary>
<p>GitHub Releases ограничивает размер одного файла до 2.00 ГБ. CI сжимает образ с помощью <code>zstd --ultra -22 --long=27</code> и делит его на части по 1950 МиБ, только если архив превышает 2 ГБ. Склейте и распакуйте части одной командой:</p>
<pre><code>cat system.img.zst.part* | zstd -d -o system.img</code></pre>
</details>

<details>
<summary><b>Почему не работают вход в Apple Account, App Store и iCloud?</b></summary>
<p>Облачные сервисы и DRM Apple требуют аппаратной криптографической аттестации Apple Silicon (SEP / FairPlay), которой нет на Snapdragon 860. Для установки приложений и твиков используйте предустановленные <b>TrollStore</b> (IPA) и <b>Sileo</b> (Procursus + ElleKit).</p>
</details>

---

## Частые проблемы и их решение

| Проблема / симптом | Как исправить |
|---|---|
| **HakiOS Installer не открывает образ системы** | Передайте распакованный сырой файл `system.img` (из `zstd -d system.img.zst -o system.img`), а не сжатый `.zst` или `.part00`. Поддерживаемые форматы описаны в [документации установщика](../../tools/android/hakios-installer/README.md). |
| **Ошибка нехватки свободного места (Insufficient storage)** | Уменьшите размер раздела данных iPadOS в ползунке установщика так, чтобы для Android оставалось минимум **5 ГБ** свободного места. |
| **Планшет не загружается или завис на тексте загрузки** | Удерживайте кнопку **Питание ~10 секунд** для принудительной перезагрузки — одноразовый A/B автоматически вернёт вас в Android. Чтобы выяснить причину, подключите USB-кабель к ПК и снимите лог командой `bash scripts/logs.sh --log`. |
| **ПК не видит планшет в `adb` или `fastboot`** | Проверьте `adb devices` (в Android) или `fastboot devices` (в загрузчике). Убедитесь, что включена отладка по USB, установлен драйвер (на Windows) и используется кабель с поддержкой передачи данных (попробуйте другой порт USB). |
| **TWRP ZIP не находит `system.img` в режиме Standalone** | Убедитесь, что вы распаковали `.zst` в `system.img` и положили его в `/sdcard/Download/system.img`, `/data/media/0/Download/system.img` или `/usb_otg/system.img`, а раздел `/data` расшифрован в TWRP. |
| **TWRP ZIP предупреждает, что DSU не найден (Dual-Boot)** | Сначала установите `system.img` в DSU из Android через **HakiOS Installer** или `scripts/install-dsu.sh`. Если вы уже перезагрузились без DSU, войдите в TWRP (**Громкость вверх + Питание**), прошейте `hakios-restore-android-twrp.zip` и вернитесь в Android. |
| **Кнопки громкости не срабатывают в TWRP ZIP** | Если `getevent` недоступен в вашей сборке рекавери, скрипт безопасно выберет Dual-Boot по умолчанию. Чтобы явно задать режим, переименуйте ZIP так, чтобы имя содержало `dualboot` или `standalone`. |
| **Не получается войти в Apple ID / App Store** | Облачные сервисы Apple не поддерживаются. Используйте **TrollStore** и **Sileo**. |

---

## Снятие диагностических логов

Если вы столкнулись с багом, зависанием или паникой ядра, снимите логи во время работы или загрузки iPadOS, подключив планшет к ПК по USB:

```sh
# Снять полный лог загрузчика UEFI и ядра XNU
bash scripts/logs.sh --log

# Сделать скриншот экрана по USB
bash scripts/logs.sh --screenshot

# Безопасно синхронизировать диск и перезагрузить планшет в Android
bash scripts/logs.sh --reboot
```

### Как правильно оформить баг-репорт

Перед созданием тикета на **[GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues/new/choose)** или отправкой сообщения в **[Telegram-чат](https://t.me/ipadosnabu)** приложите:

1. Ветку и тег релиза (например, `18.6.2` / `ipados-18.6.2`).
2. Режим установки (Dual-Boot APK, TWRP `Vol+`, TWRP Standalone `Vol-`, или `fastboot boot`) и вашу прошивку Android.
3. Пошаговое описание того, как воспроизвести проблему.
4. Выдержку из лога `bash scripts/logs.sh --log` *(удалите личные данные и идентификаторы устройства; не прикладывайте проприетарные файлы)*.
