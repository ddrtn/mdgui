Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "WinVer.nsh"

!ifndef BUNDLE_DIR
  !error "Pass /DBUNDLE_DIR=/path/to/portable"
!endif
!ifndef OUTPUT_FILE
  !error "Pass /DOUTPUT_FILE=/path/to/installer.exe"
!endif
!ifndef ICON_FILE
  !error "Pass /DICON_FILE=/path/to/mdgui.ico"
!endif
!ifndef UNINSTALL_INCLUDE
  !error "Pass /DUNINSTALL_INCLUDE=/path/to/UninstallFiles.nsh"
!endif
!ifndef APP_VERSION
  !error "Pass /DAPP_VERSION=MAJOR.MINOR.PATCH from the bundle VERSION"
!endif

Name "MDGUI ${APP_VERSION}"
OutFile "${OUTPUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\MDGUI"
InstallDirRegKey HKCU "Software\MDGUI" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID zlib
Icon "${ICON_FILE}"
UninstallIcon "${ICON_FILE}"
VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName" "MDGUI"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "FileVersion" "${APP_VERSION}"
VIAddVersionKey "FileDescription" "MDGUI Setup"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Russian"
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  SetShellVarContext current
  ${IfNot} ${RunningX64}
    MessageBox MB_OK|MB_ICONSTOP "MDGUI требует 64-разрядную Windows."
    Abort
  ${EndIf}
  ${IfNot} ${AtLeastBuild} 17763
    MessageBox MB_OK|MB_ICONSTOP "Для этой сборки MDGUI требуется Windows 10 версии 1809 (сборка 17763) или новее. Установленные библиотеки Qt 6.9 не поддерживают более ранние версии Windows. Версию системы можно посмотреть командой winver."
    SetErrorLevel 1
    Abort
  ${EndIf}
  SetRegView 64
  ReadRegStr $0 HKCU "Software\MDGUI" "InstallDir"
  ${If} $0 != ""
    StrCpy $INSTDIR $0
  ${EndIf}
FunctionEnd

Function un.onInit
  SetShellVarContext current
  SetRegView 64
FunctionEnd

Section "MDGUI" SecApp
  SectionIn RO
  SetOutPath "$INSTDIR"
  File /r "${BUNDLE_DIR}/*"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateDirectory "$SMPROGRAMS\MDGUI"
  CreateShortCut "$SMPROGRAMS\MDGUI\MDGUI.lnk" "$INSTDIR\mdgui.exe"
  CreateShortCut "$SMPROGRAMS\MDGUI\Удалить MDGUI.lnk" "$INSTDIR\Uninstall.exe"
  WriteRegStr HKCU "Software\MDGUI" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "DisplayName" "MDGUI ${APP_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "Publisher" "MDGUI"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "DisplayIcon" "$INSTDIR\mdgui.exe"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "UninstallString" '$\"$INSTDIR\Uninstall.exe$\"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "QuietUninstallString" '$\"$INSTDIR\Uninstall.exe$\" /S'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "InstallLocation" "$INSTDIR"
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "EstimatedSize" ${APP_SIZE_KB}
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI" \
    "NoRepair" 1

  ; The x64 Microsoft VC runtime is required by the bundled mmdr.exe.
  StrCpy $0 0
  ReadRegDWORD $0 HKLM "Software\Microsoft\VisualStudio\14.0\VC\Runtimes\x64" "Installed"
  ${If} $0 != 1
    SetRegView 32
    ReadRegDWORD $0 HKLM "Software\Microsoft\VisualStudio\14.0\VC\Runtimes\x64" "Installed"
    SetRegView 64
  ${EndIf}
  ${If} $0 != 1
    IfSilent runtime_done
    MessageBox MB_YESNO|MB_ICONEXCLAMATION \
      "Для диаграмм Mermaid нужен Microsoft Visual C++ Redistributable x64. Открыть официальную страницу загрузки?" \
      IDNO runtime_done
    ExecShell "open" "https://aka.ms/vc14/vc_redist.x64.exe"
  ${EndIf}
runtime_done:
SectionEnd

Section "Uninstall"
  !include "${UNINSTALL_INCLUDE}"
  Delete "$INSTDIR\Uninstall.exe"
  Delete "$SMPROGRAMS\MDGUI\MDGUI.lnk"
  Delete "$SMPROGRAMS\MDGUI\Удалить MDGUI.lnk"
  RMDir "$SMPROGRAMS\MDGUI"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\MDGUI"
  DeleteRegKey HKCU "Software\MDGUI"
  RMDir "$INSTDIR"
SectionEnd
