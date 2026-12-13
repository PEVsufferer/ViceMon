// SPDX-License-Identifier: GPL-3.0-or-later
#include "dxgi_hook.h"

#include "config.h"
#include "overlay.h"
#if VICEMON_ENABLE_WAYPOINTS
#include "scene_control.h"
#endif
#include "telemetry.h"
#include "vicesuite.h"

#include <MinHook.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <imgui_impl_win32.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <vector>

namespace fb::DxgiHook {

namespace {

using Microsoft::WRL::ComPtr;

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ExecuteCommandListsFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

struct FrameContext {
    ComPtr<ID3D12CommandAllocator> commandAllocator;
    ComPtr<ID3D12Resource> renderTarget;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{};
    UINT64 fenceValue = 0;
};

struct SrvDescriptorAllocator {
    ComPtr<ID3D12DescriptorHeap> heap;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuStart{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuStart{};
    UINT incrementSize = 0;
    UINT capacity = 0;
    std::vector<UINT> freeIndices;
    std::mutex mutex;

    bool Initialize(ID3D12Device* device, UINT numDescriptors) {
        std::lock_guard<std::mutex> lock(mutex);
        ResetLocked();

        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = numDescriptors;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)))) {
            return false;
        }

        cpuStart = heap->GetCPUDescriptorHandleForHeapStart();
        gpuStart = heap->GetGPUDescriptorHandleForHeapStart();
        incrementSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        capacity = numDescriptors;

        freeIndices.reserve(numDescriptors);
        for (UINT i = numDescriptors; i > 0; --i) {
            freeIndices.push_back(i - 1);
        }
        return true;
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(mutex);
        ResetLocked();
    }

    void ResetLocked() {
        heap.Reset();
        cpuStart = {};
        gpuStart = {};
        incrementSize = 0;
        capacity = 0;
        freeIndices.clear();
    }

    static void Alloc(
        ImGui_ImplDX12_InitInfo* info,
        D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
        D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
        auto* self = static_cast<SrvDescriptorAllocator*>(info->UserData);
        std::lock_guard<std::mutex> lock(self->mutex);
        if (self->freeIndices.empty()) {
            *outCpu = {};
            *outGpu = {};
            return;
        }
        const UINT idx = self->freeIndices.back();
        self->freeIndices.pop_back();
        outCpu->ptr = self->cpuStart.ptr + static_cast<SIZE_T>(idx) * self->incrementSize;
        outGpu->ptr = self->gpuStart.ptr + static_cast<UINT64>(idx) * self->incrementSize;
    }

    static void Free(
        ImGui_ImplDX12_InitInfo* info,
        D3D12_CPU_DESCRIPTOR_HANDLE cpu,
        D3D12_GPU_DESCRIPTOR_HANDLE /*gpu*/) {
        auto* self = static_cast<SrvDescriptorAllocator*>(info->UserData);
        std::lock_guard<std::mutex> lock(self->mutex);
        if (self->incrementSize == 0 || cpu.ptr < self->cpuStart.ptr) {
            return;
        }
        const UINT idx = static_cast<UINT>((cpu.ptr - self->cpuStart.ptr) / self->incrementSize);
        if (idx < self->capacity) {
            self->freeIndices.push_back(idx);
        }
    }
};

struct HotkeyEdgeState {
    bool prevToggle = false;
    bool prevBench = false;
    bool prevReset = false;
    bool prevCorner = false;
#if VICEMON_ENABLE_WAYPOINTS
    bool prevSaveWp = false;
    bool prevClearWp = false;
#endif
};

// Module & configuration
HMODULE g_module = nullptr;
std::filesystem::path g_dataDir;
Config g_config{};
HudMode g_hudMode = HudMode::Full;
ULONGLONG g_lastIniCheckTick = 0;
FILETIME g_lastIniWriteTime{};
HotkeyEdgeState g_hotkeyState{};
Telemetry g_telemetry;
#if VICEMON_ENABLE_WAYPOINTS
SceneController g_sceneControl;
#endif

