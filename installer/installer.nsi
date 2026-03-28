; ============================================================================
; MyVH Installer — NSIS script
;
; Requirements:
;   NSIS 3.x  (https://nsis.sourceforge.io/)
;   nsis\EnVar plug-in
;   SignTool (optional, for release builds)
;
; Build:
;   makensis installer.nsi
; ============================================================================

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "WordFunc.nsh"

; ── Product metadata ─────────────────────────────────────────────────────────
!define PRODUCT_NAME        "MyVH"
!define PRODUCT_VERSION     "1.0.0"
!define PRODUCT_PUBLISHER   "Internal"
!define PRODUCT_URL         "https://github.com/your-org/MyVH"
!define PRODUCT_REG_KEY     "Software\MyVH"
!define PRODUCT_UNINSTALL   "Software\Microsoft\Windows\CurrentVersion\Uninstall\MyVH"

; ── Distribution paths (set by build system or override on command line) ─────
;   /DBIN_DIR=<path>   folder containing MyVH-Server.exe and MyVH-Client.exe
;   /DDRV_DIR=<path>   folder containing vhci.sys and vhci.inf
!ifndef BIN_DIR
  !define BIN_DIR "..\build\Release"
!endif
!ifndef DRV_DIR
  !define DRV_DIR "..\driver\vhci"
!endif

; ── Installer settings ───────────────────────────────────────────────────────
Name                "${PRODUCT_NAME} ${PRODUCT_VERSION}"
OutFile             "MyVH-${PRODUCT_VERSION}-Setup.exe"
InstallDir          "$PROGRAMFILES64\MyVH"
InstallDirRegKey    HKLM "${PRODUCT_REG_KEY}" "InstallPath"
RequestExecutionLevel admin
SetCompressor       /SOLID lzma
ShowInstDetails     show
ShowUnInstDetails   show
BrandingText        "${PRODUCT_NAME} ${PRODUCT_VERSION}"

; ── MUI settings ─────────────────────────────────────────────────────────────
!define MUI_ABORTWARNING
!define MUI_ICON   "..\docs\icon.ico"
!define MUI_UNICON "..\docs\icon.ico"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\LICENSE"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ── Component descriptions ───────────────────────────────────────────────────
ComponentText "Select components to install:"

; ── Helper macro: enable test-signing mode ───────────────────────────────────
!macro EnableTestSigning
    ExecWait '"$WINDIR\System32\bcdedit.exe" /set testsigning on' $0
    ${If} $0 != 0
        MessageBox MB_OK|MB_ICONEXCLAMATION "Warning: Could not enable test-signing mode.$\nThe virtual USB driver may not load.$\nRun: bcdedit /set testsigning on  as Administrator."
    ${EndIf}
!macroend

; ── Section: core binaries ───────────────────────────────────────────────────
Section "Core Binaries" SEC_CORE
    SectionIn RO  ; always selected

    SetOutPath "$INSTDIR"

    ; Server executable
    File "${BIN_DIR}\MyVH-Server.exe"

    ; Client executable
    File "${BIN_DIR}\MyVH-Client.exe"

    ; Runtime config template (only if not already present)
    ${If} ${FileExists} "$INSTDIR\server.ini"
        ; keep existing config
    ${Else}
        File "..\src\server\server.ini.example"
        Rename "$INSTDIR\server.ini.example" "$INSTDIR\server.ini"
    ${EndIf}

    ; Store install path
    WriteRegStr HKLM "${PRODUCT_REG_KEY}" "InstallPath" "$INSTDIR"
    WriteRegStr HKLM "${PRODUCT_REG_KEY}" "Version"     "${PRODUCT_VERSION}"

    ; Add to PATH
    EnVar::SetHKLM
    EnVar::AddValue "PATH" "$INSTDIR"

    ; Write uninstaller
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    ; Add/Remove Programs entry
    WriteRegStr HKLM "${PRODUCT_UNINSTALL}" "DisplayName"          "${PRODUCT_NAME} ${PRODUCT_VERSION}"
    WriteRegStr HKLM "${PRODUCT_UNINSTALL}" "DisplayVersion"       "${PRODUCT_VERSION}"
    WriteRegStr HKLM "${PRODUCT_UNINSTALL}" "Publisher"            "${PRODUCT_PUBLISHER}"
    WriteRegStr HKLM "${PRODUCT_UNINSTALL}" "URLInfoAbout"         "${PRODUCT_URL}"
    WriteRegStr HKLM "${PRODUCT_UNINSTALL}" "UninstallString"      '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKLM "${PRODUCT_UNINSTALL}" "InstallLocation"      "$INSTDIR"
    WriteRegDWORD HKLM "${PRODUCT_UNINSTALL}" "NoModify"           1
    WriteRegDWORD HKLM "${PRODUCT_UNINSTALL}" "NoRepair"           1
SectionEnd

; ── Section: virtual USB host controller driver ──────────────────────────────
Section "Virtual USB Driver (vhci.sys)" SEC_DRIVER
    SectionIn 1   ; selected by default

    SetOutPath "$INSTDIR\driver"
    File "${DRV_DIR}\vhci.sys"
    File "${DRV_DIR}\vhci.inf"

    ; Enable test-signing (internal use)
    !insertmacro EnableTestSigning

    ; Install the driver via pnputil
    DetailPrint "Installing vhci.sys driver ..."
    ExecWait '"$WINDIR\System32\pnputil.exe" /add-driver "$INSTDIR\driver\vhci.inf" /install' $0

    ${If} $0 != 0
        MessageBox MB_OK|MB_ICONEXCLAMATION "Driver installation failed (pnputil returned $0).$\nYou may need to install it manually:$\n  pnputil /add-driver $\"$INSTDIR\driver\vhci.inf$\" /install"
    ${Else}
        DetailPrint "Driver installed successfully."
    ${EndIf}
SectionEnd

; ── Section: Windows Firewall rules ──────────────────────────────────────────
Section "Firewall Rules" SEC_FIREWALL
    SectionIn 1

    ; Allow inbound USB/IP port (TCP 3240)
    ExecWait '"$WINDIR\System32\netsh.exe" advfirewall firewall delete rule name="MyVH Server"' $0
    ExecWait '"$WINDIR\System32\netsh.exe" advfirewall firewall add rule \
        name="MyVH Server" \
        dir=in \
        action=allow \
        protocol=TCP \
        localport=3240 \
        program="$INSTDIR\MyVH-Server.exe" \
        description="MyVH USB-over-IP server"' $0

    ${If} $0 != 0
        DetailPrint "Warning: could not add firewall rule (error $0)"
    ${Else}
        DetailPrint "Firewall rule added (TCP 3240 inbound)."
    ${EndIf}
SectionEnd

; ── Section: Start menu shortcuts ────────────────────────────────────────────
Section "Start Menu Shortcuts" SEC_SHORTCUTS
    SectionIn 1

    CreateDirectory "$SMPROGRAMS\MyVH"
    CreateShortCut  "$SMPROGRAMS\MyVH\MyVH Server.lnk"     "$INSTDIR\MyVH-Server.exe"
    CreateShortCut  "$SMPROGRAMS\MyVH\MyVH Client.lnk"     "$INSTDIR\MyVH-Client.exe"
    CreateShortCut  "$SMPROGRAMS\MyVH\Uninstall MyVH.lnk"  "$INSTDIR\Uninstall.exe"
SectionEnd

; ── Component descriptions ───────────────────────────────────────────────────
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SEC_CORE}      "Server and client executables (required)."
  !insertmacro MUI_DESCRIPTION_TEXT ${SEC_DRIVER}    "Kernel driver providing the virtual USB host controller on the client machine."
  !insertmacro MUI_DESCRIPTION_TEXT ${SEC_FIREWALL}  "Add Windows Firewall rule allowing inbound TCP port 3240."
  !insertmacro MUI_DESCRIPTION_TEXT ${SEC_SHORTCUTS} "Start menu shortcuts."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; ── Uninstaller ──────────────────────────────────────────────────────────────
