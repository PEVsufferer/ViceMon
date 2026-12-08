# ViceMon

![Platform](https://img.shields.io/badge/Platform-Windows%20x64-00F5D4)
![DX12](https://img.shields.io/badge/Graphics-DirectX%2012-FF2E93)
![License](https://img.shields.io/badge/License-GPL--3.0-blue)

Ultra-lightweight in-process DX12 performance overlay and FrameView-compatible CSV benchmarker.

Includes the DirectX 12 frame-pacing overlay (`ViceMon.asi`) and desktop launcher (`ViceMonLauncher.exe`) for benchmarking PC games and exporting FrameView-compatible telemetry.

## Quick Start

1. Download `ViceMon-v1.0.1-win64.zip` from the [v1.0.1 release](https://github.com/PEVsufferer/ViceMon/releases/tag/v1.0.1) and extract it to a folder.
2. Start the game, then run `ViceMonLauncher.exe`.
3. Select the game in `[TARGETS]` and click **INJECT**.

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

**Launcher: Targets**

[<img src="docs/screenshots/launcher-targets.webp" width="600" alt="Launcher Targets tab">](docs/screenshots/launcher-targets.webp)

**Launcher: Reports**

[<img src="docs/screenshots/launcher-reports.webp" width="600" alt="Launcher Reports tab">](docs/screenshots/launcher-reports.webp)

## What It Does

- **DirectX 12 Overlay (`ViceMon.asi`):** Hooks `IDXGISwapChain::Present` and `Present1` via MinHook and draws a live Dear ImGui overlay with FPS, 1% Low, 0.1% Low, average/P95/P99 frametimes, hitch count (`> 2.0x` rolling average frametime), and a live `LAST 120 FRAMES` frametime graph with a dynamic Y-axis (`20–100 ms` ceiling) and automatic FPS-frametime threshold markers (`8.3ms`/`16.6ms`, `16.6ms`/`33.3ms`, or `33.3ms`/`66.7ms`).
- **Display Modes & Corners:** Switch between Full Outrun HUD, Minimal Stealth HUD (**Pill + Mini Sparkline** — a single-row dark translucent capsule pill with FPS, frametime, an inline 20-frame mini sparkline, 1% Low, and hitch counter that stays legible over bright skyboxes), or Hidden mode, and move the anchor between all four screen corners (`Top-Left` default, `Top-Right`, `Bottom-Left`, `Bottom-Right`) via `Ctrl+F4`.
- **FrameView CSV & JSON Export:** Writes per-frame 114-column NVIDIA FrameView-compatible logs (`FrameView_<App>_<Timestamp>_Log.csv`), session summaries (`FrameView_<App>_<Timestamp>_Summary.json`), and an aggregated `ViceMon_FrameView_Summary.csv`.
- **Launcher GUI (`ViceMonLauncher.exe`):** Lists running x64 processes, configures `ViceMon.ini` settings, injects `ViceMon.asi`, relaunches itself via UAC as Administrator in one click when a target requires Admin rights, and inspects saved benchmark captures in `[REPORTS]`.

### Architecture & Design

- **Low-Overhead In-Process Capture:** Hooks `IDXGISwapChain::Present` directly using lightweight `QueryPerformanceCounter` timestamps—avoiding out-of-process ETW tracing, external DWM overlay windows, and continuous NVAPI/ADL sensor polling that can add CPU or driver overhead on CPU-bound translation layers.

## How to Use It

1. Extract `ViceMon.asi` and `ViceMonLauncher.exe` into the same folder.
2. Start `ViceMonLauncher.exe` and open `[TARGETS]`.
3. Select your running DirectX 12 target process, set an optional build tag, pick HUD mode, corner, and duration (60 seconds minimum and default), and click **INJECT** (or double-click the process row).
   - If the target process is running as Administrator and the launcher is not, Windows prompts UAC once and the launcher automatically re-opens and injects the selected PID.
4. Use the in-game hotkeys to control the overlay or record timed benchmark runs, then open `[REPORTS]` in the launcher to compare results.

### Launcher CLI Options

- `--inject-pid <PID>`: Pre-select the PID on GUI startup and inject immediately.
- `--tag <TAG>`: Pre-fill the build tag on startup.
- `--pid <PID>` / `--window <TITLE>`: Headless CLI injection mode by PID or window title.
- `--duration <SECONDS>`: Set `BenchmarkDurationSec` (60 to 3600 seconds; values below 60 clamp to 60).

## Where Files Are Saved

- **Logs and reports:** written to a `ViceMon\` folder next to `ViceMon.asi`. This holds the `_Log.csv`, `_Summary.json`, and `ViceMon_FrameView_Summary.csv` files listed above.
- **Settings:** `ViceMon.ini` is also written next to the binaries. If it is missing, defaults are used: HUD mode `0` (Full Outrun), HUD corner `0` (Top-Left), HUD opacity `0.85`, benchmark duration `60` seconds, and hotkeys on `Ctrl+F1` to `Ctrl+F4`. The comments inside the file explain each value. HUD mode and corner changes made with hotkeys are saved back to it, and edits to the file are picked up while the game is running.
- Nothing is written to `%LOCALAPPDATA%` or the registry.

## Limits

- Windows x64 only.
- DirectX 12 games only. DirectX 11 and older, OpenGL, and Vulkan games are not hooked.
- Run the launcher and the game at the same privilege level, or let the launcher relaunch as Administrator when it asks.

## Building from Source & Verification

Requirements: Windows 10/11 x64, Visual Studio 2022 (MSVC v143 / C++20), CMake 3.20+, and Internet access during configure so CMake `FetchContent` can download upstream dependencies.

```powershell
cmake -B build -A x64
cmake --build build --config Release --parallel
```

Outputs are written to `build\Release\ViceMon.asi` and `build\Release\ViceMonLauncher.exe`.

### Verifying Release Binaries

Every release includes `SHA256SUMS.txt`, and `.github/workflows/build.yml` builds the same sources on GitHub Actions. Verify downloaded files in PowerShell:

```powershell
Get-FileHash .\ViceMon.asi, .\ViceMonLauncher.exe, .\ViceMon-v1.0.1-win64.zip -Algorithm SHA256
```

Compare the hashes against `SHA256SUMS.txt` from the release, or against the `ViceMon-win64-Release` artifact produced by GitHub Actions.

## Transparency & Security

- **No network code:** Neither `ViceMon.asi` nor `ViceMonLauncher.exe` links networking libraries (`wininet`, `winhttp`, `ws2_32`) or sends telemetry over the Internet.
- **Local writes only:** Settings (`ViceMon.ini`) and benchmark captures (`ViceMon\`) are written locally next to the binaries.
- **Explicit target injection:** `ViceMonLauncher.exe` injects `ViceMon.asi` only into the single PID you select, using standard `CreateRemoteThread` + `LoadLibraryW`. It asks for Administrator rights via `ShellExecuteExW` (`runas`) only when needed to open the target process.
- **Upstream dependencies:** `CMakeLists.txt` fetches unmodified upstream `MinHook v1.3.4` and `Dear ImGui v1.93.1` via CMake `FetchContent`. JSON export and parsing use plain C++ in `src/exporter.cpp` and `src/reports.cpp`.

### Antivirus and Defender

Injecting a DLL into another process with `CreateRemoteThread` + `LoadLibraryW` is the same technique cheats and malware use, so Windows Defender or other scanners can flag `ViceMonLauncher.exe` or `ViceMon.asi` as a false positive. The tool is flagged for what it does, not for anything hidden: the full source is in this repo and there is no network code. To check your download:

1. Run `Get-FileHash` as shown above and compare against `SHA256SUMS.txt` on the release page.
2. Optionally build it yourself from source, or compare with the GitHub Actions artifact.
3. If your scanner quarantines a file, add an exclusion for the folder you extracted it to, but only after the hashes match.

Do not use this in online games with anti-cheat. Anti-cheat systems can treat any injector as a cheat.

## License

ViceMon is released under the GNU General Public License v3.0. See [LICENSE](LICENSE).

Copyright (C) 2026 PEVsufferer
