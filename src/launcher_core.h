#pragma once

#include <Windows.h>
#include <filesystem>
#include <string>
#include <vector>

namespace fb::launcher {

struct D3D12ProcessInfo {
    DWORD pid = 0;
    std::wstring exeName;
    std::wstring fullExePath;
    std::wstring windowTitle;
    bool hasD3D12 = false;
    bool hasDxgi = false;
    bool alreadyLoaded = false;
    bool requiresElevation = false;
};

struct InjectResult {
    bool success = false;
    std::wstring message;
    DWORD win32Error = ERROR_SUCCESS;
};

struct ElevateResult {
    bool launched = false;
    DWORD win32Error = ERROR_SUCCESS;
};

std::wstring ToLower(std::wstring s);
std::string WideToUtf8(const std::wstring& w);
std::filesystem::path GetLauncherDirectory();
bool IsProcessModuleLoaded(DWORD pid, const wchar_t* moduleFileName);
bool IsSystemNoiseProcess(const std::wstring& exeName);
bool EnableDebugPrivilege();
bool IsProcessElevated();
bool IsTargetProcessElevated(DWORD pid);
ElevateResult RelaunchElevated(DWORD autoInjectPid = 0, const std::wstring& buildTag = {});
std::vector<D3D12ProcessInfo> EnumerateTargets(const wchar_t* asiFileName);
InjectResult InjectDll(DWORD pid, const std::filesystem::path& dllPath);
InjectResult LaunchAndInject(
    const std::filesystem::path& exePath,
    const std::vector<std::wstring>& extraArgs,
    const std::filesystem::path& dllPath);

} // namespace fb::launcher
