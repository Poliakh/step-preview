; A3D STEP Preview — one installer for:
;   * A3D STEP Thumbnails 1.0.0   (thumbnail handler, stepthumb.dll + stepthumb-render.exe)
;   * STEP Interactive Preview v2 (preview pane handler, step-preview-2.dll + step-mesh.exe)
;   * Parasolid .x_t / .x_b (the same two handlers registered on those extensions)
; Build on Windows:  installer\build.cmd
;   1. collect-payload.ps1 copies the built binaries, the VC++ runtime, licenses and
;      ПРОЧИТАЙ.txt into installer\payload\ (not stored in git).
;   2. makensis /INPUTCHARSET UTF8 installer.nsi  ->  A3D-STEP-Preview-<version>-setup.exe
Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"

!ifndef VERSION
  !define VERSION "2.5.0"
!endif
!define PAYLOAD "payload"

!define APPNAME      "A3D STEP Preview"
!define COMPANY      "Unofficial build based on A3D STEP Thumbnails"
!define UNINST_KEY   "Software\Microsoft\Windows\CurrentVersion\Uninstall\A3DStepPreview"
!define APP_KEY      "Software\A3D\StepPreview"

; Thumbnail handler
!define THUMB_CLSID  "{AE41D446-CE3B-42C7-9539-7513CF65E803}"
!define THUMB_IID    "{E357FCCD-A995-4576-B01F-234630154E96}"
!define THUMB_NAME   "A3D STEP Thumbnails"
; Preview pane handler
!define PREV_CLSID   "{3B967527-0491-4CED-93A2-E79B3018C612}"
!define PREV_V1      "{3B967526-0491-4CED-93A2-E79B3018C612}"
!define PREV_IID     "{8895B1C6-B41F-4C1C-A562-0D564250836F}"
!define PREV_NAME    "A3D STEP 3D Preview"
!define PREVHOST_APPID "{6D2B5079-2F0B-48DD-AB7F-97CEC514D30B}"
; Per-user viewer settings. AppDataLow, because the viewer runs at low integrity and the
; N key in the preview pane writes the same value.
!define VIEW_KEY     "Software\AppDataLow\A3D STEP Preview"

; Old stand-alone A3D STEP Thumbnails installer
!define OLD_THUMB_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\A3DStepThumbnails"

Name "${APPNAME}"
OutFile "A3D-STEP-Preview-${VERSION}-setup.exe"
InstallDir "$PROGRAMFILES64\A3D\STEP Preview"
InstallDirRegKey HKLM "${UNINST_KEY}" "InstallLocation"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
ShowInstDetails show
ShowUninstDetails show
BrandingText "${APPNAME} ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey /LANG=0 "ProductName" "${APPNAME}"
VIAddVersionKey /LANG=0 "CompanyName" "${COMPANY}"
VIAddVersionKey /LANG=0 "FileDescription" "${APPNAME} Setup"
VIAddVersionKey /LANG=0 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=0 "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=0 "LegalCopyright" "MIT / LGPL 2.1 (Open CASCADE)"

!define MUI_ABORTWARNING
!define MUI_ICON   "..\assets\stepthumb.ico"
!define MUI_UNICON "..\assets\stepthumb.ico"
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\ПРОЧИТАЙ.txt"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "Russian"   ; default
!insertmacro MUI_LANGUAGE "Ukrainian"
!insertmacro MUI_LANGUAGE "English"

