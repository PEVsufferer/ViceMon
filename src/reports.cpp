#include "reports.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace fb::launcher {

namespace {

void SkipWs(const std::string& s, size_t& pos) {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) {
        ++pos;
    }
}

bool ParseJsonString(const std::string& s, size_t& pos, std::string& out) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '"') {
        return false;
    }
    ++pos;
    out.clear();
    while (pos < s.size()) {
        const char ch = s[pos++];
        if (ch == '"') {
            return true;
        }
        if (ch == '\\' && pos < s.size()) {
            const char esc = s[pos++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(ch);
        }
    }
    return false;
}

bool FindJsonKeyValuePos(const std::string& json, const char* key, size_t& outValPos) {
    const std::string quotedKey = std::string("\"") + key + "\"";
    size_t searchPos = 0;
    while (searchPos < json.size()) {
        const size_t found = json.find(quotedKey, searchPos);
        if (found == std::string::npos) {
            return false;
        }
        size_t pos = found + quotedKey.size();
        SkipWs(json, pos);
        if (pos < json.size() && json[pos] == ':') {
            ++pos;
            SkipWs(json, pos);
            outValPos = pos;
            return true;
        }
        searchPos = found + quotedKey.size();
    }
    return false;
}

bool ReadJsonStringField(const std::string& json, const char* key, std::string& out) {
    size_t pos = 0;
    if (!FindJsonKeyValuePos(json, key, pos)) {
        return false;
    }
    return ParseJsonString(json, pos, out);
}

bool ReadJsonNumberField(const std::string& json, const char* key, double& out) {
    size_t pos = 0;
    if (!FindJsonKeyValuePos(json, key, pos)) {
        return false;
    }
    const char* start = json.c_str() + pos;
    char* endPtr = nullptr;
    const double val = std::strtod(start, &endPtr);
    if (endPtr == start) {
        return false;
    }
    out = val;
    return true;
}

bool ReadJsonBoolField(const std::string& json, const char* key, bool& out) {
    size_t pos = 0;
    if (!FindJsonKeyValuePos(json, key, pos)) {
        return false;
    }
    if (json.compare(pos, 4, "true") == 0) {
        out = true;
        return true;
    }
    if (json.compare(pos, 5, "false") == 0) {
        out = false;
        return true;
    }
    return false;
}

void ReadJsonFloatArrayField(const std::string& json, const char* key, std::vector<float>& out) {
    out.clear();
    size_t pos = 0;
    if (!FindJsonKeyValuePos(json, key, pos) || pos >= json.size() || json[pos] != '[') {
        return;
    }
    ++pos;
    while (pos < json.size()) {
        SkipWs(json, pos);
        if (pos >= json.size() || json[pos] == ']') {
            break;
        }
        const char* start = json.c_str() + pos;
        char* endPtr = nullptr;
        const float val = std::strtof(start, &endPtr);
        if (endPtr == start) {
            break;
        }
        out.push_back(val);
        pos = static_cast<size_t>(endPtr - json.c_str());
        SkipWs(json, pos);
        if (pos < json.size() && json[pos] == ',') {
            ++pos;
        }
    }
}

std::string FormatDisplayTimestamp(const std::string& iso) {
    // "2026-12-08T16:14:22" -> "2026-12-08 16:14"
    if (iso.size() >= 16) {
        std::string out = iso.substr(0, 16);
        if (out[10] == 'T') {
            out[10] = ' ';
        }
        return out;
    }
    return iso;
}

