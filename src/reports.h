#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fb::launcher {

struct BenchmarkReport {
    std::filesystem::path jsonPath;
    std::filesystem::path csvPath;
    std::string timestamp;
    std::string displayTimestamp;
    std::string application;
    std::string buildTag = "untagged";
    std::string gpu;
    std::string hostCpu;
    uint64_t hostRamMB = 0;
    std::string hostGpuDriver;
    std::string hostOs;
    std::string resolution;
    std::string csvLogFile;
    bool tearing = false;
    bool vramSpillover = false;
    double durationSec = 0.0;
    uint64_t frameCount = 0;
    double avgFps = 0.0;
    double minFps = 0.0;
    double maxFps = 0.0;
    double fps1PctLow = 0.0;
    double fps01PctLow = 0.0;
    double frametimeAvgMs = 0.0;
    double frametimeP99Ms = 0.0;
    double frametimeP999Ms = 0.0;
    double jitterStdDevMs = 0.0;
    double msInPresentApiAvg = 0.0;
    double stutterTimePercent = 0.0;
    uint64_t hitchCount = 0;
    double maxHitchMs = 0.0;
    double vramPeakLocalMB = 0.0;
    double vramBudgetMB = 0.0;
    std::vector<float> frametimeTraceMs;
    std::filesystem::file_time_type lastWriteTime{};
};

std::vector<BenchmarkReport> LoadReportsFromDirectory(const std::filesystem::path& reportsDir);
bool DeleteReportFiles(const BenchmarkReport& report, std::string& outError);

} // namespace fb::launcher
