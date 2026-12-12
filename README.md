# ViceMon

![Platform](https://img.shields.io/badge/Platform-Windows%20x64-00F5D4)
![DX12](https://img.shields.io/badge/Graphics-DirectX%2012-FF2E93)
![License](https://img.shields.io/badge/License-GPL--3.0-blue)

Ultra-lightweight in-process DX12 performance overlay and FrameView-compatible CSV benchmarker.

A single `.asi` plugin that shows frame pacing and VRAM in DirectX 12 games and records FrameView-compatible benchmark logs. It works with a standard ASI loader or with VISE.

## Installation

Download `ViceMon-v<version>-win64.zip` from [Releases](https://github.com/PEVsufferer/ViceMon/releases).

### Standard ASI loader

1. Put [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (x64) in the game's root folder, named `dinput8.dll`, `winmm.dll` or `version.dll`.
2. Put `ViceMon.asi` in the root folder, `plugins/` or `scripts/`.
3. Start the game. The HUD appears in the top-left corner.

### VISE

1. Install VISE.
2. Put `ViceMon.asi` in `plugins/`, or install it with your mod manager.
3. Start the game. The HUD appears in the top-left corner.

ViceMon reads only DirectX swap chain timings and video memory counters, so it needs no per-game offsets and never checks executable names or window titles.

## Hotkeys

In-game hotkeys (the game window must have focus):

| Hotkey | Action |
| :--- | :--- |
| `Ctrl+F1` | Cycle HUD mode (Outrun, Minimal, Hidden) |
| `Ctrl+F2` | Start or abort a timed benchmark capture |
| `Ctrl+F3` | Reset live stats |
| `Ctrl+F4` | Cycle HUD corner and save it to `ViceMon.ini` |

## Screenshots

Click any image for the full-size file.

**Full Outrun HUD**

[<img src="docs/screenshots/hud-outrun.png" width="900" alt="Full Outrun HUD">](docs/screenshots/hud-outrun.png)

**Minimal HUD**

[<img src="docs/screenshots/hud-minimal.png" width="900" alt="Minimal HUD">](docs/screenshots/hud-minimal.png)

## What It Does

- **DirectX 12 Overlay (`ViceMon.asi`):** Hooks `IDXGISwapChain::Present` via MinHook and draws a live Dear ImGui overlay with FPS, average FPS, 1% Low, 0.1% Low, frametime, frametime jitter, a local VRAM monitor with spillover warning, hitch count (`> 2.0x` rolling average frametime), and a live `LAST 120 FRAMES` frametime graph with a dynamic Y-axis (`20–100 ms` ceiling) and automatic FPS-frametime threshold markers (`8.3ms`/`16.6ms`, `16.6ms`/`33.3ms`, or `33.3ms`/`66.7ms`).
- **Display Modes & Corners:** Switch between Full Outrun HUD, Minimal Stealth HUD (**Pill + Mini Sparkline** — a single-row dark translucent capsule pill with FPS, frametime, an inline 20-frame mini sparkline, 1% Low, and hitch counter that stays legible over bright skyboxes), or Hidden mode, and move the anchor between all four screen corners (`Top-Left` default, `Top-Right`, `Bottom-Left`, `Bottom-Right`) via `Ctrl+F4`.
- **FrameView CSV & JSON Export:** Writes per-frame 114-column NVIDIA FrameView-compatible logs (`FrameView_<App>_<Timestamp>_Log.csv`), session summaries (`FrameView_<App>_<Timestamp>_Summary.json`), and an aggregated `ViceMon_FrameView_Summary.csv`.

### Architecture & Design

- **Low-Overhead In-Process Capture:** Hooks `IDXGISwapChain::Present` directly using lightweight `QueryPerformanceCounter` timestamps—avoiding out-of-process ETW tracing, external DWM overlay windows, and continuous NVAPI/ADL sensor polling that can add CPU or driver overhead on CPU-bound translation layers.

## Benchmarking

Press `Ctrl+F2` in game. After a 3-second countdown ViceMon records for the configured duration (60 seconds minimum and default) and writes the files below. Press `Ctrl+F2` again to abort. To label runs, set `BuildTag=` in `ViceMon.ini`.

## Where Files Are Saved

- **Logs and reports:** written to a `ViceMon\` folder next to `ViceMon.asi`. This holds the `_Log.csv`, `_Summary.json`, and `ViceMon_FrameView_Summary.csv` files listed above.
- **Settings:** `ViceMon.ini` is also written next to `ViceMon.asi`. If it is missing, defaults are used: HUD mode `0` (Full Outrun), HUD corner `0` (Top-Left), HUD opacity `0.85`, benchmark duration `60` seconds, and hotkeys on `Ctrl+F1` to `Ctrl+F4`. The comments inside the file explain each value. HUD mode and corner changes made with hotkeys are saved back to it, and edits to the file are picked up while the game is running.
- Nothing is written to `%LOCALAPPDATA%` or the registry.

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

### Verifying a download

Every release includes `SHA256SUMS.txt`. Compare it with:

```powershell
Get-FileHash .\ViceMon-v<version>-win64.zip -Algorithm SHA256
```

## Transparency & Security

- **No network code:** `ViceMon.asi` links no networking libraries (`wininet`, `winhttp`, `ws2_32`) and sends nothing over the Internet.
- **Local writes only:** Settings (`ViceMon.ini`) and benchmark captures (`ViceMon\`) are written next to the plugin.
- **Upstream dependencies:** `MinHook v1.3.4` and `Dear ImGui v1.93.1` are fetched unmodified by CMake `FetchContent`. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- Antivirus tools can flag ASI plugins because they hook functions inside a game. Check the hash, or build it yourself.

Do not use this in online games with anti-cheat. Anti-cheat systems can treat any plugin that hooks the game as a cheat.

## More DirectX 12 & .asi Tools by PEVsufferer

| Tool | What it does |
| --- | --- |
| [ViceASI](https://github.com/PEVsufferer/ViceASI) | Small, auditable x64 `.asi` loader with a Setup & Plugin Manager. |
| [ViceCam](https://github.com/PEVsufferer/ViceCam) | DirectX 12 freecam, teleport and benchmark-tour overlay for controller and keyboard/mouse. |
| [ViceCrash](https://github.com/PEVsufferer/ViceCrash) | Crash catcher, D3D12 DRED GPU-fault analyzer and diagnostic viewer. |
| **[ViceMon](https://github.com/PEVsufferer/ViceMon)** (this repo) | In-process DirectX 12 performance overlay and FrameView-compatible CSV benchmarker. |
| [VImenu](https://github.com/PEVsufferer/VImenu) | Single-player, offline mod menu and trainer overlay for DirectX 12. |

## License

ViceMon is released under the GNU General Public License v3.0. See [LICENSE](LICENSE).

Copyright (C) 2026 PEVsufferer
