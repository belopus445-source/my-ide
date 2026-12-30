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

## ESP32 core и библиотеки

Ядро загружается во время первой настройки только из официального индекса
Espressif: https://espressif.github.io/arduino-esp32/package_esp32_index.json
и только как `esp32:esp32`. Библиотеки загружаются через официальный индекс
Arduino CLI. Их лицензии находятся в загруженных каталогах библиотек; приложение
не переписывает и не скрывает эти лицензии.
