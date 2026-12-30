Unicode true
Name "Arduino IDE 2.x Portable"
OutFile "..\ArduinoIDE-Portable-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\Arduino IDE Portable"
InstallDirRegKey HKCU "Software\ArduinoIDEPortable" "InstallDir"
RequestExecutionLevel user
SetCompressor lzma
CRCCheck on
SetDateSave on
BrandingText "Official Arduino IDE 2.3.11 · per-user portable launcher"
VIProductVersion "2.3.11.0"
VIAddVersionKey "ProductName" "Arduino IDE 2.x Portable Installer"
VIAddVersionKey "FileDescription" "Official Arduino IDE 2.3.11 with an isolated-data launcher"
VIAddVersionKey "FileVersion" "2.3.11.0"
VIAddVersionKey "ProductVersion" "2.3.11.0"
VIAddVersionKey "LegalCopyright" "Arduino IDE contributors (AGPL-3.0-or-later); portable launcher and installer"

!include "MUI2.nsh"
!addplugindir "..\tools\nsis\package\Plugins\x86-unicode"
!define MUI_ABORTWARNING "Прервать установку Arduino IDE 2.x?"
!define MUI_WELCOMEFINISHBITMAP_NOSTRING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\licenses\arduino-ide-LICENSE.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Russian"
!insertmacro MUI_LANGUAGE "English"

Var Archive

Function ValidateInstallDirectory
    StrLen $R2 $INSTDIR
    IntCmp $R2 0 validate_invalid_directory
    StrCpy $R3 $INSTDIR 1 -1
    StrCmp $R3 '\' validate_invalid_directory
    StrCmp $INSTDIR $WINDIR validate_invalid_directory
    StrCmp $INSTDIR $SYSDIR validate_invalid_directory
    StrCmp $INSTDIR $PROGRAMFILES validate_invalid_directory

    IfFileExists "$INSTDIR\Arduino IDE.exe" validate_already_installed
    IfFileExists "$INSTDIR\.arduino-ide-portable-install" validate_already_installed
    FindFirst $R0 $R1 "$INSTDIR\*.*"
    IfErrors validate_directory_ready
  validate_scan_directory:
    StrCmp $R1 '.' validate_next_directory_entry
    StrCmp $R1 '..' validate_next_directory_entry
    FindClose $R0
    MessageBox MB_OK|MB_ICONSTOP "Выбранный каталог не пуст. Выберите новый пустой каталог для Arduino IDE."
    Quit
  validate_next_directory_entry:
    FindNext $R0 $R1
    IfErrors validate_close_directory
    Goto validate_scan_directory
  validate_close_directory:
    FindClose $R0
  validate_directory_ready:
    Return
  validate_already_installed:
    MessageBox MB_OK|MB_ICONSTOP "Arduino IDE уже установлена в этот каталог. Удалите её или выберите другую папку."
    Quit
  validate_invalid_directory:
    MessageBox MB_OK|MB_ICONSTOP "Нельзя использовать корень диска, Windows или системный каталог как каталог установки."
    Quit
FunctionEnd