Section "Uninstall"
    ; Remove firewall rule
    ExecWait '"$WINDIR\System32\netsh.exe" advfirewall firewall delete rule name="MyVH Server"'

    ; Uninstall driver
    ExecWait '"$WINDIR\System32\pnputil.exe" /delete-driver "$INSTDIR\driver\vhci.inf" /uninstall'

    ; Remove files
    Delete "$INSTDIR\MyVH-Server.exe"
    Delete "$INSTDIR\MyVH-Client.exe"
    Delete "$INSTDIR\server.ini"
    Delete "$INSTDIR\driver\vhci.sys"
    Delete "$INSTDIR\driver\vhci.inf"
    RMDir  "$INSTDIR\driver"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir  "$INSTDIR"

    ; Remove shortcuts
    Delete "$SMPROGRAMS\MyVH\MyVH Server.lnk"
    Delete "$SMPROGRAMS\MyVH\MyVH Client.lnk"
    Delete "$SMPROGRAMS\MyVH\Uninstall MyVH.lnk"
    RMDir  "$SMPROGRAMS\MyVH"

    ; Remove PATH entry
    EnVar::SetHKLM
    EnVar::DeleteValue "PATH" "$INSTDIR"

    ; Remove registry
    DeleteRegKey HKLM "${PRODUCT_REG_KEY}"
    DeleteRegKey HKLM "${PRODUCT_UNINSTALL}"
SectionEnd
