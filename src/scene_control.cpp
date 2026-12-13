// SPDX-License-Identifier: GPL-3.0-or-later
#include "scene_control.h"

#if VICEMON_ENABLE_WAYPOINTS

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace fb {

namespace {

constexpr wchar_t kPatternsFileName[] = L"patterns.ini";
constexpr wchar_t kPatternsSection[] = L"Patterns";
constexpr wchar_t kWaypointsFileName[] = L"waypoints.ini";
constexpr wchar_t kWaypointsSection[] = L"Waypoints";

bool SafeReadBytes(uintptr_t addr, void* dst, size_t size) {
    if (addr < 0x10000 || !dst || size == 0) {
        return false;
    }
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeWriteBytes(uintptr_t addr, const void* src, size_t size) {
    if (addr < 0x10000 || !src || size == 0) {
        return false;
    }
    __try {
        std::memcpy(reinterpret_cast<void*>(addr), src, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
bool SafeReadValue(uintptr_t addr, T& outVal) {
    return SafeReadBytes(addr, &outVal, sizeof(T));
}

template <typename T>
bool SafeWriteValue(uintptr_t addr, const T& val) {
    return SafeWriteBytes(addr, &val, sizeof(T));
}

struct PatternByte {
    uint8_t value = 0;
    bool wildcard = false;
};

bool ParseIdaPattern(const std::string& pattern, std::vector<PatternByte>& outBytes) {
    outBytes.clear();
    size_t i = 0;
    while (i < pattern.size()) {
        while (i < pattern.size() && std::isspace(static_cast<unsigned char>(pattern[i]))) {
            ++i;
        }
        if (i >= pattern.size()) {
            break;
        }
        if (pattern[i] == '?') {
            while (i < pattern.size() && pattern[i] == '?') {
                ++i;
            }
            outBytes.push_back(PatternByte{ 0, true });
            continue;
        }
        if (i + 1 >= pattern.size()) {
            outBytes.clear();
            return false;
        }
        const char c1 = pattern[i];
        const char c2 = pattern[i + 1];
        if (!std::isxdigit(static_cast<unsigned char>(c1)) ||
            !std::isxdigit(static_cast<unsigned char>(c2))) {
            outBytes.clear();
            return false;
        }
        char hex[3] = { c1, c2, '\0' };
        const uint8_t byteVal = static_cast<uint8_t>(std::strtoul(hex, nullptr, 16));
        outBytes.push_back(PatternByte{ byteVal, false });
        i += 2;
    }
    return !outBytes.empty();
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string ReadIniString(const wchar_t* iniPath, const wchar_t* section, const wchar_t* key) {
    wchar_t buf[512]{};
    GetPrivateProfileStringW(section, key, L"", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    std::string val = WideToUtf8(buf);
    while (!val.empty() && std::isspace(static_cast<unsigned char>(val.front()))) {
        val.erase(val.begin());
    }
    while (!val.empty() && std::isspace(static_cast<unsigned char>(val.back()))) {
        val.pop_back();
    }
    return val;
}

int64_t ReadIniInt64(const wchar_t* iniPath, const wchar_t* section, const wchar_t* key, int64_t defaultVal) {
    wchar_t buf[64]{};
    GetPrivateProfileStringW(section, key, L"", buf, static_cast<DWORD>(std::size(buf)), iniPath);
    if (buf[0] == L'\0') {
        return defaultVal;
    }
    wchar_t* endPtr = nullptr;
    const long long parsed = std::wcstoll(buf, &endPtr, 0);
    if (endPtr == buf) {
        return defaultVal;
    }
    return static_cast<int64_t>(parsed);
}

void WriteDefaultPatternsIni(const std::filesystem::path& iniPath) {
    std::ofstream out(iniPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }

    const char* kTemplate =
        "; patterns.ini - External AOB Signatures for ViceMon Scene & Camera Controller\n"
        "; Leave patterns empty to keep scene control cleanly disabled (SCENE: OFF).\n"
        "; Pattern syntax: IDA-style hex bytes with ? or ?? wildcards (e.g. 48 8B 05 ? ? ? ? 89 48 10)\n"
        "; RipOffset: byte offset of the 4-byte RIP-relative displacement inside the match (-1 = direct match address, default: 3)\n"
        "; Deref: 1 = dereference pointer at resolved address each frame, 0 = resolved address points directly to value\n"
        "; FieldOffset: byte offset added after optional dereference (hex or decimal, e.g. 0x0 or 0x10)\n"
        "\n"
        "[Patterns]\n"
        "ClockPattern=\n"
        "ClockRipOffset=3\n"
        "ClockDeref=0\n"
        "ClockFieldOffset=0x0\n"
        "ClockMinuteOffset=0x4\n"
        "\n"
        "WeatherPattern=\n"
        "WeatherRipOffset=3\n"
        "WeatherDeref=0\n"
        "WeatherFieldOffset=0x0\n"
        "\n"
        "CameraPosPattern=\n"
        "CameraPosRipOffset=3\n"
        "CameraPosDeref=1\n"
        "CameraPosFieldOffset=0x0\n"
        "\n"
        "CameraRotPattern=\n"
        "CameraRotRipOffset=3\n"
        "CameraRotDeref=1\n"
        "CameraRotFieldOffset=0x0\n";

    out << kTemplate;
}

float CatmullRom(float p0, float p1, float p2, float p3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * (
        (2.0f * p1) +
        (-p0 + p2) * t +
        (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
        (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

CameraWaypoint EvaluateWaypointSpline(const std::vector<CameraWaypoint>& wps, double normalizedT) {
    const size_t n = wps.size();
    if (n == 0) {
        return {};
    }
    if (n == 1) {
        return wps.front();
    }

    const double clamped = std::clamp(normalizedT, 0.0, 1.0);
    const double scaled = clamped * static_cast<double>(n - 1);
    const size_t seg = std::min(n - 2, static_cast<size_t>(std::floor(scaled)));
    const float localT = static_cast<float>(scaled - static_cast<double>(seg));

    const size_t i0 = (seg == 0) ? 0 : (seg - 1);
    const size_t i1 = seg;
    const size_t i2 = seg + 1;
    const size_t i3 = std::min(n - 1, seg + 2);

    CameraWaypoint out{};
    for (int k = 0; k < 3; ++k) {
        out.pos[k] = CatmullRom(wps[i0].pos[k], wps[i1].pos[k], wps[i2].pos[k], wps[i3].pos[k], localT);
        out.rot[k] = CatmullRom(wps[i0].rot[k], wps[i1].rot[k], wps[i2].rot[k], wps[i3].rot[k], localT);
    }
    return out;
}

} // namespace

uintptr_t ScanModulePattern(HMODULE module, const std::string& pattern, int ripOffset) {
    if (!module) {
        module = GetModuleHandleW(nullptr);
    }
    if (!module || pattern.empty()) {
        return 0;
    }

    std::vector<PatternByte> bytes;
    if (!ParseIdaPattern(pattern, bytes)) {
        return 0;
    }

    const auto base = reinterpret_cast<uintptr_t>(module);
    IMAGE_DOS_HEADER dos{};
    if (!SafeReadValue(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) {
        return 0;
    }

    IMAGE_NT_HEADERS64 nt{};
    if (!SafeReadValue(base + static_cast<uintptr_t>(dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE) {
        return 0;
    }

    const uintptr_t firstSectionAddr =
        base + static_cast<uintptr_t>(dos.e_lfanew) +
        FIELD_OFFSET(IMAGE_NT_HEADERS64, OptionalHeader) +
        nt.FileHeader.SizeOfOptionalHeader;

    const IMAGE_SECTION_HEADER* sections = reinterpret_cast<const IMAGE_SECTION_HEADER*>(firstSectionAddr);
    const IMAGE_SECTION_HEADER* targetSec = nullptr;
    const IMAGE_SECTION_HEADER* execFallback = nullptr;

    for (WORD s = 0; s < nt.FileHeader.NumberOfSections; ++s) {
        char secName[9]{};
        std::memcpy(secName, sections[s].Name, 8);
        if (std::strcmp(secName, ".text") == 0) {
            targetSec = &sections[s];
            break;
        }
        if (!execFallback &&
            ((sections[s].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0 ||
             (sections[s].Characteristics & IMAGE_SCN_CNT_CODE) != 0)) {
            execFallback = &sections[s];
        }
    }

    if (!targetSec) {
        targetSec = execFallback;
    }
    if (!targetSec || targetSec->Misc.VirtualSize < bytes.size()) {
        return 0;
    }

    const uintptr_t scanStart = base + targetSec->VirtualAddress;
    const size_t scanSize = targetSec->Misc.VirtualSize;
    const uint8_t* region = reinterpret_cast<const uint8_t*>(scanStart);
    const size_t patLen = bytes.size();

    for (size_t offset = 0; offset + patLen <= scanSize; ++offset) {
        bool matched = true;
        for (size_t j = 0; j < patLen; ++j) {
            if (!bytes[j].wildcard && region[offset + j] != bytes[j].value) {
                matched = false;
                break;
            }
        }
        if (matched) {
            const uintptr_t matchAddr = scanStart + offset;
            if (ripOffset < 0) {
                return matchAddr;
            }
            if (offset + static_cast<size_t>(ripOffset) + 4 > scanSize) {
                return 0;
            }
            int32_t disp = 0;
            if (!SafeReadValue(matchAddr + static_cast<uintptr_t>(ripOffset), disp)) {
                return 0;
            }
            return matchAddr + static_cast<uintptr_t>(ripOffset) + 4 + static_cast<intptr_t>(disp);
        }
    }

    return 0;
}

uintptr_t SceneController::PatternSlot::ResolveTargetAddress() const {
    if (baseAddress == 0) {
        return 0;
    }
    uintptr_t ptr = baseAddress;
    if (deref) {
        uintptr_t derefed = 0;
        if (!SafeReadValue(baseAddress, derefed) || derefed < 0x10000) {
            return 0;
        }
        ptr = derefed;
    }
    const intptr_t finalAddr = static_cast<intptr_t>(ptr) + static_cast<intptr_t>(fieldOffset);
    return (finalAddr >= 0x10000) ? static_cast<uintptr_t>(finalAddr) : 0;
}

void SceneController::Initialize(const std::filesystem::path& moduleDir) {
    m_moduleDir = moduleDir;

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    m_qpcFreq = std::max<int64_t>(1, freq.QuadPart);

    LoadPatterns();
    LoadWaypoints();
}

void SceneController::LoadPatterns() {
    m_clockSlot = {};
    m_weatherSlot = {};
    m_camPosSlot = {};
    m_camRotSlot = {};
    m_clockMinuteOffset = 4;

    const std::filesystem::path patternsPath = m_moduleDir / kPatternsFileName;
    std::error_code ec;
    if (!std::filesystem::exists(patternsPath, ec)) {
        WriteDefaultPatternsIni(patternsPath);
        return;
    }

    const std::wstring pathStr = patternsPath.wstring();
    const wchar_t* path = pathStr.c_str();
    const HMODULE mainExe = GetModuleHandleW(nullptr);

    auto loadSlot = [&](const wchar_t* patKey, const wchar_t* ripKey, const wchar_t* derefKey, const wchar_t* offKey, bool defaultDeref) {
        PatternSlot slot{};
        const std::string pat = ReadIniString(path, kPatternsSection, patKey);
        if (!pat.empty()) {
            const int ripOff = static_cast<int>(ReadIniInt64(path, kPatternsSection, ripKey, 3));
            slot.baseAddress = ScanModulePattern(mainExe, pat, ripOff);
            slot.deref = ReadIniInt64(path, kPatternsSection, derefKey, defaultDeref ? 1 : 0) != 0;
            slot.fieldOffset = ReadIniInt64(path, kPatternsSection, offKey, 0);
        }
        return slot;
    };

    m_clockSlot = loadSlot(L"ClockPattern", L"ClockRipOffset", L"ClockDeref", L"ClockFieldOffset", false);
    m_clockMinuteOffset = ReadIniInt64(path, kPatternsSection, L"ClockMinuteOffset", 4);
    m_weatherSlot = loadSlot(L"WeatherPattern", L"WeatherRipOffset", L"WeatherDeref", L"WeatherFieldOffset", false);
    m_camPosSlot = loadSlot(L"CameraPosPattern", L"CameraPosRipOffset", L"CameraPosDeref", L"CameraPosFieldOffset", true);
    m_camRotSlot = loadSlot(L"CameraRotPattern", L"CameraRotRipOffset", L"CameraRotDeref", L"CameraRotFieldOffset", true);
}

void SceneController::LoadWaypoints() {
    m_waypoints.clear();
    const std::filesystem::path wpPath = m_moduleDir / kWaypointsFileName;
    std::error_code ec;
    if (!std::filesystem::exists(wpPath, ec)) {
        return;
    }

    const std::wstring pathStr = wpPath.wstring();
    const wchar_t* path = pathStr.c_str();
    const int64_t count = std::clamp<int64_t>(ReadIniInt64(path, kWaypointsSection, L"Count", 0), 0, 1024);

    for (int64_t i = 0; i < count; ++i) {
        wchar_t key[32]{};
        std::swprintf(key, std::size(key), L"WP%lld", static_cast<long long>(i));
        const std::string raw = ReadIniString(path, kWaypointsSection, key);
        if (raw.empty()) {
            continue;
        }
        CameraWaypoint wp{};
        const char* cur = raw.c_str();
        bool parsedOk = true;
        float vals[6]{};
        for (int k = 0; k < 6; ++k) {
            char* endPtr = nullptr;
            vals[k] = std::strtof(cur, &endPtr);
            if (endPtr == cur) {
                parsedOk = false;
                break;
            }
            cur = endPtr;
            if (k < 5) {
                while (*cur == ' ' || *cur == '\t') {
                    ++cur;
                }
                if (*cur != ',') {
                    parsedOk = false;
                    break;
                }
                ++cur;
            }
        }
        if (parsedOk) {
            wp.pos[0] = vals[0];
            wp.pos[1] = vals[1];
            wp.pos[2] = vals[2];
            wp.rot[0] = vals[3];
            wp.rot[1] = vals[4];
            wp.rot[2] = vals[5];
            m_waypoints.push_back(wp);
        }
    }
}

void SceneController::SaveWaypoints() const {
    const std::filesystem::path wpPath = m_moduleDir / kWaypointsFileName;
    std::ofstream out(wpPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }

    out << "[Waypoints]\n";
    out << "Count=" << m_waypoints.size() << "\n";
    for (size_t i = 0; i < m_waypoints.size(); ++i) {
        const CameraWaypoint& wp = m_waypoints[i];
        char line[160]{};
        std::snprintf(
            line,
            sizeof(line),
            "WP%zu=%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n",
            i,
            static_cast<double>(wp.pos[0]),
            static_cast<double>(wp.pos[1]),
            static_cast<double>(wp.pos[2]),
            static_cast<double>(wp.rot[0]),
            static_cast<double>(wp.rot[1]),
            static_cast<double>(wp.rot[2]));
        out << line;
    }
}

void SceneController::SetToast(std::string text) {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    m_toastStartQpc = now.QuadPart;
    m_toastText = std::move(text);
}

void SceneController::SaveCurrentWaypoint() {
    if (!m_camPosSlot.IsResolved() || !m_camRotSlot.IsResolved()) {
        SetToast("SCENE: NO CAMERA PATTERN");
        return;
    }

    const uintptr_t posAddr = m_camPosSlot.ResolveTargetAddress();
    const uintptr_t rotAddr = m_camRotSlot.ResolveTargetAddress();
    if (posAddr == 0 || rotAddr == 0) {
        SetToast("CAMERA POINTER NULL");
        return;
    }

    CameraWaypoint wp{};
    if (!SafeReadBytes(posAddr, wp.pos, sizeof(wp.pos)) ||
        !SafeReadBytes(rotAddr, wp.rot, sizeof(wp.rot))) {
        SetToast("CAMERA READ FAILED");
        return;
    }

    m_waypoints.push_back(wp);
    SaveWaypoints();

    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "WAYPOINT #%zu SAVED", m_waypoints.size());
    SetToast(buf);
}

void SceneController::ClearWaypoints() {
    m_waypoints.clear();
    SaveWaypoints();
    SetToast("WAYPOINTS CLEARED");
}

void SceneController::OnFrame(const Config& cfg, const TelemetrySnapshot& telemetrySnap) {
    if (cfg.lockClock && m_clockSlot.IsResolved()) {
        const uintptr_t clockAddr = m_clockSlot.ResolveTargetAddress();
        if (clockAddr != 0) {
            SafeWriteValue(clockAddr, cfg.lockHour);
            const intptr_t minAddr = static_cast<intptr_t>(clockAddr) + static_cast<intptr_t>(m_clockMinuteOffset);
            if (minAddr >= 0x10000) {
                SafeWriteValue(static_cast<uintptr_t>(minAddr), cfg.lockMinute);
            }
        }
    }

    if (cfg.lockWeather && m_weatherSlot.IsResolved()) {
        const uintptr_t weatherAddr = m_weatherSlot.ResolveTargetAddress();
        if (weatherAddr != 0) {
            SafeWriteValue(weatherAddr, cfg.lockWeatherId);
        }
    }

    m_flythroughActive = false;
    if (telemetrySnap.benchState == BenchmarkState::Recording &&
        cfg.enableFlythrough &&
        m_camPosSlot.IsResolved() &&
        m_camRotSlot.IsResolved() &&
        m_waypoints.size() >= 2) {

        const uintptr_t posAddr = m_camPosSlot.ResolveTargetAddress();
        const uintptr_t rotAddr = m_camRotSlot.ResolveTargetAddress();
        if (posAddr != 0 && rotAddr != 0) {
            const double duration = std::max(1.0, static_cast<double>(telemetrySnap.benchDurationSec));
            const double t = std::clamp(telemetrySnap.benchElapsedSec / duration, 0.0, 1.0);
            const CameraWaypoint interp = EvaluateWaypointSpline(m_waypoints, t);
            if (SafeWriteBytes(posAddr, interp.pos, sizeof(interp.pos)) &&
                SafeWriteBytes(rotAddr, interp.rot, sizeof(interp.rot))) {
                m_flythroughActive = true;
            }
        }
    }
}

SceneStatusSnapshot SceneController::GetStatus() const {
    SceneStatusSnapshot snap{};
    snap.active =
        m_clockSlot.IsResolved() ||
        m_weatherSlot.IsResolved() ||
        m_camPosSlot.IsResolved() ||
        m_camRotSlot.IsResolved();
    snap.hasCamera = m_camPosSlot.IsResolved() && m_camRotSlot.IsResolved();
    snap.flythroughActive = m_flythroughActive;
    snap.waypointCount = m_waypoints.size();

    if (!m_toastText.empty() && m_toastStartQpc != 0) {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const double age = static_cast<double>(now.QuadPart - m_toastStartQpc) / static_cast<double>(m_qpcFreq);
        if (age >= 0.0 && age < kToastDurationSec) {
            snap.toastText = m_toastText;
        }
    }

    return snap;
}

} // namespace fb

#endif // VICEMON_ENABLE_WAYPOINTS
