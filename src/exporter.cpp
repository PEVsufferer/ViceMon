// SPDX-License-Identifier: GPL-3.0-or-later
#include "exporter.h"

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace fb {

namespace {

double SanitizeFinite(double value, double minValue = 0.0) {
    if (!std::isfinite(value)) {
        return 0.0;
    }
    return value < minValue ? minValue : value;
}

float SanitizeFiniteF(float value, float minValue = 0.0f) {
    if (!std::isfinite(value)) {
        return 0.0f;
    }
    return value < minValue ? minValue : value;
}

double ComputePercentileMs(std::vector<float>& scratch, double quantile) {
    if (scratch.empty()) {
        return 0.0;
    }
    const size_t n = scratch.size();
    const size_t idx = std::min(n - 1, static_cast<size_t>(std::floor(quantile * static_cast<double>(n - 1))));
    std::nth_element(scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(idx), scratch.end());
    return SanitizeFinite(static_cast<double>(scratch[idx]));
}

constexpr const char* kFrameViewLogHeader =
    "Application,GPU,CPU,Resolution,Runtime,AllowsTearing,ProcessID,SwapChainAddress,SyncInterval,"
    "PresentFlags,PresentMode,Dropped,FlipToken,TimeInSeconds,MsBetweenSimulationStart,MsBetweenPresents,"
    "MsBetweenDisplayChange,MsFlipDelay,MsInPresentAPI,MsRenderPresentLatency,MsUntilDisplayed,"
    "Render Queue Depth,MsPCLatency,Frame Gen Multiplier,GPU0Clk(MHz),GPU0MemClk(MHz),GPU0Util(%),"
    "GPU0Temp(C),GPU1Clk(MHz),GPU1MemClk(MHz),GPU1Util(%),GPU1Temp(C),PCAT Power Total(W),"
    "Perf/W Total(F/J) (PCAT),Perf/W Total(F/J) (API),Perf/W GPUOnly(F/J) (API),"
    "Perf/W Total-USBC(F/J) (API),GPUOnlyPwr(W) (API),NV-Total-USBCPwr(W) (API),NV Pwr(W) (API),"
    "AMDPwr(W) (API),CPUClk(MHz),CPUUtil(%),CPU Package Temp(C),CPU Package Power(W),CPU TDP (W),"
    "CPUCoreUtil%[ 0],CPUCoreUtil%[ 1],CPUCoreUtil%[ 2],CPUCoreUtil%[ 3],CPUCoreUtil%[ 4],"
    "CPUCoreUtil%[ 5],CPUCoreUtil%[ 6],CPUCoreUtil%[ 7],CPUCoreUtil%[ 8],CPUCoreUtil%[ 9],"
    "CPUCoreUtil%[10],CPUCoreUtil%[11],CPUCoreUtil%[12],CPUCoreUtil%[13],CPUCoreUtil%[14],"
    "CPUCoreUtil%[15],CPUCoreUtil%[16],CPUCoreUtil%[17],CPUCoreUtil%[18],CPUCoreUtil%[19],"
    "CPUCoreUtil%[20],CPUCoreUtil%[21],CPUCoreUtil%[22],CPUCoreUtil%[23],CPUCoreUtil%[24],"
    "CPUCoreUtil%[25],CPUCoreUtil%[26],CPUCoreUtil%[27],CPUCoreUtil%[28],CPUCoreUtil%[29],"
    "CPUCoreUtil%[30],CPUCoreUtil%[31],CPUCoreUtil%[32],CPUCoreUtil%[33],CPUCoreUtil%[34],"
    "CPUCoreUtil%[35],CPUCoreUtil%[36],CPUCoreUtil%[37],CPUCoreUtil%[38],CPUCoreUtil%[39],"
    "CPUCoreUtil%[40],CPUCoreUtil%[41],CPUCoreUtil%[42],CPUCoreUtil%[43],CPUCoreUtil%[44],"
    "CPUCoreUtil%[45],CPUCoreUtil%[46],CPUCoreUtil%[47],CPUCoreUtil%[48],CPUCoreUtil%[49],"
    "CPUCoreUtil%[50],CPUCoreUtil%[51],CPUCoreUtil%[52],CPUCoreUtil%[53],CPUCoreUtil%[54],"
    "CPUCoreUtil%[55],CPUCoreUtil%[56],CPUCoreUtil%[57],CPUCoreUtil%[58],CPUCoreUtil%[59],"
    "CPUCoreUtil%[60],CPUCoreUtil%[61],CPUCoreUtil%[62],CPUCoreUtil%[63],"
    "Current Battery Capacity(Wh),Total Battery Capacity(Wh),Battery Percentage,Battery Drain Rate(W)";

constexpr size_t CountCsvColumns(const char* header) {
    if (!header || *header == '\0') {
        return 0;
    }
    size_t count = 1;
    for (const char* p = header; *p != '\0'; ++p) {
        if (*p == ',') {
            ++count;
        }
    }
    return count;
}

static_assert(CountCsvColumns(kFrameViewLogHeader) == 114, "FrameView header must contain exactly 114 columns");

std::string SanitizeExeFileName(const std::string& appName) {
    std::string stem = appName;
    const size_t slashPos = stem.find_last_of("\\/");
    if (slashPos != std::string::npos) {
        stem = stem.substr(slashPos + 1);
    }

    std::string clean;
    clean.reserve(stem.size());
    for (char ch : stem) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (std::isalnum(u) || ch == '_' || ch == '-' || ch == '.') {
            clean.push_back(ch);
        } else if (ch == ' ') {
            clean.push_back('_');
        }
    }
    if (clean.empty()) {
        clean = "App.exe";
    }
    return clean;
}

std::string EscapeCsvField(const std::string& s) {
    if (s.find_first_of(",\"\r\n") == std::string::npos) {
        return s;
    }
    std::string out = "\"";
    for (char ch : s) {
        if (ch == '"') {
            out += "\"\"";
        } else {
            out.push_back(ch);
        }
    }
    out.push_back('"');
    return out;
}

std::string EscapeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buf[8]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    return out;
}

} // namespace

