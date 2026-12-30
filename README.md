# ESP32 Studio

ESP32 Studio — русскоязычная графическая оболочка над **Arduino CLI 1.4.1** для
ESP32. Arduino IDE не требуется для ESP32 Studio. Приложение и установщик
рассчитаны на обычного пользователя Windows 10/11 x64; другие платы и ядра
(AVR, SAM, STM32, RP2040 и
т.п.) не устанавливаются.

## Архитектура

- **C++17 + Win32 API**, кросс-сборка Zig. Electron, .NET и Arduino IDE не
  нужны.
- **NSIS**: один per-user `ESP32Studio-Setup.exe`, ярлыки и selective
  uninstaller. Скетчи сохраняются; кэш удаляется только после отдельного
  подтверждения.
- Безопасный process runner: `CreateProcessW`, отдельные аргументы без shell,
  Unicode-пути, streaming stdout/stderr, timeout и cancellation.
- Собственный JSON parser для CLI JSON и локальных metadata; regex используется
  только для разбора `#include` и `library.properties`, а не для JSON.

### Локальные pinned indexes

В `data/` поставляются:

- `package_esp32_index.json` — snapshot официального ESP32 index Espressif;
- `library_index.json` — curated каталог девяти pinned библиотек и их
  dependencies;
- `bootstrap.json` — core `3.0.7`, compilers для curated плат, common tools и
  builtin discovery/monitor metadata с SHA-256.

Перед каждым CLI-вызовом `Bootstrap` формирует локальные
`<data_dir>/package_index.json` и `<data_dir>/library_index.json`. Их присутствие
не даёт Arduino CLI 1.4.1 выполнить скрытую first-update загрузку default
Arduino indexes. Обычный index содержит только выбранный `esp32:esp32` core и
нужные ему tool dependencies. Builtin package добавляется только во временную
явную операцию установки discovery tools; после неё ordinary index снова
восстанавливается.

Это позволяет ограничить загрузки, но core ESP32 остаётся монолитным пакетом.
GUI предлагает только curated FQBN, а не все платы из core. Для выбранной платы
устанавливается только её compiler и общие инструменты; переключение на другую
curated плату может докачать другой compiler после подтверждения.

Curated список:

`esp32:esp32:esp32`, `esp32:esp32:esp32s3`, `esp32:esp32:esp32c3`,
`esp32:esp32:esp32c6`, `esp32:esp32:esp32h2`, `esp32:esp32:nodemcu-32s`,
`esp32:esp32:esp32wrover`, `esp32:esp32:esp32doit-devkit-v1`,
`esp32:esp32:esp32s2`.

## Установка и первый запуск

1. Запустите `ESP32Studio-Setup.exe` от обычного пользователя. По умолчанию
   используется `%LOCALAPPDATA%\Programs\ESP32Studio`; выбранный каталог должен
   быть новым, пустым или ранее созданным установщиком ESP32 Studio.
2. При первом запуске открывается мастер. Выберите curated плату.
3. До загрузки мастер показывает состав операции и примерный объём архивов и
   просит подтверждение. Кэшированные архивы не скачиваются повторно. Есть
   cancel и понятный журнал CLI.
4. Мастер устанавливает только `esp32:esp32@3.0.7`, выбранный toolchain и
   discovery tools. Затем по выбору ставит базовые библиотеки:
   `ArduinoJson`, `DHT sensor library`, `Adafruit GFX Library`,
   `Adafruit SSD1306`, `PubSubClient`, `FastLED`, `AsyncTCP`. Зависимости
   `Adafruit Unified Sensor` и `Adafruit BusIO` разрешаются из curated index.
   `WiFi` и `Preferences` поставляются core. `ESPAsyncWebServer` не добавляется
   молча из-за совместимости с AsyncTCP/core.
5. Создайте Blink для выбранной платы и нажмите **Скомпилировать**.

## Отдельный Arduino IDE 2.x

В каталоге `arduino-ide/` добавлен независимый Windows x64 установщик официального
**Arduino IDE 2.3.11**: `ArduinoIDE-Portable-Setup.exe`. Он не заменяет и не
изменяет ESP32 Studio или `ESP32Studio-Setup.exe`.

Установщик является лёгким online bootstrap: пользователь выбирает новый пустой
каталог, затем программа скачивает официальный ZIP с GitHub, проверяет SHA-256
и распаковывает его. Для запуска используйте `Start-ArduinoIDE.exe` из ярлыка:
launcher перенаправляет home, Electron, Arduino CLI, кэш и временные файлы в
`data` внутри выбранного каталога и передаёт `--user-data-dir` и официальный
`--electronUserData`.
Подробный layout и команды сборки находятся в `arduino-ide/README.md`.

Это launcher вокруг официального релиза, не сторонний portable-форк. Строгое
отсутствие записей вне выбранного каталога ещё нужно проверить на чистой
Windows 10/11 x64; официальный Windows ZIP и Windows runtime недоступны в этой
песочнице. ESP32 Studio по-прежнему не требует Arduino IDE.

AsyncTCP имеет registry name `AsyncTCP`, а в `library.properties` ZIP указано
`Async TCP`. Сравнение имён игнорирует регистр и разделители, поэтому повторная
установка не запускается из-за этого различия.

## Компиляция и библиотеки

Перед компиляцией редактируемый файл сохраняется на диск. `Arduino::compile`
вызывает `ensure_core(fqbn)` и `ensure_builtin_tools()`, а не только проверку
библиотек; upload использует ту же подготовку. Рекурсивный scanner просматривает
`.ino`, `.h`, `.hpp`, `.c`, `.cc`, `.cpp` и подкаталоги скетча.

