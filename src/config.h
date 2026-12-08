#pragma once

#ifndef VICEMON_ENABLE_WAYPOINTS
#define VICEMON_ENABLE_WAYPOINTS 0
#endif

#include <Windows.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fb {

enum class HudMode : uint8_t {
    Full = 0,    // Full Outrun Deck
    Minimal = 1, // Stealth Minimal
    Hidden = 2,  // Hidden
};

enum class HudCorner : uint8_t {
    TopLeft = 0,
    TopRight = 1,
    BottomLeft = 2,
    BottomRight = 3,
};

constexpr uint32_t kMinBenchmarkDurationSec = 60;
constexpr uint32_t kMaxBenchmarkDurationSec = 3600;

struct Config {
    bool requireCtrl = true;
    bool requireShift = false;
    bool requireAlt = false;
    uint32_t toggleHudVk = VK_F1;      // 0x70
    uint32_t benchmarkVk = VK_F2;      // 0x71
    uint32_t resetVk = VK_F3;          // 0x72
    uint32_t cornerVk = VK_F4;         // 0x73
#if VICEMON_ENABLE_WAYPOINTS
    uint32_t saveWaypointVk = VK_F5;   // 0x74
    uint32_t clearWaypointsVk = VK_F6; // 0x75
#endif
    uint32_t benchmarkDurationSec = kMinBenchmarkDurationSec;
    HudMode hudMode = HudMode::Full;
    HudCorner hudCorner = HudCorner::TopLeft;
    float hudOpacity = 0.85f;

#if VICEMON_ENABLE_WAYPOINTS
    // Optional deterministic scene & camera benchmark locks (active only when patterns.ini resolves)
    bool lockClock = false;
    int32_t lockHour = 12;
    int32_t lockMinute = 0;
    bool lockWeather = false;
    int32_t lockWeatherId = 0;
    bool enableFlythrough = true;
#endif

    // Launcher preferences
    std::vector<std::wstring> recentTargets;
    bool autoCloseOnInject = false;
    std::string buildTag;
};

/// Returns the directory containing the given module, or current_path on failure.
std::filesystem::path GetModuleDirectory(HMODULE hModule);

/// Loads ViceMon.ini from moduleDir, or generates one with default values if missing.
Config LoadOrCreateConfig(const std::filesystem::path& moduleDir);

/// Persists HudMode into ViceMon.ini.
void SaveHudMode(const std::filesystem::path& moduleDir, HudMode mode);

/// Persists HudCorner into ViceMon.ini.
void SaveHudCorner(const std::filesystem::path& moduleDir, HudCorner corner);

/// Persists BenchmarkDurationSec into ViceMon.ini.
void SaveBenchmarkDuration(const std::filesystem::path& moduleDir, uint32_t durationSec);

/// Persists AutoCloseOnInject into ViceMon.ini.
void SaveAutoCloseOnInject(const std::filesystem::path& moduleDir, bool enabled);

/// Persists BuildTag into ViceMon.ini.
void SaveBuildTag(const std::filesystem::path& moduleDir, const std::string& buildTag);

/// Persists up to 4 RecentTargets into ViceMon.ini.
void SaveRecentTargets(const std::filesystem::path& moduleDir, const std::vector<std::wstring>& targets);

/// Adds or promotes an executable path to the front of recentTargets (max 4) and saves to ViceMon.ini.
void AddRecentTarget(
    const std::filesystem::path& moduleDir,
    std::vector<std::wstring>& targets,
    const std::wstring& exePath);

/// Formats a configured hotkey combination (e.g., "Ctrl+F1") for HUD display.
std::string FormatHotkey(const Config& cfg, uint32_t vk);

/// Formats a configured hotkey combination in uppercase (e.g., "CTRL+F1").
std::string FormatHotkeyUpper(const Config& cfg, uint32_t vk);

} // namespace fb
