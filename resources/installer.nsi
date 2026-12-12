Unicode true
!include "FileFunc.nsh"
!ifndef SS_STAGE
  !error "SS_STAGE is required"
!endif
!ifndef SS_OUTPUT
  !error "SS_OUTPUT is required"
!endif
Name "SmartSchedule 智能课表"
OutFile "${SS_OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\SmartSchedule"
RequestExecutionLevel user
SetCompressor /SOLID lzma
ShowInstDetails show
ShowUninstDetails show
Page directory
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles
LoadLanguageFile "${NSISDIR}\Contrib\Language files\SimpChinese.nlf"
Var TestMode

Function .onInit
  StrCpy $TestMode 0
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/TESTMODE" $1
  IfErrors +2 0
  StrCpy $TestMode 1
FunctionEnd
Function un.onInit
  StrCpy $TestMode 0
  ${un.GetParameters} $0
  ClearErrors
  ${un.GetOptions} $0 "/TESTMODE" $1
  IfErrors +2 0
  StrCpy $TestMode 1
FunctionEnd

Section "SmartSchedule"
  SetShellVarContext current
  SetOutPath "$INSTDIR"
  File "${SS_STAGE}\SmartScheduleApp.exe"
  File "${SS_STAGE}\README.txt"
  SetOutPath "$INSTDIR\resources"
  File "${SS_STAGE}\resources\background.jpg"
  SetOutPath "$INSTDIR\licenses"
  File "${SS_STAGE}\licenses\SQLite.txt"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  StrCmp $TestMode 1 done
  SetOutPath "$INSTDIR"
  CreateDirectory "$SMPROGRAMS\SmartSchedule"
  CreateShortcut "$SMPROGRAMS\SmartSchedule\SmartSchedule.lnk" "$INSTDIR\SmartScheduleApp.exe"
  CreateShortcut "$SMPROGRAMS\SmartSchedule\卸载.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortcut "$DESKTOP\SmartSchedule.lnk" "$INSTDIR\SmartScheduleApp.exe"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule" "DisplayName" "SmartSchedule 智能课表"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule" "DisplayVersion" "0.2.0"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule" "UninstallString" '$\"$INSTDIR\Uninstall.exe$\"'
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule" "NoRepair" 1
done:
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  StrCmp $TestMode 1 files
  ReadRegStr $0 HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule" "InstallLocation"
  StrCmp $0 $INSTDIR 0 files
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SmartSchedule"
  Delete "$DESKTOP\SmartSchedule.lnk"
  Delete "$SMPROGRAMS\SmartSchedule\SmartSchedule.lnk"
  Delete "$SMPROGRAMS\SmartSchedule\卸载.lnk"
  RMDir "$SMPROGRAMS\SmartSchedule"
files:
  Delete "$INSTDIR\SmartScheduleApp.exe"
  Delete "$INSTDIR\README.txt"
  Delete "$INSTDIR\resources\background.jpg"
  Delete "$INSTDIR\licenses\SQLite.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR\resources"
  RMDir "$INSTDIR\licenses"
  RMDir "$INSTDIR"
  ; User databases live separately in LocalAppData\SmartSchedule and survive.
SectionEnd
