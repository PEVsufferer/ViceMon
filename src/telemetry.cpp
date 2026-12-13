// SPDX-License-Identifier: GPL-3.0-or-later
#include "telemetry.h"

#include "config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace fb {

namespace {

constexpr double kBytesPerMiB = 1024.0 * 1024.0;

std::string WideToUtf8Local(const std::wstring& w) {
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

std::string GetHostApplicationName() {
    std::vector<wchar_t> buf(MAX_PATH);
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return "Unknown.exe";
        }
        if (len < buf.size() - 1) {
            const std::filesystem::path p(buf.data(), buf.data() + len);
            return WideToUtf8Local(p.filename().wstring());
        }
        if (buf.size() >= 32768) {
            return "Unknown.exe";
        }
        buf.resize(buf.size() * 2);
    }
}

std::string TrimAndCollapseSpaces(std::string text) {
    std::string out;
    out.reserve(text.size());
    bool prevSpace = true;
    for (unsigned char ch : text) {
        if (std::isspace(ch)) {
            if (!prevSpace) {
                out.push_back(' ');
                prevSpace = true;
            }
        } else {
            out.push_back(static_cast<char>(ch));
            prevSpace = false;
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string ResolveBuildTag(const std::string& configBuildTag) {
    wchar_t envBuf[256]{};
    const DWORD len = GetEnvironmentVariableW(L"VICEMON_BUILD_TAG", envBuf, static_cast<DWORD>(std::size(envBuf)));
    if (len > 0 && len < std::size(envBuf)) {
        const std::string fromEnv = TrimAndCollapseSpaces(WideToUtf8Local(std::wstring(envBuf, len)));
        if (!fromEnv.empty()) {
            return fromEnv;
        }
    }
    const std::string fromIni = TrimAndCollapseSpaces(configBuildTag);
    if (!fromIni.empty()) {
        return fromIni;
    }
    return "untagged";
}

std::string QueryHostCpuName() {
    wchar_t cpuBuf[256]{};
    DWORD cbSize = sizeof(cpuBuf);
    const LSTATUS st = RegGetValueW(
        HKEY_LOCAL_MACHINE,
        L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
        L"ProcessorNameString",
        RRF_RT_REG_SZ,
        nullptr,
        cpuBuf,
        &cbSize);
    if (st == ERROR_SUCCESS) {
        const std::string cpu = TrimAndCollapseSpaces(WideToUtf8Local(cpuBuf));
        if (!cpu.empty()) {
            return cpu;
        }
    }
    return "Unknown CPU";
}

uint64_t QueryHostRamMB() {
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        return static_cast<uint64_t>(mem.ullTotalPhys / (1024ULL * 1024ULL));
    }
    return 0;
}

std::string QueryHostOsString() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (hNtdll) {
        const auto pRtlGetVersion = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(hNtdll, "RtlGetVersion"));
        if (pRtlGetVersion) {
            OSVERSIONINFOW osvi{};
            osvi.dwOSVersionInfoSize = sizeof(osvi);
            if (pRtlGetVersion(&osvi) == 0) {
                char buf[64]{};
                std::snprintf(
                    buf,
                    sizeof(buf),
                    "Windows %lu.%lu (Build %lu)",
                    osvi.dwMajorVersion,
                    osvi.dwMinorVersion,
                    osvi.dwBuildNumber);
                return buf;
            }
        }
    }
    return "Windows";
}

std::string QueryGpuDriverVersion(IDXGIAdapter3* adapter) {
    if (!adapter) {
        return "Unknown";
    }
    LARGE_INTEGER umdVer{};
    if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVer))) {
        const uint64_t raw = static_cast<uint64_t>(umdVer.QuadPart);
        const unsigned p3 = static_cast<unsigned>((raw >> 48) & 0xFFFF);
        const unsigned p2 = static_cast<unsigned>((raw >> 32) & 0xFFFF);
        const unsigned p1 = static_cast<unsigned>((raw >> 16) & 0xFFFF);
        const unsigned p0 = static_cast<unsigned>(raw & 0xFFFF);
        char buf[48]{};
        std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", p3, p2, p1, p0);
        return buf;
    }
    return "Unknown";
}

} // namespace

