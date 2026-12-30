Unicode true
Name "ESP32 Studio"
OutFile "..\ESP32Studio-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\ESP32Studio"
InstallDirRegKey HKCU "Software\ESP32Studio" "InstallDir"
RequestExecutionLevel user
SetCompressor lzma
CRCCheck on
SetDateSave on
BrandingText "ESP32 Studio · per-user installation"
VIProductVersion "1.0.0.0"
VIAddVersionKey "ProductName" "ESP32 Studio"
VIAddVersionKey "FileDescription" "ESP32 Studio per-user installer"
VIAddVersionKey "FileVersion" "1.0.0.0"
VIAddVersionKey "ProductVersion" "1.0.0.0"
VIAddVersionKey "LegalCopyright" "ESP32 Studio contributors (MIT); Arduino CLI (GPLv3)"

!include "MUI2.nsh"
!define MUI_ABORTWARNING "Прервать установку ESP32 Studio?"
!define MUI_WELCOMEFINISHBITMAP_NOSTRING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Russian"
!insertmacro MUI_LANGUAGE "English"

Var StartMenuFolder

; The directory page is intentionally available, but installation is limited
; to a new/empty directory or a directory previously created by ESP32 Studio.
; This prevents selecting an existing documents/system directory and later
; deleting its contents during uninstallation.
Function ValidateInstallDirectory
    StrLen $R2 $INSTDIR
    IntCmp $R2 0 validate_invalid_directory
    StrCpy $R3 $INSTDIR 1 -1
    StrCmp $R3 '\' validate_invalid_directory
    StrCmp $INSTDIR $WINDIR validate_invalid_directory
    StrCmp $INSTDIR $SYSDIR validate_invalid_directory
    StrCmp $INSTDIR $PROGRAMFILES validate_invalid_directory

    IfFileExists "$INSTDIR\.ESP32Studio-install" validate_directory_ready
    FindFirst $R0 $R1 "$INSTDIR\*.*"
    IfErrors validate_directory_ready
  validate_scan_directory:
    StrCmp $R1 '.' validate_next_directory_entry
    StrCmp $R1 '..' validate_next_directory_entry
    FindClose $R0
    MessageBox MB_OK|MB_ICONSTOP "Выбранный каталог не пуст. Выберите новый пустой каталог или каталог предыдущей установки ESP32 Studio."
    Quit
  validate_next_directory_entry:
    FindNext $R0 $R1
    IfErrors validate_close_directory
    Goto validate_scan_directory
  validate_close_directory:
    FindClose $R0
  validate_directory_ready:
    Return
  validate_invalid_directory:
    MessageBox MB_OK|MB_ICONSTOP "Нельзя использовать корень диска, Windows или системный каталог как каталог установки."
    Quit
FunctionEnd

Section "ESP32 Studio application" SEC_MAIN
    SectionIn RO
    Call ValidateInstallDirectory
    SetShellVarContext current
    StrCpy $StartMenuFolder "ESP32 Studio"
    ; MUI_PAGE_DIRECTORY does not guarantee that a new directory exists yet.
    ; Create it before writing the installation marker, otherwise a clean
    ; per-user installation fails before any application files are copied.
    CreateDirectory "$INSTDIR"
    SetOutPath "$INSTDIR"

    FileOpen $R0 "$INSTDIR\.ESP32Studio-install" w
    IfErrors install_marker_failed
    FileWrite $R0 "ESP32 Studio installation marker"
    FileClose $R0
    Goto install_marker_written
  install_marker_failed:
    MessageBox MB_OK|MB_ICONSTOP "Не удалось создать маркер установки в выбранном каталоге."
    Quit
  install_marker_written:

    File /r "..\build\app\*"
    File "..\LICENSE"
    File "..\README.md"
    File "..\THIRD_PARTY_NOTICES.md"
    SetOutPath "$INSTDIR\data"
    File /r "..\data\*"
    SetOutPath "$INSTDIR\licenses"
    File /r "..\licenses\*"
    SetOutPath "$INSTDIR\source"
    File /r "..\src\*"
    File "..\build.ps1"

    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESP32Studio" \
        "DisplayName" "ESP32 Studio"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESP32Studio" \
        "UninstallString" "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESP32Studio" \
        "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESP32Studio" \
        "DisplayIcon" "$INSTDIR\ESP32Studio.exe"
    WriteRegStr HKCU "Software\ESP32Studio" "InstallDir" "$INSTDIR"

    CreateDirectory "$SMPROGRAMS\$StartMenuFolder"
    CreateShortcut "$SMPROGRAMS\$StartMenuFolder\ESP32 Studio.lnk" \
        "$INSTDIR\ESP32Studio.exe" "" "$INSTDIR\ESP32Studio.exe" 0
    CreateShortcut "$SMPROGRAMS\$StartMenuFolder\Деинсталляция.lnk" \
        "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0
    CreateShortcut "$DESKTOP\ESP32 Studio.lnk" \
        "$INSTDIR\ESP32Studio.exe" "" "$INSTDIR\ESP32Studio.exe" 0
SectionEnd

!ifdef OFFLINE_PAYLOAD
Section "Offline ESP32 payload" SEC_OFFLINE
    SectionIn RO
    # Offline builds contain a pre-populated arduino15 directory, including
    # data/user/libraries. Copy it into the selected program directory only
    # when no core is present, so a reinstall does not overwrite user cores.
    IfFileExists "$INSTDIR\arduino15\packages\esp32" offline_core_exists
    SetOutPath "$INSTDIR\arduino15"
    File /r "..\build\offline\arduino15\*"
  offline_core_exists:
    IfFileExists "$INSTDIR\arduino15\user\libraries" offline_libraries_exist
    SetOutPath "$INSTDIR\arduino15\user"
    File /r "..\build\offline\arduino15\user\*"
  offline_libraries_exist:
