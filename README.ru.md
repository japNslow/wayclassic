# wayclassic

**[🇷🇺 Русский](README.ru.md) · [🇬🇧 English](README.md)**

**Легковесный Linux-раннер в духе Waydroid для запуска классических ARM-прошивок Android (2.3–11) прямо поверх ядра Linux.**

Запускает классические оболочки — **Sony Xperia UI**, **HTC Sense**, **Samsung TouchWiz**, MIUI и AOSP — без полноценной виртуальной машины, без `root` и без вмешательства в хостовые `/dev/` или сеть: через `unshare -Urmpf --mount-proc`, `overlayfs`, user-mode `qemu-arm`/`qemu-aarch64`, собственный `binderd` v7 и нативное SDL2-окно на Intel/AMD Mesa iGPU.

---

## Протестированные прошивки и честный рейтинг

| Статус | Прошивка | Версия Android | Оценка | Краткий вердикт |
| --- | --- | --- | --- | --- |
| 🥇 **Самая адекватная** | **Sony Xperia T (`LT30p`, Xperia UI)** | Android 4.1.2 (API 16) | **Плавно и стабильно** | Загрузка за ~8 сек (`SONY → XPERIA → волна`), 0 падений, плавный интерфейс, работают звук, SIM, H+, браузер, YouTube 2012, поворот и выключение |
| 🥈 **Средняя** | **HTC Desire (HTC Sense 2.1)** | Android 2.3.3 (API 10) | **Шустро, но старая ОС** | Лёгкий и быстрый рабочий стол Rosie, звук, SIM, H, сон/пробуждение, выключение; но иногда может перезапуститься `SystemUI`, а часть системных диалогов рендерится белым |
| 🥉 **С лагами и ошибками** | **Samsung Galaxy S3 Neo (`GT-I9301I`, TouchWiz)** | Android 4.4.2 (API 19) | **Работает, но тяжело** | Рабочий стол (особенно Easy Home), звук, SIM, H+ и прощальная `shutdown.qmg` работают, но интерфейс заметно лагает, бывают зависания в Настройках и окна `... has stopped` |

### Галерея (живые скриншоты из `fb0`)

| 🥇 Sony Xperia T · Android 4.1.2 (`xperia412`) | 🥈 HTC Desire · Android 2.3.3 (`htc23`) | 🥉 Samsung S3 Neo · Android 4.4.2 (`tw442`) |
| :---: | :---: | :---: |
| ![Sony Xperia T Android 4.1.2](docs/screenshots/xperia412.png) | ![HTC Desire Android 2.3.3](docs/screenshots/htc23.png) | ![Samsung Galaxy S3 Neo Android 4.4.2](docs/screenshots/tw442.png) |
| **Самая адекватная и плавная:** 0 FATAL-крашей, `SONY → XPERIA → волна`, PipeWire-звук, SIM/SMS/звонки, `H+` + `NXDOMAIN`, поворот `0°/270°/90°` с акселерометром, YouTube 2012 | **Средняя (быстрая классика 2011):** быстрый HTC Sense 2.1, звук `/dev/eac`, SIM/звонки, `H`, сон/пробуждение и выключение; редкие перезапуски `SystemUI` и белый фон в отдельных диалогах | **Работает, но лагает и ошибается:** тяжёлый TouchWiz 4.4.2 — заметные тормоза, подвисания в Настройках, окна `stopped` и NPE в `ShutdownThread` (обходится супервизором после `shutdown.qmg`) |

---

## Что уже работает ✅

- **Безопасная изоляция без `root`**: unprivileged `unshare -Urmpf --mount-proc` + `overlayfs` (базовый `/system` read-only, мгновенные снапшоты `/data`), хостовые `/dev/` и сеть не изменяются.
- **Импорт разных форматов прошивок**: CWM/TWRP `.zip`, Block-OTA `*.new.dat(.br)` + `transfer.list`, Samsung Odin `.tar`/`.tar.md5`, Sony Flashtool `.ftf` (`.sin` v2 sparse ext4 + Sony ELF `kernel.sin`), `boot.img` и raw/sparse `.img`.
- **Загрузка и родные заставки**: декодирование `/logo.rle` / `/initlogo.rle` прямо в `fb0`, фирменные `bootanimation.zip` / `bootsamsung.qmg`, родное меню выключения (`⏻ Выкл` на пульте или зажатие `F12`) с прощальной анимацией (`shutdown.qmg`, HTC `shutdown`) и чистым автозакрытием `wayclassic`.
- **Дисплей, тач и поворот экрана**: SDL2-окно на Intel/AMD Mesa iGPU, мультитач (Type A для API ≤ 13 и Type B для API 14+), живой поворот **`0° / 270° / 90°`** (`F8` или кнопки на пульте) с **виртуальным 3-осевым акселерометром** (`sensors.default.so`), чтобы поворачивался и сам Android.
- **Звук и запись экрана в MP4**: PipeWire/PulseAudio через `wayclassic-audio` (Audio HAL v1.0 с автодетектом Qualcomm CAF `set_fm_volume`, Audio HAL v2.0 и `/dev/eac` для Android 2.3), выравниватель громкости, а также запись экрана со звуком в MP4 по **`F9`** (сохраняется в `~/.local/share/wayclassic/images/<id>/shared/Movies/ScreenRecorder/`).
- **Виртуальная SIM, звонки, SMS и мобильный интернет `H+`**: собственный `rild` + `netd` + авто-APN `WayClassic Internet` (`250/01`), входящие/исходящие звонки, SMS на русском/English, полноценный `TYPE_MOBILE CONNECTED`, живой переключатель мобильных данных, **фильтр доменов в `NXDOMAIN`** прямо с пульта и локальный DNS-маппинг (`wayclassic net <id> map <домен> 127.0.0.1` + порт `80 → 18080` без `root` для ретро-серверов вроде YouTube 2012).
- **Пульт управления и отладка**: опциональный PySide6-пульт (`--panel`), потоковый лог (`-v` / `--verbose`) и системные вызовы QEMU (`--strace` / `-vv`).

