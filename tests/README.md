# Проверки ESP32 Studio

Из корня репозитория:

```sh
g++ -std=c++17 -Isrc tests/core_tests.cpp src/json.cpp src/sketch.cpp -o /tmp/esp32-core-tests
/tmp/esp32-core-tests
g++ -std=c++17 -Isrc tests/bootstrap_tests.cpp src/bootstrap.cpp src/json.cpp -o /tmp/esp32-bootstrap-tests
/tmp/esp32-bootstrap-tests "$PWD"
python3 tests/static_checks.py
```

`core_tests` проверяет JSON (UTF-8, Unicode escapes и roundtrip), рекурсивный
сканер `.ino/.cpp`, игнорирование commented include, directive
`// lib: Name@version` и эквивалентность имён `AsyncTCP` / `Async TCP`.

`bootstrap_tests` использует реальные files из `data/` и временные каталоги.
Он проверяет все curated FQBN, обычный и temporary builtin index, selected
tool dependencies, platform.local.txt mapping, numeric choice между core
`3.0.9` и `3.0.10`, executable check для builtin tools и восстановление
повреждённого managed block. Dummy discovery tools в production не используются.

`static_checks` проверяет curated FQBN, pinned core reference, absence of
unsafe install, per-user NSIS, presence of bootstrap data and SHA-256 checks.

Для проверки CLI JSON и install mechanism с Arduino CLI 1.4.1 использованы
локальные fixture indexes и реальные library ZIP archives. `provides:DHT.h`
вернул `DHT sensor library 1.4.7`; ArduinoJson, DHT с зависимостью и
`AsyncTCP@3.6.1` установились в isolated `arduino15/user/libraries` с проверкой
SHA-256. Separate isolated fixture с реальным CLI установил builtin
discovery/monitor tools из temporary index; после возврата ordinary index
повторных warnings не было. Isolated core-install fixture также проверил selected
dependencies и раскрытие runtime path через `board details`, но это не реальная
компиляция ESP32.

Реальная сетевая установка ESP32 core, компиляция Blink с реальным toolchain,
upload/serial monitor на железе и PowerShell offline build требуют Windows,
internet и hardware; в этой песочнице они не заявляются как пройденные.