bool ParseReportJsonFile(const std::filesystem::path& jsonPath, BenchmarkReport& out) {
    std::ifstream in(jsonPath, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }

    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    if (text.empty()) {
        return false;
    }

    out = BenchmarkReport{};
    out.jsonPath = jsonPath;
    std::error_code ec;
    out.lastWriteTime = std::filesystem::last_write_time(jsonPath, ec);

    ReadJsonStringField(text, "timestamp", out.timestamp);
    out.displayTimestamp = FormatDisplayTimestamp(out.timestamp);

    if (!ReadJsonStringField(text, "application", out.application) || out.application.empty()) {
        out.application = jsonPath.stem().string();
    }
    if (!ReadJsonStringField(text, "build_tag", out.buildTag) || out.buildTag.empty()) {
        out.buildTag = "untagged";
    }
    if (!ReadJsonStringField(text, "gpu", out.gpu) || out.gpu.empty()) {
        out.gpu = "DXGI Adapter";
    }
    ReadJsonStringField(text, "cpu", out.hostCpu);
    ReadJsonStringField(text, "gpu_driver", out.hostGpuDriver);
    ReadJsonStringField(text, "os", out.hostOs);
    if (!ReadJsonStringField(text, "resolution", out.resolution) || out.resolution.empty()) {
        out.resolution = "N/A";
    }

    if (!ReadJsonStringField(text, "csv_log_file", out.csvLogFile)) {
        ReadJsonStringField(text, "csv_file", out.csvLogFile);
    }
    if (!out.csvLogFile.empty()) {
        out.csvPath = jsonPath.parent_path() / out.csvLogFile;
    } else {
        out.csvPath = jsonPath;
        out.csvPath.replace_extension(".csv");
    }

    ReadJsonBoolField(text, "tearing", out.tearing);
    if (!ReadJsonBoolField(text, "vram_spillover", out.vramSpillover)) {
        ReadJsonBoolField(text, "vram_spillover_detected", out.vramSpillover);
    }

    if (!ReadJsonNumberField(text, "duration_sec", out.durationSec)) {
        ReadJsonNumberField(text, "actual_duration_sec", out.durationSec);
    }

    double num = 0.0;
    if (ReadJsonNumberField(text, "ram_mb", num)) {
        out.hostRamMB = static_cast<uint64_t>(std::max(0.0, num));
    }
    if (ReadJsonNumberField(text, "frame_count", num) || ReadJsonNumberField(text, "total_frames", num)) {
        out.frameCount = static_cast<uint64_t>(std::max(0.0, num));
    }
    ReadJsonNumberField(text, "avg_fps", out.avgFps);
    ReadJsonNumberField(text, "min_fps", out.minFps);
    ReadJsonNumberField(text, "max_fps", out.maxFps);

    if (!ReadJsonNumberField(text, "fps_1_percent_low", out.fps1PctLow)) {
        ReadJsonNumberField(text, "one_percent_low_fps", out.fps1PctLow);
    }
    if (!ReadJsonNumberField(text, "fps_0_1_percent_low", out.fps01PctLow)) {
        ReadJsonNumberField(text, "point_one_percent_low_fps", out.fps01PctLow);
    }

    if (!ReadJsonNumberField(text, "frametime_avg_ms", out.frametimeAvgMs)) {
        ReadJsonNumberField(text, "avg_frame_time_ms", out.frametimeAvgMs);
    }
    if (!ReadJsonNumberField(text, "frametime_p99_ms", out.frametimeP99Ms)) {
        ReadJsonNumberField(text, "p99_frame_time_ms", out.frametimeP99Ms);
    }
    if (!ReadJsonNumberField(text, "frametime_p99_9_ms", out.frametimeP999Ms)) {
        ReadJsonNumberField(text, "p999_frame_time_ms", out.frametimeP999Ms);
    }
    if (!ReadJsonNumberField(text, "jitter_stddev_ms", out.jitterStdDevMs)) {
        ReadJsonNumberField(text, "jitter_ms", out.jitterStdDevMs);
    }
    ReadJsonNumberField(text, "ms_in_present_api_avg", out.msInPresentApiAvg);
    ReadJsonNumberField(text, "stutter_time_percent", out.stutterTimePercent);

    if (ReadJsonNumberField(text, "hitch_count", num) || ReadJsonNumberField(text, "hitch_count_gt_50ms", num)) {
        out.hitchCount = static_cast<uint64_t>(std::max(0.0, num));
    }
    if (!ReadJsonNumberField(text, "max_hitch_ms", out.maxHitchMs)) {
        ReadJsonNumberField(text, "max_frame_time_ms", out.maxHitchMs);
    }

    if (!ReadJsonNumberField(text, "vram_peak_local_mb", out.vramPeakLocalMB)) {
        ReadJsonNumberField(text, "vram_peak_mib", out.vramPeakLocalMB);
    }
    if (!ReadJsonNumberField(text, "vram_budget_mb", out.vramBudgetMB)) {
        ReadJsonNumberField(text, "vram_budget_mib", out.vramBudgetMB);
    }

    ReadJsonFloatArrayField(text, "frametime_trace_ms", out.frametimeTraceMs);
    return true;
}

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::vector<std::string> SplitCsvLine(const std::string& line) {
    std::vector<std::string> fields;
    std::string cur;
    bool inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (inQuotes) {
            if (ch == '"') {
                if ((i + 1) < line.size() && line[i + 1] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                cur.push_back(ch);
            }
        } else {
            if (ch == '"') {
                inQuotes = true;
            } else if (ch == ',') {
                fields.push_back(std::move(cur));
                cur.clear();
            } else if (ch != '\r') {
                cur.push_back(ch);
            }
        }
    }
    fields.push_back(std::move(cur));
    return fields;
}

