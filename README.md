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
| Visual Studio 2022 (MSVC) | C17 + C++17 |
| CMake ≥ 3.22 | `cmake` must be on PATH |
| Windows Driver Kit (WDK) | Matching your Windows 11 SDK; required only for driver build |
| Git | For submodule init |
| NSIS 3.x | Optional — for building the installer |

---

## Quick start

### 1. Clone and initialise submodules

```powershell
git clone https://github.com/your-org/MyVH.git
cd MyVH
git submodule update --init --recursive
# Submodules: third_party/mbedtls  third_party/libjuice  third_party/inih
```

### 2. Build (user-space components only, no TLS/NAT)

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

Binaries land in `build\Release\`:  `MyVH-Server.exe`, `MyVH-Client.exe`.

### 3. Build with TLS + NAT

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DMYVH_ENABLE_TLS=ON `
      -DMYVH_ENABLE_NAT=ON
cmake --build build --config Release
```

### 4. Build the kernel driver

Open a **WDK Developer Command Prompt**:

```cmd
cmake -S . -B build-wdk -G "Visual Studio 17 2022" -A x64 ^
      -DMYVH_BUILD_DRIVER=ON
cmake --build build-wdk --config Release
```

The driver files (`vhci.sys`, `vhci.inf`) appear in `build-wdk\driver\vhci\Release\`.

---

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

### Server (machine with the physical USB device)

```powershell
# Edit config
copy src\server\server.ini.example server.ini
notepad server.ini

# Run
MyVH-Server.exe --config server.ini

# Quick test (no config — uses defaults)
MyVH-Server.exe
```

The server prints a table of exported devices:

```
[INFO] [server] Exported devices:
  busid=1-1  VID=05C6 PID=9008  speed=High  name=QHSUSB__BULK (Qualcomm EDL)
  busid=1-2  VID=0BDA PID=8153  speed=Super name=Realtek USB GbE
```

### Client (machine where you want the device to appear)

```powershell
# List available devices on the server
MyVH-Client.exe --host 192.168.1.10 --list

# Attach a device
MyVH-Client.exe --host 192.168.1.10 --attach 1-1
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
- [ ] Phase 5 — GUI (system tray app)
- [ ] Phase 6 — Relay server component
- [ ] Phase 7 — EV code-signing for public release

---

## License

Proprietary — internal use only.
