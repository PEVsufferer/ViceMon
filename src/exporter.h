// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fb {

struct FrameRecord {
    double timeInSeconds = 0.0;
    float msBetweenPresents = 0.0f;
    float msBetweenDisplayChange = 0.0f;
    float msInPresentApi = 0.0f;
    float msRenderPresentLatency = 0.0f;
    float msUntilDisplayed = 0.0f;
    float renderQueueDepth = 0.0f;
    float localVramMB = 0.0f;
    uint64_t flipToken = 0;
    uint32_t syncInterval = 0;
    uint32_t presentFlags = 0;
    bool allowsTearing = false;
    bool isFlipOrFullscreen = true;
    bool dropped = false;
};

struct ExportMetadata {
    std::string application;
    std::string buildTag = "untagged";
    std::string gpu;
    std::string hostGpuDriver;
    std::string hostCpu;
    uint64_t hostRamMB = 0;
    std::string hostOs;
    std::string resolution;
    std::string runtime = "DX12";
    uint32_t processId = 0;
    uint64_t swapChainAddress = 0;
    bool allowsTearing = false;
    bool isFlipOrFullscreen = true;
    uint32_t configuredDurationSec = 60;
    double vramBudgetMB = 0.0;
};

/// Writes FrameView-compatible per-frame CSV, append-only summary CSV, and chart-ready JSON.
bool WriteFrameViewExport(
    const std::filesystem::path& outputRootDir,
    const ExportMetadata& meta,
    const std::vector<FrameRecord>& frames,
    std::string* outStatus);

} // namespace fb