## Что пока НЕ работает / известные ограничения ⚠️

- **Chrome на Android 4.1.2 (`xperia412`)**: показывает белый экран, так как его GPU-композитор требует полный OpenGL ES 2.0 command buffer (встроенный `Browser.apk` и `YouTube.apk` работают нормально).
- **Тяжёлый 3D / OpenGL ES 2.0**: реализована только базовая прослойка `wayclassic-gl`; требовательные 3D-игры и сложные GLES2-приложения пока не поддерживаются.
- **Артефакты и лаги отдельных оболочек**:
  - **Sony Xperia 4.1.2**: у части иконок на рабочем столе видны белые силуэты (особенность софтового `PixelFlinger` GLES 1.1) и в самой прошивке нет `downanimation.zip`.
  - **HTC Sense 2.3.3**: иногда под нагрузкой перезапускается `SystemUI`, в части системных диалогов рендерится белый фон, а браузер Android 2.3 не знает современные TLS 1.2/1.3 сайты.
  - **Samsung TouchWiz 4.4.2**: тяжёлая оболочка заметно тормозит под QEMU ARMv7, может подвисать в Настройках и показывать окна `... has stopped` (удобнее использовать TouchWiz Easy Home).
- **Оборудование, которого нет в эмуляции**: аппаратные видеокодеки `OMX` (используется софтовый Stagefright), камера, микрофон, Bluetooth, NFC, GPS, отдельный Wi-Fi интерфейс и реальная сотовая связь.
- **Новые Android (6–14 / One UI)**: базовая поддержка ARM64 и `binderfs` заложена, но запуск современных систем пока в разработке.

---

## Быстрый старт и горячие клавиши

```bash
make all                                   # Сборка CLI, SDL2 дисплея/аудио, binderd, glserver и ARM32/64 шимов
wayclassic doctor                          # Проверка окружения (binderfs, overlayfs, qemu, Mesa iGPU)
wayclassic import /path/to/rom.zip myrom   # Импорт ZIP / FTF / TAR / IMG
wayclassic run xperia412 --panel           # Запуск телефона + GUI-пульт (SIM, SMS, NXDOMAIN, поворот, выключение)
wayclassic run xperia412 -v                # Запуск с живым потоком логов Android
wayclassic net xperia412 block youtube.com # Добавить домен в NXDOMAIN из терминала
wayclassic call xperia412 +79990001337     # Входящий звонок на виртуальную SIM
wayclassic sms xperia412 +79990001337 "Привет!"
```

**Горячие клавиши в окне телефона:**
- `Esc` — Назад · `Home` — Домой · `F2` — Меню
- `F10` / `F11` — Громкость тише / громче
- `F12` — Короткое нажатие: сон/экран · **Зажать ~1.2с**: меню выключения Android
- `F8` — Поворот экрана (`0° → 270° → 90°`) вместе с виртуальным акселерометром
- `F9` — Старт/стоп записи экрана со звуком в MP4 (`~/.local/share/wayclassic/images/<id>/shared/Movies/ScreenRecorder/`)
- `Ctrl+Q` — Закрыть окно

## Благодарности и лицензия

Извлечение прошивок ZIP/OTA (`transfer.list`, `boot.img`, `updater-script`) и формат Bionic `PropArea` портированы на Rust из **[AEmulator](https://github.com/uxazu/aemulator)** (GPL-3.0, на базе **[SENSES](https://github.com/Istratii-tech/SENSES)**). Подробнее — в [CREDITS.md](CREDITS.md). Лицензия: **GPL-3.0-or-later**.
