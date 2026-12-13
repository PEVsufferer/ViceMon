// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <vector>

namespace fb {

namespace {

constexpr wchar_t kIniFileName[] = L"ViceMon.ini";
constexpr wchar_t kIniSection[] = L"ViceMon";

std::wstring ToLowerW(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return s;
}

std::string WideToUtf8Config(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8,
        0,
        w.c_str(),
        static_cast<int>(w.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        w.c_str(),
        static_cast<int>(w.size()),
        out.data(),
        needed,
        nullptr,
        nullptr);
    return out;
}


std::string ReadIniUtf8(const wchar_t* iniPath, const wchar_t* key) {
    wchar_t buf[128]{};
    GetPrivateProfileStringW(kIniSection, key, L"", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    std::string out = WideToUtf8Config(buf);
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.front()))) {
        out.erase(out.begin());
    }
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) {
        out.pop_back();
    }
    return out;
}

uint32_t ReadIniUInt(const wchar_t* iniPath, const wchar_t* key, const wchar_t* defaultValue) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(kIniSection, key, defaultValue, buf, static_cast<DWORD>(std::size(buf)), iniPath);
    wchar_t* endPtr = nullptr;
    const unsigned long parsed = std::wcstoul(buf, &endPtr, 0);
    if (endPtr == buf) {
        return static_cast<uint32_t>(std::wcstoul(defaultValue, nullptr, 0));
    }
    return static_cast<uint32_t>(parsed);
}

#if VICEMON_ENABLE_WAYPOINTS
int32_t ReadIniInt(const wchar_t* iniPath, const wchar_t* key, const wchar_t* defaultValue) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(kIniSection, key, defaultValue, buf, static_cast<DWORD>(std::size(buf)), iniPath);
    wchar_t* endPtr = nullptr;
    const long parsed = std::wcstol(buf, &endPtr, 0);
    if (endPtr == buf) {
        return static_cast<int32_t>(std::wcstol(defaultValue, nullptr, 0));
    }
    return static_cast<int32_t>(parsed);
}
#endif

float ReadIniFloat(const wchar_t* iniPath, const wchar_t* key, const wchar_t* defaultValue) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(kIniSection, key, defaultValue, buf, static_cast<DWORD>(std::size(buf)), iniPath);
    wchar_t* endPtr = nullptr;
    const float parsed = std::wcstof(buf, &endPtr);
    if (endPtr == buf) {
        return std::wcstof(defaultValue, nullptr);
    }
    return parsed;
}

bool ReadIniBool(const wchar_t* iniPath, const wchar_t* key, bool defaultValue) {
    return ReadIniUInt(iniPath, key, defaultValue ? L"1" : L"0") != 0;
}

HudMode ReadIniHudMode(const wchar_t* iniPath) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(kIniSection, L"HudMode", L"0", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    std::wstring val(buf);
    while (!val.empty() && std::iswspace(val.front())) {
        val.erase(val.begin());
    }
    while (!val.empty() && std::iswspace(val.back())) {
        val.pop_back();
    }
    val = ToLowerW(std::move(val));

    if (val == L"1" || val == L"minimal" || val == L"stealth" || val == L"stealth minimal") {
        return HudMode::Minimal;
    }
    if (val == L"2" || val == L"hidden" || val == L"off") {
        return HudMode::Hidden;
    }
    if (val == L"0" || val == L"full" || val == L"full outrun" || val == L"full outrun deck" || val.empty()) {
        return HudMode::Full;
    }
    return HudMode::Full;
}

HudCorner ReadIniHudCorner(const wchar_t* iniPath) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(kIniSection, L"HudCorner", L"0", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    std::wstring val(buf);
    while (!val.empty() && std::iswspace(val.front())) {
        val.erase(val.begin());
    }
    while (!val.empty() && std::iswspace(val.back())) {
        val.pop_back();
    }
    val = ToLowerW(std::move(val));

    if (val == L"1" || val == L"top-right" || val == L"topright" || val == L"top right") {
        return HudCorner::TopRight;
    }
    if (val == L"2" || val == L"bottom-left" || val == L"bottomleft" || val == L"bottom left") {
        return HudCorner::BottomLeft;
    }
    if (val == L"3" || val == L"bottom-right" || val == L"bottomright" || val == L"bottom right") {
        return HudCorner::BottomRight;
    }
    return HudCorner::TopLeft;
}