LangString SEC_THUMB   ${LANG_RUSSIAN}   "Миниатюры STEP"
LangString SEC_THUMB   ${LANG_UKRAINIAN} "Мініатюри STEP"
LangString SEC_THUMB   ${LANG_ENGLISH}   "STEP thumbnails"
LangString SEC_PREV    ${LANG_RUSSIAN}   "3D-просмотр (вращение мышью)"
LangString SEC_PREV    ${LANG_UKRAINIAN} "3D-перегляд (обертання мишею)"
LangString SEC_PREV    ${LANG_ENGLISH}   "3D preview (rotate with mouse)"
LangString DESC_THUMB  ${LANG_RUSSIAN}   "Значки-миниатюры деталей для .step и .stp в Проводнике."
LangString DESC_THUMB  ${LANG_UKRAINIAN} "Мініатюри деталей для .step і .stp у Провіднику."
LangString DESC_THUMB  ${LANG_ENGLISH}   "Part thumbnails for .step and .stp files in Explorer."
LangString DESC_PREV   ${LANG_RUSSIAN}   "Область просмотра (Alt+P): вращение мышью, масштаб колесом."
LangString DESC_PREV   ${LANG_UKRAINIAN} "Область перегляду (Alt+P): обертання мишею, масштаб коліщатком."
LangString DESC_PREV   ${LANG_ENGLISH}   "Preview pane (Alt+P): drag to rotate, wheel to zoom."
LangString SEC_XT      ${LANG_RUSSIAN}   "Файлы Parasolid X_T / X_B"
LangString SEC_XT      ${LANG_UKRAINIAN} "Файли Parasolid X_T / X_B"
LangString SEC_XT      ${LANG_ENGLISH}   "Parasolid X_T / X_B files"
LangString DESC_XT     ${LANG_RUSSIAN}   "Миниатюры и 3D-просмотр ещё и для .x_t, .x_b, .xmt_txt, .xmt_bin."
LangString DESC_XT     ${LANG_UKRAINIAN} "Мініатюри та 3D-перегляд також для .x_t, .x_b, .xmt_txt, .xmt_bin."
LangString DESC_XT     ${LANG_ENGLISH}   "Thumbnails and 3D preview for .x_t, .x_b, .xmt_txt, .xmt_bin as well."
LangString SEC_NAV     ${LANG_RUSSIAN}   "Навигация как в CAD"
LangString SEC_NAV     ${LANG_UKRAINIAN} "Навігація як у CAD"
LangString SEC_NAV     ${LANG_ENGLISH}   "CAD-style navigation"
LangString DESC_NAV    ${LANG_RUSSIAN}   "В 3D-просмотре: правая кнопка двигает деталь, колесо приближает к точке под курсором. Переключается и клавишей N или в меню значка-шестерёнки."
LangString DESC_NAV    ${LANG_UKRAINIAN} "У 3D-перегляді: права кнопка зсуває деталь, коліщатко наближає до точки під курсором. Перемикається і клавішею N або в меню значка-шестірні."
LangString DESC_NAV    ${LANG_ENGLISH}   "In the 3D preview: right-drag moves the part, the wheel zooms toward the cursor. The N key or the gear menu toggles it too."
LangString SEC_ORBIT   ${LANG_RUSSIAN}   "Вращение вокруг точки под курсором"
LangString SEC_ORBIT   ${LANG_UKRAINIAN} "Обертання навколо точки під курсором"
LangString SEC_ORBIT   ${LANG_ENGLISH}   "Rotate about the point under the cursor"
LangString DESC_ORBIT  ${LANG_RUSSIAN}   "В 3D-просмотре деталь вращается вокруг точки, на которой нажата кнопка мыши, а не вокруг своего центра. Переключается и клавишей P или в меню значка-шестерёнки."
LangString DESC_ORBIT  ${LANG_UKRAINIAN} "У 3D-перегляді деталь обертається навколо точки, на якій натиснуто кнопку миші, а не навколо свого центру. Перемикається і клавішею P або в меню значка-шестірні."
LangString DESC_ORBIT  ${LANG_ENGLISH}   "In the 3D preview the part turns about the point where the mouse button was pressed, not about its centre. The P key or the gear menu toggles it too."
LangString NEED_X64    ${LANG_RUSSIAN}   "Для ${APPNAME} нужна 64-битная Windows."
LangString NEED_X64    ${LANG_UKRAINIAN} "Для ${APPNAME} потрібна 64-бітна Windows."
LangString NEED_X64    ${LANG_ENGLISH}   "${APPNAME} requires 64-bit Windows."
LangString OLD_THUMB   ${LANG_RUSSIAN}   "Удаляю старую отдельную версию A3D STEP Thumbnails..."
LangString OLD_THUMB   ${LANG_UKRAINIAN} "Видаляю стару окрему версію A3D STEP Thumbnails..."
LangString OLD_THUMB   ${LANG_ENGLISH}   "Removing the old stand-alone A3D STEP Thumbnails..."
LangString OLD_PREV    ${LANG_RUSSIAN}   "Убираю экспериментальную регистрацию 3D-просмотра из профиля пользователя..."
LangString OLD_PREV    ${LANG_UKRAINIAN} "Прибираю експериментальну реєстрацію 3D-перегляду з профілю користувача..."
LangString OLD_PREV    ${LANG_ENGLISH}   "Removing the experimental per-user 3D preview registration..."
LangString STOP_HOST   ${LANG_RUSSIAN}   "Перезапускаю область просмотра Windows (prevhost.exe)..."
LangString STOP_HOST   ${LANG_UKRAINIAN} "Перезапускаю область перегляду Windows (prevhost.exe)..."
LangString STOP_HOST   ${LANG_ENGLISH}   "Restarting the Windows preview host (prevhost.exe)..."
LangString REOPEN      ${LANG_RUSSIAN}   "Область просмотра Windows перезапущена.$\r$\n$\r$\nВ окнах Проводника, которые уже открыты, она останется пустой: закройте их и откройте заново."
LangString REOPEN      ${LANG_UKRAINIAN} "Область перегляду Windows перезапущено.$\r$\n$\r$\nУ вікнах Провідника, які вже відкриті, вона залишиться порожньою: закрийте їх і відкрийте знову."
LangString REOPEN      ${LANG_ENGLISH}   "The Windows preview host was restarted.$\r$\n$\r$\nIn File Explorer windows that are already open the preview pane stays empty: close them and open them again."

