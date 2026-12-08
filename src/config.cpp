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

std::wstring Utf8ToWideConfig(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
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

std::vector<std::wstring> ReadRecentTargets(const wchar_t* iniPath) {
    std::vector<wchar_t> buf(4096, L'\0');
    GetPrivateProfileStringW(kIniSection, L"RecentTargets", L"", buf.data(), static_cast<DWORD>(buf.size()), iniPath);

    std::vector<std::wstring> out;
    const std::wstring raw(buf.data());
    size_t start = 0;
    while (start <= raw.size() && out.size() < 4) {
        const size_t sep = raw.find(L'|', start);
        const size_t end = (sep == std::wstring::npos) ? raw.size() : sep;
        std::wstring item = raw.substr(start, end - start);
        while (!item.empty() && std::iswspace(item.front())) {
            item.erase(item.begin());
        }
        while (!item.empty() && std::iswspace(item.back())) {
            item.pop_back();
        }
        if (!item.empty()) {
            out.push_back(std::move(item));
        }
        if (sep == std::wstring::npos) {
            break;
        }
        start = sep + 1;
    }
    return out;
}

void WriteDefaultIni(const std::filesystem::path& iniPath) {
    std::ofstream out(iniPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }

    const char* kDefaultIni =
        "; ViceMon.ini - Configuration for ViceMon.asi & ViceMonLauncher.exe\n"
        "; Modifiers: 1 = required, 0 = not required\n"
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
        "RequireShift=0\n"
        "RequireAlt=0\n"
        "ToggleHudVk=0x70\n"
        "BenchmarkVk=0x71\n"
        "ResetVk=0x72\n"
        "CornerVk=0x73\n"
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
        "AutoCloseOnInject=0\n"
        "RecentTargets=\n"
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
    cfg.toggleHudVk = ReadIniUInt(path, L"ToggleHudVk", L"0x70");
    cfg.benchmarkVk = ReadIniUInt(path, L"BenchmarkVk", L"0x71");
    cfg.resetVk = ReadIniUInt(path, L"ResetVk", L"0x72");
    cfg.cornerVk = ReadIniUInt(path, L"CornerVk", L"0x73");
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

    cfg.autoCloseOnInject = ReadIniBool(path, L"AutoCloseOnInject", cfg.autoCloseOnInject);
    cfg.recentTargets = ReadRecentTargets(path);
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

void SaveBenchmarkDuration(const std::filesystem::path& moduleDir, uint32_t durationSec) {
    const std::filesystem::path iniPath = EnsureIniExists(moduleDir);
    const uint32_t clamped = std::clamp(durationSec, kMinBenchmarkDurationSec, kMaxBenchmarkDurationSec);
    wchar_t valBuf[16]{};
    std::swprintf(valBuf, std::size(valBuf), L"%u", clamped);
    const std::wstring iniPathStr = iniPath.wstring();
    WritePrivateProfileStringW(kIniSection, L"BenchmarkDurationSec", valBuf, iniPathStr.c_str());
}

void SaveAutoCloseOnInject(const std::filesystem::path& moduleDir, bool enabled) {
    const std::filesystem::path iniPath = EnsureIniExists(moduleDir);
    const std::wstring iniPathStr = iniPath.wstring();
    WritePrivateProfileStringW(kIniSection, L"AutoCloseOnInject", enabled ? L"1" : L"0", iniPathStr.c_str());
}

void SaveBuildTag(const std::filesystem::path& moduleDir, const std::string& buildTag) {
    const std::filesystem::path iniPath = EnsureIniExists(moduleDir);
    std::string clean = buildTag;
    while (!clean.empty() && std::isspace(static_cast<unsigned char>(clean.front()))) {
        clean.erase(clean.begin());
    }
    while (!clean.empty() && std::isspace(static_cast<unsigned char>(clean.back()))) {
        clean.pop_back();
    }
    const std::wstring valW = Utf8ToWideConfig(clean);
    const std::wstring iniPathStr = iniPath.wstring();
    WritePrivateProfileStringW(kIniSection, L"BuildTag", valW.c_str(), iniPathStr.c_str());
}

void SaveRecentTargets(const std::filesystem::path& moduleDir, const std::vector<std::wstring>& targets) {
    const std::filesystem::path iniPath = EnsureIniExists(moduleDir);
    std::wstring joined;
    const size_t count = std::min<size_t>(targets.size(), 4);
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            joined.push_back(L'|');
        }
        joined += targets[i];
    }
    const std::wstring iniPathStr = iniPath.wstring();
    WritePrivateProfileStringW(kIniSection, L"RecentTargets", joined.c_str(), iniPathStr.c_str());
}

void AddRecentTarget(
    const std::filesystem::path& moduleDir,
    std::vector<std::wstring>& targets,
    const std::wstring& exePath) {
    if (exePath.empty()) {
        return;
    }

    const std::wstring normNew = ToLowerW(std::filesystem::path(exePath).lexically_normal().wstring());
    std::vector<std::wstring> updated;
    updated.reserve(4);
    updated.push_back(exePath);

    for (const auto& existing : targets) {
        if (updated.size() >= 4) {
            break;
        }
        const std::wstring normOld = ToLowerW(std::filesystem::path(existing).lexically_normal().wstring());
        if (normOld != normNew) {
            updated.push_back(existing);
        }
    }

    targets = std::move(updated);
    SaveRecentTargets(moduleDir, targets);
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
