# ViceMon

![Platform](https://img.shields.io/badge/Platform-Windows%20x64-00F5D4)
![DX12](https://img.shields.io/badge/Graphics-DirectX%2012-FF2E93)
![License](https://img.shields.io/badge/License-GPL--3.0-blue)

A lightweight DirectX 12 frame-pacing overlay (`ViceMon.asi`) and desktop launcher (`ViceMonLauncher.exe`) for benchmarking PC games and exporting FrameView-compatible telemetry.

## Screenshots

| Full Outrun HUD | Minimal HUD |
| :---: | :---: |
| ![Outrun HUD](docs/screenshots/hud-outrun.png) | ![Minimal HUD](docs/screenshots/hud-minimal.png) |

| Launcher Targets | Launcher Reports |
| :---: | :---: |
| ![Launcher Targets](docs/screenshots/launcher-targets.webp) | ![Launcher Reports](docs/screenshots/launcher-reports.webp) |

## What It Does

- **DirectX 12 Overlay (`ViceMon.asi`):** Hooks `IDXGISwapChain::Present` and `Present1` via MinHook and draws a live Dear ImGui overlay with FPS, 1% Low, 0.1% Low, average/P95/P99 frametimes, hitch count (`> 2.0x` rolling average frametime), and a live frametime graph.
- **Display Modes & Corners:** Switch between Full Outrun HUD, Minimal Stealth HUD, or Hidden mode, and move the anchor between all four screen corners (`Top-Left` default, `Top-Right`, `Bottom-Left`, `Bottom-Right`).
- **FrameView CSV & JSON Export:** Writes per-frame 114-column NVIDIA FrameView-compatible logs (`FrameView_<App>_<Timestamp>_Log.csv`), session summaries (`FrameView_<App>_<Timestamp>_Summary.json`), and an aggregated `ViceMon_FrameView_Summary.csv` into `ViceMon\` next to the binaries.
- **Launcher GUI (`ViceMonLauncher.exe`):** Lists running x64 processes, configures `ViceMon.ini` settings, injects `ViceMon.asi`, relaunches itself via UAC as Administrator in one click when a target requires Admin rights, and inspects saved benchmark captures in `[REPORTS]`.

## How to Use It

1. Extract `ViceMon.asi` and `ViceMonLauncher.exe` into the same folder.
2. Start `ViceMonLauncher.exe` and open `[TARGETS]`.
3. Select your running DirectX 12 target process, set an optional build tag, pick HUD mode/corner/duration (60 seconds minimum and default), and click **INJECT** (or double-click the process row).
   - If the target process is running as Administrator and the launcher is not, Windows prompts UAC once and the launcher automatically re-opens and injects the selected PID.
4. Use in-game hotkeys to control the overlay or record timed benchmark runs, then open `[REPORTS]` in the launcher to compare results.

### Launcher CLI Options

`ViceMonLauncher.exe` also supports command-line arguments:

- `--inject-pid <PID>`: Pre-select the PID on GUI startup and inject immediately.
- `--tag <TAG>`: Pre-fill the build tag on startup.
- `--pid <PID>` / `--window <TITLE>`: Headless CLI injection mode by PID or window title.
- `--duration <SECONDS>`: Set `BenchmarkDurationSec` (60 to 3600 seconds; values below 60 clamp to 60).

## Hotkeys

Press in game while the target window has focus:

| Hotkey | Action |
| :--- | :--- |
| `Ctrl+F1` | Cycle HUD mode (Outrun -> Minimal -> Hidden) |
| `Ctrl+F2` | Start or abort timed benchmark capture |
| `Ctrl+F3` | Reset live overlay stats |
| `Ctrl+F4` | Cycle HUD corner (Top-Left -> Top-Right -> Bottom-Left -> Bottom-Right) and save to `ViceMon.ini` |

## Building from Source & Verification

Requirements: Windows 10/11 x64, Visual Studio 2022 (MSVC v143 / C++20), CMake 3.20+, and Internet access during configure so CMake `FetchContent` can download upstream dependencies.

```powershell
cmake -B build -A x64
cmake --build build --config Release --parallel
```

Outputs are written to `build\Release\ViceMon.asi` and `build\Release\ViceMonLauncher.exe`.

### Verifying Release Binaries

Every release includes `SHA256SUMS.txt` and matches the GitHub Actions workflow in `.github/workflows/build.yml`. Verify downloaded binaries in PowerShell:

```powershell
Get-FileHash .\ViceMon.asi, .\ViceMonLauncher.exe, .\ViceMon-v1.0.0-win64.zip -Algorithm SHA256
```

Compare the hashes against `SHA256SUMS.txt` or the `ViceMon-win64-Release` artifact produced by GitHub Actions.

## Transparency & Security

- **No network code:** Neither `ViceMon.asi` nor `ViceMonLauncher.exe` links networking libraries (`wininet`, `winhttp`, `ws2_32`) or sends telemetry over the Internet.
- **Local writes only:** Settings (`ViceMon.ini`) and benchmark captures (`ViceMon\`) are written locally next to the binaries.
- **Explicit target injection:** `ViceMonLauncher.exe` injects `ViceMon.asi` strictly into the single PID selected by the user via standard `CreateRemoteThread` + `LoadLibraryW`, and only requests Administrator rights via `ShellExecuteExW` (`runas`) when needed to open the target process.
- **Upstream dependencies:** `CMakeLists.txt` fetches unmodified upstream `MinHook v1.3.4` and `Dear ImGui v1.93.1` via CMake `FetchContent` (JSON export and parsing use plain C++ in `src/exporter.cpp` and `src/reports.cpp`).
- **License:** Released under the GNU General Public License v3.0 (`LICENSE`).