Если включён **Автоустановка библиотек**:

```cpp
#include <ArduinoJson.h>
// lib: DHT sensor library@1.4.7
#include <DHT.h>
```

приложение:

- пропускает core headers и уже установленные библиотеки;
- ищет по локальному `providesIncludes` через JSON `lib search`;
- показывает, какой header и файл потребовали библиотеку;
- выполняет `arduino-cli lib install Name@version` с зависимостями;
- повторяет compile, если установилась дополнительная библиотека;
- открывает GUI-выбор при нескольких provider для одного header — молчаливого
  угадывания нет.

Автоустановка отключается в настройках. Повторная установка уже присутствующей
библиотеки не выполняется. Для отсутствующей pinned версии даётся понятная
ошибка вместо незаметной замены на другую версию.

## Интерфейс и данные

Нативный тёмный Win32 interface содержит редактор нескольких файлов, список
скетча, compile/upload, журнал, менеджер библиотек, настройки, COM-порт и serial
monitor. Финальная визуальная проверка на Windows ещё требуется; это не
утверждается как полностью готовый Windows UI.

- `<папка программы>\arduino-cli.exe` и `arduino-cli.yaml` — CLI и config.
- `<папка программы>\arduino15` — core, indices, archives и библиотеки в
  `arduino15\user\libraries`.
- `%LOCALAPPDATA%\ESP32Studio\sketchbook` — скетчи пользователя, отдельно от
  библиотек CLI.
- `%LOCALAPPDATA%\ESP32Studio\Logs\esp32studio.log` — постоянный журнал.
- Кнопка **Очистить кэш** удаляет только CLI cache; скетчи не трогает. Локальные
  indexes восстанавливаются из поставляемых `data/` при следующем вызове.

Настройки позволяют задать data/sketchbook paths, proxy, auto-install,
подробный log и interval. Дополнительные board URLs не являются способом
установить другие ядра: принимает только официальный ESP32 URL для совместимости
со старыми настройками, а установка всё равно использует bundled pinned index.

## Сборка из исходников

Требования: Windows 10/11 x64, PowerShell 5.1+, Windows `tar.exe` и internet для
первой сборки. Zig и NSIS можно передать через `-ZigPath` и `-MakensisPath`;
иначе скрипт скачивает pinned npm archives и проверяет SHA-256. Arduino CLI тоже
скачивается с проверкой SHA-256, исходный архив сохраняется для GPL notices.

Online (лёгкий installer, рекомендуемый):

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Mode Online
```

Offline (pinned payload; требует явного подтверждения большой загрузки):

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 `
  -Mode Offline -ConfirmLargeDownload
```

Offline build формирует тот же минимальный local index и устанавливает core,
selected classic-ESP32 toolchain, discovery tools и base libraries в
`build/offline/arduino15`. Другие curated compilers докачиваются позже после
подтверждения. Extracted payload может занимать несколько GiB; это не скрытая
загрузка на конечном ПК. Offline build в этой песочнице не выполнялся: нет
PowerShell и реальный core archive недоступен из-за network restrictions.

Итоговый installer, размер и SHA-256 печатаются в конце `build.ps1`.

## Что проверено и что ещё нужно проверить

Проверено в этой песочнице:

- `core tests: OK` — JSON, Unicode и recursive include scanner;
- `bootstrap tests: OK` — все curated FQBN, два режима local index, tool paths,
  numeric core version selection, executable check для builtin tools и recovery
  damaged `platform.local.txt`;
- `static checks: OK`, включая создание install directory и per-user NSIS;
- полный Windows x64 link всех модулей Zig с manifest/version resources;
- реальный Arduino CLI 1.4.1 на локальных fixture данных: `provides:DHT.h`,
  установка ArduinoJson, DHT с зависимостью и `AsyncTCP@3.6.1`, SHA-256;
- isolated fixture с реальным CLI установил builtin discovery/monitor tools из
  temporary index и не выдал повторных warnings после возврата ordinary index;
- isolated core-install fixture проверил selected tool dependencies и
  expansion `compiler.path` через `board details`; это не реальная сборка ESP32;
- current online `ESP32Studio-Setup.exe` успешно собран NSIS в песочнице;
- `Arduino IDE installer static checks: OK`; Windows x64 launcher и отдельный
  `ArduinoIDE-Portable-Setup.exe` успешно собраны NSIS в песочнице.

Не проверено здесь:

- запуск installer и GUI на чистой Windows;
- downloading и installation реального ESP32 core 3.0.7 (GitHub release
  redirect/TLS и `fetch_page` HTTP 500 в песочнице);
- реальная компиляция Blink с ESP32 toolchain;
- upload и serial monitor на физической ESP32/COM port;
- выполнение `build.ps1` (online и offline) и deinstaller на Windows;
- скачивание, установка и запуск официального Arduino IDE 2.3.11 на чистой
  Windows, а также строгий containment всех его данных в выбранном каталоге.

Эти сценарии нужно проверить на Windows с ESP32 и internet. Fixture и локальные
архивы не считаются production installation или успешным Blink build.

## Лицензии

Собственный код — MIT (`LICENSE`). Arduino CLI — GPLv3; текст и исходный архив
находятся в `licenses/`. Происхождение core, toolchain и библиотек, а также
их hashes описаны в `THIRD_PARTY_NOTICES.md`.