bool WriteFrameViewExport(
    const std::filesystem::path& outputRootDir,
    const ExportMetadata& meta,
    const std::vector<FrameRecord>& frames,
    std::string* outStatus) {

    SYSTEMTIME st{};
    GetLocalTime(&st);

    char fileTimestampTag[32]{};
    std::snprintf(
        fileTimestampTag,
        sizeof(fileTimestampTag),
        "%04u_%02u_%02uT%02u%02u%02u",
        st.wYear,
        st.wMonth,
        st.wDay,
        st.wHour,
        st.wMinute,
        st.wSecond);

    char isoTimestamp[40]{};
    std::snprintf(
        isoTimestamp,
        sizeof(isoTimestamp),
        "%04u-%02u-%02uT%02u:%02u:%02u",
        st.wYear,
        st.wMonth,
        st.wDay,
        st.wHour,
        st.wMinute,
        st.wSecond);

    std::filesystem::path rootDir = outputRootDir;
    if (rootDir.empty()) {
        HMODULE selfMod = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&WriteFrameViewExport),
                &selfMod) &&
            selfMod) {
            std::vector<wchar_t> modPath(MAX_PATH);
            for (;;) {
                const DWORD len = GetModuleFileNameW(selfMod, modPath.data(), static_cast<DWORD>(modPath.size()));
                if (len == 0 || modPath.size() >= 32768) {
                    break;
                }
                if (len < modPath.size() - 1) {
                    rootDir = std::filesystem::path(modPath.data(), modPath.data() + len).parent_path().lexically_normal();
                    break;
                }
                modPath.resize(modPath.size() * 2);
            }
        }
    }

    const std::filesystem::path benchDir = rootDir / L"ViceMon";
    std::error_code ec;
    std::filesystem::create_directories(benchDir, ec);
    if (ec) {
        if (outStatus) {
            *outStatus = "Export error: cannot create ViceMon folder";
        }
        return false;
    }

    const std::string appName = meta.application.empty() ? "Unknown.exe" : meta.application;
    const std::string buildTagStr = meta.buildTag.empty() ? "untagged" : meta.buildTag;
    const std::string gpuName = meta.gpu.empty() ? "Unknown GPU" : meta.gpu;
    const std::string gpuDriverStr = meta.hostGpuDriver.empty() ? "Unknown" : meta.hostGpuDriver;
    const std::string cpuStr = meta.hostCpu.empty() ? "Unknown CPU" : meta.hostCpu;
    const std::string osStr = meta.hostOs.empty() ? "Windows" : meta.hostOs;
    const std::string resStr = meta.resolution.empty() ? "0x0" : meta.resolution;
    const std::string runtimeStr = meta.runtime.empty() ? "DX12" : meta.runtime;
    const std::string exeTag = SanitizeExeFileName(appName);

    const std::string baseName = "FrameView_" + exeTag + "_" + fileTimestampTag;
    const std::string csvLogFile = baseName + "_Log.csv";
    const std::filesystem::path logCsvPath = benchDir / csvLogFile;
    const std::filesystem::path summaryCsvPath = benchDir / "ViceMon_FrameView_Summary.csv";
    const std::filesystem::path jsonPath = benchDir / (baseName + "_Summary.json");

    // Compute per-frame HitchFlag using a 30-frame prior rolling average baseline (> 2.0x rolling average)
    constexpr size_t kHitchBaselineWindow = 30;
    constexpr size_t kHitchMinBaselineFrames = 15;
    constexpr double kHitchMultiplier = 2.0;

    const size_t n = frames.size();
    std::vector<uint8_t> hitchFlags(n, 0);

    uint64_t hitchCount = 0;
    double maxHitchMs = 0.0;
    double stutterTimeMs = 0.0;
    double presentApiTotalMs = 0.0;
    double totalMs = 0.0;
    double minFrameMs = 0.0;
    bool hasMinFrame = false;
    double maxFrameMs = 0.0;
    double vramPeakMB = 0.0;

    std::vector<float> sanitizedFrameTimes(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        sanitizedFrameTimes[i] = SanitizeFiniteF(frames[i].msBetweenPresents);
    }

    std::vector<float> frameTimes;
    frameTimes.reserve(n);

    for (size_t i = 0; i < n; ++i) {
        const double ft = static_cast<double>(sanitizedFrameTimes[i]);
        const size_t priorCount = std::min(i, kHitchBaselineWindow);
        if (priorCount >= kHitchMinBaselineFrames) {
            double baselineSum = 0.0;
            for (size_t k = i - priorCount; k < i; ++k) {
                baselineSum += static_cast<double>(sanitizedFrameTimes[k]);
            }
            const double rollingAvgMs = SanitizeFinite(baselineSum / static_cast<double>(priorCount));
            if (rollingAvgMs > 0.001 && ft > kHitchMultiplier * rollingAvgMs) {
                hitchFlags[i] = 1;
                ++hitchCount;
                maxHitchMs = std::max(maxHitchMs, ft);
                stutterTimeMs += std::max(0.0, ft - rollingAvgMs);
            }
        }

        presentApiTotalMs += SanitizeFinite(static_cast<double>(frames[i].msInPresentApi));
        totalMs += ft;
        minFrameMs = hasMinFrame ? std::min(minFrameMs, ft) : ft;
        hasMinFrame = true;
        maxFrameMs = std::max(maxFrameMs, ft);
        vramPeakMB = std::max(vramPeakMB, SanitizeFinite(static_cast<double>(frames[i].localVramMB)));
        frameTimes.push_back(sanitizedFrameTimes[i]);
    }

    const double actualDurationSec = n > 0 ? SanitizeFinite(frames.back().timeInSeconds) : 0.0;
    const double avgFrameMs = n > 0 ? SanitizeFinite(totalMs / static_cast<double>(n)) : 0.0;
    const double msInPresentApiAvg = n > 0 ? SanitizeFinite(presentApiTotalMs / static_cast<double>(n)) : 0.0;
    const double stutterTimePercent = totalMs > 0.0
        ? std::clamp(SanitizeFinite(stutterTimeMs * 100.0 / totalMs), 0.0, 100.0)
        : 0.0;
    const double avgFps = totalMs > 0.0 ? SanitizeFinite(static_cast<double>(n) * 1000.0 / totalMs) : 0.0;
    const double minFps = maxFrameMs > 0.001 ? SanitizeFinite(1000.0 / maxFrameMs) : 0.0;
    const double maxFps = minFrameMs > 0.001 ? SanitizeFinite(1000.0 / minFrameMs) : 0.0;

    double jitterSqSum = 0.0;
    for (float ft : frameTimes) {
        const double diff = static_cast<double>(ft) - avgFrameMs;
        jitterSqSum += diff * diff;
    }
    const double jitterStdDevMs = n > 0 ? SanitizeFinite(std::sqrt(std::max(0.0, jitterSqSum / static_cast<double>(n)))) : 0.0;

    const double p99Ms = SanitizeFinite(ComputePercentileMs(frameTimes, 0.99));
    const double p999Ms = SanitizeFinite(ComputePercentileMs(frameTimes, 0.999));
    const double fps1PctLow = p99Ms > 0.001 ? SanitizeFinite(1000.0 / p99Ms) : 0.0;
    const double fps01PctLow = p999Ms > 0.001 ? SanitizeFinite(1000.0 / p999Ms) : 0.0;
    maxHitchMs = SanitizeFinite(maxHitchMs);
    vramPeakMB = SanitizeFinite(vramPeakMB);
    totalMs = SanitizeFinite(totalMs);
    const double vramBudgetMB = SanitizeFinite(meta.vramBudgetMB);
    const bool vramSpillover = (vramBudgetMB > 0.0 && vramPeakMB > vramBudgetMB);

    // 1. Write FrameView-compatible per-frame Log CSV
    {
        std::ofstream csv(logCsvPath, std::ios::binary | std::ios::trunc);
        if (!csv.is_open()) {
            if (outStatus) {
                *outStatus = "Export error: failed writing FrameView Log CSV";
            }
            return false;
        }

        const std::string escApp = EscapeCsvField(appName);
        const std::string escGpu = EscapeCsvField(gpuName);
        const std::string escCpu = EscapeCsvField(cpuStr);
        const std::string escRes = EscapeCsvField(resStr);
        const std::string escRuntime = EscapeCsvField(runtimeStr);

        char swapChainAddrBuf[32]{};
        std::snprintf(
            swapChainAddrBuf,
            sizeof(swapChainAddrBuf),
            "0x%016llX",
            static_cast<unsigned long long>(meta.swapChainAddress));
        const std::string swapChainAddrStr(swapChainAddrBuf);

        std::string trailingNaFields;
        trailingNaFields.reserve(90 * 3);
        for (int col = 0; col < 90; ++col) {
            trailingNaFields += ",NA";
        }

        csv << kFrameViewLogHeader << '\n';
        csv << std::fixed;
        for (size_t i = 0; i < n; ++i) {
            const FrameRecord& fr = frames[i];
            const char* presentModeStr = (fr.allowsTearing || fr.isFlipOrFullscreen)
                ? "Hardware: Independent Flip"
                : "Composed: Flip";
            const uint64_t flipTokenVal = (fr.flipToken > 0) ? fr.flipToken : static_cast<uint64_t>(i + 1);

            csv << escApp << ','
                << escGpu << ','
                << escCpu << ','
                << escRes << ','
                << escRuntime << ','
                << (fr.allowsTearing ? 1 : 0) << ','
                << meta.processId << ','
                << swapChainAddrStr << ','
                << fr.syncInterval << ','
                << fr.presentFlags << ','
                << presentModeStr << ','
                << (fr.dropped ? 1 : 0) << ','
                << flipTokenVal << ','
                << std::setprecision(6) << SanitizeFinite(fr.timeInSeconds) << ','
                << "NA" << ','
                << std::setprecision(3) << SanitizeFiniteF(fr.msBetweenPresents) << ','
                << std::setprecision(3) << SanitizeFiniteF(fr.msBetweenDisplayChange) << ','
                << "0.000" << ','
                << std::setprecision(3) << SanitizeFiniteF(fr.msInPresentApi) << ','
                << std::setprecision(3) << SanitizeFiniteF(fr.msRenderPresentLatency) << ','
                << std::setprecision(3) << SanitizeFiniteF(fr.msUntilDisplayed) << ','
                << std::setprecision(3) << SanitizeFiniteF(fr.renderQueueDepth) << ','
                << "NA" << ','
                << 0
                << trailingNaFields << '\n';
        }
    }

    // 2. Append row to ViceMon_FrameView_Summary.csv
    {
        std::error_code szEc;
        const bool needHeader =
            !std::filesystem::exists(summaryCsvPath, szEc) ||
            std::filesystem::file_size(summaryCsvPath, szEc) == 0;

        std::ofstream sumCsv(summaryCsvPath, std::ios::binary | std::ios::app);
        if (sumCsv.is_open()) {
            if (needHeader) {
                sumCsv << "Timestamp,Application,BuildTag,Log Name,GPU0,GPU Driver,CPU,RAM (MB),OS,"
                          "Resolution,Runtime,Avg FPS,Min FPS,Max FPS,1% Low FPS,0.1% Low FPS,"
                          "Jitter StdDev (ms),Hitch Count,Max Hitch (ms),Stutter Time (%),"
                          "Peak VRAM (MB),VRAM Budget (MB),Time (ms)\n";
            }
            sumCsv << std::fixed << std::setprecision(2)
                   << EscapeCsvField(isoTimestamp) << ','
                   << EscapeCsvField(appName) << ','
                   << EscapeCsvField(buildTagStr) << ','
                   << EscapeCsvField(csvLogFile) << ','
                   << EscapeCsvField(gpuName) << ','
                   << EscapeCsvField(gpuDriverStr) << ','
                   << EscapeCsvField(cpuStr) << ','
                   << meta.hostRamMB << ','
                   << EscapeCsvField(osStr) << ','
                   << EscapeCsvField(resStr) << ','
                   << EscapeCsvField(runtimeStr) << ','
                   << avgFps << ','
                   << minFps << ','
                   << maxFps << ','
                   << fps1PctLow << ','
                   << fps01PctLow << ','
                   << std::setprecision(3) << jitterStdDevMs << ','
                   << hitchCount << ','
                   << std::setprecision(3) << maxHitchMs << ','
                   << std::setprecision(3) << stutterTimePercent << ','
                   << std::setprecision(2) << vramPeakMB << ','
                   << std::setprecision(2) << vramBudgetMB << ','
                   << std::setprecision(2) << totalMs << '\n';
        }
    }

    // 3. Build 120-sample peak-preserving frametime_trace_ms and write JSON
    constexpr size_t kTraceBuckets = 120;
    std::vector<float> trace;
    if (n <= kTraceBuckets) {
        trace.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            trace.push_back(sanitizedFrameTimes[i]);
        }
    } else {
        trace.reserve(kTraceBuckets);
        for (size_t b = 0; b < kTraceBuckets; ++b) {
            const size_t start = (b * n) / kTraceBuckets;
            const size_t end = std::max(start + 1, ((b + 1) * n) / kTraceBuckets);
            double sum = 0.0;
            float bucketMax = 0.0f;
            bool hasHitch = false;
            for (size_t idx = start; idx < end && idx < n; ++idx) {
                const float ft = sanitizedFrameTimes[idx];
                sum += static_cast<double>(ft);
                bucketMax = std::max(bucketMax, ft);
                if (hitchFlags[idx] != 0) {
                    hasHitch = true;
                }
            }
            const double count = static_cast<double>(std::min(end, n) - start);
            trace.push_back(SanitizeFiniteF(hasHitch ? bucketMax : static_cast<float>(sum / std::max(1.0, count))));
        }
    }

    {
        std::ofstream json(jsonPath, std::ios::binary | std::ios::trunc);
        if (json.is_open()) {
            json << std::fixed << std::setprecision(3);
            json << "{\n"
                 << "  \"timestamp\": \"" << EscapeJsonString(isoTimestamp) << "\",\n"
                 << "  \"application\": \"" << EscapeJsonString(appName) << "\",\n"
                 << "  \"build_tag\": \"" << EscapeJsonString(buildTagStr) << "\",\n"
                 << "  \"gpu\": \"" << EscapeJsonString(gpuName) << "\",\n"
                 << "  \"host\": {\n"
                 << "    \"cpu\": \"" << EscapeJsonString(cpuStr) << "\",\n"
                 << "    \"ram_mb\": " << meta.hostRamMB << ",\n"
                 << "    \"gpu_driver\": \"" << EscapeJsonString(gpuDriverStr) << "\",\n"
                 << "    \"os\": \"" << EscapeJsonString(osStr) << "\"\n"
                 << "  },\n"
                 << "  \"resolution\": \"" << EscapeJsonString(resStr) << "\",\n"
                 << "  \"tearing\": " << (meta.allowsTearing ? "true" : "false") << ",\n"
                 << "  \"duration_sec\": " << actualDurationSec << ",\n"
                 << "  \"frame_count\": " << n << ",\n"
                 << "  \"avg_fps\": " << avgFps << ",\n"
                 << "  \"min_fps\": " << minFps << ",\n"
                 << "  \"max_fps\": " << maxFps << ",\n"
                 << "  \"fps_1_percent_low\": " << fps1PctLow << ",\n"
                 << "  \"fps_0_1_percent_low\": " << fps01PctLow << ",\n"
                 << "  \"frametime_avg_ms\": " << avgFrameMs << ",\n"
                 << "  \"frametime_p99_ms\": " << p99Ms << ",\n"
                 << "  \"frametime_p99_9_ms\": " << p999Ms << ",\n"
                 << "  \"jitter_stddev_ms\": " << jitterStdDevMs << ",\n"
                 << "  \"ms_in_present_api_avg\": " << msInPresentApiAvg << ",\n"
                 << "  \"hitch_count\": " << hitchCount << ",\n"
                 << "  \"stutter_time_percent\": " << stutterTimePercent << ",\n"
                 << "  \"max_hitch_ms\": " << maxHitchMs << ",\n"
                 << "  \"vram_peak_local_mb\": " << vramPeakMB << ",\n"
                 << "  \"vram_budget_mb\": " << vramBudgetMB << ",\n"
                 << "  \"vram_spillover\": " << (vramSpillover ? "true" : "false") << ",\n"
                 << "  \"csv_log_file\": \"" << EscapeJsonString(csvLogFile) << "\",\n"
                 << "  \"frametime_trace_ms\": [";
            json << std::setprecision(2);
            for (size_t i = 0; i < trace.size(); ++i) {
                if (i > 0) {
                    json << ',';
                }
                json << SanitizeFiniteF(trace[i]);
            }
            json << "]\n"
                 << "}\n";
        }
    }

    if (outStatus) {
        *outStatus = "Saved: ViceMon\\" + csvLogFile;
    }
    return true;
}

} // namespace fb