// Hook targets & originals
void* g_presentTarget = nullptr;
void* g_resizeBuffersTarget = nullptr;
void* g_executeCmdListsTarget = nullptr;
PresentFn g_oPresent = nullptr;
ResizeBuffersFn g_oResizeBuffers = nullptr;
ExecuteCommandListsFn g_oExecuteCommandLists = nullptr;
std::atomic<bool> g_hooksInstalled{ false };
std::atomic<bool> g_shuttingDown{ false };

// Queue capture synchronization
std::atomic<ID3D12Device*> g_deviceRaw{ nullptr };
std::atomic<bool> g_queueCaptured{ false };
std::mutex g_queueMutex;
ComPtr<ID3D12CommandQueue> g_commandQueue;

// Render state (guarded by g_renderMutex)
std::mutex g_renderMutex;
bool g_initialized = false;
bool g_imguiWin32Init = false;
bool g_imguiDx12Init = false;
HWND g_gameHwnd = nullptr;
ComPtr<IDXGISwapChain3> g_swapChain;
ComPtr<ID3D12Device> g_device;
ComPtr<ID3D12DescriptorHeap> g_rtvHeap;
ComPtr<ID3D12GraphicsCommandList> g_commandList;
ComPtr<ID3D12Fence> g_fence;
HANDLE g_fenceEvent = nullptr;
UINT64 g_fenceValue = 0;
DXGI_FORMAT g_rtvFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
std::vector<FrameContext> g_frameContexts;
SrvDescriptorAllocator g_srvAlloc;

