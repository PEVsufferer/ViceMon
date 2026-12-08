#include "launcher_core.h"

#include "config.h"
#include "launcher_gui.h"

#include <Shellapi.h>
#include <TlHelp32.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <iostream>
#include <map>

namespace fb::launcher {

namespace {

struct UniqueHandle {
    HANDLE handle = nullptr;
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE h) : handle(h) {}
    ~UniqueHandle() { Reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    UniqueHandle(UniqueHandle&& other) noexcept : handle(other.handle) { other.handle = nullptr; }
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle = other.handle;
            other.handle = nullptr;
        }
        return *this;
    }

    void Reset(HANDLE h = nullptr) {
        if (handle && handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
        handle = h;
    }

    bool Valid() const { return handle != nullptr && handle != INVALID_HANDLE_VALUE; }
    HANDLE Get() const { return handle; }
};

std::wstring FormatWin32Error(DWORD err) {
    if (err == 0) {
        return L"No error (0)";
    }
    wchar_t* msgBuf = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = FormatMessageW(
        flags,
        nullptr,
        err,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msgBuf),
        0,
        nullptr);

    std::wstring result;
    if (len > 0 && msgBuf) {
        result.assign(msgBuf, len);
        while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n' || result.back() == L' ')) {
            result.pop_back();
        }
        LocalFree(msgBuf);
    } else {
        result = L"Unknown Win32 error";
    }
    result += L" (code " + std::to_wstring(err) + L")";
    return result;
}

bool IsTargetProcessX64(HANDLE hProcess, std::wstring& outArchError) {
    using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    const HMODULE hKernel = GetModuleHandleW(L"kernel32.dll");
    if (hKernel) {
        const auto pIsWow64Process2 =
            reinterpret_cast<IsWow64Process2Fn>(GetProcAddress(hKernel, "IsWow64Process2"));
        if (pIsWow64Process2) {
            USHORT processMachine = IMAGE_FILE_MACHINE_UNKNOWN;
            USHORT nativeMachine = IMAGE_FILE_MACHINE_UNKNOWN;
            if (pIsWow64Process2(hProcess, &processMachine, &nativeMachine)) {
                if (processMachine == IMAGE_FILE_MACHINE_UNKNOWN) {
                    if (nativeMachine == IMAGE_FILE_MACHINE_AMD64) {
                        return true;
                    }
                    outArchError = L"Target native architecture is not x64 (machine 0x" +
                        std::to_wstring(nativeMachine) + L").";
                    return false;
                }
                outArchError = L"Target process is 32-bit/WOW64 (machine 0x" +
                    std::to_wstring(processMachine) + L"), while ViceMon.asi is 64-bit (x64).";
                return false;
            }
        }
    }

    BOOL isWow64 = FALSE;
    if (!IsWow64Process(hProcess, &isWow64)) {
        outArchError = L"IsWow64Process failed: " + FormatWin32Error(GetLastError());
        return false;
    }
    if (isWow64) {
        outArchError = L"Target process is 32-bit (x86 WOW64), while ViceMon.asi is 64-bit (x64).";
        return false;
    }
    return true;
}

UniqueHandle OpenTargetProcessForQuery(DWORD pid) {
    UniqueHandle hProc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid));
    if (!hProc.Valid()) {
        hProc.Reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    }
    return hProc;
}