Telemetry::~Telemetry() {
    Shutdown();
}

void Telemetry::Initialize(
    const std::filesystem::path& outputRootDir,
    ID3D12Device* device,
    const std::string& configBuildTag) {
    m_outputRootDir = outputRootDir;

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    m_qpcFreq = std::max<int64_t>(1, freq.QuadPart);

    m_exportMeta = ExportMetadata{};
    m_exportMeta.application = GetHostApplicationName();
    m_exportMeta.buildTag = ResolveBuildTag(configBuildTag);
    m_exportMeta.hostCpu = QueryHostCpuName();
    m_exportMeta.hostRamMB = QueryHostRamMB();
    m_exportMeta.hostOs = QueryHostOsString();
    m_exportMeta.hostGpuDriver = "Unknown";
    m_exportMeta.runtime = "DX12";
    m_exportMeta.processId = GetCurrentProcessId();
    m_exportMeta.gpu = "Unknown GPU";

    m_adapter3.Reset();
    if (device) {
        Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
            const LUID luid = device->GetAdapterLuid();
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
            if (SUCCEEDED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter1)))) {
                adapter1.As(&m_adapter3);
            } else if (SUCCEEDED(factory->EnumAdapters1(0, &adapter1))) {
                adapter1.As(&m_adapter3);
            }
        }
    }

    if (m_adapter3) {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(m_adapter3->GetDesc1(&desc))) {
            const std::string gpuName = WideToUtf8Local(desc.Description);
            if (!gpuName.empty()) {
                m_exportMeta.gpu = gpuName;
            }
        }
        m_exportMeta.hostGpuDriver = QueryGpuDriverVersion(m_adapter3.Get());
    }

    ResetSession();

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    QueryVram(now.QuadPart);
}

void Telemetry::SetSwapChainInfo(
    uint32_t width,
    uint32_t height,
    bool allowsTearing,
    uint64_t swapChainAddress,
    bool isFlipOrFullscreen) {
    char resBuf[32]{};
    std::snprintf(resBuf, sizeof(resBuf), "%ux%u", width, height);
    m_exportMeta.resolution = resBuf;
    m_exportMeta.allowsTearing = allowsTearing;
    m_exportMeta.swapChainAddress = swapChainAddress;
    m_exportMeta.isFlipOrFullscreen = isFlipOrFullscreen;
}

void Telemetry::Shutdown() {
    JoinExportThread();
    m_adapter3.Reset();
}

void Telemetry::ResetSession() {
    m_ringHead = 0;
    m_ringCount = 0;
    m_sessionFrames = 0;
    m_sessionTotalMs = 0.0;
    m_hitchCount = 0;
    m_lastFrameMs = 0.0f;
    m_instantFps = 0.0;
    m_avgFps = 0.0;
    m_onePctLowFps = 0.0;
    m_pointOnePctLowFps = 0.0;
    m_jitterMs = 0.0;
    m_rollingAvgFrameMs = 0.0;
    m_hasPrevQpc = false;
    m_hasPrevPostPresentQpc = false;
    m_lastPercentileQpc = 0;
}