bool GetIniWriteTime(const std::filesystem::path& moduleDir, FILETIME& outFt) {
    const std::filesystem::path iniPath = moduleDir / L"ViceMon.ini";
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(iniPath.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    outFt = fad.ftLastWriteTime;
    return true;
}

void PollIniHotReload() {
    const ULONGLONG nowTick = GetTickCount64();
    if ((nowTick - g_lastIniCheckTick) < 500) {
        return;
    }
    g_lastIniCheckTick = nowTick;

    FILETIME ft{};
    if (!GetIniWriteTime(g_dataDir, ft)) {
        return;
    }
    if (CompareFileTime(&ft, &g_lastIniWriteTime) != 0) {
        g_lastIniWriteTime = ft;
        g_config = LoadOrCreateConfig(g_dataDir);
        g_config.benchmarkDurationSec = std::max(kMinBenchmarkDurationSec, g_config.benchmarkDurationSec);
        g_hudMode = g_config.hudMode;
    }
}

// Exact modifier set from Require*; read below every user32 detour, so another mod's input
// filtering (menu or freecam open) never swallows these.
unsigned HotkeyMods(const Config& cfg) {
    return (cfg.requireCtrl ? vicesuite::kModCtrl : 0u) | (cfg.requireShift ? vicesuite::kModShift : 0u) |
           (cfg.requireAlt ? vicesuite::kModAlt : 0u);
}

void PollHotkeys() {
    if (!g_gameHwnd) {
        return;
    }

    const HWND fg = GetForegroundWindow();
    const bool isGameFocused = (fg == g_gameHwnd) || (GetAncestor(g_gameHwnd, GA_ROOT) == fg);
    if (!isGameFocused) {
        g_hotkeyState.prevToggle = false;
        g_hotkeyState.prevBench = false;
        g_hotkeyState.prevReset = false;
        g_hotkeyState.prevCorner = false;
#if VICEMON_ENABLE_WAYPOINTS
        g_hotkeyState.prevSaveWp = false;
        g_hotkeyState.prevClearWp = false;
#endif
        return;
    }

    const unsigned mods = HotkeyMods(g_config);
    const bool toggleDown = vicesuite::ChordDown(g_config.toggleHudVk, mods);
    const bool benchDown = vicesuite::ChordDown(g_config.benchmarkVk, mods);
    const bool resetDown = vicesuite::ChordDown(g_config.resetVk, mods);
    const bool cornerDown = vicesuite::ChordDown(g_config.cornerVk, mods);
#if VICEMON_ENABLE_WAYPOINTS
    const bool saveWpDown = vicesuite::ChordDown(g_config.saveWaypointVk, mods);
    const bool clearWpDown = vicesuite::ChordDown(g_config.clearWaypointsVk, mods);
#endif

    if (toggleDown && !g_hotkeyState.prevToggle) {
        const uint8_t nextMode = (static_cast<uint8_t>(g_hudMode) + 1) % 3;
        g_hudMode = static_cast<HudMode>(nextMode);
        SaveHudMode(g_dataDir, g_hudMode);
        GetIniWriteTime(g_dataDir, g_lastIniWriteTime);
    }
    if (benchDown && !g_hotkeyState.prevBench) {
        g_telemetry.ToggleBenchmark(g_config.benchmarkDurationSec);
    }
    if (resetDown && !g_hotkeyState.prevReset) {
        g_telemetry.ResetSession();
    }
    if (cornerDown && !g_hotkeyState.prevCorner) {
        const uint8_t nextCorner = (static_cast<uint8_t>(g_config.hudCorner) + 1) % 4;
        g_config.hudCorner = static_cast<HudCorner>(nextCorner);
        SaveHudCorner(g_dataDir, g_config.hudCorner);
        GetIniWriteTime(g_dataDir, g_lastIniWriteTime);
        NotifyCornerChanged(g_config.hudCorner);
    }
#if VICEMON_ENABLE_WAYPOINTS
    if (saveWpDown && !g_hotkeyState.prevSaveWp) {
        g_sceneControl.SaveCurrentWaypoint();
    }
    if (clearWpDown && !g_hotkeyState.prevClearWp) {
        g_sceneControl.ClearWaypoints();
    }
#endif

    g_hotkeyState.prevToggle = toggleDown;
    g_hotkeyState.prevBench = benchDown;
    g_hotkeyState.prevReset = resetDown;
    g_hotkeyState.prevCorner = cornerDown;
#if VICEMON_ENABLE_WAYPOINTS
    g_hotkeyState.prevSaveWp = saveWpDown;
    g_hotkeyState.prevClearWp = clearWpDown;
#endif
}

void WaitForGpu() {
    if (!g_commandQueue || !g_fence || !g_fenceEvent) {
        return;
    }
    const UINT64 waitVal = ++g_fenceValue;
    if (SUCCEEDED(g_commandQueue->Signal(g_fence.Get(), waitVal))) {
        if (g_fence->GetCompletedValue() < waitVal) {
            if (SUCCEEDED(g_fence->SetEventOnCompletion(waitVal, g_fenceEvent))) {
                WaitForSingleObject(g_fenceEvent, 2000);
            }
        }
    }
}

void ReleaseSwapChainTargets() {
    g_frameContexts.clear();
    g_rtvHeap.Reset();
}

bool CreateSwapChainTargets(IDXGISwapChain3* swapChain, UINT bufferCount, DXGI_FORMAT rtvFormat) {
    ReleaseSwapChainTargets();

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = bufferCount;
    rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(g_device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_rtvHeap)))) {
        return false;
    }

    const UINT rtvStep = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtvStart = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();

    g_frameContexts.resize(bufferCount);
    for (UINT i = 0; i < bufferCount; ++i) {
        FrameContext& ctx = g_frameContexts[i];
        ctx.rtvHandle.ptr = rtvStart.ptr + static_cast<SIZE_T>(i) * rtvStep;
        if (FAILED(swapChain->GetBuffer(i, IID_PPV_ARGS(&ctx.renderTarget)))) {
            ReleaseSwapChainTargets();
            return false;
        }
        D3D12_RENDER_TARGET_VIEW_DESC rtvViewDesc{};
        rtvViewDesc.Format = rtvFormat;
        rtvViewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        g_device->CreateRenderTargetView(ctx.renderTarget.Get(), &rtvViewDesc, ctx.rtvHandle);

        if (FAILED(g_device->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&ctx.commandAllocator)))) {
            ReleaseSwapChainTargets();
            return false;
        }
    }
    return true;
}

bool InitImGuiDx12(UINT bufferCount, DXGI_FORMAT rtvFormat) {
    ImGui_ImplDX12_InitInfo info{};
    info.Device = g_device.Get();
    info.CommandQueue = g_commandQueue.Get();
    info.NumFramesInFlight = static_cast<int>(bufferCount);
    info.RTVFormat = rtvFormat;
    info.DSVFormat = DXGI_FORMAT_UNKNOWN;
    info.UserData = &g_srvAlloc;
    info.SrvDescriptorHeap = g_srvAlloc.heap.Get();
    info.SrvDescriptorAllocFn = &SrvDescriptorAllocator::Alloc;
    info.SrvDescriptorFreeFn = &SrvDescriptorAllocator::Free;

    if (!ImGui_ImplDX12_Init(&info)) {
        return false;
    }
    g_imguiDx12Init = true;
    return true;
}

