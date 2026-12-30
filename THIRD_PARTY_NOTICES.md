# Сторонние компоненты и происхождение бинарников

## ESP32 Studio

Исходный код приложения в этом репозитории распространяется по MIT-лицензии
(`LICENSE`). Приложение не содержит телеметрии, рекламы или скрытых сетевых
запросов. Сетевые операции выполняются только явными командами `arduino-cli`
и видны в журнале.

## Arduino CLI 1.4.1

- Бинарник: `arduino-cli.exe`, версия 1.4.1, commit `e39419312`.
- Проект и соответствующий исходный код: https://github.com/arduino/arduino-cli
- Лицензия Arduino CLI: GNU GPL v3; полный текст: `licenses/arduino-cli-LICENSE.txt`.
- Исходный архив для соответствия GPL: `licenses/source/arduino-cli-v1.4.1.tar.gz`.
  SHA-256 архива: `5a07d1848a5e2e6fbf49aef0ba6794aa865c8b31d74ffed979eb382810725bdd`.
- Бинарный архив взят из npm-дистрибуции `kidsblock-arduino-cli@1.4.1`:
  https://registry.npmjs.org/kidsblock-arduino-cli/-/kidsblock-arduino-cli-1.4.1.tgz
  SHA-256 архива: `c8d5c560c4cdcdbad9a4b082defe38d0f49ddfb8cf7ee8da08e951e5c5af2437`.
- SHA-256 извлечённого `bin/win32-x64/arduino-cli.exe`:
  `8f73503f7ac280dc1245b085c4e856c9549eb1e88c2904c777bf229692ee4c39`.
- Метаданные npm-упаковщика сохранены в
  `licenses/kidsblock-arduino-cli-package.json` (в них указан AGPL-3.0 для
  упаковщика); сам Arduino CLI распространяется по своей GPLv3-лицензии.

## Instrumentation для сборки (не входит в установленное приложение)

- Zig 0.17.1 использовался для кросс-компиляции C++17 в Windows x64.
  npm-архив `@zigc/win32-x64@0.17.0` для воспроизводимой сборки:
  https://registry.npmjs.org/@zigc/win32-x64/-/win32-x64-0.17.0.tgz
  SHA-256: `f9c87d6e5d2185f4be5760d41f154b7d2687065806f3918b335511e9e78dc9c2`.
- NSIS 3.x использовался только как компилятор инсталлера. Лицензия NSIS:
  `licenses/NSIS-LICENSE.txt`.

## ESP32 core, toolchain и библиотеки

`data/package_esp32_index.json` — snapshot официального ESP32 index Espressif
(https://github.com/espressif/arduino-esp32, ветка `gh-pages`). Приложение не
загружает default Arduino package index и не добавляет другие board URLs.
Pinned core `3.0.7` и выбранный toolchain берутся из этого metadata; archive
URL и SHA-256 проверяются Arduino CLI при установке.

`data/library_index.json` — curated каталог девяти pinned библиотек. Их archive
URL ведут в официальные GitHub source ZIP (codeload.github.com), а размеры и
SHA-256 сохранены в JSON. Зависимости DHT/GFX/SSD1306 разрешает
Arduino CLI из того же каталога. AsyncTCP имеет registry name `AsyncTCP`, хотя
в `library.properties` ZIP указано `Async TCP`; приложение сравнивает имена без
регистра и разделителей.

Discovery/monitor archives берутся из официальных releases Arduino:
`serial-discovery` 1.5.2, `mdns-discovery` 1.1.0 и `serial-monitor` 0.15.0.
Их SHA-256 записаны в `data/bootstrap.json`; checksum для serial-monitor
проверена по официальному `v0.15.0-checksums.txt`. Builtin package добавляется
только во временный explicit installation operation, а не в ordinary CLI index.

Лицензии загруженных библиотек и toolchain находятся в их каталогах после
установки; приложение не изменяет эти лицензии и не скрывает происхождение
архивов.
