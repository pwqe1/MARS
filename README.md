<div align="center">
  <img src="assets/mars_logo.png" alt="MARS Logo" width="96" />
  <h1>MARS</h1>
  <p>Multi-engine Windows in-game DirectX 11 overlay, GDI+ desktop loader, and Python backend server for single-player / offline experimentation and learning.</p>
</div>

---

## What's Inside

MARS is split into three pieces that work together:

1. **Desktop Loader (`src/loader/mars_loader.cpp`)** — A 64-bit Win32 + GDI+ client with custom theming, key/account login, HWID binding, OTA self-updating, and DLL injection. Game payloads are embedded at build time via `tools/pack_mars_dll.py` and can also be pulled live from the server.
2. **In-Game Modules (`src/modules/`)** — Engine-specific overlays and instrumentation hooks targeting native x86 DirectX 11, Unreal Engine 5, Unity IL2CPP, and Unity Mono (via C++ bootstrap bridges loading managed C# assemblies).
3. **Backend & Tunnel Tooling (`server/`)** — A multi-threaded Python HTTP server (`server/mars_server.py`) on port `17880` providing the loader REST API, payload/OTA serving, and an `/admin` web dashboard, paired with an optional Cloudflare Tunnel + GitHub Gist updater (`server/publish_tunnel.py`).

```mermaid
flowchart TD
    LDR["MARSLoader.exe (Win32 + GDI+)"] -->|"Optional: fetch live tunnel host"| GIST["GitHub Gist (mars_tunnel.txt)"]
    LDR -->|"Auth, key redeem & payload pull"| CF["Cloudflare Tunnel / Localhost :17880"]
    CF --> SRV["server/mars_server.py (:17880 + /admin)"]
    SRV <--> DB["server/mars_db.json (auto-generated)"]
    PUB["server/publish_tunnel.py"] -->|"Updates URL from cloudflared.log"| GIST
    LDR -->|"Injects module DLL"| MODS["In-Game Modules (DX11 / UE5 / IL2CPP / Mono)"]
```

---

## Supported Engines & Modules

| Target Game | Engine / Runtime | Architecture | Source File(s) |
| :--- | :--- | :--- | :--- |
| **Ready or Not** | Unreal Engine 5.3.2 (CppSDK) | x64 | `src/modules/mars_ron_dll.cpp` |
| **R.E.P.O.** | Unity Mono (C++ Bridge + C#) | x64 | `src/modules/mars_repo_bridge.cpp`, `src/modules/mars_repo_cs.cs` |
| **Bloons TD 6** | Unity 6 IL2CPP (DX11) | x64 | `src/modules/mars_btd6_dll.cpp` |
| **MiSide** | Unity IL2CPP (DX11) | x64 | `src/modules/mars_miside_dll.cpp` |
| **Haste** | Unity Mono (C++ Bridge + C#) | x64 | `src/modules/mars_haste_bridge.cpp`, `src/modules/mars_haste_cs.cs` |
| **Alien: Isolation** | Native Engine (x86 Detours + DX11) | x86 | `src/modules/mars_alien_dll.cpp` |

---

## Project Layout

```text
MARS/
├── build_mars.bat                      # 10-step MSVC + .NET csc + Python packer build script
├── build_env.example.bat               # Template for local SDK and game Managed folder paths
├── start_server.bat                    # Starts backend server + optional Cloudflare tunnel
├── LICENSE                             # MIT License
├── README.md
├── assets/
│   ├── mars_loader.rc                  # Windows icon resource script
│   └── mars_logo.{ico,png,jpg,jpeg}    # Brand icons & raster exports
├── server/
│   ├── mars_server.py                  # HTTP API, /admin dashboard & OTA payload server
│   ├── publish_tunnel.py               # Reads cloudflared.log and updates a GitHub Gist
│   └── tunnel_config.example.json      # Template for GitHub Gist credentials
├── src/
│   ├── loader/
│   │   ├── mars_loader.cpp             # Desktop loader source
│   │   └── loader_config.example.hpp   # Template for tunnel host & Gist endpoint paths
│   └── modules/                        # In-game C++ / C# module sources
└── tools/
    ├── gen_mars_icon.py                # Procedural logo & multi-res .ico generator
    └── pack_mars_dll.py                # Generates embedded_mars_dll.hpp and bumps build version
```

---

## Building from Source

### Prerequisites
- **Visual Studio 2022** with C++ desktop development (both **x64** and **x86** MSVC toolsets + Windows SDK)
- **.NET Framework 4.x** compiler (`csc.exe` at `C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe`)
- **Python 3** on `PATH`
- Target game headers/assemblies if rebuilding all 6 modules:
  - A Dumper-7 C++ SDK dump for Ready or Not (`SDK`)
  - Local `*_Data\Managed` directories for R.E.P.O. (`REPO_MANAGED`) and Haste (`HASTE_MANAGED`)

### Build Steps
1. Copy `build_env.example.bat` to `build_env.local.bat` (gitignored) and set `SDK`, `REPO_MANAGED`, and `HASTE_MANAGED` to your local paths.
2. *(Optional)* Copy `src/loader/loader_config.example.hpp` to `src/loader/loader_config.hpp` (gitignored) and set your own Gist/tunnel endpoints. If omitted, `mars_loader.cpp` falls back to `loader_config.example.hpp`.
3. Run `build_mars.bat`. It compiles all modules into `build/dlls/`, packs them into `src/loader/embedded_mars_dll.hpp`, and outputs `MARSLoader.exe` at the repo root.

---

## Running the Backend Server

- **Local only (no Cloudflare tunnel):**
  Run `python -B server\mars_server.py`. On first launch, `server/mars_db.json` is created automatically, and the admin panel is available at `http://127.0.0.1:17880/admin`.
- **With Cloudflare Tunnel + GitHub Gist discovery:**
  1. Download `cloudflared.exe` from [Cloudflare Downloads](https://developers.cloudflare.com/cloudflare-one/connections/connect-networks/downloads/) and place it at `server\cloudflared.exe`.
  2. Copy `server\tunnel_config.example.json` to `server\tunnel_config.json` (gitignored) and fill in your GitHub username, Gist ID, and PAT (`gist` scope).
  3. Run `start_server.bat` (as Administrator if needed). It launches `cloudflared.exe`, publishes the live `*.trycloudflare.com` hostname to your Gist via `server\publish_tunnel.py`, opens `/admin`, and starts `mars_server.py`.

---

## Disclaimer

This repository is shared for **educational purposes** — exploring Windows internals, x86/x64 hooking, DirectX 11 overlay rendering, cross-runtime Mono/IL2CPP bridging, and custom tooling. Keep experimentation to offline/single-player environments and respect game Terms of Service.
