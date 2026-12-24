; TT3 VR installer (NSIS 3). Build with scripts/build-release.sh, which passes:
;   -DVERSION=0.4.1 -DSTAGE=<staged folder> -DOUTFILE=<path to TT3VR-Setup.exe>
; The setup installs the launcher + mod payload for the current user; the launcher then
; finds TT3 and installs the mod files into the game folder.
Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef VERSION
  !define VERSION "0.4.1"
!endif
!ifndef STAGE
  !define STAGE "../artifacts/release/stage"
!endif
!ifndef OUTFILE
  !define OUTFILE "../artifacts/release/TT3VR-Setup.exe"
!endif

Name "TT3 VR ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\TT3VR"
InstallDirRegKey HKCU "Software\TT3VR" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText "TT3 VR ${VERSION} - MIT License"

!define MUI_ICON "..\launcher\tt3vr.ico"
!define MUI_UNICON "..\launcher\tt3vr.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\TT3VR-Launcher.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Open the TT3 VR Launcher to install the mod into the game"
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\README.md"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Open the README"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Section "TT3 VR" SecMain
  SetOutPath "$INSTDIR"
  File "${STAGE}\TT3VR-Launcher.exe"
  File "${STAGE}\README.md"
  File "${STAGE}\CHANGELOG.md"
  File "${STAGE}\LICENSE"
  File "${STAGE}\THIRD-PARTY-NOTICES.md"
  SetOutPath "$INSTDIR\payload"
  File "${STAGE}\payload\TT3VR.asi"
  File "${STAGE}\payload\version.dll"
  File "${STAGE}\payload\openxr_loader.dll"
  File "${STAGE}\payload\TT3VR.ini"
  SetOutPath "$INSTDIR\licenses"
  File "${STAGE}\licenses\*.txt"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKCU "Software\TT3VR" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "DisplayName" "TT3 VR (launcher)"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "Publisher" "TT3 VR contributors"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "DisplayIcon" "$INSTDIR\TT3VR-Launcher.exe"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR" "EstimatedSize" "$0"

  CreateDirectory "$SMPROGRAMS\TT3 VR"
  CreateShortcut "$SMPROGRAMS\TT3 VR\TT3 VR Launcher.lnk" "$INSTDIR\TT3VR-Launcher.exe"
  CreateShortcut "$SMPROGRAMS\TT3 VR\Uninstall TT3 VR.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortcut "$DESKTOP\TT3 VR Launcher.lnk" "$INSTDIR\TT3VR-Launcher.exe"
SectionEnd

Section "Uninstall"
  ; Remove the mod from the game folder first (restores a backed-up version.dll, keeps TT3VR.ini).
  IfFileExists "$INSTDIR\TT3VR-Launcher.exe" 0 skip_mod
  IfSilent silent_remove 0
  MessageBox MB_YESNO|MB_ICONQUESTION "Also remove the TT3 VR mod files from the TT3 game folder?$\n(Your TT3VR.ini settings are kept.)" IDNO skip_mod
  silent_remove:
  ExecWait '"$INSTDIR\TT3VR-Launcher.exe" --uninstall --quiet'
  skip_mod:
  Delete "$INSTDIR\TT3VR-Launcher.exe"
  Delete "$INSTDIR\TT3VR-Launcher-detect.txt"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\CHANGELOG.md"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\THIRD-PARTY-NOTICES.md"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir /r "$INSTDIR\payload"
  RMDir /r "$INSTDIR\licenses"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\TT3 VR\TT3 VR Launcher.lnk"
  Delete "$SMPROGRAMS\TT3 VR\Uninstall TT3 VR.lnk"
  RMDir "$SMPROGRAMS\TT3 VR"
  Delete "$DESKTOP\TT3 VR Launcher.lnk"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\TT3VR"
  DeleteRegKey HKCU "Software\TT3VR"
SectionEnd
