Arduino IDE 2.3.11 Portable — OFFLINE Windows x64 archive
=========================================================

Содержимое
----------
Архив содержит официальные бинарные файлы Arduino IDE 2.3.11, launcher
Start-ArduinoIDE.exe, официальные package/library indexes и installed Windows
built-in tools (serial-discovery, mdns-discovery и serial-monitor). Online
installer, Download-ArduinoIDE.ps1 и другие скрипты сетевой установки в архив
не включены. Indexes и built-in tools добавляются на этапе сборки; при
запуске этого ZIP они не нужно скачивать.

Установка без интернета
-----------------------
1. Распакуйте весь ZIP в выбранный каталог, например D:\Arduino IDE Portable.
2. Запустите именно Start-ArduinoIDE.exe из этого каталога. Launcher также
   передаёт early Chromium userData flags, поэтому он предпочтительнее прямого
   запуска Arduino IDE.exe. Bootstrap поддерживает извлечённый portable ZIP и
   при прямом запуске, но не заменяет эти launcher flags.
   Launcher создаёт пользовательские каталоги, перенаправляет home, Electron,
   Arduino CLI, кэш и temp внутрь data и при каждом запуске восстанавливает
   portable-пути в data\home\.arduinoIDE\arduino-cli.yaml. Перед загрузкой
   official backend также выполняется portable-bootstrap.js: он перенаправляет
   os.homedir() и все managed-пути до старта Arduino CLI daemon.
3. Не требует запуска установщика и не скачивает саму программу Arduino IDE.
4. Библиотеки Library Manager должны попадать в:
   <каталог архива>\data\Sketchbook\libraries
   Если вы видите их в C:\Users\...\Documents\Arduino\libraries, закройте IDE,
   перезапустите через Start-ArduinoIDE.exe и проверьте File → Preferences →
   Sketchbook location: там должен быть абсолютный путь к data\Sketchbook
   внутри каталога архива.

Структура данных
----------------
  data\home\.arduinoIDE\       конфигурация backend Arduino IDE
  data\app-data\               Electron userData
  data\Arduino15\              cores, packages, indices, builtin libraries и staging
  data\portable-paths.json     фактические portable-пути для проверки запуска
  data\arduino-cli-path.txt    относительный путь к bundled arduino-cli.exe
  data\logs\                   журнал Electron
  data\Sketchbook\             скетчи и пользовательские библиотеки
  data\Sketchbook\libraries\   библиотеки, установленные через Library Manager
  data\Sketchbook\hardware\    локальные платформы и hardware-библиотеки
  data\build-cache\            кэш компиляции
  data\Temp\                   временные файлы
  data\AppData\Roaming\        перенаправленный APPDATA
  data\AppData\Local\          перенаправленный LOCALAPPDATA

Важно про офлайн-компиляцию
---------------------------
Этот архив содержит саму Arduino IDE, официальные indexes и built-in tools,
но НЕ содержит ESP32 cores, toolchains и пользовательские библиотеки. При
установке дополнительных ядер или загрузке библиотек из Library Manager
Arduino IDE может обращаться к интернету. Для полностью офлайн-компиляции их
нужно добавить заранее в data\Arduino15 и data\Sketchbook либо использовать
отдельный офлайн-пакет. Локальный ZIP library install через bundled CLI
размещается в data\Sketchbook\libraries без загрузки indexes или built-in tools.

Безопасность и проверка
-----------------------
Исходный официальный ZIP:
arduino-ide_2.3.11_Windows_64bit.zip
SHA-256: c52f6bb6ae8ca511875d28b76d552c835a2f8c4dc0ef823614e0a107021a0544

Это launcher вокруг официального релиза, не сторонний portable-форк. В ZIP
изменяются только официальные JavaScript entry point для ранней загрузки
bootstrap; официальные executable и arduino-cli.exe не заменяются.
Строгое отсутствие записей вне выбранного каталога должно быть проверено
на чистой Windows 10/11 x64. Сборка archive не заменяет Windows runtime test.

Лицензия
--------
Официальная AGPL-лицензия Arduino IDE включена как ArduinoIDE-LICENSE.txt.