void Telemetry::ToggleBenchmark(uint32_t durationSec) {
    if (m_benchState == BenchmarkState::Idle) {
        m_benchDurationSec = std::clamp(durationSec, kMinBenchmarkDurationSec, kMaxBenchmarkDurationSec);
        const size_t reserveCount = std::clamp<size_t>(
            static_cast<size_t>(m_benchDurationSec) * 500,
            16384,
            500000);
        m_benchSamples.clear();
        m_benchSamples.reserve(reserveCount);
        m_pendingFinishExport = false;

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        m_benchPhaseStartQpc = now.QuadPart;
        m_benchCountdownRemainingSec = kCountdownDurationSec;
        m_benchElapsedSec = 0.0;
        m_benchState = BenchmarkState::Countdown;
        m_lastSaveQpc.store(0, std::memory_order_release);
        SetStatusText("Benchmark countdown started...");
        return;
    }

    m_benchState = BenchmarkState::Idle;
    m_pendingFinishExport = false;
    m_benchCountdownRemainingSec = 0.0;
    m_benchElapsedSec = 0.0;
    m_benchSamples.clear();
    SetStatusText("Benchmark aborted");
}

void Telemetry::OnPresent(uint32_t syncInterval, uint32_t presentFlags) {
    LARGE_INTEGER nowLi{};
    QueryPerformanceCounter(&nowLi);
    const int64_t now = nowLi.QuadPart;
    m_lastPresentStartQpc = now;

    QueryVram(now);

    if (!m_hasPrevQpc) {
        m_prevQpc = now;
        m_hasPrevQpc = true;
        return;
    }

    double dtMs = static_cast<double>(now - m_prevQpc) * 1000.0 / static_cast<double>(m_qpcFreq);
    m_prevQpc = now;
    if (dtMs < 0.001) {
        dtMs = 0.001;
    }

    const float dtMsF = static_cast<float>(dtMs);
    m_lastFrameMs = dtMsF;

    // Evaluate hitch against prior rolling baseline before inserting current frame
    if (m_ringCount >= kHitchMinBaselineFrames) {
        const size_t priorCount = std::min(m_ringCount, kHitchBaselineWindow);
        double baselineSum = 0.0;
        for (size_t i = 0; i < priorCount; ++i) {
            const size_t idx = (m_ringHead + kRingCapacity - 1 - i) % kRingCapacity;
            baselineSum += static_cast<double>(m_ring[idx]);
        }
        const double rollingAvgMs = baselineSum / static_cast<double>(priorCount);
        m_rollingAvgFrameMs = rollingAvgMs;
        if (rollingAvgMs > 0.001 && dtMs > kHitchMultiplier * rollingAvgMs) {
            ++m_hitchCount;
        }
    } else if (m_ringCount > 0) {
        double baselineSum = 0.0;
        for (size_t i = 0; i < m_ringCount; ++i) {
            const size_t idx = (m_ringHead + kRingCapacity - 1 - i) % kRingCapacity;
            baselineSum += static_cast<double>(m_ring[idx]);
        }
        m_rollingAvgFrameMs = baselineSum / static_cast<double>(m_ringCount);
    }

    m_ring[m_ringHead] = dtMsF;
    m_ringHead = (m_ringHead + 1) % kRingCapacity;
    if (m_ringCount < kRingCapacity) {
        ++m_ringCount;
    }

    ++m_sessionFrames;
    m_sessionTotalMs += dtMs;

    m_avgFps = (m_sessionTotalMs > 0.0)
        ? (static_cast<double>(m_sessionFrames) * 1000.0 / m_sessionTotalMs)
        : 0.0;

    UpdateInstantFpsAndJitter();
    RecomputePercentiles(now);

    if (m_benchState == BenchmarkState::Countdown) {
        const double elapsed = static_cast<double>(now - m_benchPhaseStartQpc) / static_cast<double>(m_qpcFreq);
        m_benchCountdownRemainingSec = std::max(0.0, kCountdownDurationSec - elapsed);
        if (elapsed >= kCountdownDurationSec) {
            ResetSession();
            m_prevQpc = now;
            m_hasPrevQpc = true;
            m_benchPhaseStartQpc = now;
            m_benchElapsedSec = 0.0;
            m_benchFlipToken = 0;
            m_benchSamples.clear();
            m_pendingFinishExport = false;
            m_benchState = BenchmarkState::Recording;
            SetStatusText("Recording benchmark...");
        }
    } else if (m_benchState == BenchmarkState::Recording) {
        const double elapsed = static_cast<double>(now - m_benchPhaseStartQpc) / static_cast<double>(m_qpcFreq);
        m_benchElapsedSec = elapsed;
        ++m_benchFlipToken;

        FrameRecord rec{};
        rec.timeInSeconds = elapsed;
        rec.msBetweenPresents = dtMsF;
        rec.msBetweenDisplayChange = dtMsF;
        rec.msInPresentApi = 0.0f;
        rec.msRenderPresentLatency = 0.0f;
        rec.msUntilDisplayed = 0.0f;
        rec.renderQueueDepth = 0.0f;
        rec.localVramMB = static_cast<float>(m_vramUsedMiB);
        rec.flipToken = m_benchFlipToken;
        rec.syncInterval = syncInterval;
        rec.presentFlags = presentFlags;
        rec.allowsTearing = m_exportMeta.allowsTearing;
        rec.isFlipOrFullscreen = m_exportMeta.isFlipOrFullscreen;
        rec.dropped = false;
        m_benchSamples.push_back(rec);

        if (elapsed >= static_cast<double>(m_benchDurationSec)) {
            m_pendingFinishExport = true;
        }
    }
}