bool TryParseDouble(const std::string& s, double& out) {
    if (s.empty() || s == "NA" || s == "na") {
        return false;
    }
    char* endPtr = nullptr;
    const double v = std::strtod(s.c_str(), &endPtr);
    if (endPtr == s.c_str() || !std::isfinite(v)) {
        return false;
    }
    out = v;
    return true;
}

struct SummaryRowMeta {
    std::string timestamp;
    std::string buildTag;
    std::string gpuDriver;
    std::string cpu;
    uint64_t ramMB = 0;
    std::string os;
    double vramPeakMB = 0.0;
    double vramBudgetMB = 0.0;
};

using SummaryMetaMap = std::unordered_map<std::string, SummaryRowMeta>;

SummaryMetaMap LoadSummaryCsvMetadata(const std::filesystem::path& summaryCsvPath) {
    SummaryMetaMap map;
    std::ifstream in(summaryCsvPath, std::ios::binary);
    if (!in.is_open()) {
        return map;
    }

    std::string headerLine;
    if (!std::getline(in, headerLine)) {
        return map;
    }
    const std::vector<std::string> headers = SplitCsvLine(headerLine);
    std::unordered_map<std::string, size_t> colIdx;
    for (size_t i = 0; i < headers.size(); ++i) {
        colIdx.emplace(ToLowerAscii(headers[i]), i);
    }

    auto findCol = [&](const char* name) -> size_t {
        const auto it = colIdx.find(name);
        return (it != colIdx.end()) ? it->second : static_cast<size_t>(-1);
    };

    const size_t cLogName = findCol("log name");
    if (cLogName == static_cast<size_t>(-1)) {
        return map;
    }
    const size_t cTimestamp = findCol("timestamp");
    const size_t cBuildTag = findCol("buildtag");
    const size_t cGpuDriver = findCol("gpu driver");
    const size_t cCpu = findCol("cpu");
    const size_t cRam = findCol("ram (mb)");
    const size_t cOs = findCol("os");
    const size_t cVramPeak = findCol("peak vram (mb)");
    const size_t cVramBudget = findCol("vram budget (mb)");

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const std::vector<std::string> cols = SplitCsvLine(line);
        if (cLogName >= cols.size() || cols[cLogName].empty()) {
            continue;
        }
        SummaryRowMeta meta{};
        if (cTimestamp < cols.size()) meta.timestamp = cols[cTimestamp];
        if (cBuildTag < cols.size()) meta.buildTag = cols[cBuildTag];
        if (cGpuDriver < cols.size()) meta.gpuDriver = cols[cGpuDriver];
        if (cCpu < cols.size()) meta.cpu = cols[cCpu];
        if (cRam < cols.size()) {
            double ram = 0.0;
            if (TryParseDouble(cols[cRam], ram) && ram > 0.0) {
                meta.ramMB = static_cast<uint64_t>(ram);
            }
        }
        if (cOs < cols.size()) meta.os = cols[cOs];
        if (cVramPeak < cols.size()) TryParseDouble(cols[cVramPeak], meta.vramPeakMB);
        if (cVramBudget < cols.size()) TryParseDouble(cols[cVramBudget], meta.vramBudgetMB);

        map[ToLowerAscii(cols[cLogName])] = std::move(meta);
    }
    return map;
}

