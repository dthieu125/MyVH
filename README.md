# MyVH — USB over IP for Windows

MyVH forwards physical USB devices (Qualcomm EDL flashing ports, USB-to-serial adapters, USB Ethernet dongles, and others) over the internet, eliminating the need for multi-user Remote Desktop sessions.

It implements the **USB/IP v1.1.1 protocol** in native C/C++, is compatible with the standard Linux `usbip` client, and adds Windows-specific extensions: TLS encryption, ICE/STUN/TURN NAT traversal, and a KMDF/UDE virtual USB host controller driver.

---

## Architecture

```
[Server machine]                        [Client machine]
 Physical USB device
      │
   WinUSB API
      │
  MyVH-Server.exe  ──── TCP / TLS ────  MyVH-Client.exe
  (USB/IP server)       (internet)       (USB/IP client)
                                              │
                                         vhci.sys (KMDF+UDE)
                                              │
                                      Virtual USB host controller
                                              │
                                       Windows sees device as
                                       locally attached USB
```

| Component | Technology |
|-----------|-----------|
| Server-side USB I/O | WinUSB API + SetupAPI |
| TCP server | IOCP + AcceptEx (async) |
| Protocol | USB/IP v1.1.1 (big-endian) |
| Encryption | mbedTLS 3.x (TLS 1.3) |
| NAT traversal | libjuice (ICE/STUN/TURN) |
| Virtual USB host | KMDF + Udecx (UDE) kernel driver |
| Config | INI file via inih |
| Build | CMake 3.22+, MSVC |

---

## Prerequisites