void Telemetry::OnPostPresent(int64_t qpcBeforePresent, int64_t qpcAfterPresent, HRESULT presentHr) {
    const double presentApiMs = std::max(
        0.0,
        static_cast<double>(qpcAfterPresent - qpcBeforePresent) * 1000.0 / static_cast<double>(m_qpcFreq));
    const double renderPresentLatencyMs = std::max(
        presentApiMs,
        static_cast<double>(qpcAfterPresent - m_lastPresentStartQpc) * 1000.0 / static_cast<double>(m_qpcFreq));

    double displayChangeMs = 0.0;
    if (m_hasPrevPostPresentQpc) {
        displayChangeMs = std::max(
            0.001,
            static_cast<double>(qpcAfterPresent - m_prevPostPresentQpc) * 1000.0 / static_cast<double>(m_qpcFreq));
    }
    m_prevPostPresentQpc = qpcAfterPresent;
    m_hasPrevPostPresentQpc = true;

    if (m_benchState == BenchmarkState::Recording && !m_benchSamples.empty()) {
        FrameRecord& last = m_benchSamples.back();
        last.dropped = (presentHr == DXGI_STATUS_OCCLUDED);
        last.msInPresentApi = static_cast<float>(presentApiMs);
        last.msRenderPresentLatency = static_cast<float>(renderPresentLatencyMs);
        last.msUntilDisplayed = static_cast<float>(
            (last.syncInterval > 0 && displayChangeMs > renderPresentLatencyMs)
                ? displayChangeMs
                : renderPresentLatencyMs);
        last.renderQueueDepth = 0.0f;
        if (displayChangeMs > 0.0) {
            last.msBetweenDisplayChange = static_cast<float>(displayChangeMs);
        }

        if (m_pendingFinishExport) {
            m_pendingFinishExport = false;
            std::vector<FrameRecord> completed = std::move(m_benchSamples);
            m_benchSamples.clear();
            m_benchState = BenchmarkState::Idle;
            m_benchElapsedSec = 0.0;

            ExportMetadata meta = m_exportMeta;
            meta.configuredDurationSec = m_benchDurationSec;
            meta.vramBudgetMB = m_vramBudgetMiB;
            LaunchExportThread(std::move(completed), std::move(meta));
        }
    }
}

