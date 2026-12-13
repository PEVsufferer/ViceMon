// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "exporter.h"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fb {

enum class BenchmarkState : uint8_t {
    Idle = 0,
    Countdown = 1,
    Recording = 2,
};

struct TelemetrySnapshot {
    double instantFps = 0.0;
    double avgFps = 0.0;
    double onePctLowFps = 0.0;
    double pointOnePctLowFps = 0.0;
    double jitterMs = 0.0;
    double rollingAvgFrameMs = 0.0;
    float lastFrameMs = 0.0f;
    uint64_t hitchCount = 0;
    uint64_t sessionFrames = 0;

    double vramUsedMiB = 0.0;
    double vramBudgetMiB = 0.0;
    double vramSpilloverMiB = 0.0;
    bool vramValid = false;
    bool vramSpillover = false;

    BenchmarkState benchState = BenchmarkState::Idle;
    double benchCountdownRemainingSec = 0.0;
    double benchElapsedSec = 0.0;
    uint32_t benchDurationSec = 60;
    bool recentlySaved = false;
};

class Telemetry {
public:
    static constexpr size_t kRingCapacity = 16384;
    static constexpr size_t kJitterWindow = 120;
    static constexpr double kCountdownDurationSec = 3.0;
    static constexpr size_t kHitchBaselineWindow = 30;
    static constexpr size_t kHitchMinBaselineFrames = 15;
    static constexpr double kHitchMultiplier = 2.0;
    static constexpr double kSavedBadgeDurationSec = 6.0;

    Telemetry() = default;
    ~Telemetry();

    Telemetry(const Telemetry&) = delete;
    Telemetry& operator=(const Telemetry&) = delete;

    void Initialize(
        const std::filesystem::path& outputRootDir,
        ID3D12Device* device,
        const std::string& configBuildTag = {});
    void SetSwapChainInfo(
        uint32_t width,
        uint32_t height,
        bool allowsTearing,
        uint64_t swapChainAddress = 0,
        bool isFlipOrFullscreen = true);
    void Shutdown();

    /// Called once per presented frame before IDXGISwapChain::Present. Zero heap allocations in steady state.
    void OnPresent(uint32_t syncInterval = 0, uint32_t presentFlags = 0);

    /// Called right after IDXGISwapChain::Present returns to record Present API latency and display change delta.
    void OnPostPresent(int64_t qpcBeforePresent, int64_t qpcAfterPresent, HRESULT presentHr = S_OK);

    void ResetSession();
    void ToggleBenchmark(uint32_t durationSec);

    TelemetrySnapshot GetSnapshot() const;
    std::string GetLastStatusText() const;

    size_t GetRingCount() const { return m_ringCount; }
    float GetRecentFrameTimeMs(size_t indexFromOldest, size_t windowSize) const;

private:
    void QueryVram(int64_t nowQpc);
    void RecomputePercentiles(int64_t nowQpc);
    void UpdateInstantFpsAndJitter();
    void LaunchExportThread(std::vector<FrameRecord>&& samples, ExportMetadata meta);
    void JoinExportThread();
    void SetStatusText(std::string text);

    std::filesystem::path m_outputRootDir;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> m_adapter3;
    ExportMetadata m_exportMeta{};

    int64_t m_qpcFreq = 1;
    int64_t m_prevQpc = 0;
    bool m_hasPrevQpc = false;
    int64_t m_prevPostPresentQpc = 0;
    bool m_hasPrevPostPresentQpc = false;
    int64_t m_lastPresentStartQpc = 0;

    int64_t m_lastVramQueryQpc = 0;
    int64_t m_lastPercentileQpc = 0;

    std::array<float, kRingCapacity> m_ring{};
    std::array<float, kRingCapacity> m_sortScratch{};
    size_t m_ringHead = 0;
    size_t m_ringCount = 0;

    uint64_t m_sessionFrames = 0;
    double m_sessionTotalMs = 0.0;
    uint64_t m_hitchCount = 0;
    float m_lastFrameMs = 0.0f;

    double m_instantFps = 0.0;
    double m_avgFps = 0.0;
    double m_onePctLowFps = 0.0;
    double m_pointOnePctLowFps = 0.0;
    double m_jitterMs = 0.0;
    double m_rollingAvgFrameMs = 0.0;

    double m_vramUsedMiB = 0.0;
    double m_vramBudgetMiB = 0.0;
    bool m_vramValid = false;
    bool m_vramSpillover = false;

    BenchmarkState m_benchState = BenchmarkState::Idle;
    bool m_pendingFinishExport = false;
    int64_t m_benchPhaseStartQpc = 0;
    uint32_t m_benchDurationSec = 60;
    double m_benchCountdownRemainingSec = 0.0;
    double m_benchElapsedSec = 0.0;
    uint64_t m_benchFlipToken = 0;
    std::vector<FrameRecord> m_benchSamples;

    std::atomic<int64_t> m_lastSaveQpc{ 0 };
    std::thread m_exportThread;
    mutable std::mutex m_statusMutex;
    std::string m_lastStatusText;
};

} // namespace fb