std::string ExtractTimestampFromStem(const std::string& stem) {
    // Matches "..._YYYY_MM_DDTHHMMSS_Log"
    if (stem.size() < 21) {
        return {};
    }
    const size_t tagPos = stem.rfind("_Log");
    const size_t endPos = (tagPos == stem.size() - 4) ? tagPos : stem.size();
    if (endPos < 17) {
        return {};
    }
    const std::string ts = stem.substr(endPos - 17, 17);
    if (ts[4] == '_' && ts[7] == '_' && ts[10] == 'T') {
        return ts.substr(0, 4) + "-" + ts.substr(5, 2) + "-" + ts.substr(8, 2) +
            "T" + ts.substr(11, 2) + ":" + ts.substr(13, 2) + ":" + ts.substr(15, 2);
    }
    return {};
}

bool ParseLogCsvFile(
    const std::filesystem::path& csvPath,
    const SummaryMetaMap& summaryMap,
    BenchmarkReport& out) {
    std::ifstream in(csvPath, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }

    std::string headerLine;
    if (!std::getline(in, headerLine)) {
        return false;
    }
    const std::vector<std::string> headers = SplitCsvLine(headerLine);
    std::unordered_map<std::string, size_t> colIdx;
    for (size_t i = 0; i < headers.size(); ++i) {
        colIdx.emplace(ToLowerAscii(headers[i]), i);
    }

    auto findCol = [&](const char* name) -> size_t {
        const auto it = colIdx.find(name);
        return (it != colIdx.end()) ? it->second : static_cast<size_t>(-1);
    };

    const size_t cApp = findCol("application");
    const size_t cGpu = findCol("gpu");
    const size_t cCpu = findCol("cpu");
    const size_t cRes = findCol("resolution");
    const size_t cTear = findCol("allowstearing");
    const size_t cTime = findCol("timeinseconds");
    const size_t cMsPresents = findCol("msbetweenpresents");
    const size_t cMsPresentApi = findCol("msinpresentapi");
    const size_t cLocalVram = findCol("localvrammb");

    if (cMsPresents == static_cast<size_t>(-1)) {
        return false;
    }

    out = BenchmarkReport{};
    out.csvPath = csvPath;
    out.csvLogFile = csvPath.filename().string();
    std::error_code ec;
    out.lastWriteTime = std::filesystem::last_write_time(csvPath, ec);

    std::vector<float> frameTimes;
    double totalMs = 0.0;
    double minFrameMs = 0.0;
    bool hasMinFrame = false;
    double maxFrameMs = 0.0;
    double presentApiTotalMs = 0.0;
    size_t presentApiSamples = 0;
    double vramPeakMB = 0.0;
    double lastTimeSec = 0.0;
    bool parsedMetadataRow = false;

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const std::vector<std::string> cols = SplitCsvLine(line);
        if (!parsedMetadataRow) {
            parsedMetadataRow = true;
            if (cApp < cols.size() && !cols[cApp].empty()) out.application = cols[cApp];
            if (cGpu < cols.size() && !cols[cGpu].empty()) out.gpu = cols[cGpu];
            if (cCpu < cols.size() && !cols[cCpu].empty() && cols[cCpu] != "NA") out.hostCpu = cols[cCpu];
            if (cRes < cols.size() && !cols[cRes].empty()) out.resolution = cols[cRes];
            if (cTear < cols.size()) {
                double tearVal = 0.0;
                if (TryParseDouble(cols[cTear], tearVal)) {
                    out.tearing = (tearVal != 0.0);
                }
            }
        }

        double ftMs = 0.0;
        if (cMsPresents >= cols.size() || !TryParseDouble(cols[cMsPresents], ftMs) || ftMs <= 0.0) {
            continue;
        }

        const float ftF = static_cast<float>(ftMs);
        frameTimes.push_back(ftF);
        totalMs += ftMs;
        minFrameMs = hasMinFrame ? std::min(minFrameMs, ftMs) : ftMs;
        hasMinFrame = true;
        maxFrameMs = std::max(maxFrameMs, ftMs);

        if (cTime < cols.size()) {
            double tSec = 0.0;
            if (TryParseDouble(cols[cTime], tSec)) {
                lastTimeSec = std::max(lastTimeSec, tSec);
            }
        }
        if (cMsPresentApi < cols.size()) {
            double apiMs = 0.0;
            if (TryParseDouble(cols[cMsPresentApi], apiMs)) {
                presentApiTotalMs += apiMs;
                ++presentApiSamples;
            }
        }
        if (cLocalVram < cols.size()) {
            double vram = 0.0;
            if (TryParseDouble(cols[cLocalVram], vram)) {
                vramPeakMB = std::max(vramPeakMB, vram);
            }
        }
    }

    if (frameTimes.empty()) {
        return false;
    }

    constexpr size_t kHitchBaselineWindow = 30;
    constexpr size_t kHitchMinBaselineFrames = 15;
    constexpr double kHitchMultiplier = 2.0;

    const size_t n = frameTimes.size();
    std::vector<uint8_t> hitchFlags(n, 0);
    uint64_t hitchCount = 0;
    double maxHitchMs = 0.0;
    double stutterTimeMs = 0.0;

    for (size_t i = 0; i < n; ++i) {
        const double ft = static_cast<double>(frameTimes[i]);
        const size_t priorCount = std::min(i, kHitchBaselineWindow);
        if (priorCount >= kHitchMinBaselineFrames) {
            double baselineSum = 0.0;
            for (size_t k = i - priorCount; k < i; ++k) {
                baselineSum += static_cast<double>(frameTimes[k]);
            }
            const double rollingAvgMs = baselineSum / static_cast<double>(priorCount);
            if (rollingAvgMs > 0.001 && ft > kHitchMultiplier * rollingAvgMs) {
                hitchFlags[i] = 1;
                ++hitchCount;
                maxHitchMs = std::max(maxHitchMs, ft);
                stutterTimeMs += std::max(0.0, ft - rollingAvgMs);
            }
        }
    }

    std::vector<float> sorted = frameTimes;
    auto percentile = [&](double q) -> double {
        const size_t idx = std::min(n - 1, static_cast<size_t>(std::floor(q * static_cast<double>(n - 1))));
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(idx), sorted.end());
        return static_cast<double>(sorted[idx]);
    };

    const double avgMs = totalMs / static_cast<double>(n);
    double sqSum = 0.0;
    for (float ft : frameTimes) {
        const double diff = static_cast<double>(ft) - avgMs;
        sqSum += diff * diff;
    }

    const double p99Ms = percentile(0.99);
    const double p999Ms = percentile(0.999);

    out.frameCount = static_cast<uint64_t>(n);
    out.durationSec = (lastTimeSec > 0.0) ? lastTimeSec : (totalMs / 1000.0);
    out.avgFps = totalMs > 0.0 ? (static_cast<double>(n) * 1000.0 / totalMs) : 0.0;
    out.minFps = maxFrameMs > 0.001 ? (1000.0 / maxFrameMs) : 0.0;
    out.maxFps = minFrameMs > 0.001 ? (1000.0 / minFrameMs) : 0.0;
    out.fps1PctLow = p99Ms > 0.001 ? (1000.0 / p99Ms) : 0.0;
    out.fps01PctLow = p999Ms > 0.001 ? (1000.0 / p999Ms) : 0.0;
    out.frametimeAvgMs = avgMs;
    out.frametimeP99Ms = p99Ms;
    out.frametimeP999Ms = p999Ms;
    out.jitterStdDevMs = std::sqrt(std::max(0.0, sqSum / static_cast<double>(n)));
    out.msInPresentApiAvg = presentApiSamples > 0 ? (presentApiTotalMs / static_cast<double>(presentApiSamples)) : 0.0;
    out.hitchCount = hitchCount;
    out.maxHitchMs = maxHitchMs;
    out.stutterTimePercent = totalMs > 0.0 ? std::clamp(stutterTimeMs * 100.0 / totalMs, 0.0, 100.0) : 0.0;
    out.vramPeakLocalMB = vramPeakMB;

    constexpr size_t kTraceBuckets = 120;
    if (n <= kTraceBuckets) {
        out.frametimeTraceMs = frameTimes;
    } else {
        out.frametimeTraceMs.reserve(kTraceBuckets);
        for (size_t b = 0; b < kTraceBuckets; ++b) {
            const size_t start = (b * n) / kTraceBuckets;
            const size_t end = std::max(start + 1, ((b + 1) * n) / kTraceBuckets);
            double sum = 0.0;
            float bucketMax = 0.0f;
            bool hasHitch = false;
            for (size_t idx = start; idx < end && idx < n; ++idx) {
                const float ft = frameTimes[idx];
                sum += static_cast<double>(ft);
                bucketMax = std::max(bucketMax, ft);
                if (hitchFlags[idx] != 0) {
                    hasHitch = true;
                }
            }
            const double cnt = static_cast<double>(std::min(end, n) - start);
            out.frametimeTraceMs.push_back(hasHitch ? bucketMax : static_cast<float>(sum / std::max(1.0, cnt)));
        }
    }

    const auto sumIt = summaryMap.find(ToLowerAscii(out.csvLogFile));
    if (sumIt != summaryMap.end()) {
        const SummaryRowMeta& meta = sumIt->second;
        if (!meta.timestamp.empty()) out.timestamp = meta.timestamp;
        if (!meta.buildTag.empty()) out.buildTag = meta.buildTag;
        if (!meta.gpuDriver.empty()) out.hostGpuDriver = meta.gpuDriver;
        if (out.hostCpu.empty() && !meta.cpu.empty()) out.hostCpu = meta.cpu;
        if (meta.ramMB > 0) out.hostRamMB = meta.ramMB;
        if (!meta.os.empty()) out.hostOs = meta.os;
        if (meta.vramPeakMB > 0.0) out.vramPeakLocalMB = meta.vramPeakMB;
        if (meta.vramBudgetMB > 0.0) out.vramBudgetMB = meta.vramBudgetMB;
    }

    out.vramSpillover = (out.vramBudgetMB > 0.0 && out.vramPeakLocalMB > out.vramBudgetMB);

    if (out.timestamp.empty()) {
        out.timestamp = ExtractTimestampFromStem(csvPath.stem().string());
    }
    out.displayTimestamp = FormatDisplayTimestamp(out.timestamp);
    if (out.application.empty()) out.application = csvPath.stem().string();
    if (out.gpu.empty()) out.gpu = "DXGI Adapter";
    if (out.resolution.empty()) out.resolution = "N/A";
    return true;
}

} // namespace