void Telemetry::QueryVram(int64_t nowQpc) {
    if (!m_adapter3) {
        return;
    }

    const double elapsedMs = static_cast<double>(nowQpc - m_lastVramQueryQpc) * 1000.0 / static_cast<double>(m_qpcFreq);
    if (m_lastVramQueryQpc != 0 && elapsedMs < 250.0) {
        return;
    }
    m_lastVramQueryQpc = nowQpc;

    DXGI_QUERY_VIDEO_MEMORY_INFO memInfo{};
    if (SUCCEEDED(m_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memInfo))) {
        m_vramUsedMiB = static_cast<double>(memInfo.CurrentUsage) / kBytesPerMiB;
        m_vramBudgetMiB = static_cast<double>(memInfo.Budget) / kBytesPerMiB;
        m_exportMeta.vramBudgetMB = m_vramBudgetMiB;
        m_vramValid = true;
        m_vramSpillover = (memInfo.Budget > 0 && memInfo.CurrentUsage > memInfo.Budget);
    }
}

void Telemetry::UpdateInstantFpsAndJitter() {
    if (m_ringCount == 0) {
        m_instantFps = 0.0;
        m_jitterMs = 0.0;
        return;
    }

    // Trailing ~250ms window average for stable, responsive instant FPS
    double windowMs = 0.0;
    size_t fpsFrames = 0;
    for (size_t i = 0; i < m_ringCount; ++i) {
        const size_t idx = (m_ringHead + kRingCapacity - 1 - i) % kRingCapacity;
        windowMs += static_cast<double>(m_ring[idx]);
        ++fpsFrames;
        if (windowMs >= 250.0) {
            break;
        }
    }
    m_instantFps = (windowMs > 0.0) ? (static_cast<double>(fpsFrames) * 1000.0 / windowMs) : 0.0;

    // Rolling frame-time standard deviation over the last kJitterWindow frames
    const size_t jitterCount = std::min(m_ringCount, kJitterWindow);
    double sum = 0.0;
    for (size_t i = 0; i < jitterCount; ++i) {
        const size_t idx = (m_ringHead + kRingCapacity - 1 - i) % kRingCapacity;
        sum += static_cast<double>(m_ring[idx]);
    }
    const double mean = sum / static_cast<double>(jitterCount);
    double sqDiffSum = 0.0;
    for (size_t i = 0; i < jitterCount; ++i) {
        const size_t idx = (m_ringHead + kRingCapacity - 1 - i) % kRingCapacity;
        const double diff = static_cast<double>(m_ring[idx]) - mean;
        sqDiffSum += diff * diff;
    }
    m_jitterMs = std::sqrt(sqDiffSum / static_cast<double>(jitterCount));
}

void Telemetry::RecomputePercentiles(int64_t nowQpc) {
    if (m_ringCount == 0) {
        return;
    }

    const double elapsedMs = static_cast<double>(nowQpc - m_lastPercentileQpc) * 1000.0 / static_cast<double>(m_qpcFreq);
    if (m_lastPercentileQpc != 0 && m_ringCount >= 256 && elapsedMs < 100.0) {
        return;
    }
    m_lastPercentileQpc = nowQpc;

    const size_t n = m_ringCount;
    const size_t oldest = (m_ringCount < kRingCapacity) ? 0 : m_ringHead;
    if (oldest + n <= kRingCapacity) {
        std::copy_n(m_ring.data() + oldest, n, m_sortScratch.data());
    } else {
        const size_t firstPart = kRingCapacity - oldest;
        std::copy_n(m_ring.data() + oldest, firstPart, m_sortScratch.data());
        std::copy_n(m_ring.data(), n - firstPart, m_sortScratch.data() + firstPart);
    }

    const size_t p99Idx = std::min(n - 1, static_cast<size_t>(std::floor(0.99 * static_cast<double>(n - 1))));
    std::nth_element(
        m_sortScratch.begin(),
        m_sortScratch.begin() + static_cast<std::ptrdiff_t>(p99Idx),
        m_sortScratch.begin() + static_cast<std::ptrdiff_t>(n));
    const double p99Ms = static_cast<double>(m_sortScratch[p99Idx]);

    const size_t p999Idx = std::min(n - 1, static_cast<size_t>(std::floor(0.999 * static_cast<double>(n - 1))));
    std::nth_element(
        m_sortScratch.begin() + static_cast<std::ptrdiff_t>(p99Idx),
        m_sortScratch.begin() + static_cast<std::ptrdiff_t>(p999Idx),
        m_sortScratch.begin() + static_cast<std::ptrdiff_t>(n));
    const double p999Ms = static_cast<double>(m_sortScratch[p999Idx]);

    m_onePctLowFps = (p99Ms > 0.001) ? (1000.0 / p99Ms) : 0.0;
    m_pointOnePctLowFps = (p999Ms > 0.001) ? (1000.0 / p999Ms) : 0.0;
}

