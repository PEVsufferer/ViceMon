// SPDX-License-Identifier: GPL-3.0-or-later
#include "dxgi_hook.h"
#include "pev_identity.hpp"
#include "version.h"

#include <Windows.h>
#include <vise.h>

#include <mutex>

namespace {

HMODULE g_module = nullptr;
std::once_flag g_initOnce;

BOOL CALLBACK FindRenderWindow(HWND hwnd, LPARAM found) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    RECT rc{};
    if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd) && GetClientRect(hwnd, &rc) &&
        rc.right >= 320 && rc.bottom >= 200) {
        *reinterpret_cast<bool*>(found) = true;
        return FALSE;
    }
    return TRUE;
}

// Loaded at process start, so wait until the host has brought up Direct3D 12 and a real window.
DWORD WINAPI HookThreadProc(LPVOID) {
    for (;;) {
        bool hasWindow = false;
        if (GetModuleHandleW(L"d3d12.dll") && GetModuleHandleW(L"dxgi.dll")) {
            EnumWindows(&FindRenderWindow, reinterpret_cast<LPARAM>(&hasWindow));
        }
        if (hasWindow) {
            break;
        }
        Sleep(100);
    }
    fb::DxgiHook::Install(g_module);
    return 0;
}

} // namespace

// Called by ASI loaders after LoadLibrary, and by our own thread for loaders that don't.
// Never blocks the caller, which may be the host's main thread.
extern "C" __declspec(dllexport) void InitializeASI() {
    std::call_once(g_initOnce, [] {
        // Pin the module: hooks point into our code, so we must never be unmapped.
        // DLL_PROCESS_DETACH then only happens at process exit.
        HMODULE pinned = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&HookThreadProc),
            &pinned);
        if (HANDLE thread = CreateThread(nullptr, 0, HookThreadProc, nullptr, 0, nullptr)) {
            CloseHandle(thread);
        }
    });
}

// VISE plugin entry. The overlay needs nothing from the host, only to be started.
VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    if (!info) {
        return VISE_ERR_INVALID_ARG;
    }
    if (!vise_host_compatible(host)) {
        return VISE_ERR_ABI_MISMATCH;
    }
    static constexpr char kName[] = "ViceMon";
    static constexpr char kAuthor[] = "PEVsufferer";
    static constexpr char kVersion[] = VICEMON_VERSION_STRING;
    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = VISE_ABI_MINOR;
    info->name = { kName, sizeof(kName) - 1 };
    info->version = { kVersion, sizeof(kVersion) - 1 };
    info->author = { kAuthor, sizeof(kAuthor) - 1 };
    if (host->log) {
        host->log(host->ctx, VISE_LOG_INFO, { pev::kBanner, sizeof(pev::kBanner) - 1 });
    }
    InitializeASI();
    return VISE_OK;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        (void)pev::AnchorIdentity();
        OutputDebugStringA(PEV_BANNER "\n");
        g_module = hModule;
        DisableThreadLibraryCalls(hModule);
        const auto bootstrap = [](LPVOID) -> DWORD {
            InitializeASI();
            return 0;
        };
        if (HANDLE thread = CreateThread(nullptr, 0, bootstrap, nullptr, 0, nullptr)) {
            CloseHandle(thread);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        fb::DxgiHook::ShutdownForProcessExit();
    }
    return TRUE;
}