| Tool | Notes |
|------|-------|
| Visual Studio 2019 Build Tools (MSVC) | C17; install "Desktop development with C++" workload |
| CMake ≥ 3.22 | `cmake` must be on PATH — [cmake.org/download](https://cmake.org/download/) |
| PowerShell 5.1+ | Included in Windows 10/11; used for icon conversion |
| Windows Driver Kit (WDK) | Required only for kernel driver build |
| NSIS 3.x | Optional — for building the installer |

> **Note:** VS 2022 can be used by replacing `"Visual Studio 16 2019"` with `"Visual Studio 17 2022"` in the cmake command.

---

## Build

### One-line build (recommended)

```bat
build.bat
```

This runs CMake configure + build and prints the output paths.  
Optional flags: `Debug`, `tls`, `nat`, `tests`, `gui`, `all`

```bat
build.bat Release tls nat gui    :: full release with TLS + NAT + GUI
build.bat Debug tests            :: debug build with unit tests
```

### Manual build

#### 1. Convert PNG icons (first time only)

```powershell
powershell -File tools\convert_icons.ps1
```

This reads `imgs\app.png`, `imgs\client.png`, `imgs\server.png` and writes
`src\gui\app.ico`, `src\gui\client.ico`, `src\gui\server.ico`.

#### 2. Configure

```bat
cmake -S . -B build -G "Visual Studio 16 2019" -A x64 ^
      -DMYVH_ENABLE_TLS=OFF ^
      -DMYVH_ENABLE_NAT=OFF ^
      -DMYVH_BUILD_GUI=ON
```

#### 3. Build all targets

```bat
cmake --build build --config Release
```

#### Output paths

| Binary | Path |
|--------|------|
| `MyVH-Server.exe` | `build\src\server\Release\MyVH-Server.exe` |
| `MyVH-Client.exe` | `build\src\client\Release\MyVH-Client.exe` |
| `MyVH-GUI.exe` | `build\src\gui\Release\MyVH-GUI.exe` |
| `myvh_common.lib` | `build\src\common\Release\myvh_common.lib` |

#### Build with TLS + NAT

```bat
cmake -S . -B build -G "Visual Studio 16 2019" -A x64 ^
      -DMYVH_ENABLE_TLS=ON ^
      -DMYVH_ENABLE_NAT=ON ^
      -DMYVH_BUILD_GUI=ON
cmake --build build --config Release
```

#### Build the kernel driver

Open a **WDK Developer Command Prompt**:

```bat
cmake -S . -B build-wdk -G "Visual Studio 16 2019" -A x64 ^
      -DMYVH_BUILD_DRIVER=ON
cmake --build build-wdk --config Release
```

The driver files (`vhci.sys`, `vhci.inf`) appear in `build-wdk\driver\vhci\Release\`.

---

## Quick start

### 1. Clone and get dependencies

```bat
git clone https://github.com/dthieu125/MyVH.git
cd MyVH

:: Clone third-party libraries (not submodules)
git clone https://github.com/benhoyt/inih.git          third_party/inih
git clone https://github.com/Mbed-TLS/mbedtls.git      third_party/mbedtls
git clone https://github.com/paullouisageneau/libjuice.git third_party/libjuice
```

### 2. Build (user-space components + GUI)

```bat
build.bat
```

### 3. Run the GUI

```bat
build\src\gui\Release\MyVH-GUI.exe
```

A MyVH icon appears in the system tray. Right-click for the menu.

## Installation

### Automated (NSIS installer)

```powershell
# After building:
makensis installer\installer.nsi
# Run the generated MyVH-1.0.0-Setup.exe as Administrator
```

The installer:
1. Copies `MyVH-Server.exe` and `MyVH-Client.exe` to `%ProgramFiles%\MyVH`.
2. Installs `vhci.sys` via `pnputil /add-driver`.
3. Enables test-signing (`bcdedit /set testsigning on`) — required for the internally-signed driver.
4. Adds a Windows Firewall inbound rule for TCP 3240.

> **Reboot required** after enabling test-signing.

### Manual driver installation

```powershell
# Run as Administrator
bcdedit /set testsigning on
# Reboot, then:
pnputil /add-driver driver\vhci\vhci.inf /install
```

---

## Usage

### GUI (MyVH-GUI.exe)

Double-click `MyVH-GUI.exe` — a MyVH icon appears in the system tray.

| Right-click menu item | Action |
|----------------------|--------|
| Start Server | Begin sharing USB devices on the local machine |
| Stop Server | Stop sharing |
| Show Devices… | List all locally attached USB devices |
| Connect… | Connect to a remote MyVH server and attach a device |
| Disconnect | Detach the currently attached remote device |
| About MyVH | Version info |
| Exit | Quit the app |

### Server (command line — MyVH-Server.exe)

Machine with the physical USB device:

```bat
:: Edit configuration (first time)
copy src\server\server.ini.example server.ini
notepad server.ini

:: Run with config
build\src\server\Release\MyVH-Server.exe --config server.ini

:: Quick start with defaults (port 3240)
build\src\server\Release\MyVH-Server.exe
```

The server prints its exported device table on startup:

```
[INFO] [server] Exported devices:
  busid=1-1  VID=05C6 PID=9008  speed=High  name=QHSUSB__BULK (Qualcomm EDL)
  busid=1-2  VID=0BDA PID=8153  speed=Super name=Realtek USB GbE
```

### Client (command line — MyVH-Client.exe)

Machine where you want the device to appear:

```bat
:: List available devices on the server
build\src\client\Release\MyVH-Client.exe --host 192.168.1.10 --list

:: Attach device by bus ID
build\src\client\Release\MyVH-Client.exe --host 192.168.1.10 --attach 1-1

:: Custom port
build\src\client\Release\MyVH-Client.exe --host 192.168.1.10 --port 3241 --attach 1-1
```

The device will appear in Windows Device Manager as a locally attached USB device.

### Linux client (standard usbip)

MyVH-Server is wire-compatible with the Linux USB/IP client:

```bash
usbip list -r <server-ip>
usbip attach -r <server-ip> -b 1-1
```

---

## Configuration (server.ini)

```ini
[network]
port    = 3240
backlog = 16
threads = 4

[security]
; tls_cert = C:\certs\server.crt
; tls_key  = C:\certs\server.key
; tls_ca   = C:\certs\ca.crt
; auth_token = your-secret-token

[devices]
; whitelist = 05C6:9008, 0BDA:8153
; blacklist =

[logging]
level   = info   ; debug | info | warn | error
logfile = myvh-server.log
```

---

## Testing

```powershell
cmake --build build --config Debug
ctest --test-dir build --output-on-failure
```

---

## Third-party dependencies

| Library | License | Purpose |
|---------|---------|---------|
| [inih](https://github.com/benhoyt/inih) | BSD-3-Clause | INI config parsing |
| [mbedTLS](https://github.com/Mbed-TLS/mbedtls) | Apache-2.0 | TLS 1.3 encryption |
| [libjuice](https://github.com/paullouisageneau/libjuice) | MPL-2.0 | ICE/STUN/TURN NAT traversal |

---

## Roadmap

- [x] Phase 1 — USB/IP server (WinUSB + IOCP)
- [x] Phase 2 — USB/IP client + vhci.sys skeleton
- [x] Phase 3 — TLS encryption
- [x] Phase 3 — ICE/STUN/TURN NAT traversal
- [ ] Phase 4 — Full UDE URB dispatch in vhci.sys
- [x] Phase 5 — Win32 system tray GUI (MyVH-GUI.exe)
- [ ] Phase 6 — Relay server component
- [ ] Phase 7 — EV code-signing for public release

---

## License

Proprietary — internal use only.