void Telemetry::LaunchExportThread(std::vector<FrameRecord>&& samples, ExportMetadata meta) {
    JoinExportThread();
    SetStatusText("Exporting FrameView CSV/JSON...");

    m_exportThread = std::thread([this, root = m_outputRootDir, data = std::move(samples), m = std::move(meta)]() {
        std::string status;
        const bool ok = WriteFrameViewExport(root, m, data, &status);
        if (ok) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            m_lastSaveQpc.store(now.QuadPart, std::memory_order_release);
        }
        SetStatusText(std::move(status));
    });
}

void Telemetry::JoinExportThread() {
    if (m_exportThread.joinable()) {
        m_exportThread.join();
    }
}

void Telemetry::SetStatusText(std::string text) {
    std::lock_guard<std::mutex> lock(m_statusMutex);
    m_lastStatusText = std::move(text);
}

std::string Telemetry::GetLastStatusText() const {
    std::lock_guard<std::mutex> lock(m_statusMutex);
    return m_lastStatusText;
}

TelemetrySnapshot Telemetry::GetSnapshot() const {
    TelemetrySnapshot snap{};
    snap.instantFps = m_instantFps;
    snap.avgFps = m_avgFps;
    snap.onePctLowFps = m_onePctLowFps;
    snap.pointOnePctLowFps = m_pointOnePctLowFps;
    snap.jitterMs = m_jitterMs;
    snap.rollingAvgFrameMs = m_rollingAvgFrameMs;
    snap.lastFrameMs = m_lastFrameMs;
    snap.hitchCount = m_hitchCount;
    snap.sessionFrames = m_sessionFrames;
    snap.vramUsedMiB = m_vramUsedMiB;
    snap.vramBudgetMiB = m_vramBudgetMiB;
    snap.vramValid = m_vramValid;
    snap.vramSpillover = m_vramSpillover;
    snap.vramSpilloverMiB = (m_vramValid && m_vramBudgetMiB > 0.0 && m_vramUsedMiB > m_vramBudgetMiB)
        ? (m_vramUsedMiB - m_vramBudgetMiB)
        : 0.0;
    snap.benchState = m_benchState;
    snap.benchCountdownRemainingSec = m_benchCountdownRemainingSec;
    snap.benchElapsedSec = m_benchElapsedSec;
    snap.benchDurationSec = m_benchDurationSec;

    if (m_benchState == BenchmarkState::Idle) {
        const int64_t saveQpc = m_lastSaveQpc.load(std::memory_order_acquire);
        if (saveQpc != 0) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            const double ageSec = static_cast<double>(now.QuadPart - saveQpc) / static_cast<double>(m_qpcFreq);
            snap.recentlySaved = (ageSec >= 0.0 && ageSec < kSavedBadgeDurationSec);
        }
    }

    return snap;
}

float Telemetry::GetRecentFrameTimeMs(size_t indexFromOldest, size_t windowSize) const {
    if (m_ringCount == 0 || windowSize == 0) {
        return 0.0f;
    }
    const size_t count = std::min(m_ringCount, windowSize);
    if (indexFromOldest >= count) {
        return 0.0f;
    }
    const size_t oldestInWindow = (m_ringHead + kRingCapacity - count) % kRingCapacity;
    const size_t idx = (oldestInWindow + indexFromOldest) % kRingCapacity;
    return m_ring[idx];
}

} // namespace fb
