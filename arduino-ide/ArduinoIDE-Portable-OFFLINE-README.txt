Arduino IDE 2.3.11 Portable — OFFLINE Windows x64 archive
=========================================================

Содержимое
----------
Архив содержит официальные бинарные файлы Arduino IDE 2.3.11 и launcher
Start-ArduinoIDE.exe. Online installer, Download-ArduinoIDE.ps1 и другие
скрипты сетевой установки в архив не включены.

Установка без интернета
-----------------------
1. Распакуйте весь ZIP в выбранный каталог, например D:\Arduino IDE Portable.
2. Запустите Start-ArduinoIDE.exe из этого каталога, а не Arduino IDE.exe
   напрямую. Launcher создаёт пользовательские каталоги и перенаправляет
   home, Electron, Arduino CLI, кэш и temp внутрь data.
3. Не требует запуска установщика и не скачивает саму программу Arduino IDE.

Структура данных
----------------
  data\home\.arduinoIDE\       конфигурация backend Arduino IDE
  data\app-data\               Electron userData
  data\Arduino15\              cores, packages, indices и staging
  data\Sketchbook\             скетчи и пользовательские библиотеки
  data\build-cache\            кэш компиляции
  data\Temp\                   временные файлы
  data\AppData\Roaming\        перенаправленный APPDATA
  data\AppData\Local\          перенаправленный LOCALAPPDATA

Важно про офлайн-компиляцию
---------------------------
Этот архив содержит саму Arduino IDE, но НЕ содержит ESP32 cores, toolchains
и библиотеки. При установке ядер или библиотек Arduino IDE может обращаться
к интернету. Для полностью офлайн-компиляции их нужно добавить заранее в
data\Arduino15 и data\Sketchbook либо использовать отдельный офлайн-пакет.

Безопасность и проверка
-----------------------
Исходный официальный ZIP:
arduino-ide_2.3.11_Windows_64bit.zip
SHA-256: c52f6bb6ae8ca511875d28b76d552c835a2f8c4dc0ef823614e0a107021a0544

Это launcher вокруг официального релиза, не сторонний portable-форк.
Строгое отсутствие записей вне выбранного каталога должно быть проверено
на чистой Windows 10/11 x64. Сборка archive не заменяет Windows runtime test.

Лицензия
--------
Официальная AGPL-лицензия Arduino IDE включена как ArduinoIDE-LICENSE.txt.
