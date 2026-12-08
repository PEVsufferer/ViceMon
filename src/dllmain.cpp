#include "dxgi_hook.h"

#include <Windows.h>
#include <atomic>

namespace {

HANDLE g_initThread = nullptr;
std::atomic<bool> g_exiting{ false };

DWORD WINAPI InitThreadProc(LPVOID param) {
    if (g_exiting.load(std::memory_order_acquire)) {
        return 0;
    }
    auto hModule = static_cast<HMODULE>(param);
    fb::DxgiHook::Install(hModule);
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    switch (ul_reason_for_call) {
        case DLL_PROCESS_ATTACH: {
            DisableThreadLibraryCalls(hModule);
            g_initThread = CreateThread(nullptr, 0, InitThreadProc, hModule, 0, nullptr);
            break;
        }
        case DLL_PROCESS_DETACH: {
            g_exiting.store(true, std::memory_order_release);
            if (lpReserved == nullptr) {
                if (g_initThread) {
                    WaitForSingleObject(g_initThread, 5000);
                    CloseHandle(g_initThread);
                    g_initThread = nullptr;
                }
                fb::DxgiHook::Shutdown();
            } else if (g_initThread) {
                CloseHandle(g_initThread);
                g_initThread = nullptr;
            }
            break;
        }
        default:
            break;
    }
    return TRUE;
}