std::wstring GetProcessFullImagePathFromHandle(HANDLE hProc) {
    if (!hProc || hProc == INVALID_HANDLE_VALUE) {
        return {};
    }
    std::vector<wchar_t> buf(MAX_PATH);
    for (;;) {
        DWORD size = static_cast<DWORD>(buf.size());
        if (QueryFullProcessImageNameW(hProc, 0, buf.data(), &size)) {
            return std::wstring(buf.data(), size);
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

UniqueHandle CreateModuleSnapshotWithRetry(DWORD pid, DWORD& outLastError) {
    outLastError = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 5; ++attempt) {
        SetLastError(ERROR_SUCCESS);
        UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
        if (snap.Valid()) {
            outLastError = ERROR_SUCCESS;
            return snap;
        }
        outLastError = GetLastError();
        if (outLastError != ERROR_BAD_LENGTH) {
            break;
        }
        SwitchToThread();
    }
    return UniqueHandle{};
}

struct ProcessModuleFlags {
    bool snapshotSucceeded = false;
    DWORD snapshotError = ERROR_SUCCESS;
    bool hasD3D12 = false;
    bool hasDxgi = false;
    bool hasAsi = false;
};

bool ModuleMatchesLower(const MODULEENTRY32W& me, const std::wstring& targetLower) {
    if (targetLower.empty()) {
        return false;
    }
    if (ToLower(me.szModule) == targetLower) {
        return true;
    }
    const std::wstring exeLower = ToLower(me.szExePath);
    return exeLower.ends_with(L"\\" + targetLower);
}

ProcessModuleFlags InspectProcessModules(DWORD pid, const std::wstring& asiLower) {
    ProcessModuleFlags flags{};
    const UniqueHandle snap = CreateModuleSnapshotWithRetry(pid, flags.snapshotError);
    if (!snap.Valid()) {
        return flags;
    }
    flags.snapshotSucceeded = true;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (!Module32FirstW(snap.Get(), &me)) {
        flags.snapshotError = GetLastError();
        return flags;
    }

    do {
        const std::wstring modLower = ToLower(me.szModule);
        const std::wstring pathLower = ToLower(me.szExePath);

        if (modLower == L"d3d12.dll" || pathLower.ends_with(L"\\d3d12.dll") ||
            modLower == L"d3d12core.dll" || pathLower.ends_with(L"\\d3d12core.dll")) {
            flags.hasD3D12 = true;
        }
        if (modLower == L"dxgi.dll" || pathLower.ends_with(L"\\dxgi.dll")) {
            flags.hasDxgi = true;
        }
        if (!asiLower.empty() &&
            (modLower == asiLower || pathLower.ends_with(L"\\" + asiLower))) {
            flags.hasAsi = true;
        }
    } while (Module32NextW(snap.Get(), &me));

    return flags;
}

bool IsExcludedTargetExecutable(const std::wstring& exeNameLower) {
    static constexpr const wchar_t* kExcludedList[] = {
        L"vicemonlauncher.exe",
        L"explorer.exe",
        L"dwm.exe",
        L"svchost.exe",
        L"searchhost.exe",
        L"textinputhost.exe",
        L"shellexperiencehost.exe",
        L"applicationframehost.exe",
        L"systemsettings.exe",
        L"taskmgr.exe",
        L"msedge.exe",
        L"chrome.exe",
        L"discord.exe",
    };

    for (const wchar_t* excluded : kExcludedList) {
        if (exeNameLower == excluded) {
            return true;
        }
    }
    return false;
}

std::wstring QuoteArgIfNeeded(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring quoted = L"\"";
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            quoted.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
        } else {
            quoted.append(backslashes, L'\\');
            quoted.push_back(arg[i]);
        }
    }
    quoted.push_back(L'"');
    return quoted;
}

void PrintUsage() {
    std::wcout
        << L"ViceMonLauncher.exe - Standalone x64 injector for ViceMon.asi\n\n"
        << L"Usage:\n"
        << L"  ViceMonLauncher.exe                                       Launch Outrun Control Deck GUI\n"
        << L"  ViceMonLauncher.exe --inject-pid <PID> [--tag \"<TAG>\"]    Open GUI and auto-inject PID\n"
        << L"  ViceMonLauncher.exe \"C:\\path\\to\\app.exe\" [args...]      Launch app and inject\n"
        << L"  ViceMonLauncher.exe --pid <PID>                           Attach to running PID (headless)\n"
        << L"  ViceMonLauncher.exe --window \"<Substring>\"                Attach by window title (headless)\n"
        << L"  ViceMonLauncher.exe [--duration <SEC>] ...                Set benchmark duration (min 60s, default 60s)\n";
}

} // namespace

struct WindowMatch {
    DWORD pid = 0;
    std::wstring title;
    bool isPrimaryAppWindow = false;
};

struct WindowSearchCtx {
    std::wstring needleLower;
    std::vector<WindowMatch> matches;
};