; Set to 1 when StopPreviewHosts stopped at least one host.
Var HostsStopped

; ---------------------------------------------------------------------------
Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "$(NEED_X64)"
    Abort
  ${EndIf}
  SetRegView 64
  Call InitNav
FunctionEnd

Function un.onInit
  SetRegView 64
FunctionEnd

; Put a file in place even if Explorer has the old copy loaded:
; a loaded DLL cannot be overwritten, but it can be renamed.
!macro PutFile NAME
  ${If} ${FileExists} "$INSTDIR\${NAME}"
    Delete "$INSTDIR\${NAME}.old"
    Rename "$INSTDIR\${NAME}" "$INSTDIR\${NAME}.old"
    Delete /REBOOTOK "$INSTDIR\${NAME}.old"
  ${EndIf}
  File "${PAYLOAD}\${NAME}"
!macroend

; Register a shell handler (IID -> CLSID) on one extension.
; If the extension's ProgID (SolidWorks, eDrawings, ...) already has a
; different handler, it is saved under APP_KEY and restored on uninstall.
!macro RegisterExt EXT IID CLSID BAK
  WriteRegStr HKLM "Software\Classes\${EXT}\ShellEx\${IID}" "" "${CLSID}"
  WriteRegStr HKLM "Software\Classes\SystemFileAssociations\${EXT}\ShellEx\${IID}" "" "${CLSID}"
  ReadRegStr $0 HKCR "${EXT}" ""
  ${If} $0 != ""
    ReadRegStr $1 HKCR "$0\ShellEx\${IID}" ""
    ${If} $1 != ""
    ${AndIf} $1 != "${CLSID}"
      WriteRegStr HKLM "${APP_KEY}\Backup\${BAK}" "$0" "$1"
    ${EndIf}
    WriteRegStr HKLM "${APP_KEY}\ProgIds\${BAK}" "$0" "1"
    WriteRegStr HKLM "Software\Classes\$0\ShellEx\${IID}" "" "${CLSID}"
  ${EndIf}
!macroend

; prevhost.exe keeps a preview DLL loaded for as long as it runs (often days), so an
; old copy would go on serving previews, with its old converter, after an update.
; Stop the hosts that have one of our preview DLLs loaded; Windows starts a new host
; on the next preview. 64-bit PowerShell (Sysnative) is needed to see 64-bit modules.
; File Explorer windows that are already open keep a handle to the stopped host's
; window and show an empty preview pane until they are reopened (seen on Windows 11),
; so the user is told to reopen them when a host was stopped.
!macro StopPreviewHosts
  DetailPrint "$(STOP_HOST)"
  nsExec::ExecToStack `"$WINDIR\Sysnative\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "$$p = @(Get-Process prevhost -ErrorAction SilentlyContinue | Where-Object { $$_.Modules.FileName -match 'step-preview' }); $$p | Stop-Process -Force; $$p.Count"`
  Pop $0
  Pop $1
  IntOp $1 $1 + 0
  ${If} $0 == 0
  ${AndIf} $1 > 0
    StrCpy $HostsStopped 1
  ${EndIf}
