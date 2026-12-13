// SPDX-License-Identifier: GPL-3.0-or-later
// Loads ViceMon.asi the way a loader would: exports, repeat init, VISE entry, clean process exit.
#include <Windows.h>
#include <vise.h>

#include <cstdio>

using ViseInit = vise_status_t (VISE_CALL*)(const vise_host_api_v1*, vise_plugin_info_v1*);

#define CHECK(x) do { if (!(x)) { std::printf("FAILED: %s\n", #x); return 1; } } while (0)

int wmain(int argc, wchar_t** argv) {
    CHECK(argc == 2);
    const HMODULE asi = LoadLibraryW(argv[1]);
    CHECK(asi != nullptr);

    const auto init = reinterpret_cast<void (*)()>(GetProcAddress(asi, "InitializeASI"));
    const auto vise = reinterpret_cast<ViseInit>(GetProcAddress(asi, "vise_plugin_init"));
    CHECK(init != nullptr);
    CHECK(vise != nullptr);
    init();
    init();

    vise_plugin_info_v1 info{};
    CHECK(vise(nullptr, nullptr) == VISE_ERR_INVALID_ARG);
    CHECK(vise(nullptr, &info) == VISE_ERR_ABI_MISMATCH);
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    CHECK(vise(&host, &info) == VISE_OK);
    CHECK(info.name.len == 7);

    // The module pins itself, so freeing it must leave it mapped.
    FreeLibrary(asi);
    CHECK(GetModuleHandleW(L"ViceMon.asi") != nullptr);
    std::puts("ok");
    return 0;
}