BOOL CALLBACK EnumWindowsSearchProc(HWND hwnd, LPARAM lParam) {
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }
    const int textLen = GetWindowTextLengthW(hwnd);
    if (textLen <= 0) {
        return TRUE;
    }

    std::wstring title(static_cast<size_t>(textLen) + 1, L'\0');
    const int copied = GetWindowTextW(hwnd, title.data(), textLen + 1);
    if (copied <= 0) {
        return TRUE;
    }
    title.resize(static_cast<size_t>(copied));

    auto* ctx = reinterpret_cast<WindowSearchCtx*>(lParam);
    if (ctx->needleLower.empty() || ToLower(title).find(ctx->needleLower) != std::wstring::npos) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != 0) {
            const bool isPrimary =
                (GetWindow(hwnd, GW_OWNER) == nullptr) &&
                ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) == 0);
            ctx->matches.push_back(WindowMatch{ pid, std::move(title), isPrimary });
        }
    }
    return TRUE;
}

std::wstring ToLower(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return s;
}

std::string WideToUtf8(const std::wstring& w) {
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

std::filesystem::path GetLauncherDirectory() {
    std::vector<wchar_t> buf(MAX_PATH);
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return std::filesystem::current_path();
        }
        if (len < buf.size() - 1) {
            return std::filesystem::path(buf.data(), buf.data() + len).parent_path();
        }
        if (buf.size() >= 32768) {
            return std::filesystem::current_path();
        }
        buf.resize(buf.size() * 2);
    }
}

bool IsProcessModuleLoaded(DWORD pid, const wchar_t* moduleFileName) {
    if (!moduleFileName || *moduleFileName == L'\0') {
        return false;
    }
    DWORD lastErr = ERROR_SUCCESS;
    const UniqueHandle snap = CreateModuleSnapshotWithRetry(pid, lastErr);
    if (!snap.Valid()) {
        return false;
    }

    const std::wstring targetLower = ToLower(moduleFileName);
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (!Module32FirstW(snap.Get(), &me)) {
        return false;
    }

    do {
        if (ModuleMatchesLower(me, targetLower)) {
            return true;
        }
    } while (Module32NextW(snap.Get(), &me));

    return false;
}

bool IsSystemNoiseProcess(const std::wstring& exeName) {
    static constexpr const wchar_t* kExtraNoiseList[] = {
        L"phoneexperiencehost.exe",
        L"startmenuexperiencehost.exe",
        L"lockapp.exe",
        L"widgets.exe",
        L"msedgewebview2.exe",
        L"gemini.exe",
        L"nvidia overlay.exe",
        L"snippingtool.exe",
    };

    const std::wstring lower = ToLower(exeName);
    if (IsExcludedTargetExecutable(lower)) {
        return true;
    }
    for (const wchar_t* noise : kExtraNoiseList) {
        if (lower == noise) {
            return true;
        }
    }
    return false;
}

bool EnableDebugPrivilege() {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &rawToken)) {
        return false;
    }
    const UniqueHandle hToken(rawToken);

    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid)) {
        return false;
    }

    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    if (!AdjustTokenPrivileges(hToken.Get(), FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
        return false;
    }
    return GetLastError() == ERROR_SUCCESS;
}

bool IsProcessElevated() {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) {
        return false;
    }
    const UniqueHandle hToken(rawToken);

    TOKEN_ELEVATION elevation{};
    DWORD retLen = 0;
    if (!GetTokenInformation(hToken.Get(), TokenElevation, &elevation, sizeof(elevation), &retLen)) {
        return false;
    }
    return elevation.TokenIsElevated != 0;
}

bool IsTargetProcessElevated(DWORD pid) {
    const UniqueHandle hProc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!hProc.Valid()) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(hProc.Get(), TOKEN_QUERY, &rawToken)) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    const UniqueHandle hToken(rawToken);

    TOKEN_ELEVATION elevation{};
    DWORD retLen = 0;
    if (!GetTokenInformation(hToken.Get(), TokenElevation, &elevation, sizeof(elevation), &retLen)) {
        return false;
    }
    return elevation.TokenIsElevated != 0;
}