void WriteDefaultIni(const std::filesystem::path& iniPath) {
    std::ofstream out(iniPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }

    const char* kDefaultIni =
        "; ViceMon.ini - Configuration for ViceMon.asi\n"
        "; Modifiers: 1 = required, 0 = not required. Hotkeys fire only on exactly this modifier set.\n"
        "; Virtual-key codes support hex (0x70 = F1) or decimal values.\n"
        "; HudMode: 0 = Full Outrun Deck, 1 = Stealth Minimal, 2 = Hidden\n"
        "; HudCorner: 0 = Top-Left, 1 = Top-Right, 2 = Bottom-Left, 3 = Bottom-Right\n"
        "; HudOpacity: 0.15 - 1.00 (default: 0.85)\n"
#if VICEMON_ENABLE_WAYPOINTS
        "; Scene Locks (only active when patterns.ini resolves valid pointers):\n"
        ";   LockClock=1, LockHour=12, LockMinute=0\n"
        ";   LockWeather=1, LockWeatherId=0\n"
        ";   EnableFlythrough=1 (Catmull-Rom spline across waypoints.ini during benchmark)\n"
#endif
        "\n"
        "[ViceMon]\n"
        "RequireCtrl=1\n"
        "RequireShift=1\n"
        "RequireAlt=0\n"
        "ToggleHudVk=0x4D\n"
        "BenchmarkVk=0x42\n"
        "ResetVk=0x52\n"
        "CornerVk=0x43\n"
#if VICEMON_ENABLE_WAYPOINTS
        "SaveWaypointVk=0x74\n"
        "ClearWaypointsVk=0x75\n"
#endif
        "BenchmarkDurationSec=60\n"
        "HudMode=0\n"
        "HudCorner=0\n"
        "HudOpacity=0.85\n"
#if VICEMON_ENABLE_WAYPOINTS
        "LockClock=0\n"
        "LockHour=12\n"
        "LockMinute=0\n"
        "LockWeather=0\n"
        "LockWeatherId=0\n"
        "EnableFlythrough=1\n"
#endif
        "BuildTag=\n";

    out << kDefaultIni;
}

std::filesystem::path EnsureIniExists(const std::filesystem::path& moduleDir) {
    const std::filesystem::path iniPath = moduleDir / kIniFileName;
    std::error_code ec;
    if (!std::filesystem::exists(iniPath, ec)) {
        WriteDefaultIni(iniPath);
    }
    return iniPath;
}

std::string VkToName(uint32_t vk) {
    if (vk >= VK_F1 && vk <= VK_F24) {
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "F%u", vk - VK_F1 + 1);
        return buf;
    }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        return std::string(1, static_cast<char>(vk));
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "Num%u", vk - VK_NUMPAD0);
        return buf;
    }

    switch (vk) {
        case VK_INSERT: return "Ins";
        case VK_DELETE: return "Del";
        case VK_HOME: return "Home";
        case VK_END: return "End";
        case VK_PRIOR: return "PgUp";
        case VK_NEXT: return "PgDn";
        case VK_PAUSE: return "Pause";
        case VK_SCROLL: return "ScrLk";
        case VK_SPACE: return "Space";
        case VK_TAB: return "Tab";
        case VK_BACK: return "Backspace";
        case VK_RETURN: return "Enter";
        case VK_ESCAPE: return "Esc";
        case VK_OEM_3: return "`";
        default: break;
    }

    char hexBuf[16]{};
    std::snprintf(hexBuf, sizeof(hexBuf), "0x%02X", vk);
    return hexBuf;
}

} // namespace

std::filesystem::path GetModuleDirectory(HMODULE hModule) {
    if (!hModule) {
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&GetModuleDirectory),
            &hModule);
    }

    std::vector<wchar_t> pathBuf(MAX_PATH);
    for (;;) {
        const DWORD len = GetModuleFileNameW(hModule, pathBuf.data(), static_cast<DWORD>(pathBuf.size()));
        if (len == 0) {
            return std::filesystem::current_path();
        }
        if (len < pathBuf.size() - 1) {
            std::filesystem::path fullPath(pathBuf.data(), pathBuf.data() + len);
            return fullPath.parent_path().lexically_normal();
        }
        if (pathBuf.size() >= 32768) {
            return std::filesystem::current_path();
        }
        pathBuf.resize(pathBuf.size() * 2);
    }
}