!macroend

!macro TellReopen
  ${If} $HostsStopped == 1
  ${AndIfNot} ${Silent}
    MessageBox MB_ICONINFORMATION "$(REOPEN)"
  ${EndIf}
!macroend

; Remove our handler from one extension (only if it is still ours).
!macro UnregisterExt EXT IID CLSID
  ReadRegStr $0 HKLM "Software\Classes\${EXT}\ShellEx\${IID}" ""
  ${If} $0 == "${CLSID}"
    DeleteRegKey HKLM "Software\Classes\${EXT}\ShellEx\${IID}"
  ${EndIf}
  DeleteRegKey /ifempty HKLM "Software\Classes\${EXT}\ShellEx"
  ReadRegStr $0 HKLM "Software\Classes\SystemFileAssociations\${EXT}\ShellEx\${IID}" ""
  ${If} $0 == "${CLSID}"
    DeleteRegKey HKLM "Software\Classes\SystemFileAssociations\${EXT}\ShellEx\${IID}"
  ${EndIf}
  DeleteRegKey /ifempty HKLM "Software\Classes\SystemFileAssociations\${EXT}\ShellEx"
  DeleteRegKey /ifempty HKLM "Software\Classes\SystemFileAssociations\${EXT}"
!macroend

; Remove the per-user registration left by Install.cmd of Interactive Preview v1/v2.
; A per-user CLSID would override the machine-wide one, so it has to go.
!macro CleanUserPreviewExt ROOT
  ReadRegStr $0 HKCU "${ROOT}\shellex\${PREV_IID}" ""
  ${If} $0 == "${PREV_CLSID}"
  ${OrIf} $0 == "${PREV_V1}"
    DeleteRegKey HKCU "${ROOT}\shellex\${PREV_IID}"
    DeleteRegKey /ifempty HKCU "${ROOT}\shellex"
    DeleteRegKey /ifempty HKCU "${ROOT}"
  ${EndIf}
!macroend

; ---------------------------------------------------------------------------
Section "-Core" SecCore
  SetRegView 64
  SetOutPath "$INSTDIR"
  File "${PAYLOAD}\ПРОЧИТАЙ.txt"
  File "${PAYLOAD}\stepthumb.ico"
  File "${PAYLOAD}\sample.step"
  SetOutPath "$INSTDIR\licenses"
  File "${PAYLOAD}\licenses\*.*"
  SetOutPath "$INSTDIR"
  ; Visual C++ runtime, app-local: stepthumb-render.exe and step-mesh.exe need it.
  !insertmacro PutFile "msvcp140.dll"
  !insertmacro PutFile "msvcp140_1.dll"
  !insertmacro PutFile "msvcp140_2.dll"
  !insertmacro PutFile "msvcp140_atomic_wait.dll"
  !insertmacro PutFile "msvcp140_codecvt_ids.dll"
  !insertmacro PutFile "vcruntime140.dll"
  !insertmacro PutFile "vcruntime140_1.dll"
  !insertmacro PutFile "vcruntime140_threads.dll"
  !insertmacro PutFile "concrt140.dll"
  !insertmacro PutFile "vccorlib140.dll"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${APPNAME}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "${COMPANY}"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\stepthumb.ico"
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
SectionEnd