ElevateResult RelaunchElevated(DWORD autoInjectPid, const std::wstring& buildTag) {
    std::vector<wchar_t> buf(MAX_PATH);
    std::wstring exePath;
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return { false, GetLastError() };
        }
        if (len < buf.size() - 1) {
            exePath.assign(buf.data(), len);
            break;
        }
        if (buf.size() >= 32768) {
            return { false, ERROR_BUFFER_OVERFLOW };
        }
        buf.resize(buf.size() * 2);
    }

    std::wstring params;
    if (autoInjectPid != 0) {
        params = L"--inject-pid " + std::to_wstring(autoInjectPid);
    }
    if (!buildTag.empty()) {
        if (!params.empty()) {
            params.push_back(L' ');
        }
        params += L"--tag " + QuoteArgIfNeeded(buildTag);
    }

    const std::filesystem::path dir = std::filesystem::path(exePath).parent_path();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = nullptr;
    sei.lpVerb = L"runas";
    sei.lpFile = exePath.c_str();
    sei.lpParameters = params.empty() ? nullptr : params.c_str();
    sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        return { false, GetLastError() };
    }
    if (sei.hProcess) {
        CloseHandle(sei.hProcess);
    }
    return { true, ERROR_SUCCESS };
}

std::vector<D3D12ProcessInfo> EnumerateTargets(const wchar_t* asiFileName) {
    WindowSearchCtx winCtx{};
    EnumWindows(EnumWindowsSearchProc, reinterpret_cast<LPARAM>(&winCtx));

    struct WindowTitleEntry {
        std::wstring title;
        bool isPrimary = false;
    };
    std::map<DWORD, WindowTitleEntry> pidToTitle;
    for (const auto& m : winCtx.matches) {
        auto it = pidToTitle.find(m.pid);
        if (it == pidToTitle.end()) {
            pidToTitle.emplace(m.pid, WindowTitleEntry{ m.title, m.isPrimaryAppWindow });
        } else if (!it->second.isPrimary && m.isPrimaryAppWindow) {
            it->second.title = m.title;
            it->second.isPrimary = true;
        }
    }

    std::vector<D3D12ProcessInfo> result;
    const UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap.Valid()) {
        return result;
    }

    const std::wstring asiLower = (asiFileName && *asiFileName != L'\0') ? ToLower(asiFileName) : std::wstring{};
    const DWORD selfPid = GetCurrentProcessId();
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!Process32FirstW(snap.Get(), &pe)) {
        return result;
    }

    do {
        if (pe.th32ProcessID == 0 || pe.th32ProcessID == selfPid) {
            continue;
        }

        const std::wstring exeName = pe.szExeFile;
        const std::wstring exeLower = ToLower(exeName);
        if (exeLower == L"vicemonlauncher.exe") {
            continue;
        }

        const UniqueHandle hProc = OpenTargetProcessForQuery(pe.th32ProcessID);
        const auto winIt = pidToTitle.find(pe.th32ProcessID);
        const bool hasVisibleWindow = (winIt != pidToTitle.end() && !winIt->second.title.empty());

        const ProcessModuleFlags mods = InspectProcessModules(pe.th32ProcessID, asiLower);
        const bool includeViaD3D12 = mods.hasD3D12;
        const bool includeViaDxgiWindow =
            mods.hasDxgi && hasVisibleWindow && !IsExcludedTargetExecutable(exeLower);
        const bool includeViaProtectedWindowFallback =
            !mods.snapshotSucceeded &&
            mods.snapshotError == ERROR_ACCESS_DENIED &&
            hProc.Valid() &&
            hasVisibleWindow &&
            !IsExcludedTargetExecutable(exeLower) &&
            !IsSystemNoiseProcess(exeName);

        if (includeViaD3D12 || includeViaDxgiWindow || includeViaProtectedWindowFallback) {
            D3D12ProcessInfo info{};
            info.pid = pe.th32ProcessID;
            info.exeName = exeName;
            info.fullExePath = GetProcessFullImagePathFromHandle(hProc.Get());
            info.hasD3D12 = mods.hasD3D12;
            info.hasDxgi = mods.hasDxgi;
            info.alreadyLoaded = mods.hasAsi;
            info.requiresElevation =
                (!mods.snapshotSucceeded && mods.snapshotError == ERROR_ACCESS_DENIED) ||
                IsTargetProcessElevated(pe.th32ProcessID);
            if (hasVisibleWindow) {
                info.windowTitle = winIt->second.title;
            }
            result.push_back(std::move(info));
        }
    } while (Process32NextW(snap.Get(), &pe));

    std::sort(result.begin(), result.end(), [](const D3D12ProcessInfo& a, const D3D12ProcessInfo& b) {
        const bool aHasWin = !a.windowTitle.empty();
        const bool bHasWin = !b.windowTitle.empty();
        if (aHasWin != bHasWin) {
            return aHasWin > bHasWin;
        }
        if (a.hasD3D12 != b.hasD3D12) {
            return a.hasD3D12 > b.hasD3D12;
        }
        const std::wstring aLower = ToLower(a.exeName);
        const std::wstring bLower = ToLower(b.exeName);
        if (aLower != bLower) {
            return aLower < bLower;
        }
        return a.pid < b.pid;
    });

    return result;
}