SectionEnd
!endif

Section "Uninstall"
    SetShellVarContext current
    StrCpy $R9 0
    IfFileExists "$INSTDIR\.ESP32Studio-install" uninstall_marker_found
    Goto uninstall_cleanup_shortcuts
  uninstall_marker_found:
    StrCpy $R9 1
    StrLen $R2 $INSTDIR
    IntCmp $R2 0 uninstall_refuse_directory
    StrCpy $R3 $INSTDIR 1 -1
    StrCmp $R3 '\' uninstall_refuse_directory
    StrCmp $INSTDIR $WINDIR uninstall_refuse_directory
    StrCmp $INSTDIR $SYSDIR uninstall_refuse_directory
    StrCmp $INSTDIR $PROGRAMFILES uninstall_refuse_directory
    Goto uninstall_cleanup_shortcuts
  uninstall_refuse_directory:
    MessageBox MB_OK|MB_ICONSTOP "Каталог установки небезопасен или не помечен как ESP32 Studio. Файлы каталога не будут удалены."
  uninstall_cleanup_shortcuts:
    Delete "$DESKTOP\ESP32 Studio.lnk"
    Delete "$SMPROGRAMS\ESP32 Studio\ESP32 Studio.lnk"
    Delete "$SMPROGRAMS\ESP32 Studio\Деинсталляция.lnk"
    RMDir "$SMPROGRAMS\ESP32 Studio"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESP32Studio"
    DeleteRegKey HKCU "Software\ESP32Studio"

    StrCmp $R9 1 0 uninstall_skip_application_directory
    ; Remove only files/directories owned by this installer. RMDir without /r
    ; for the root preserves any unrelated files the user added later.
    Delete "$INSTDIR\ESP32Studio.exe"
    Delete "$INSTDIR\arduino-cli.exe"
    Delete "$INSTDIR\arduino-cli.yaml"
    Delete "$INSTDIR\LICENSE"
    Delete "$INSTDIR\README.md"
    Delete "$INSTDIR\THIRD_PARTY_NOTICES.md"
    Delete "$INSTDIR\build.ps1"
    Delete "$INSTDIR\Uninstall.exe"
    Delete "$INSTDIR\.ESP32Studio-install"

    Delete "$INSTDIR\data\arduino-cli.yaml"
    Delete "$INSTDIR\data\blink.ino"
    Delete "$INSTDIR\data\curated-boards.json"
    Delete "$INSTDIR\data\bootstrap.json"
    Delete "$INSTDIR\data\library_index.json"
    Delete "$INSTDIR\data\package_esp32_index.json"
    RMDir "$INSTDIR\data"

    Delete "$INSTDIR\licenses\NSIS-LICENSE.txt"
    Delete "$INSTDIR\licenses\arduino-cli-LICENSE.txt"
    Delete "$INSTDIR\licenses\arduino-cli-go.mod"
    Delete "$INSTDIR\licenses\kidsblock-arduino-cli-package.json"
    Delete "$INSTDIR\licenses\source\arduino-cli-v1.4.1.tar.gz"
    RMDir "$INSTDIR\licenses\source"
    RMDir "$INSTDIR\licenses"

    Delete "$INSTDIR\source\app.manifest"
    Delete "$INSTDIR\source\arduino.cpp"
    Delete "$INSTDIR\source\arduino.h"
    Delete "$INSTDIR\source\bootstrap.cpp"
    Delete "$INSTDIR\source\bootstrap.h"
    Delete "$INSTDIR\source\boards.h"
    Delete "$INSTDIR\source\gui.cpp"
    Delete "$INSTDIR\source\json.cpp"
    Delete "$INSTDIR\source\json.h"
    Delete "$INSTDIR\source\main.cpp"
    Delete "$INSTDIR\source\process.cpp"
    Delete "$INSTDIR\source\process.h"
    Delete "$INSTDIR\source\resources.rc"
    Delete "$INSTDIR\source\sketch.cpp"
    Delete "$INSTDIR\source\sketch.h"
    RMDir "$INSTDIR\source"
    RMDir "$INSTDIR"
  uninstall_skip_application_directory:

    # Sketches are user data and are deliberately preserved. The cache is
    # removed only after an explicit question.
    MessageBox MB_YESNO "Удалить кэш Arduino CLI, журнал и настройки ESP32 Studio? Скетчи останутся." \
        IDNO uninstall_cache_preserved
    ; New versions keep CLI data and libraries in the selected program folder.
    RMDir /r "$INSTDIR\arduino15"
    RMDir /r "$INSTDIR\staging"
    ; Also clean up caches created by earlier versions.
    RMDir /r "$LOCALAPPDATA\ESP32Studio\arduino15"
    RMDir /r "$LOCALAPPDATA\ESP32Studio\staging"
    RMDir /r "$LOCALAPPDATA\ESP32Studio\Logs"
    Delete "$LOCALAPPDATA\ESP32Studio\settings.json"
  uninstall_cache_preserved:
    RMDir "$LOCALAPPDATA\ESP32Studio"
    RMDir "$INSTDIR"
SectionEnd