Section "$(SEC_THUMB)" SecThumb
  SetRegView 64

  ; Replace the old stand-alone installation, if any (same handler CLSID).
  ReadRegStr $R0 HKLM "${OLD_THUMB_KEY}" "InstallLocation"
  ${If} $R0 != ""
  ${AndIf} ${FileExists} "$R0\uninstall.exe"
    DetailPrint "$(OLD_THUMB)"
    ExecWait '"$R0\uninstall.exe" /S _?=$R0'
    Delete "$R0\uninstall.exe"
    RMDir "$R0"
  ${EndIf}

  SetOutPath "$INSTDIR"
  !insertmacro PutFile "stepthumb.dll"
  !insertmacro PutFile "stepthumb-render.exe"

  WriteRegStr HKLM "Software\Classes\CLSID\${THUMB_CLSID}" "" "${THUMB_NAME}"
  WriteRegStr HKLM "Software\Classes\CLSID\${THUMB_CLSID}\InprocServer32" "" "$INSTDIR\stepthumb.dll"
  WriteRegStr HKLM "Software\Classes\CLSID\${THUMB_CLSID}\InprocServer32" "ThreadingModel" "Both"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved" "${THUMB_CLSID}" "${THUMB_NAME}"
  !insertmacro RegisterExt ".step" "${THUMB_IID}" "${THUMB_CLSID}" "Thumb"
  !insertmacro RegisterExt ".stp"  "${THUMB_IID}" "${THUMB_CLSID}" "Thumb"
  WriteRegDWORD HKLM "${APP_KEY}" "Thumbnails" 1
SectionEnd

Section "$(SEC_PREV)" SecPrev
  SetRegView 64

  !insertmacro StopPreviewHosts
  DetailPrint "$(OLD_PREV)"
  DeleteRegKey HKCU "Software\Classes\CLSID\${PREV_CLSID}"
  DeleteRegKey HKCU "Software\Classes\CLSID\${PREV_V1}"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\PreviewHandlers" "${PREV_CLSID}"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\PreviewHandlers" "${PREV_V1}"
  !insertmacro CleanUserPreviewExt "Software\Classes\.step"
  !insertmacro CleanUserPreviewExt "Software\Classes\.stp"
  !insertmacro CleanUserPreviewExt "Software\Classes\SystemFileAssociations\.step"
  !insertmacro CleanUserPreviewExt "Software\Classes\SystemFileAssociations\.stp"
  DeleteRegKey /ifempty HKCU "Software\Classes\SystemFileAssociations"
  Delete "$LOCALAPPDATA\A3D\InteractivePreview\registration-backup.json"
  RMDir "$LOCALAPPDATA\A3D\InteractivePreview"
  RMDir "$LOCALAPPDATA\A3D"

  SetOutPath "$INSTDIR"
  !insertmacro PutFile "step-preview-2.dll"
  !insertmacro PutFile "step-mesh.exe"
  !insertmacro PutFile "preview-test.exe"

  WriteRegStr HKLM "Software\Classes\CLSID\${PREV_CLSID}" "" "${PREV_NAME}"
  WriteRegStr HKLM "Software\Classes\CLSID\${PREV_CLSID}" "DisplayName" "${PREV_NAME}"
  WriteRegStr HKLM "Software\Classes\CLSID\${PREV_CLSID}" "AppID" "${PREVHOST_APPID}"
  WriteRegStr HKLM "Software\Classes\CLSID\${PREV_CLSID}\InprocServer32" "" "$INSTDIR\step-preview-2.dll"
  WriteRegStr HKLM "Software\Classes\CLSID\${PREV_CLSID}\InprocServer32" "ThreadingModel" "Apartment"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\PreviewHandlers" "${PREV_CLSID}" "${PREV_NAME}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved" "${PREV_CLSID}" "${PREV_NAME}"
  !insertmacro RegisterExt ".step" "${PREV_IID}" "${PREV_CLSID}" "Preview"
  !insertmacro RegisterExt ".stp"  "${PREV_IID}" "${PREV_CLSID}" "Preview"
  WriteRegDWORD HKLM "${APP_KEY}" "Preview" 1
SectionEnd

!macro XtExts ACTION IID CLSID BAK
  !insertmacro ${ACTION} ".x_t"     "${IID}" "${CLSID}" "${BAK}"
  !insertmacro ${ACTION} ".x_b"     "${IID}" "${CLSID}" "${BAK}"
  !insertmacro ${ACTION} ".xmt_txt" "${IID}" "${CLSID}" "${BAK}"
  !insertmacro ${ACTION} ".xmt_bin" "${IID}" "${CLSID}" "${BAK}"
!macroend
!macro UnregisterExt4 EXT IID CLSID BAK
  !insertmacro UnregisterExt "${EXT}" "${IID}" "${CLSID}"
!macroend