void CleanupRenderState() {
    WaitForGpu();

    if (g_imguiDx12Init) {
        ImGui_ImplDX12_Shutdown();
        g_imguiDx12Init = false;
    }
    if (g_imguiWin32Init) {
        ImGui_ImplWin32_Shutdown();
        g_imguiWin32Init = false;
    }
    if (ImGui::GetCurrentContext()) {
        ShutdownOverlay();
        ImGui::DestroyContext();
    }

    ReleaseSwapChainTargets();
    g_srvAlloc.Reset();
    g_commandList.Reset();
    g_fence.Reset();
    if (g_fenceEvent) {
        CloseHandle(g_fenceEvent);
        g_fenceEvent = nullptr;
    }
    g_commandQueue.Reset();
    g_device.Reset();
    g_swapChain.Reset();
    g_gameHwnd = nullptr;
    g_initialized = false;
}

bool InitializeRenderState(IDXGISwapChain3* swapChain, ID3D12Device* device) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swapChain->GetDesc(&desc)) || desc.BufferCount == 0 || !desc.OutputWindow) {
        return false;
    }

    g_swapChain = swapChain;
    g_device = device;
    g_gameHwnd = desc.OutputWindow;
    g_rtvFormat = desc.BufferDesc.Format;

    if (!g_srvAlloc.Initialize(g_device.Get(), 64)) {
        CleanupRenderState();
        return false;
    }

    if (!CreateSwapChainTargets(swapChain, desc.BufferCount, g_rtvFormat)) {
        CleanupRenderState();
        return false;
    }

    if (FAILED(g_device->CreateCommandList(
            0,
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            g_frameContexts[0].commandAllocator.Get(),
            nullptr,
            IID_PPV_ARGS(&g_commandList)))) {
        CleanupRenderState();
        return false;
    }
    g_commandList->Close();

    if (FAILED(g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) {
        CleanupRenderState();
        return false;
    }
    g_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_fenceEvent) {
        CleanupRenderState();
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;

    InitOverlayStyle();
    LoadOverlayFonts();

    if (!ImGui_ImplWin32_Init(g_gameHwnd)) {
        CleanupRenderState();
        return false;
    }
    g_imguiWin32Init = true;

    if (!InitImGuiDx12(desc.BufferCount, g_rtvFormat)) {
        CleanupRenderState();
        return false;
    }

    // The exporter appends "ViceMon", so FrameView files land in %LOCALAPPDATA%\ViceSuite\ViceMon.
    g_telemetry.Initialize(g_dataDir.parent_path(), g_device.Get(), g_config.buildTag);
    const bool isFlipOrFullscreen =
        (!desc.Windowed) ||
        desc.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD ||
        desc.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    g_telemetry.SetSwapChainInfo(
        desc.BufferDesc.Width,
        desc.BufferDesc.Height,
        (desc.Flags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0,
        reinterpret_cast<uint64_t>(swapChain),
        isFlipOrFullscreen);
    g_initialized = true;
    return true;
}

void RenderImGuiFrame() {
    if (!g_initialized || !g_swapChain || !g_commandQueue || g_frameContexts.empty()) {
        return;
    }

    const UINT bbIdx = g_swapChain->GetCurrentBackBufferIndex();
    if (bbIdx >= g_frameContexts.size()) {
        return;
    }

    FrameContext& ctx = g_frameContexts[bbIdx];
    if (!ctx.renderTarget) {
        return;
    }
    const D3D12_RESOURCE_DESC rtDesc = ctx.renderTarget->GetDesc();
    const uint32_t backbufferWidth = static_cast<uint32_t>(rtDesc.Width);
    const uint32_t backbufferHeight = static_cast<uint32_t>(rtDesc.Height);
    if (backbufferWidth == 0 || backbufferHeight == 0) {
        return;
    }

    if (ctx.fenceValue != 0 && g_fence->GetCompletedValue() < ctx.fenceValue) {
        if (SUCCEEDED(g_fence->SetEventOnCompletion(ctx.fenceValue, g_fenceEvent))) {
            WaitForSingleObject(g_fenceEvent, 1000);
        }
    }

    if (FAILED(ctx.commandAllocator->Reset())) {
        return;
    }
    if (FAILED(g_commandList->Reset(ctx.commandAllocator.Get(), nullptr))) {
        return;
    }

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = ctx.renderTarget.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_commandList->ResourceBarrier(1, &barrier);

    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(backbufferWidth), static_cast<float>(backbufferHeight));
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    ImGui::NewFrame();

#if VICEMON_ENABLE_WAYPOINTS
    RenderOverlay(g_telemetry, g_sceneControl.GetStatus(), g_config, g_hudMode, backbufferWidth, backbufferHeight);
#else
    RenderOverlay(g_telemetry, g_config, g_hudMode, backbufferWidth, backbufferHeight);
#endif

    ImGui::Render();

    g_commandList->OMSetRenderTargets(1, &ctx.rtvHandle, FALSE, nullptr);
    ID3D12DescriptorHeap* heaps[] = { g_srvAlloc.heap.Get() };
    g_commandList->SetDescriptorHeaps(1, heaps);
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_commandList.Get());

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    g_commandList->ResourceBarrier(1, &barrier);

    if (SUCCEEDED(g_commandList->Close())) {
        ID3D12CommandList* lists[] = { g_commandList.Get() };
        if (g_oExecuteCommandLists) {
            g_oExecuteCommandLists(g_commandQueue.Get(), 1, lists);
        } else {
            g_commandQueue->ExecuteCommandLists(1, lists);
        }

        const UINT64 nextFence = ++g_fenceValue;
        if (SUCCEEDED(g_commandQueue->Signal(g_fence.Get(), nextFence))) {
            ctx.fenceValue = nextFence;
        }
    }
}