InjectResult InjectDll(DWORD pid, const std::filesystem::path& dllPath) {
    std::error_code ec;
    if (!std::filesystem::exists(dllPath, ec)) {
        return { false, L"ViceMon.asi not found at: " + dllPath.wstring() };
    }

    const std::wstring dllName = dllPath.filename().wstring();
    if (IsProcessModuleLoaded(pid, dllName.c_str())) {
        return { true, dllName + L" is already loaded in PID " + std::to_wstring(pid) + L"." };
    }

    const DWORD access =
        PROCESS_CREATE_THREAD |
        PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION |
        PROCESS_VM_WRITE |
        PROCESS_VM_READ;
    const UniqueHandle hProcess(OpenProcess(access, FALSE, pid));
    if (!hProcess.Valid()) {
        const DWORD err = GetLastError();
        std::wstring msg = L"OpenProcess failed for PID " + std::to_wstring(pid) + L": " + FormatWin32Error(err);
        if (err == ERROR_ACCESS_DENIED) {
            msg += L" (Click ELEVATE or run as Administrator)";
        }
        return { false, msg, err };
    }

    std::wstring archErr;
    if (!IsTargetProcessX64(hProcess.Get(), archErr)) {
        return { false, L"Architecture mismatch for PID " + std::to_wstring(pid) + L": " + archErr };
    }

    const std::wstring absDllPath = std::filesystem::absolute(dllPath).wstring();
    const SIZE_T byteCount = (absDllPath.size() + 1) * sizeof(wchar_t);

    void* remoteMem = VirtualAllocEx(hProcess.Get(), nullptr, byteCount, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteMem) {
        return { false, L"VirtualAllocEx failed: " + FormatWin32Error(GetLastError()) };
    }

    auto freeRemote = [&]() {
        if (remoteMem) {
            VirtualFreeEx(hProcess.Get(), remoteMem, 0, MEM_RELEASE);
            remoteMem = nullptr;
        }
    };

    SIZE_T written = 0;
    if (!WriteProcessMemory(hProcess.Get(), remoteMem, absDllPath.c_str(), byteCount, &written) ||
        written != byteCount) {
        const std::wstring err = FormatWin32Error(GetLastError());
        freeRemote();
        return { false, L"WriteProcessMemory failed: " + err };
    }

    const HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
    const auto pLoadLibraryW = hKernel32
        ? reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hKernel32, "LoadLibraryW"))
        : nullptr;
    if (!pLoadLibraryW) {
        freeRemote();
        return { false, L"Failed to resolve kernel32!LoadLibraryW." };
    }

    const UniqueHandle hThread(
        CreateRemoteThread(hProcess.Get(), nullptr, 0, pLoadLibraryW, remoteMem, 0, nullptr));
    if (!hThread.Valid()) {
        const std::wstring err = FormatWin32Error(GetLastError());
        freeRemote();
        return { false, L"CreateRemoteThread failed: " + err };
    }

    const DWORD waitRes = WaitForSingleObject(hThread.Get(), 10000);
    if (waitRes != WAIT_OBJECT_0) {
        return {
            false,
            L"Remote LoadLibraryW timed out or failed (wait=" + std::to_wstring(waitRes) +
                L", err=" + FormatWin32Error(GetLastError()) + L")."
        };
    }

    DWORD exitCode = 0;
    if (!GetExitCodeThread(hThread.Get(), &exitCode)) {
        const std::wstring err = FormatWin32Error(GetLastError());
        freeRemote();
        return { false, L"GetExitCodeThread failed: " + err };
    }

    freeRemote();

    if (exitCode == 0 && !IsProcessModuleLoaded(pid, dllName.c_str())) {
        return {
            false,
            L"Remote LoadLibraryW returned 0 for " + absDllPath + L" (check x64 architecture and permissions)."
        };
    }

    return { true, L"Injected " + dllName + L" into PID " + std::to_wstring(pid) + L"." };
}