; Parasolid files use the same two handlers: the converters recognise the format
; from the file contents.
Section "$(SEC_XT)" SecXt
  SetRegView 64
  ${If} ${SectionIsSelected} ${SecThumb}
    !insertmacro XtExts RegisterExt "${THUMB_IID}" "${THUMB_CLSID}" "Thumb"
  ${Else}
    !insertmacro XtExts UnregisterExt4 "${THUMB_IID}" "${THUMB_CLSID}" ""
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecPrev}
    !insertmacro XtExts RegisterExt "${PREV_IID}" "${PREV_CLSID}" "Preview"
  ${Else}
    !insertmacro XtExts UnregisterExt4 "${PREV_IID}" "${PREV_CLSID}" ""
  ${EndIf}
  WriteRegDWORD HKLM "${APP_KEY}" "Parasolid" 1
SectionEnd

Section "$(SEC_NAV)" SecNav
SectionEnd

Section "$(SEC_ORBIT)" SecOrbit
SectionEnd

; The view option boxes show the current settings.
; CAD navigation and rotation about the cursor are on unless the user turned them off. Up to
; 2.4.1 both were off by default and every install, the silent one too, stored 0 even if nobody
; chose that, so a 0 written before the NavDefaultOn mark (set by 2.4.2 and later installers and
; by any change made in the 3D view) is not taken as a choice: such an update turns both on once.
; A 0 stored after that mark is kept.
Function InitNav
  ReadRegDWORD $0 HKCU "${VIEW_KEY}" "CadNavigation"
  ReadRegDWORD $1 HKCU "${VIEW_KEY}" "NavDefaultOn"
  ${If} $1 == 1
  ${AndIf} $0 == 0
    !insertmacro UnselectSection ${SecNav}
  ${Else}
    !insertmacro SelectSection ${SecNav}
  ${EndIf}
  ReadRegDWORD $0 HKCU "${VIEW_KEY}" "OrbitAtCursor"
  ${If} $1 == 1
  ${AndIf} $0 == 0
    !insertmacro UnselectSection ${SecOrbit}
  ${Else}
    !insertmacro SelectSection ${SecOrbit}
  ${EndIf}
FunctionEnd

; Re-running the installer without the X_T component takes its registration away.
Section "-XtOff"
  SetRegView 64
  ${IfNot} ${SectionIsSelected} ${SecXt}
    !insertmacro XtExts UnregisterExt4 "${THUMB_IID}" "${THUMB_CLSID}" ""
    !insertmacro XtExts UnregisterExt4 "${PREV_IID}"  "${PREV_CLSID}"  ""
    DeleteRegValue HKLM "${APP_KEY}" "Parasolid"
  ${EndIf}
SectionEnd

Section "-Finish"
  SetRegView 64
  ${If} ${SectionIsSelected} ${SecNav}
    WriteRegDWORD HKCU "${VIEW_KEY}" "CadNavigation" 1
  ${Else}
    WriteRegDWORD HKCU "${VIEW_KEY}" "CadNavigation" 0
  ${EndIf}
  WriteRegDWORD HKCU "${VIEW_KEY}" "NavDefaultOn" 1
  ${If} ${SectionIsSelected} ${SecOrbit}
    WriteRegDWORD HKCU "${VIEW_KEY}" "OrbitAtCursor" 1
  ${Else}
    WriteRegDWORD HKCU "${VIEW_KEY}" "OrbitAtCursor" 0
  ${EndIf}
  ; Files that were in use were renamed and new copies are already in place,
  ; so the leftovers can wait for the next reboot without asking for one now.
  SetRebootFlag false
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINST_KEY}" "EstimatedSize" "$0"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  !insertmacro TellReopen
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecThumb} "$(DESC_THUMB)"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecPrev}  "$(DESC_PREV)"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecXt}    "$(DESC_XT)"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecNav}   "$(DESC_NAV)"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecOrbit} "$(DESC_ORBIT)"
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; ---------------------------------------------------------------------------

