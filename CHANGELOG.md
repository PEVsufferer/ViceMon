# Changelog

## v1.2.1 (2026-12-22)

### Changed
- CI release workflow now attests `dist/SHA256SUMS.txt` alongside the release `.zip` and `.asi` via `actions/attest-build-provenance@v2`.
- Standardized the **Security & Verification** section in `README.md` (offline single-player design, GPL-3.0-or-later licensing, `SHA256SUMS.txt` and GitHub attestation verification) and fixed the stale `%LOCALAPPDATA%` note under *Where Files Are Saved*.
- Maintenance release only: zero functional, gameplay, or config-breaking changes.

## v1.1.0

### Changed
- ViceMon now loads as a standard ASI plugin (Ultimate ASI Loader or similar) or as a VISE plugin. Releases ship `ViceMon-v<version>-win64.zip` with `ViceMon.asi` and the license files.
- Exports `InitializeASI` and `vise_plugin_init`; hooks are installed only once Direct3D 12 and a game window are up.

### Removed
- `ViceMonLauncher.exe` and process injection, including its benchmark report viewer and settings screen. Reports are still written to the `ViceMon\` folder; settings are in `ViceMon.ini`.

## v1.0.1
- HUD visual update, version resources, and release packaging on version tags.

## v1.0.0
- Initial release: DirectX 12 telemetry HUD and FrameView-compatible benchmark export.
