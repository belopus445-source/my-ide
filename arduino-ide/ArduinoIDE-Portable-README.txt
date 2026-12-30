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
   Start-ArduinoIDE.exe, а не Arduino IDE.exe напрямую.

Portable layout
---------------
Программа и её launcher находятся в выбранном каталоге. Launcher создаёт и
перенаправляет пользовательские данные в подкаталог data:

  data\home\.arduinoIDE\       конфигурация, используемая backend Arduino IDE
  data\app-data\               Electron userData (early Chromium and Theia)
  data\Arduino15\              cores, packages, indices и staging
  data\Sketchbook\             скетчи и пользовательские библиотеки
  data\build-cache\            кэш компиляции
  data\Temp\                   временные файлы
  data\AppData\Roaming\        перенаправленный APPDATA
  data\AppData\Local\          перенаправленный LOCALAPPDATA
  data\arduino-cli.log         журнал Arduino CLI

Launcher задаёт HOME, USERPROFILE, APPDATA, LOCALAPPDATA, TEMP, TMP,
THEIA_CONFIG_DIR и ARDUINO_* переменные перед запуском официального Arduino
IDE.exe. Он передаёт оба параметра userData: Chromium --user-data-dir (ранний
electronStore) и официальный Arduino --electronUserData. Конфигурация
arduino-cli.yaml создаётся только при первом запуске и затем не перезаписывается.

Важно: это launcher вокруг официального релиза, а не официальный portable-форк.
Бинарные файлы Arduino IDE не модифицируются. Строгое отсутствие любых записей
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