void STDMETHODCALLTYPE hkExecuteCommandLists(
    ID3D12CommandQueue* pQueue,
    UINT NumCommandLists,
    ID3D12CommandList* const* ppCommandLists) {

    // Once captured this is a pure pass-through. The hook is never disabled: MH_DisableHook would restore
    // the bytes MinHook saw at create time and wipe any detour another mod stacked on top since.
    if (g_queueCaptured.load(std::memory_order_acquire)) {
        return g_oExecuteCommandLists(pQueue, NumCommandLists, ppCommandLists);
    }
    if (!g_shuttingDown.load(std::memory_order_acquire)) {
        ID3D12Device* expectedDevice = g_deviceRaw.load(std::memory_order_acquire);
        if (expectedDevice && pQueue && pQueue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            ComPtr<ID3D12Device> queueDevice;
            if (SUCCEEDED(pQueue->GetDevice(IID_PPV_ARGS(&queueDevice))) && queueDevice.Get() == expectedDevice) {
                std::lock_guard<std::mutex> lock(g_queueMutex);
                if (!g_queueCaptured.load(std::memory_order_relaxed)) {
                    g_commandQueue = pQueue;
                    g_queueCaptured.store(true, std::memory_order_release);
                }
            }
        }
    }

    g_oExecuteCommandLists(pQueue, NumCommandLists, ppCommandLists);
}

HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    thread_local bool s_inPresent = false;
    if (s_inPresent || g_shuttingDown.load(std::memory_order_acquire) || (Flags & DXGI_PRESENT_TEST) != 0) {
        return g_oPresent(pSwapChain, SyncInterval, Flags);
    }

    s_inPresent = true;

    bool trackPostPresent = false;
    {
        std::lock_guard<std::mutex> lock(g_renderMutex);
        if (!g_initialized) {
            ComPtr<IDXGISwapChain3> sc3;
            ComPtr<ID3D12Device> dev;
            if (SUCCEEDED(pSwapChain->QueryInterface(IID_PPV_ARGS(&sc3))) &&
                SUCCEEDED(sc3->GetDevice(IID_PPV_ARGS(&dev)))) {
                g_deviceRaw.store(dev.Get(), std::memory_order_release);
                if (g_queueCaptured.load(std::memory_order_acquire) && g_commandQueue) {
                    InitializeRenderState(sc3.Get(), dev.Get());
                }
            }
        }

        if (g_initialized && pSwapChain == g_swapChain.Get()) {
            PollIniHotReload();
            PollHotkeys();
            g_telemetry.OnPresent(SyncInterval, Flags);
#if VICEMON_ENABLE_WAYPOINTS
            g_sceneControl.OnFrame(g_config, g_telemetry.GetSnapshot());
#endif
            if (g_hudMode != HudMode::Hidden) {
                RenderImGuiFrame();
            }
            trackPostPresent = true;
        }
    }

    LARGE_INTEGER qpcBefore{};
    LARGE_INTEGER qpcAfter{};
    if (trackPostPresent) {
        QueryPerformanceCounter(&qpcBefore);
    }
    const HRESULT hr = g_oPresent(pSwapChain, SyncInterval, Flags);
    if (trackPostPresent) {
        QueryPerformanceCounter(&qpcAfter);
        std::lock_guard<std::mutex> lock(g_renderMutex);
        g_telemetry.OnPostPresent(qpcBefore.QuadPart, qpcAfter.QuadPart, hr);
    }

    s_inPresent = false;
    return hr;
}

HRESULT STDMETHODCALLTYPE hkResizeBuffers(
    IDXGISwapChain* pSwapChain,
    UINT BufferCount,
    UINT Width,
    UINT Height,
    DXGI_FORMAT NewFormat,
    UINT SwapChainFlags) {

    if (g_shuttingDown.load(std::memory_order_acquire)) {
        return g_oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
    }

    std::lock_guard<std::mutex> lock(g_renderMutex);

    const bool isTargetSwapChain = g_initialized && (pSwapChain == g_swapChain.Get());
    const UINT oldBufferCount = static_cast<UINT>(g_frameContexts.size());
    if (isTargetSwapChain) {
        WaitForGpu();
        if (g_imguiDx12Init) {
            ImGui_ImplDX12_InvalidateDeviceObjects();
        }
        ReleaseSwapChainTargets();
    }

    const HRESULT hr = g_oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);

    if (isTargetSwapChain && SUCCEEDED(hr)) {
        DXGI_SWAP_CHAIN_DESC desc{};
        if (SUCCEEDED(g_swapChain->GetDesc(&desc)) && desc.BufferCount > 0) {
            const bool isFlipOrFullscreen =
                (!desc.Windowed) ||
                desc.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD ||
                desc.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            g_telemetry.SetSwapChainInfo(
                desc.BufferDesc.Width,
                desc.BufferDesc.Height,
                (desc.Flags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0,
                reinterpret_cast<uint64_t>(g_swapChain.Get()),
                isFlipOrFullscreen);
            const DXGI_FORMAT newFmt = desc.BufferDesc.Format;
            if (CreateSwapChainTargets(g_swapChain.Get(), desc.BufferCount, newFmt)) {
                if (newFmt != g_rtvFormat || desc.BufferCount != oldBufferCount) {
                    g_rtvFormat = newFmt;
                    if (g_imguiDx12Init) {
                        ImGui_ImplDX12_Shutdown();
                        g_imguiDx12Init = false;
                    }
                    InitImGuiDx12(desc.BufferCount, g_rtvFormat);
                } else if (g_imguiDx12Init) {
                    ImGui_ImplDX12_CreateDeviceObjects();
                }
            }
        }
    }

    return hr;
}

