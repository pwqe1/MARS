<div align="center">
  <img src="assets/mars_logo.png" alt="MARS" width="84" />
  <h1>MARS</h1>
  <p>my personal game loader, dx11 in-game overlay, and python backend project.</p>
</div>

---

### what this is
MARS is a multi-game loader + overlay project i built to mess around with windows internals, directx 11 rendering, hooking across different game engines, and making a clean desktop UI + backend from scratch.

it's made of 3 main parts:
- **loader (`src/loader/mars_loader.cpp`)** - 64-bit win32 / gdi+ desktop app with themes, login/key redeem, hwid binding, auto-updates, and dll injection.
- **game modules (`src/modules/`)** - in-game overlays & hooks for 6 games across a few different engines (native x86, UE5, unity il2cpp, unity mono).
- **backend (`server/`)** - python http server on port `17880` with a local `/admin` panel for keys/users, plus a script for cloudflare tunnel + github gist url updates.

### games / engines included
- **Ready or Not** (UE 5.3.2, x64) - `src/modules/mars_ron_dll.cpp`
- **R.E.P.O.** (Unity Mono C++ bridge + C#, x64) - `src/modules/mars_repo_bridge.cpp`, `mars_repo_cs.cs`
- **Bloons TD 6** (Unity IL2CPP / DX11, x64) - `src/modules/mars_btd6_dll.cpp`
- **MiSide** (Unity IL2CPP / DX11, x64) - `src/modules/mars_miside_dll.cpp`
- **Haste** (Unity Mono C++ bridge + C#, x64) - `src/modules/mars_haste_bridge.cpp`, `mars_haste_cs.cs`
- **Alien: Isolation** (Native x86 detours + DX11) - `src/modules/mars_alien_dll.cpp`

### quick setup (if you're building it yourself)
1. you'll need **Visual Studio 2022** (c++ x64 & x86), **.NET 4.x `csc.exe`**, and **Python 3**.
2. copy `build_env.example.bat` -> `build_env.local.bat` and point it to your own game SDK / `Managed` folders.
3. copy `src/loader/loader_config.example.hpp` -> `src/loader/loader_config.hpp` if you want your own tunnel/gist URLs.
4. run `build_mars.bat` to compile the dlls, pack them into `embedded_mars_dll.hpp`, and build `MARSLoader.exe`.
5. for the server, run `python -B server\mars_server.py` (it auto-creates a fresh `server/mars_db.json` and opens the local admin panel at `http://127.0.0.1:17880/admin`).

### disclaimer / note
this is purely for educational stuff and experimenting. it's built kinda like KLAR and other game loaders, so it's **not** a plug-and-play exe out of the box - there are no prebuilt binaries or live servers included here, and you'd still need to set up a few things yourself to make it work like an actual loader (like dumping/pointing to the right game SDK & managed files to compile, setting up your own `cloudflared` tunnel + gist or real hosting, configuring your own endpoints/keys, etc., plus extra stuff if you ever wanted it fully operational).

use it for learning / offline single-player messing around only.

ps: 67 c++ haha