; ProgIDs we touched: restore the previous handler, or remove ours.
!macro RestoreProgIds IID CLSID BAK UID
  StrCpy $2 0
  loop_${UID}:
    EnumRegValue $0 HKLM "${APP_KEY}\ProgIds\${BAK}" $2
    StrCmp $0 "" done_${UID}
    ReadRegStr $1 HKLM "${APP_KEY}\Backup\${BAK}" "$0"
    ${If} $1 != ""
      WriteRegStr HKLM "Software\Classes\$0\ShellEx\${IID}" "" "$1"
    ${Else}
      ReadRegStr $3 HKLM "Software\Classes\$0\ShellEx\${IID}" ""
      ${If} $3 == "${CLSID}"
        DeleteRegKey HKLM "Software\Classes\$0\ShellEx\${IID}"
        DeleteRegKey /ifempty HKLM "Software\Classes\$0\ShellEx"
      ${EndIf}
    ${EndIf}
    IntOp $2 $2 + 1
    Goto loop_${UID}
  done_${UID}:
!macroend

!macro UnFile NAME
  Delete /REBOOTOK "$INSTDIR\${NAME}"
  Delete /REBOOTOK "$INSTDIR\${NAME}.old"
!macroend

Section "Uninstall"
  SetRegView 64

  !insertmacro UnregisterExt ".step" "${THUMB_IID}" "${THUMB_CLSID}"
  !insertmacro UnregisterExt ".stp"  "${THUMB_IID}" "${THUMB_CLSID}"
  !insertmacro UnregisterExt ".step" "${PREV_IID}"  "${PREV_CLSID}"
  !insertmacro UnregisterExt ".stp"  "${PREV_IID}"  "${PREV_CLSID}"
  !insertmacro XtExts UnregisterExt4 "${THUMB_IID}" "${THUMB_CLSID}" ""
  !insertmacro XtExts UnregisterExt4 "${PREV_IID}"  "${PREV_CLSID}"  ""
  !insertmacro RestoreProgIds "${THUMB_IID}" "${THUMB_CLSID}" "Thumb"   t
  !insertmacro RestoreProgIds "${PREV_IID}"  "${PREV_CLSID}"  "Preview" p

  DeleteRegKey HKLM "Software\Classes\CLSID\${THUMB_CLSID}"
  DeleteRegKey HKLM "Software\Classes\CLSID\${PREV_CLSID}"
  DeleteRegValue HKLM "Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved" "${THUMB_CLSID}"
  DeleteRegValue HKLM "Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved" "${PREV_CLSID}"
  DeleteRegValue HKLM "Software\Microsoft\Windows\CurrentVersion\PreviewHandlers" "${PREV_CLSID}"
  DeleteRegKey HKLM "${APP_KEY}"
  DeleteRegKey HKCU "${VIEW_KEY}"
  ; Pictures kept by the thumbnail handler
  RMDir /r "$PROFILE\AppData\LocalLow\A3D STEP Preview\thumbs"
  DeleteRegKey /ifempty HKLM "Software\A3D"
  DeleteRegKey HKLM "${UNINST_KEY}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'

  ; Explorer / prevhost may still hold the DLLs: delete on reboot if needed.
  !insertmacro StopPreviewHosts
  !insertmacro UnFile "stepthumb.dll"
  !insertmacro UnFile "stepthumb-render.exe"
  !insertmacro UnFile "step-preview-2.dll"
  !insertmacro UnFile "step-mesh.exe"
  !insertmacro UnFile "preview-test.exe"
  !insertmacro UnFile "msvcp140.dll"
  !insertmacro UnFile "msvcp140_1.dll"
  !insertmacro UnFile "msvcp140_2.dll"
  !insertmacro UnFile "msvcp140_atomic_wait.dll"
  !insertmacro UnFile "msvcp140_codecvt_ids.dll"
  !insertmacro UnFile "vcruntime140.dll"
  !insertmacro UnFile "vcruntime140_1.dll"
  !insertmacro UnFile "vcruntime140_threads.dll"
  !insertmacro UnFile "concrt140.dll"
  !insertmacro UnFile "vccorlib140.dll"
  Delete "$INSTDIR\ПРОЧИТАЙ.txt"
  Delete "$INSTDIR\stepthumb.ico"
  Delete "$INSTDIR\sample.step"
  RMDir /r "$INSTDIR\licenses"
  Delete "$INSTDIR\uninstall.exe"
  RMDir /REBOOTOK "$INSTDIR"
  RMDir "$PROGRAMFILES64\A3D"
  !insertmacro TellReopen
SectionEnd
