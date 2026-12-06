; BML+ setup for Windows: adds the Loader and the bundled Mods to a Ballance.
; RUNTIME sdl installs into the modular Ballance of the current user, without
; administrator rights. RUNTIME virtools installs into a Ballance that runs
; BallancePlayer, which often lives in Program Files, so it asks for them when
; the account has them.
;
;   makensis -INPUTCHARSET UTF8 -DVERSION=<version> -DFILE_VERSION=<a.b.c.d>
;            -DRUNTIME=<sdl|virtools> -DPAYLOAD_FILES=<payload wildcard>
;            -DOUTFILE=<setup.exe> BMLPlusSetup.nsi
;
; The payload holds ModLoader\installed-files.txt, which names its files, then
; its folders, deepest first and ending in a backslash. Updates and the
; uninstaller remove exactly these, so the Mods, settings and maps that players
; add stay, and so does Ballance.

!ifndef VERSION | FILE_VERSION | RUNTIME | PAYLOAD_FILES | OUTFILE
    !error "VERSION, FILE_VERSION, RUNTIME, PAYLOAD_FILES and OUTFILE are required"
!endif

Unicode true
ManifestDPIAware true
SetCompressor /SOLID lzma
!if ${RUNTIME} == "virtools"
    RequestExecutionLevel highest
!else if ${RUNTIME} == "sdl"
    RequestExecutionLevel user
!else
    !error "RUNTIME must be sdl or virtools"
!endif

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!define BALLANCE_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Ballance"
!if ${RUNTIME} == "virtools"
    !define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\BMLPlus-BallancePlayer"
    !define DISPLAY_NAME "BML+ for BallancePlayer"
    !define DEFAULT_DIR "$PROGRAMFILES32\Ballance"
    !define FOLDER_TEXT "Choose your Ballance folder, the one that contains base.cmo and Bin\Player.exe. BML+ needs BallancePlayer 0.3.9 in Bin; the original Player.exe cannot load it."
!else
    !define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\BMLPlus"
    !define DISPLAY_NAME "BML+ (Ballance Mod Loader Plus)"
    !define DEFAULT_DIR "$LOCALAPPDATA\Programs\Ballance"
    !define FOLDER_TEXT "Choose your Ballance folder, the one that the Ballance setup installed and that contains Bin\Player.exe. BML+ needs the modular Ballance; the static one cannot load it."
!endif
!define FILE_LIST "ModLoader\installed-files.txt"
!define UNINSTALLER "ModLoader\Uninstall BML+.exe"

Name "BML+ ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "${DEFAULT_DIR}"
BrandingText "BML+ ${VERSION}"

VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "BML+"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "BML+ Setup"
VIAddVersionKey "LegalCopyright" "Ballance Mod Loader Plus"

!define MUI_ABORTWARNING
!define MUI_DIRECTORYPAGE_TEXT_TOP "${FOLDER_TEXT}$\r$\n$\r$\nRun this setup again to update BML+. Your Mods, settings and maps stay."
!define MUI_DIRECTORYPAGE_TEXT_DESTINATION "Ballance folder"
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CheckWritable
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\Bin\Player.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Ballance"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Function .onInit
    ; An earlier BML+ installation first, then the Ballance setup's folder.
    ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "InstallLocation"
!if ${RUNTIME} == "sdl"
    ${If} $0 == ""
        ReadRegStr $0 HKCU "${BALLANCE_KEY}" "InstallLocation"
    ${EndIf}
!endif
    ${If} $0 != ""
        StrCpy $INSTDIR $0
    ${EndIf}
FunctionEnd

; Next stays disabled until the folder holds a Ballance that BML+ can go into.
Function .onVerifyInstDir
    ${IfNot} ${FileExists} "$INSTDIR\Bin\Player.exe"
        Abort
    ${EndIf}
!if ${RUNTIME} == "virtools"
    ${IfNot} ${FileExists} "$INSTDIR\base.cmo"
!else
    ${IfNot} ${FileExists} "$INSTDIR\Bin\CK2.dll"
!endif
        Abort
    ${EndIf}
FunctionEnd

; Windows protects some folders, such as Program Files, from accounts without
; administrator rights.
Function CheckWritable
    ClearErrors
    FileOpen $0 "$INSTDIR\.bmlplus-setup-check" w
    ${If} ${Errors}
        MessageBox MB_ICONEXCLAMATION|MB_OK "Windows does not let this setup change $INSTDIR. Run the setup as administrator, or choose another folder."
        Abort
    ${EndIf}
    FileClose $0
    Delete "$INSTDIR\.bmlplus-setup-check"
FunctionEnd

!macro REMOVE_INSTALLED_FILES un
Function ${un}RemoveInstalledFiles
    ClearErrors
    FileOpen $0 "$INSTDIR\${FILE_LIST}" r
    ${IfNot} ${Errors}
        ${Do}
            FileRead $0 $1
            ${If} ${Errors}
                ${ExitDo}
            ${EndIf}
            ${Do}
                StrCpy $2 $1 1 -1
                ${If} $2 == "$\r"
                ${OrIf} $2 == "$\n"
                    StrCpy $1 $1 -1
                ${Else}
                    ${ExitDo}
                ${EndIf}
            ${Loop}
            StrCpy $2 $1 1 -1
            ${If} $1 == ""
            ${ElseIf} $2 == "\"
                StrCpy $1 $1 -1
                RMDir "$INSTDIR\$1"
            ${Else}
                Delete "$INSTDIR\$1"
            ${EndIf}
        ${Loop}
        FileClose $0
        Delete "$INSTDIR\${FILE_LIST}"
    ${EndIf}
FunctionEnd
!macroend
!insertmacro REMOVE_INSTALLED_FILES ""
!insertmacro REMOVE_INSTALLED_FILES "un."

Section "BML+"
    SetOutPath "$INSTDIR"
    ; Replace the files of an earlier version.
    Call RemoveInstalledFiles
!if ${RUNTIME} == "virtools"
    ; BML+ 0.3 installed an Updater, which this version replaces with the setup.
    Delete "$INSTDIR\Bin\Updater.exe"
    Delete "$INSTDIR\Bin\Updater-README.txt"
    RMDir /r "$INSTDIR\ModLoader\Updater"
!endif
    File /r "${PAYLOAD_FILES}"
    WriteUninstaller "$INSTDIR\${UNINSTALLER}"

    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${DISPLAY_NAME}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\Bin\Player.exe"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\${UNINSTALLER}"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "URLInfoAbout" "https://github.com/doyaGu/BallanceModLoaderPlus"
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
    ; The uninstaller runs from ModLoader, inside the Ballance folder.
    ${GetParent} "$INSTDIR" $INSTDIR
    Call un.RemoveInstalledFiles
    Delete "$INSTDIR\${UNINSTALLER}"
    RMDir "$INSTDIR\ModLoader"
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
SectionEnd
