# Проверки ESP32 Studio

Из корня репозитория:

```sh
g++ -std=c++17 -Isrc tests/core_tests.cpp src/json.cpp src/sketch.cpp -o /tmp/esp32-core-tests
/tmp/esp32-core-tests
python3 tests/static_checks.py
```

`core_tests` проверяет JSON (включая UTF-8/Unicode escapes и roundtrip),
рекурсивный сканер `.ino/.cpp`, игнорирование commented include и directive
`// lib: Name@version`.

`static_checks` проверяет curated FQBN, единственную автоматическую команду
установки `esp32:esp32`, per-user NSIS и pinned SHA-256.

Для проверки QV resolve с Arduino CLI 1.4.1 использован локальный
`library_index.json` с `providesIncludes`. Команда
`arduino-cli lib search "provides:DHT.h" --json` вернула
`DHT sensor library 1.4.4`; аналогично `ArduinoJson.h` вернул `ArduinoJson
7.0.4`, а отсутствующий header вернул пустой список. Реальная сетевая установка
и компиляция ESP32 требуют Windows, интернет и toolchain, недоступные в этой
песочнице.