Config LoadOrCreateConfig(const std::filesystem::path& moduleDir) {
    Config cfg{};
    const std::filesystem::path iniPath = moduleDir / kIniFileName;

    std::error_code ec;
    if (!std::filesystem::exists(iniPath, ec)) {
        WriteDefaultIni(iniPath);
        return cfg;
    }

    const std::wstring iniPathStr = iniPath.wstring();
    const wchar_t* path = iniPathStr.c_str();

    cfg.requireCtrl = ReadIniBool(path, L"RequireCtrl", cfg.requireCtrl);
    cfg.requireShift = ReadIniBool(path, L"RequireShift", cfg.requireShift);
    cfg.requireAlt = ReadIniBool(path, L"RequireAlt", cfg.requireAlt);
    cfg.toggleHudVk = ReadIniUInt(path, L"ToggleHudVk", L"0x4D");
    cfg.benchmarkVk = ReadIniUInt(path, L"BenchmarkVk", L"0x42");
    cfg.resetVk = ReadIniUInt(path, L"ResetVk", L"0x52");
    cfg.cornerVk = ReadIniUInt(path, L"CornerVk", L"0x43");
#if VICEMON_ENABLE_WAYPOINTS
    cfg.saveWaypointVk = ReadIniUInt(path, L"SaveWaypointVk", L"0x74");
    cfg.clearWaypointsVk = ReadIniUInt(path, L"ClearWaypointsVk", L"0x75");
#endif

    const uint32_t rawDuration = ReadIniUInt(path, L"BenchmarkDurationSec", L"60");
    cfg.benchmarkDurationSec = std::clamp(rawDuration, kMinBenchmarkDurationSec, kMaxBenchmarkDurationSec);

    cfg.hudMode = ReadIniHudMode(path);
    cfg.hudCorner = ReadIniHudCorner(path);

    const float rawOpacity = ReadIniFloat(path, L"HudOpacity", L"0.85");
    cfg.hudOpacity = std::clamp(rawOpacity, 0.15f, 1.0f);

#if VICEMON_ENABLE_WAYPOINTS
    cfg.lockClock = ReadIniBool(path, L"LockClock", cfg.lockClock);
    cfg.lockHour = std::clamp(ReadIniInt(path, L"LockHour", L"12"), 0, 23);
    cfg.lockMinute = std::clamp(ReadIniInt(path, L"LockMinute", L"0"), 0, 59);
    cfg.lockWeather = ReadIniBool(path, L"LockWeather", cfg.lockWeather);
    cfg.lockWeatherId = ReadIniInt(path, L"LockWeatherId", L"0");
    cfg.enableFlythrough = ReadIniBool(path, L"EnableFlythrough", cfg.enableFlythrough);
#endif

    cfg.buildTag = ReadIniUtf8(path, L"BuildTag");

    return cfg;
}

void SaveHudMode(const std::filesystem::path& moduleDir, HudMode mode) {
    const std::filesystem::path iniPath = EnsureIniExists(moduleDir);
    wchar_t valBuf[8]{};
    std::swprintf(valBuf, std::size(valBuf), L"%u", static_cast<unsigned>(static_cast<uint8_t>(mode)));
    const std::wstring iniPathStr = iniPath.wstring();
    WritePrivateProfileStringW(kIniSection, L"HudMode", valBuf, iniPathStr.c_str());
}

void SaveHudCorner(const std::filesystem::path& moduleDir, HudCorner corner) {
    const std::filesystem::path iniPath = EnsureIniExists(moduleDir);
    wchar_t valBuf[8]{};
    std::swprintf(valBuf, std::size(valBuf), L"%u", static_cast<unsigned>(static_cast<uint8_t>(corner)));
    const std::wstring iniPathStr = iniPath.wstring();
    WritePrivateProfileStringW(kIniSection, L"HudCorner", valBuf, iniPathStr.c_str());
}

std::string FormatHotkey(const Config& cfg, uint32_t vk) {
    std::string result;
    if (cfg.requireCtrl) {
        result += "Ctrl+";
    }
    if (cfg.requireShift) {
        result += "Shift+";
    }
    if (cfg.requireAlt) {
        result += "Alt+";
    }
    result += VkToName(vk);
    return result;
}

std::string FormatHotkeyUpper(const Config& cfg, uint32_t vk) {
    std::string text = FormatHotkey(cfg, vk);
    for (char& ch : text) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return text;
}

} // namespace fb
