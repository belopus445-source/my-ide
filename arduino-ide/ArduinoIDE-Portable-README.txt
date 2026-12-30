Arduino IDE 2.x Portable Launcher
=================================

Это отдельный установщик официального Arduino IDE 2.3.11 для Windows x64.
ESP32 Studio и его установщик не изменяются и не зависят от этого каталога.

Установка
---------
1. Запустите ArduinoIDE-Portable-Setup.exe от обычного пользователя Windows.
2. Выберите новый пустой каталог. По умолчанию предлагается
   %LOCALAPPDATA%\Programs\Arduino IDE Portable.
3. Инсталлятор скачает официальный ZIP с GitHub (около 198 MiB), проверит
   SHA-256 и распакует полную программу. Нужен интернет и примерно 1 GiB
   свободного места; фактический размер распакованной программы больше ZIP.
4. Запустите Arduino IDE 2.x из меню Пуск или ярлыка. Запускайте именно
   Start-ArduinoIDE.exe: launcher передаёт early Chromium userData flags.
   Установщик также копирует portable-bootstrap.js и патчит official JS
   entry points, поэтому bootstrap доступен и при прямом запуске официального
   executable, но launcher остаётся рекомендуемым вариантом.

Portable layout
---------------
Программа и её launcher находятся в выбранном каталоге. Launcher создаёт и
перенаправляет пользовательские данные в подкаталог data:

  data\home\.arduinoIDE\       конфигурация, используемая backend Arduino IDE
  data\app-data\               Electron userData (early Chromium and Theia)
  data\Arduino15\              cores, packages, indices, builtin libraries и staging
  data\portable-paths.json     фактические portable-пути для проверки запуска
  data\arduino-cli-path.txt    относительный путь к bundled arduino-cli.exe
  data\logs\                   журнал Electron
  data\Sketchbook\             скетчи и пользовательские библиотеки
  data\build-cache\            кэш компиляции
  data\Temp\                   временные файлы
  data\AppData\Roaming\        перенаправленный APPDATA
  data\AppData\Local\          перенаправленный LOCALAPPDATA
  data\arduino-cli.log         журнал Arduino CLI

Launcher задаёт HOME, USERPROFILE, APPDATA, LOCALAPPDATA, TEMP, TMP,
THEIA_CONFIG_DIR и ARDUINO_* переменные перед запуском официального Arduino
IDE.exe. Он передаёт оба параметра userData: Chromium --user-data-dir (ранний
electronStore) и официальный Arduino --electronUserData. При каждом запуске
launcher через официальный arduino-cli config set восстанавливает portable-значения
directories.data, directories.downloads, directories.user,
directories.builtin.libraries, build_cache.path и logging.file, поэтому старый
конфиг с путями на C: не должен продолжать использоваться. Portable-bootstrap.js
загружается до официального Electron/backend entry point и переопределяет
os.homedir(), поскольку Arduino IDE 2.3.11 использует его для поиска .arduinoIDE.

Важно: это launcher вокруг официального релиза, а не официальный portable-форк.
Бинарные executable-файлы Arduino IDE не модифицируются; изменяются только
официальные JavaScript entry point для загрузки bootstrap. Строгое отсутствие любых записей
вне выбранного каталога должно быть проверено на чистой Windows 10/11 x64:
наблюдайте data, профиль пользователя, %APPDATA%, %LOCALAPPDATA%, Temp и журнал.
В сборочной песочнице официальный Windows ZIP и Windows runtime недоступны, поэтому
это не заявлено как уже проверенный production portable-режим.

Удаление
--------
Деинсталлятор спросит, удалять ли данные. При сохранении данных удаляются только
программные файлы, перечисленные в .arduino-ide-program-files.txt; папка data остаётся
внутри выбранного каталога. При удалении данных также удаляется data. Никогда не
удаляется корень диска или произвольный непустой каталог.

Исходники и сборка
------------------
Download-ArduinoIDE.ps1 — fallback-загрузка через PowerShell/TLS 1.2.
Install-ArduinoIDE.ps1 — проверка SHA-256, распаковка и транзакционная установка.
Start-ArduinoIDE.cpp — Unicode Win32 launcher.
ArduinoIDEPortable.nsi — Windows UI, загрузка, реестр, ярлыки и deinstaller.

См. README.md в корне репозитория и arduino-ide/README.md для команд сборки.
Официальная лицензия Arduino IDE включена как ArduinoIDE-LICENSE.txt.