std::vector<BenchmarkReport> LoadReportsFromDirectory(const std::filesystem::path& reportsDir) {
    std::vector<BenchmarkReport> reports;
    std::error_code ec;
    if (!std::filesystem::exists(reportsDir, ec) || !std::filesystem::is_directory(reportsDir, ec)) {
        return reports;
    }

    std::unordered_set<std::string> linkedCsvNames;
    for (const auto& entry : std::filesystem::directory_iterator(reportsDir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::filesystem::path& p = entry.path();
        if (ToLowerAscii(p.extension().string()) != ".json") {
            continue;
        }
        BenchmarkReport rep;
        if (ParseReportJsonFile(p, rep)) {
            if (!rep.csvPath.empty()) {
                linkedCsvNames.insert(ToLowerAscii(rep.csvPath.filename().string()));
            }
            reports.push_back(std::move(rep));
        }
    }

    const SummaryMetaMap summaryMap = LoadSummaryCsvMetadata(reportsDir / "ViceMon_FrameView_Summary.csv");
    for (const auto& entry : std::filesystem::directory_iterator(reportsDir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::filesystem::path& p = entry.path();
        const std::string lowerName = ToLowerAscii(p.filename().string());
        if (!lowerName.ends_with("_log.csv")) {
            continue;
        }
        if (linkedCsvNames.find(lowerName) != linkedCsvNames.end()) {
            continue;
        }
        BenchmarkReport rep;
        if (ParseLogCsvFile(p, summaryMap, rep)) {
            reports.push_back(std::move(rep));
        }
    }

    std::sort(reports.begin(), reports.end(), [](const BenchmarkReport& a, const BenchmarkReport& b) {
        if (a.timestamp != b.timestamp) {
            return a.timestamp > b.timestamp;
        }
        return a.lastWriteTime > b.lastWriteTime;
    });

    return reports;
}

bool DeleteReportFiles(const BenchmarkReport& report, std::string& outError) {
    std::error_code ec;
    if (!report.jsonPath.empty() && std::filesystem::exists(report.jsonPath, ec)) {
        if (!std::filesystem::remove(report.jsonPath, ec)) {
            outError = "Failed to delete JSON: " + ec.message();
            return false;
        }
    }
    if (!report.csvPath.empty() && std::filesystem::exists(report.csvPath, ec)) {
        if (!std::filesystem::remove(report.csvPath, ec)) {
            outError = "Failed to delete CSV: " + ec.message();
            return false;
        }
    }
    return true;
}

} // namespace fb::launcher