bool ResolveDummyVtableAddresses() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ViceMonDummyClass";

    const ATOM atom = RegisterClassExW(&wc);
    if (!atom) {
        return false;
    }

    HWND dummyHwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"ViceMonDummy",
        WS_OVERLAPPEDWINDOW,
        0,
        0,
        100,
        100,
        nullptr,
        nullptr,
        wc.hInstance,
        nullptr);

    bool ok = false;
    if (dummyHwnd) {
        {
            ComPtr<IDXGIFactory4> factory;
            ComPtr<ID3D12Device> device;
            ComPtr<ID3D12CommandQueue> cmdQueue;
            ComPtr<IDXGISwapChain1> swapChain1;
            ComPtr<IDXGISwapChain3> swapChain3;

            if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) &&
                SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {

                D3D12_COMMAND_QUEUE_DESC cqDesc{};
                cqDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
                if (SUCCEEDED(device->CreateCommandQueue(&cqDesc, IID_PPV_ARGS(&cmdQueue)))) {
                    DXGI_SWAP_CHAIN_DESC1 scDesc{};
                    scDesc.BufferCount = 2;
                    scDesc.Width = 100;
                    scDesc.Height = 100;
                    scDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                    scDesc.SampleDesc.Count = 1;

                    if (SUCCEEDED(factory->CreateSwapChainForHwnd(
                            cmdQueue.Get(),
                            dummyHwnd,
                            &scDesc,
                            nullptr,
                            nullptr,
                            &swapChain1)) &&
                        SUCCEEDED(swapChain1.As(&swapChain3))) {
                        void** scVtable = *reinterpret_cast<void***>(swapChain3.Get());
                        void** cqVtable = *reinterpret_cast<void***>(cmdQueue.Get());
                        g_presentTarget = scVtable[8];
                        g_resizeBuffersTarget = scVtable[13];
                        g_executeCmdListsTarget = cqVtable[10];
                        ok = (g_presentTarget && g_resizeBuffersTarget && g_executeCmdListsTarget);
                    }
                }
            }
        }

        DestroyWindow(dummyHwnd);
    }

    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return ok;
}

} // namespace

void Install(HMODULE hModule) {
    g_module = hModule;
    // Everything ViceMon writes lives in %LOCALAPPDATA%\ViceSuite\ViceMon; copies beside the .asi are only read, once.
    const std::filesystem::path moduleDir = GetModuleDirectory(hModule);
#if VICEMON_ENABLE_WAYPOINTS
    vicesuite::DataFile(moduleDir, L"ViceMon", L"patterns.ini");
    vicesuite::DataFile(moduleDir, L"ViceMon", L"waypoints.ini");
#endif
    g_dataDir = vicesuite::DataFile(moduleDir, L"ViceMon", L"ViceMon.ini").parent_path();
    g_config = LoadOrCreateConfig(g_dataDir);
    g_hudMode = g_config.hudMode;
    GetIniWriteTime(g_dataDir, g_lastIniWriteTime);
    g_lastIniCheckTick = GetTickCount64();
#if VICEMON_ENABLE_WAYPOINTS
    g_sceneControl.Initialize(g_dataDir);
#endif

    if (!ResolveDummyVtableAddresses()) {
        return;
    }

    // Create+enable must not interleave with another ViceSuite DLL patching the same prologues.
    const vicesuite::ScopedLock hookLock(vicesuite::kD3D12HookLock);
    if (MH_Initialize() != MH_OK) {
        return;
    }

    if (MH_CreateHook(
            g_presentTarget,
            reinterpret_cast<void*>(&hkPresent),
            reinterpret_cast<void**>(&g_oPresent)) != MH_OK ||
        MH_CreateHook(
            g_resizeBuffersTarget,
            reinterpret_cast<void*>(&hkResizeBuffers),
            reinterpret_cast<void**>(&g_oResizeBuffers)) != MH_OK ||
        MH_CreateHook(
            g_executeCmdListsTarget,
            reinterpret_cast<void*>(&hkExecuteCommandLists),
            reinterpret_cast<void**>(&g_oExecuteCommandLists)) != MH_OK) {
        MH_Uninitialize();
        return;
    }

    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        MH_Uninitialize();
        return;
    }

    g_hooksInstalled.store(true, std::memory_order_release);
}

void ShutdownForProcessExit() {
    // Called from DLL_PROCESS_DETACH under the loader lock. The module is pinned, so this
    // only happens at process exit: never wait on GPU fences or release D3D12/ImGui
    // objects here (the OS reclaims them); just stop the hooks.
    g_shuttingDown.store(true, std::memory_order_release);
    if (g_hooksInstalled.exchange(false, std::memory_order_acq_rel)) {
        MH_DisableHook(MH_ALL_HOOKS);
    }
}

} // namespace fb::DxgiHook
