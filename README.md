<p align="center"><img src="assets/banner.png" alt="ViceMon — part of ViceSuite" width="100%"></p>

> Part of **[ViceSuite](https://github.com/PEVsufferer/ViceSuite)**: [ViceASI](https://github.com/PEVsufferer/ViceASI) · [ViceCrash](https://github.com/PEVsufferer/ViceCrash) · **ViceMon** · [ViceCam](https://github.com/PEVsufferer/ViceCam) · [VImenu](https://github.com/PEVsufferer/VImenu) · [ViceDrive](https://github.com/PEVsufferer/ViceDrive). Settings and logs live in `%LOCALAPPDATA%\ViceSuite\ViceMon\`.

# ViceMon

![Platform](https://img.shields.io/badge/Platform-Windows%20x64-29C2FF)
![DX12](https://img.shields.io/badge/Graphics-DirectX%2012-FF2A85)
![License](https://img.shields.io/badge/License-GPL--3.0-blue)

Ultra-lightweight in-process DX12 performance overlay and FrameView-compatible CSV benchmarker.

A single `.asi` plugin that shows frame pacing and VRAM in DirectX 12 games and records FrameView-compatible benchmark logs. It works with a standard ASI loader or with VISE.

## Installation

Download `ViceMon-v<version>-win64.zip` from [Releases](https://github.com/PEVsufferer/ViceMon/releases).

### Standard ASI loader

1. Put [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (x64) in the game's root folder, named `dinput8.dll`, `winmm.dll` or `version.dll`.
2. Put `ViceMon.asi` in the root folder, `plugins/` or `scripts/`.
3. Start the game. The HUD appears in the bottom-right corner.

### VISE

1. Install VISE.
2. Put `ViceMon.asi` in `plugins/`, or install it with your mod manager.
3. Start the game. The HUD appears in the bottom-right corner.

ViceMon reads only DirectX swap chain timings and video memory counters, so it needs no per-game offsets and never checks executable names or window titles.

## Hotkeys

In-game hotkeys (the game window must have focus):

| Hotkey | Action |
| :--- | :--- |
| `Ctrl+Shift+M` | Cycle HUD mode (Outrun, Minimal, Hidden) |
| `Ctrl+Shift+B` | Start or abort a timed benchmark capture |
| `Ctrl+Shift+R` | Reset live stats |
| `Ctrl+Shift+C` | Cycle HUD corner and save it to `ViceMon.ini` |

## Screenshots

Click any image for the full-size file.

**Full Outrun HUD**

[<img src="docs/screenshots/hud-outrun.png" width="900" alt="Full Outrun HUD">](docs/screenshots/hud-outrun.png)

**Minimal HUD**

[<img src="docs/screenshots/hud-minimal.png" width="900" alt="Minimal HUD">](docs/screenshots/hud-minimal.png)

## What It Does

- **DirectX 12 Overlay (`ViceMon.asi`):** Hooks `IDXGISwapChain::Present` via MinHook and draws a live Dear ImGui overlay with FPS, average FPS, 1% Low, 0.1% Low, frametime, frametime jitter, a local VRAM monitor with spillover warning, hitch count (`> 2.0x` rolling average frametime), and a live `LAST 120 FRAMES` frametime graph with a dynamic Y-axis (`20–100 ms` ceiling) and automatic FPS-frametime threshold markers (`8.3ms`/`16.6ms`, `16.6ms`/`33.3ms`, or `33.3ms`/`66.7ms`).
- **Display Modes & Corners:** Switch between Full Outrun HUD, Minimal Stealth HUD (**Pill + Mini Sparkline** — a single-row dark translucent capsule pill with FPS, frametime, an inline 20-frame mini sparkline, 1% Low, and hitch counter that stays legible over bright skyboxes), or Hidden mode, and move the anchor between all four screen corners (`Top-Left`, `Top-Right`, `Bottom-Left`, `Bottom-Right` default, so it stays clear of the VImenu and ViceCam menus) via `Ctrl+Shift+C`.
- **FrameView CSV & JSON Export:** Writes per-frame 114-column NVIDIA FrameView-compatible logs (`FrameView_<App>_<Timestamp>_Log.csv`), session summaries (`FrameView_<App>_<Timestamp>_Summary.json`), and an aggregated `ViceMon_FrameView_Summary.csv`.

### Architecture & Design

- **Low-Overhead In-Process Capture:** Hooks `IDXGISwapChain::Present` directly using lightweight `QueryPerformanceCounter` timestamps—avoiding out-of-process ETW tracing, external DWM overlay windows, and continuous NVAPI/ADL sensor polling that can add CPU or driver overhead on CPU-bound translation layers.

## Benchmarking

Press `Ctrl+Shift+B` in game. After a 3-second countdown ViceMon records for the configured duration (60 seconds minimum and default) and writes the files below. Press `Ctrl+Shift+B` again to abort; an aborted run saves nothing. To label runs, set `BuildTag=` in `ViceMon.ini`.

## Where Files Are Saved

- **Logs and reports:** written to `%LOCALAPPDATA%\ViceSuite\ViceMon\` (never the game folder). This holds the `_Log.csv`, `_Summary.json`, and `ViceMon_FrameView_Summary.csv` files listed above.
- **Settings:** `ViceMon.ini` lives in the same folder; an existing copy next to `ViceMon.asi` is copied there once and otherwise only read. If it is missing, defaults are used: HUD mode `0` (Full Outrun), HUD corner `3` (Bottom-Right), HUD opacity `0.85`, benchmark duration `60` seconds, and hotkeys on `Ctrl+Shift+M` / `B` / `R` / `C` (exact modifiers only; read below other mods' input filters, so an open menu never swallows them). The comments inside the file explain each value. HUD mode and corner changes made with hotkeys are saved back to it, and edits to the file are picked up while the game is running.
- Nothing is written to the game folder or the Windows registry.

## Limits

- Windows x64 only.
- DirectX 12 games only. DirectX 11 and older, OpenGL, and Vulkan games are not hooked.
- The HUD attaches to the first swap chain the game presents. If a game replaces it later (for example after a splash window), the HUD can stop updating.

## Building from Source & Verification

Requirements: Windows 10/11 x64, Visual Studio 2022 (MSVC v143 / C++20), CMake 3.20+, and Internet access during configure so CMake `FetchContent` can download upstream dependencies.

```powershell
cmake -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\package_release.ps1
```

The plugin is written to `build\Release\ViceMon.asi` and the release zip to `dist\`.

## Security & Verification

- **Offline, single-player only:** `ViceMon.asi` links no networking libraries (`wininet`, `winhttp`, `ws2_32`) and sends nothing over the Internet. Do not use it in online games with anti-cheat software.
- **Local writes only:** Settings (`ViceMon.ini`) and benchmark captures are written to `%LOCALAPPDATA%\ViceSuite\ViceMon\`.
- **License & upstream dependencies:** Licensed under **GPL-3.0-or-later** (see [LICENSE](LICENSE)). `MinHook v1.3.4` and `Dear ImGui v1.93.1` are fetched unmodified by CMake `FetchContent`; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **Verify downloads:** Antivirus tools can flag ASI plugins because they hook functions inside a game. Every release includes `SHA256SUMS.txt` and GitHub build-provenance attestations:

```powershell
Get-FileHash .\ViceMon-v<version>-win64.zip -Algorithm SHA256
gh attestation verify .\ViceMon-v<version>-win64.zip --owner PEVsufferer
```

## More DirectX 12 & .asi Tools by PEVsufferer

| Tool | What it does |
| --- | --- |
| [ViceASI](https://github.com/PEVsufferer/ViceASI) | Small, auditable x64 `.asi` loader with a Setup & Plugin Manager. |
| [ViceCam](https://github.com/PEVsufferer/ViceCam) | DirectX 12 freecam, teleport and benchmark-tour overlay for controller and keyboard/mouse. |
| [ViceCrash](https://github.com/PEVsufferer/ViceCrash) | Crash catcher, D3D12 DRED GPU-fault analyzer and diagnostic viewer. |
| **[ViceMon](https://github.com/PEVsufferer/ViceMon)** (this repo) | In-process DirectX 12 performance overlay and FrameView-compatible CSV benchmarker. |
| [VImenu](https://github.com/PEVsufferer/VImenu) | Single-player, offline mod menu and trainer overlay for DirectX 12. |
| [ViceDrive](https://github.com/PEVsufferer/ViceDrive) | Digital vehicle dash and custom car radio overlay for DirectX 12. |
| [ViceSuite](https://github.com/PEVsufferer/ViceSuite) | Hub for all six: unified keymap, `%LOCALAPPDATA%\ViceSuite\` layout and the all-in-one bundle. |

## License

ViceMon is released under the GNU General Public License v3.0. See [LICENSE](LICENSE).

Copyright (C) 2026 PEVsufferer

Free & open source forever — if you'd like to help cover dev costs or buy me a coffee, [Ko-fi](https://ko-fi.com/devsott) is open (totally optional!).
