// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.h"

#if VICEMON_ENABLE_WAYPOINTS

#include "telemetry.h"

#include <Windows.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fb {

struct CameraWaypoint {
    float pos[3]{};
    float rot[3]{};
};

struct SceneStatusSnapshot {
    bool active = false;
    bool hasCamera = false;
    bool flythroughActive = false;
    size_t waypointCount = 0;
    std::string toastText;
};

/// Scans the .text section of `module` (or the main executable if null) using an IDA-style AOB pattern.
/// If `ripOffset >= 0`, resolves [match + ripOffset + 4 + *(int32_t*)(match + ripOffset)].
uintptr_t ScanModulePattern(HMODULE module, const std::string& pattern, int ripOffset = -1);

class SceneController {
public:
    static constexpr double kToastDurationSec = 4.0;

    void Initialize(const std::filesystem::path& moduleDir);
    void OnFrame(const Config& cfg, const TelemetrySnapshot& telemetrySnap);

    void SaveCurrentWaypoint();
    void ClearWaypoints();

    SceneStatusSnapshot GetStatus() const;

private:
    struct PatternSlot {
        uintptr_t baseAddress = 0;
        bool deref = false;
        int64_t fieldOffset = 0;

        bool IsResolved() const { return baseAddress != 0; }
        uintptr_t ResolveTargetAddress() const;
    };

    void LoadPatterns();
    void LoadWaypoints();
    void SaveWaypoints() const;
    void SetToast(std::string text);

    std::filesystem::path m_moduleDir;
    PatternSlot m_clockSlot{};
    int64_t m_clockMinuteOffset = 4;
    PatternSlot m_weatherSlot{};
    PatternSlot m_camPosSlot{};
    PatternSlot m_camRotSlot{};

    std::vector<CameraWaypoint> m_waypoints;
    bool m_flythroughActive = false;

    int64_t m_qpcFreq = 1;
    int64_t m_toastStartQpc = 0;
    std::string m_toastText;
};

} // namespace fb

#endif // VICEMON_ENABLE_WAYPOINTS
