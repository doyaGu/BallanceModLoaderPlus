; BML+ setup for Windows: adds the Loader and the bundled Mods to the modular
; Ballance of the current user, without administrator rights.
;
;   makensis -INPUTCHARSET UTF8 -DVERSION=<version> -DFILE_VERSION=<a.b.c.d>
;            -DPAYLOAD=<payload folder> -DOUTFILE=<setup.exe> BMLPlusSetup.nsi
;
; The payload holds ModLoader\installed-files.txt, which names its files, then
; its folders, deepest first and ending in a backslash. Updates and the
; uninstaller remove exactly these, so the Mods, settings and maps that players
; add stay, and so does Ballance.

!ifndef VERSION | FILE_VERSION | PAYLOAD | OUTFILE
    !error "VERSION, FILE_VERSION, PAYLOAD and OUTFILE are required"
!endif

Unicode true
ManifestDPIAware true
SetCompressor /SOLID lzma
RequestExecutionLevel user

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!define BALLANCE_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Ballance"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\BMLPlus"
!define FILE_LIST "ModLoader\installed-files.txt"
!define UNINSTALLER "ModLoader\Uninstall BML+.exe"

Name "BML+ ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\Ballance"
BrandingText "BML+ ${VERSION}"

VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "BML+"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "BML+ Setup"
VIAddVersionKey "LegalCopyright" "Ballance Mod Loader Plus"

!define MUI_ABORTWARNING
!define MUI_DIRECTORYPAGE_TEXT_TOP "Choose your Ballance folder, the one that the Ballance setup installed and that contains Bin\Player.exe. BML+ needs the modular Ballance; the static one cannot load it.$\r$\n$\r$\nRun this setup again to update BML+. Your Mods, settings and maps stay."
!define MUI_DIRECTORYPAGE_TEXT_DESTINATION "Ballance folder"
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
    ${If} $0 == ""
        ReadRegStr $0 HKCU "${BALLANCE_KEY}" "InstallLocation"
    ${EndIf}
    ${If} $0 != ""
        StrCpy $INSTDIR $0
    ${EndIf}
FunctionEnd

; Next stays disabled until the folder holds a modular Ballance.
Function .onVerifyInstDir
    ${IfNot} ${FileExists} "$INSTDIR\Bin\Player.exe"
    ${OrIfNot} ${FileExists} "$INSTDIR\Bin\CK2.dll"
        Abort
    ${EndIf}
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
    File /r "${PAYLOAD}/*"
    WriteUninstaller "$INSTDIR\${UNINSTALLER}"

    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "BML+ (Ballance Mod Loader Plus)"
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
