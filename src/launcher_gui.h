#pragma once

#include <Windows.h>
#include <filesystem>
#include <string>

namespace fb::launcher {

struct LauncherStartupOptions {
    DWORD autoInjectPid = 0;
    std::wstring buildTagOverride;
    bool hasBuildTagOverride = false;
};

int RunLauncherGui(
    HINSTANCE hInstance,
    const std::filesystem::path& launcherDir,
    const std::filesystem::path& dllPath,
    const LauncherStartupOptions& startupOpts = {});

} // namespace fb::launcher