Section "Arduino IDE 2.3.11" SEC_MAIN
    SectionIn RO
    Call ValidateInstallDirectory
    SetShellVarContext current

    ; The directory page does not create a new directory. NSISdl needs the
    ; parent directory to exist before it can open the temporary ZIP path.
    CreateDirectory "$INSTDIR"
    IfErrors create_install_directory_failed
    Goto install_directory_ready
  create_install_directory_failed:
    MessageBox MB_OK|MB_ICONSTOP "Не удалось создать выбранный каталог установки. Проверьте права пользователя и путь."
    Quit
  install_directory_ready:

    ; Keep installer-only files in NSIS's temporary directory. The selected
    ; installation folder contains only the temporary download at this stage.
    InitPluginsDir
    SetOutPath "$PLUGINSDIR"
    File "Install-ArduinoIDE.ps1"
    File "Download-ArduinoIDE.ps1"
    File "Uninstall-ArduinoIDE.ps1"
    File "ArduinoIDE-Portable-README.txt"
    File "portable-bootstrap.js"
    File /oname=ArduinoIDE-LICENSE.txt "..\licenses\arduino-ide-LICENSE.txt"
    File "..\build\arduino-ide\Start-ArduinoIDE.exe"

    StrCpy $Archive "$INSTDIR\.arduino-ide-download.zip"
    DetailPrint "Downloading official Arduino IDE 2.3.11 Windows x64 ZIP..."
    NSISdl::download /TIMEOUT=300000 "https://github.com/arduino/arduino-ide/releases/download/2.3.11/arduino-ide_2.3.11_Windows_64bit.zip" "$Archive"
    Pop $R0
    StrCmp $R0 "success" download_complete
    DetailPrint "NSISdl failed: $R0. Trying PowerShell TLS 1.2 download..."
    Delete "$Archive"
    nsExec::ExecToLog 'powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PLUGINSDIR\Download-ArduinoIDE.ps1" -Url "https://github.com/arduino/arduino-ide/releases/download/2.3.11/arduino-ide_2.3.11_Windows_64bit.zip" -ArchivePath "$Archive" -ExpectedSha256 "c52f6bb6ae8ca511875d28b76d552c835a2f8c4dc0ef823614e0a107021a0544"'
    Pop $R0
    StrCmp $R0 0 download_complete
    Delete "$Archive"
    DetailPrint "PowerShell download failed with exit code $R0."
    MessageBox MB_OK|MB_ICONSTOP "Не удалось скачать официальный Arduino IDE ZIP. Проверьте интернет-соединение и попробуйте снова."
    Quit
  download_complete:

    DetailPrint "Verifying SHA-256 and unpacking Arduino IDE..."
    nsExec::ExecToLog 'powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PLUGINSDIR\Install-ArduinoIDE.ps1" -InstallDir "$INSTDIR" -ArchivePath "$Archive" -LauncherPath "$PLUGINSDIR\Start-ArduinoIDE.exe" -SupportDirectory "$PLUGINSDIR"'
    Pop $R0
    StrCmp $R0 0 install_complete
    Delete "$Archive"
    DetailPrint "PowerShell installation failed with exit code $R0."
    MessageBox MB_OK|MB_ICONSTOP "Установка не завершена. Проверьте права на выбранную папку и свободное место. Подробности показаны в журнале установки."
    Quit
  install_complete:
    Delete "$Archive"

    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ArduinoIDEPortable" \
        "DisplayName" "Arduino IDE 2.x Portable"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ArduinoIDEPortable" \
        "DisplayVersion" "2.3.11"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ArduinoIDEPortable" \
        "UninstallString" "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ArduinoIDEPortable" \
        "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ArduinoIDEPortable" \
        "DisplayIcon" "$INSTDIR\Arduino IDE.exe"
    WriteRegStr HKCU "Software\ArduinoIDEPortable" "InstallDir" "$INSTDIR"

    CreateDirectory "$SMPROGRAMS\Arduino IDE Portable"
    CreateShortcut "$SMPROGRAMS\Arduino IDE Portable\Arduino IDE 2.x.lnk" \
        "$INSTDIR\Start-ArduinoIDE.exe" "" "$INSTDIR\Arduino IDE.exe" 0
    CreateShortcut "$SMPROGRAMS\Arduino IDE Portable\Деинсталляция.lnk" \
        "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0
    CreateShortcut "$DESKTOP\Arduino IDE 2.x Portable.lnk" \
        "$INSTDIR\Start-ArduinoIDE.exe" "" "$INSTDIR\Arduino IDE.exe" 0
SectionEnd

Section "Uninstall"
    SetShellVarContext current
    IfFileExists "$INSTDIR\.arduino-ide-portable-install" uninstall_marked
    Delete "$DESKTOP\Arduino IDE 2.x Portable.lnk"
    Delete "$SMPROGRAMS\Arduino IDE Portable\Arduino IDE 2.x.lnk"
    Delete "$SMPROGRAMS\Arduino IDE Portable\Деинсталляция.lnk"
    RMDir "$SMPROGRAMS\Arduino IDE Portable"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ArduinoIDEPortable"
    DeleteRegKey HKCU "Software\ArduinoIDEPortable"
    MessageBox MB_OK|MB_ICONINFORMATION "Маркер установки отсутствует. Файлы Arduino IDE оставлены без изменений."
    Quit
  uninstall_marked:
    MessageBox MB_YESNO "Удалить Arduino IDE 2.x и все её данные из выбранного каталога? Если выбрать Нет, папка data с скетчами и настройками сохранится." \
        IDNO uninstall_preserve_data
    nsExec::ExecToLog 'powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$INSTDIR\Uninstall-ArduinoIDE.ps1" -InstallDir "$INSTDIR" -DeleteData'
    Pop $R0
    StrCmp $R0 0 uninstall_program_removed
    MessageBox MB_OK|MB_ICONSTOP "Не удалось удалить Arduino IDE. Закройте программу и её фоновые процессы, затем попробуйте снова."
    Quit
  uninstall_preserve_data:
    nsExec::ExecToLog 'powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$INSTDIR\Uninstall-ArduinoIDE.ps1" -InstallDir "$INSTDIR"'
    Pop $R0
    StrCmp $R0 0 uninstall_program_removed
    MessageBox MB_OK|MB_ICONSTOP "Не удалось удалить программные файлы Arduino IDE. Файлы не должны быть повреждены; проверьте права и попробуйте снова."
    Quit
  uninstall_program_removed:
    Delete "$INSTDIR\Uninstall-ArduinoIDE.ps1"
    Delete "$INSTDIR\Uninstall.exe"
    Delete "$DESKTOP\Arduino IDE 2.x Portable.lnk"
    Delete "$SMPROGRAMS\Arduino IDE Portable\Arduino IDE 2.x.lnk"
    Delete "$SMPROGRAMS\Arduino IDE Portable\Деинсталляция.lnk"
    RMDir "$SMPROGRAMS\Arduino IDE Portable"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ArduinoIDEPortable"
    DeleteRegKey HKCU "Software\ArduinoIDEPortable"
    ; RMDir without /r removes the folder only when it is empty. Preserved data
    ; and any user-added files are deliberately left untouched.
    RMDir "$INSTDIR"
SectionEnd