InjectResult LaunchAndInject(
    const std::filesystem::path& exePath,
    const std::vector<std::wstring>& extraArgs,
    const std::filesystem::path& dllPath) {

    std::error_code ec;
    if (!std::filesystem::exists(exePath, ec)) {
        return { false, L"Target executable not found: " + exePath.wstring() };
    }

    const std::filesystem::path absExe = std::filesystem::absolute(exePath);
    std::wstring cmdLine = QuoteArgIfNeeded(absExe.wstring());
    for (const std::wstring& arg : extraArgs) {
        cmdLine.push_back(L' ');
        cmdLine += QuoteArgIfNeeded(arg);
    }

    const std::wstring workDir = absExe.parent_path().wstring();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    if (!CreateProcessW(
            absExe.c_str(),
            cmdLine.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            workDir.empty() ? nullptr : workDir.c_str(),
            &si,
            &pi)) {
        const DWORD err = GetLastError();
        return { false, L"CreateProcessW failed: " + FormatWin32Error(err), err };
    }

    const UniqueHandle hProcess(pi.hProcess);
    const UniqueHandle hThread(pi.hThread);

    // Wait up to 3000ms for GUI message loop / main module initialization without CREATE_SUSPENDED
    const DWORD idleRes = WaitForInputIdle(hProcess.Get(), 3000);
    if (idleRes == WAIT_FAILED) {
        const ULONGLONG startTick = GetTickCount64();
        const std::wstring exeName = absExe.filename().wstring();
        while ((GetTickCount64() - startTick) < 3000) {
            if (WaitForSingleObject(hProcess.Get(), 0) != WAIT_TIMEOUT) {
                break;
            }
            if (IsProcessModuleLoaded(pi.dwProcessId, exeName.c_str())) {
                Sleep(150);
                break;
            }
            Sleep(50);
        }
    }

    if (WaitForSingleObject(hProcess.Get(), 0) != WAIT_TIMEOUT) {
        DWORD exitCode = 0;
        GetExitCodeProcess(hProcess.Get(), &exitCode);
        return { false, L"Target process exited prematurely (exit code " + std::to_wstring(exitCode) + L")." };
    }

    return InjectDll(pi.dwProcessId, dllPath);
}

} // namespace fb::launcher

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    fb::launcher::EnableDebugPrivilege();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return 1;
    }

    const std::filesystem::path launcherDir = fb::launcher::GetLauncherDirectory();
    const std::filesystem::path dllPath = launcherDir / L"ViceMon.asi";

    // GUI mode when double-clicked / launched with no arguments
    if (argc <= 1) {
        LocalFree(argv);
        return fb::launcher::RunLauncherGui(hInstance, launcherDir, dllPath);
    }

    auto parsePositiveDword = [&](const wchar_t* val, DWORD& outVal) -> bool {
        if (!val || *val == L'\0') {
            return false;
        }
        wchar_t* endPtr = nullptr;
        const unsigned long raw = std::wcstoul(val, &endPtr, 10);
        if (endPtr == val || *endPtr != L'\0' || raw == 0) {
            return false;
        }
        outVal = static_cast<DWORD>(raw);
        return true;
    };

    auto parseDurationArg = [&](const wchar_t* val, uint32_t& outSec) -> bool {
        if (!val || *val == L'\0') {
            return false;
        }
        wchar_t* endPtr = nullptr;
        const unsigned long raw = std::wcstoul(val, &endPtr, 10);
        if (endPtr == val || *endPtr != L'\0' || raw == 0) {
            return false;
        }
        const unsigned long clamped = std::clamp<unsigned long>(
            raw,
            fb::kMinBenchmarkDurationSec,
            fb::kMaxBenchmarkDurationSec);
        outSec = static_cast<uint32_t>(clamped);
        return true;
    };

    // Pre-scan GUI startup flags (--inject-pid / --tag) before attaching console
    fb::launcher::LauncherStartupOptions startupOpts{};
    std::vector<std::wstring> args;
    args.reserve(static_cast<size_t>(argc - 1));
    bool hasDurationOverride = false;
    uint32_t durationOverrideSec = fb::kMinBenchmarkDurationSec;
    std::wstring parseErrorMsg;

    for (int i = 1; i < argc; ++i) {
        const std::wstring cur = argv[i];
        if (cur == L"--duration") {
            if ((i + 1) >= argc) {
                parseErrorMsg = L"Missing duration seconds after --duration.";
                break;
            }
            if (!parseDurationArg(argv[i + 1], durationOverrideSec)) {
                parseErrorMsg = L"Invalid --duration value: " + std::wstring(argv[i + 1]);
                break;
            }
            hasDurationOverride = true;
            ++i;
            continue;
        }
        if (cur == L"--inject-pid") {
            if ((i + 1) >= argc) {
                parseErrorMsg = L"Missing PID argument after --inject-pid.";
                break;
            }
            DWORD parsedPid = 0;
            if (!parsePositiveDword(argv[i + 1], parsedPid)) {
                parseErrorMsg = L"Invalid --inject-pid value: " + std::wstring(argv[i + 1]);
                break;
            }
            startupOpts.autoInjectPid = parsedPid;
            ++i;
            continue;
        }
        if (cur == L"--tag") {
            if ((i + 1) >= argc) {
                parseErrorMsg = L"Missing tag argument after --tag.";
                break;
            }
            startupOpts.buildTagOverride = argv[i + 1];
            startupOpts.hasBuildTagOverride = true;
            ++i;
            continue;
        }
        // Preserve any --duration passed as a target executable argument after the exe path
        args.push_back(cur);
        if (cur != L"--pid" && cur != L"--window") {
            for (int j = i + 1; j < argc; ++j) {
                args.emplace_back(argv[j]);
            }
            break;
        }
        if ((i + 1) < argc) {
            args.emplace_back(argv[++i]);
        }
    }

    if (parseErrorMsg.empty() && args.empty() && (startupOpts.autoInjectPid != 0 || startupOpts.hasBuildTagOverride) && !hasDurationOverride) {
        LocalFree(argv);
        return fb::launcher::RunLauncherGui(hInstance, launcherDir, dllPath, startupOpts);
    }

    // CLI mode: preserve redirected stdout/stderr pipes if present, otherwise attach to parent console
    const DWORD outType = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));
    const DWORD errType = GetFileType(GetStdHandle(STD_ERROR_HANDLE));
    bool hasConsole = (outType != FILE_TYPE_UNKNOWN) || (errType != FILE_TYPE_UNKNOWN);
    if (!hasConsole && AttachConsole(ATTACH_PARENT_PROCESS) != FALSE) {
        FILE* fOut = nullptr;
        FILE* fErr = nullptr;
        freopen_s(&fOut, "CONOUT$", "w", stdout);
        freopen_s(&fErr, "CONOUT$", "w", stderr);
        hasConsole = true;
    }

    auto reportError = [&](const std::wstring& msg) {
        if (hasConsole) {
            std::wcerr << L"[Error] " << msg << L"\n";
        } else {
            MessageBoxW(nullptr, msg.c_str(), L"ViceMonLauncher Error", MB_OK | MB_ICONERROR);
        }
    };

    if (!parseErrorMsg.empty()) {
        reportError(parseErrorMsg);
        LocalFree(argv);
        return 1;
    }

    const std::wstring firstArg = argv[1];
    if (firstArg == L"--help" || firstArg == L"-h" || firstArg == L"/?") {
        if (hasConsole) {
            fb::launcher::PrintUsage();
        } else {
            MessageBoxW(
                nullptr,
                L"ViceMonLauncher.exe\n\n"
                L"  (no args)                              Open Outrun Control Deck GUI\n"
                L"  --inject-pid <PID> [--tag \"<TAG>\"]     Open GUI and auto-inject PID\n"
                L"  \"C:\\path\\to\\app.exe\" [args]         Launch app and inject\n"
                L"  --pid <PID>                            Attach to PID (headless)\n"
                L"  --window \"<Title>\"                   Attach by window title (headless)\n"
                L"  --duration <SEC>                       Set benchmark duration (min 60s, default 60s)",
                L"ViceMonLauncher",
                MB_OK | MB_ICONINFORMATION);
        }
        LocalFree(argv);
        return 0;
    }

    if (hasDurationOverride) {
        fb::SaveBenchmarkDuration(launcherDir, durationOverrideSec);
        if (args.empty() && startupOpts.autoInjectPid == 0) {
            if (hasConsole) {
                std::wcout << L"[ViceMonLauncher] BenchmarkDurationSec set to " << durationOverrideSec << L"s.\n";
            }
            LocalFree(argv);
            return 0;
        }
    }

    if (args.empty()) {
        LocalFree(argv);
        return fb::launcher::RunLauncherGui(hInstance, launcherDir, dllPath, startupOpts);
    }

    const std::wstring& arg1 = args[0];
    if (arg1 == L"--help" || arg1 == L"-h" || arg1 == L"/?") {
        if (hasConsole) {
            fb::launcher::PrintUsage();
        }
        LocalFree(argv);
        return 0;
    }

    std::error_code ec;
    if (!std::filesystem::exists(dllPath, ec)) {
        reportError(L"ViceMon.asi not found next to ViceMonLauncher.exe:\nExpected: " + dllPath.wstring());
        LocalFree(argv);
        return 1;
    }

    int exitCode = 0;
    if (arg1 == L"--pid") {
        if (args.size() < 2) {
            reportError(L"Missing PID argument after --pid.");
            exitCode = 1;
        } else {
            wchar_t* endPtr = nullptr;
            const unsigned long pid = std::wcstoul(args[1].c_str(), &endPtr, 10);
            if (endPtr == args[1].c_str() || *endPtr != L'\0' || pid == 0) {
                reportError(L"Invalid PID: " + args[1]);
                exitCode = 1;
            } else {
                const auto res = fb::launcher::InjectDll(static_cast<DWORD>(pid), dllPath);
                if (res.success) {
                    if (hasConsole) {
                        std::wcout << L"[ViceMonLauncher] " << res.message << L"\n";
                    }
                } else {
                    reportError(res.message);
                    exitCode = 1;
                }
            }
        }
    } else if (arg1 == L"--window") {
        if (args.size() < 2) {
            reportError(L"Missing window title substring after --window.");
            exitCode = 1;
        } else {
            fb::launcher::WindowSearchCtx ctx{};
            ctx.needleLower = fb::launcher::ToLower(args[1]);
            EnumWindows(fb::launcher::EnumWindowsSearchProc, reinterpret_cast<LPARAM>(&ctx));
            if (ctx.matches.empty()) {
                reportError(L"No visible window found matching \"" + args[1] + L"\".");
                exitCode = 1;
            } else {
                const auto& match = ctx.matches.front();
                if (hasConsole) {
                    std::wcout << L"[ViceMonLauncher] Matched window \"" << match.title
                               << L"\" (PID " << match.pid << L")\n";
                }
                const auto res = fb::launcher::InjectDll(match.pid, dllPath);
                if (res.success) {
                    if (hasConsole) {
                        std::wcout << L"[ViceMonLauncher] " << res.message << L"\n";
                    }
                } else {
                    reportError(res.message);
                    exitCode = 1;
                }
            }
        }
    } else {
        std::vector<std::wstring> extraArgs;
        for (size_t i = 1; i < args.size(); ++i) {
            extraArgs.push_back(args[i]);
        }
        const std::filesystem::path exePath(arg1);
        const auto res = fb::launcher::LaunchAndInject(exePath, extraArgs, dllPath);
        if (res.success) {
            fb::Config cfg = fb::LoadOrCreateConfig(launcherDir);
            fb::AddRecentTarget(launcherDir, cfg.recentTargets, std::filesystem::absolute(exePath).wstring());
            if (hasConsole) {
                std::wcout << L"[ViceMonLauncher] " << res.message << L"\n";
            }
        } else {
            reportError(res.message);
            exitCode = 1;
        }
    }

    LocalFree(argv);
    return exitCode;
}
