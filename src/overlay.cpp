// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay.h"
#include "pev_identity.hpp"
#include "version.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace fb {

namespace {

ImFont* g_fontRegular = nullptr;
ImFont* g_fontBold = nullptr;
ULONGLONG g_cornerFlashUntilTick = 0;
std::string g_cornerFlashText;
constexpr float kFontRegularSize = 15.0f;
constexpr float kFontBoldSize = 17.0f;

const char* CornerDisplayLabel(HudCorner corner) {
    switch (corner) {
        case HudCorner::TopRight: return "CORNER: TOP-RIGHT";
        case HudCorner::BottomLeft: return "CORNER: BOTTOM-LEFT";
        case HudCorner::BottomRight: return "CORNER: BOTTOM-RIGHT";
        case HudCorner::TopLeft:
        default:
            return "CORNER: TOP-LEFT";
    }
}

bool IsCornerFlashActive() {
    return !g_cornerFlashText.empty() && GetTickCount64() < g_cornerFlashUntilTick;
}

// ViceSuite palette (sky #29C2FF, magenta #FF2A85, gold #FFB02E, navy #0A0D18)
constexpr ImU32 kColCyan = IM_COL32(41, 194, 255, 255);       // #29C2FF sky
constexpr ImU32 kColLavender = IM_COL32(167, 155, 184, 255);  // #A79BB8
constexpr ImU32 kColHotPink = IM_COL32(255, 42, 133, 235);    // #FF2A85 magenta
constexpr ImU32 kColHotPinkFull = IM_COL32(255, 42, 133, 255);
constexpr ImU32 kColHotPinkGlow = IM_COL32(255, 42, 133, 55);
constexpr ImU32 kColSunsetOrange = IM_COL32(255, 176, 46, 255); // #FFB02E gold: warnings
constexpr ImU32 kColSunsetGold = IM_COL32(255, 176, 46, 255);   // #FFB02E
constexpr ImU32 kColCrimsonPink = IM_COL32(255, 46, 99, 255); // #FF2E63
constexpr ImU32 kColSavedGreen = IM_COL32(46, 204, 113, 255);  // #2ECC71
constexpr ImU32 kColTitleWhite = IM_COL32(255, 240, 248, 255);
constexpr ImU32 kColSubtitle = IM_COL32(213, 180, 224, 255);
constexpr ImU32 kColSoftWhite = IM_COL32(232, 226, 240, 255);
constexpr ImU32 kColTrackBg = IM_COL32(10, 13, 24, 215);
constexpr ImU32 kColTrackBorder = IM_COL32(41, 194, 255, 70);
constexpr ImU32 kColShadow = IM_COL32(0, 0, 0, 215);

std::string FormatCommaUInt(uint64_t value) {
    std::string raw = std::to_string(value);
    std::string out;
    out.reserve(raw.size() + raw.size() / 3);
    int count = 0;
    for (auto it = raw.rbegin(); it != raw.rend(); ++it) {
        if (count > 0 && (count % 3) == 0) {
            out.push_back(',');
        }
        out.push_back(*it);
        ++count;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

ImU32 LerpColor(ImU32 a, ImU32 b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const int ar = static_cast<int>((a >> IM_COL32_R_SHIFT) & 0xFF);
    const int ag = static_cast<int>((a >> IM_COL32_G_SHIFT) & 0xFF);
    const int ab = static_cast<int>((a >> IM_COL32_B_SHIFT) & 0xFF);
    const int aa = static_cast<int>((a >> IM_COL32_A_SHIFT) & 0xFF);

    const int br = static_cast<int>((b >> IM_COL32_R_SHIFT) & 0xFF);
    const int bg = static_cast<int>((b >> IM_COL32_G_SHIFT) & 0xFF);
    const int bb = static_cast<int>((b >> IM_COL32_B_SHIFT) & 0xFF);
    const int ba = static_cast<int>((b >> IM_COL32_A_SHIFT) & 0xFF);

    const int r = ar + static_cast<int>(std::lround(static_cast<float>(br - ar) * t));
    const int g = ag + static_cast<int>(std::lround(static_cast<float>(bg - ag) * t));
    const int bl = ab + static_cast<int>(std::lround(static_cast<float>(bb - ab) * t));
    const int al = aa + static_cast<int>(std::lround(static_cast<float>(ba - aa) * t));
    return IM_COL32(r, g, bl, al);
}

ImVec2 CalcTextExtent(ImFont* font, float size, const char* text) {
    if (!font) {
        return ImGui::CalcTextSize(text);
    }
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
}

void DrawShadowText(
    ImDrawList* dl,
    ImFont* font,
    float size,
    const ImVec2& pos,
    ImU32 col,
    const char* text,
    float shadowOffset = 1.0f) {
    dl->AddText(font, size, ImVec2(pos.x + shadowOffset, pos.y + shadowOffset), kColShadow, text);
    dl->AddText(font, size, pos, col, text);
}

void DrawRightAlignedText(
    ImDrawList* dl,
    ImFont* font,
    float size,
    float rightX,
    float y,
    ImU32 col,
    const char* text,
    bool shadow = false,
    float shadowOffset = 1.0f) {
    const ImVec2 sz = CalcTextExtent(font, size, text);
    const ImVec2 pos(rightX - sz.x, y);
    if (shadow) {
        DrawShadowText(dl, font, size, pos, col, text, shadowOffset);
    } else {
        dl->AddText(font, size, pos, col, text);
    }
}

void DrawCheckmark(ImDrawList* dl, const ImVec2& origin, float size, ImU32 col, float thickness = 1.8f) {
    const ImVec2 p0(origin.x, origin.y + size * 0.55f);
    const ImVec2 p1(origin.x + size * 0.38f, origin.y + size * 0.90f);
    const ImVec2 p2(origin.x + size, origin.y + size * 0.15f);
    dl->AddLine(p0, p1, col, thickness);
    dl->AddLine(p1, p2, col, thickness);
}

float ComputeDynamicCeilingMs(const Telemetry& telemetry, size_t windowFrames = 120) {
    const size_t ringCount = telemetry.GetRingCount();
    const size_t sampleCount = std::min(ringCount, windowFrames);
    float peakMs = 0.0f;
    for (size_t i = 0; i < sampleCount; ++i) {
        peakMs = std::max(peakMs, telemetry.GetRecentFrameTimeMs(i, sampleCount));
    }
    return std::clamp(peakMs * 1.15f, 20.0f, 100.0f);
}

struct FrametimeMarker {
    float ms;
    const char* label;
};

std::array<FrametimeMarker, 2> SelectFrametimeMarkers(float ceilingMs) {
    if (ceilingMs <= 25.0f) {
        return {{ { 8.3f, "8.3ms" }, { 16.6f, "16.6ms" } }};
    }
    if (ceilingMs <= 55.0f) {
        return {{ { 16.6f, "16.6ms" }, { 33.3f, "33.3ms" } }};
    }
    return {{ { 33.3f, "33.3ms" }, { 66.7f, "66.7ms" } }};
}

ImU32 GetFrameBarColor(float ftMs, size_t ringCount, double rollingAvgFrameMs) {
    if (ringCount >= Telemetry::kHitchMinBaselineFrames && rollingAvgFrameMs > 0.001) {
        const float hitchCutoff = static_cast<float>(Telemetry::kHitchMultiplier * rollingAvgFrameMs);
        const float warnCutoff = static_cast<float>(1.5 * rollingAvgFrameMs);
        if (ftMs > hitchCutoff) {
            return kColHotPinkFull;
        }
        if (ftMs > warnCutoff) {
            return kColSunsetOrange;
        }
        // Healthy frames stroke sky -> magenta as they approach the warn line.
        return LerpColor(kColCyan, kColHotPinkFull, std::clamp(ftMs / warnCutoff, 0.0f, 1.0f) * 0.75f);
    }
    return kColCyan;
}

void DrawDashedHLine(
    ImDrawList* dl,
    float x0,
    float x1,
    float y,
    ImU32 col,
    float dashLen,
    float gapLen,
    float thickness) {
    if (x1 <= x0 || dashLen <= 0.0f) {
        return;
    }
    const float step = dashLen + std::max(0.5f, gapLen);
    for (float x = x0; x < x1; x += step) {
        const float segEnd = std::min(x + dashLen, x1);
        dl->AddLine(ImVec2(x, y), ImVec2(segEnd, y), col, thickness);
    }
}

void RenderStealthMinimal(
    const Telemetry& telemetry,
    const TelemetrySnapshot& snap,
    const Config& config,
    float uiScale,
    HudCorner corner) {
    auto S = [uiScale](float v) { return v * uiScale; };
    const float fontRegSize = S(14.5f);
    const float fontBoldSize = S(14.5f);
    const float shadowOff = std::max(1.0f, std::round(uiScale));

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(1.0f), S(1.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoInputs;

    if (ImGui::Begin("##ViceMonMinimal", nullptr, flags)) {
        ImFont* fontBold = g_fontBold ? g_fontBold : ImGui::GetFont();
        ImFont* fontReg = g_fontRegular ? g_fontRegular : ImGui::GetFont();

        char fpsText[32]{};
        std::snprintf(fpsText, sizeof(fpsText), "%.1f FPS", snap.instantFps);

        char msText[32]{};
        std::snprintf(msText, sizeof(msText), "%.1f ms", static_cast<double>(snap.lastFrameMs));

        char lowText[32]{};
        std::snprintf(lowText, sizeof(lowText), "1%%L %.1f", snap.onePctLowFps);

        char hitchText[32]{};
        std::snprintf(hitchText, sizeof(hitchText), "H: %llu", static_cast<unsigned long long>(snap.hitchCount));

        const char* sepText = "|";
        const ImVec2 vmSz = CalcTextExtent(fontBold, fontBoldSize, "VM");
        const ImVec2 sepSz = CalcTextExtent(fontReg, fontRegSize, sepText);
        const ImVec2 fpsSz = CalcTextExtent(fontBold, fontBoldSize, fpsText);
        const ImVec2 msSz = CalcTextExtent(fontBold, fontBoldSize, msText);
        const ImVec2 lowSz = CalcTextExtent(fontBold, fontBoldSize, lowText);
        const ImVec2 hitchSz = CalcTextExtent(fontReg, fontRegSize, hitchText);

        const bool isRecording = (snap.benchState == BenchmarkState::Recording);
        const ImVec2 recSz = isRecording ? CalcTextExtent(fontBold, fontRegSize, "REC") : ImVec2(0.0f, 0.0f);

        const float padX = S(12.0f);
        const float padY = S(5.0f);
        const float triW = S(8.0f);
        const float triH = S(6.5f);
        const float triGap = S(5.0f);
        const float sepGap = S(7.0f);
        const float sparkGap = S(6.0f);
        const float sparkW = S(44.0f);
        const float sparkH = S(13.0f);
        const float recDotR = S(3.5f);
        const float recDotGap = S(5.0f);

        const float lineH = std::max({ fontRegSize, fontBoldSize, sparkH, S(14.0f) });
        const float pillH = lineH + padY * 2.0f;
        const float sepTotalW = sepGap * 2.0f + sepSz.x;

        float contentW =
            triW + triGap + vmSz.x +
            sepTotalW + fpsSz.x +
            sepTotalW + msSz.x + sparkGap + sparkW +
            sepTotalW + lowSz.x +
            sepTotalW + hitchSz.x;
        if (isRecording) {
            contentW += sepTotalW + recDotR * 2.0f + recDotGap + recSz.x;
        }
        const float pillW = contentW + padX * 2.0f;

        const bool showCornerFlash = IsCornerFlashActive();
        const float flashFontSize = S(13.0f);
        const float flashGap = S(4.0f);
        const ImVec2 flashSz = showCornerFlash
            ? CalcTextExtent(fontReg, flashFontSize, g_cornerFlashText.c_str())
            : ImVec2(0.0f, 0.0f);

        const float totalW = std::max(pillW, flashSz.x);
        const float totalH = pillH + (showCornerFlash ? (flashGap + flashSz.y) : 0.0f);

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(totalW, totalH));

        const bool alignRight = (corner == HudCorner::TopRight || corner == HudCorner::BottomRight);
        const bool alignBottom = (corner == HudCorner::BottomLeft || corner == HudCorner::BottomRight);

        const float pillX = alignRight ? (origin.x + totalW - pillW) : origin.x;
        const float pillY = (alignBottom && showCornerFlash)
            ? (origin.y + flashSz.y + flashGap)
            : origin.y;

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const int bgAlpha = std::clamp(static_cast<int>(std::lround(config.hudOpacity * 255.0f)), 38, 255);
        const ImU32 pillBg = IM_COL32(10, 13, 24, bgAlpha);
        const ImU32 pillBorder = IM_COL32(255, 255, 255, 31);
        const ImU32 sepCol = IM_COL32(120, 128, 148, 165);
        const ImU32 whiteCol = IM_COL32(255, 255, 255, 255);
        const ImU32 mutedGrayCol = IM_COL32(150, 155, 175, 255);

        const float radius = pillH * 0.5f;
        const ImVec2 pillMin(pillX, pillY);
        const ImVec2 pillMax(pillX + pillW, pillY + pillH);
        dl->AddRectFilled(pillMin, pillMax, pillBg, radius);
        dl->AddRect(pillMin, pillMax, pillBorder, radius, 0, S(1.0f));

        const float midY = pillY + pillH * 0.5f;
        const float textY = midY - fontRegSize * 0.5f;
        const float boldY = midY - fontBoldSize * 0.5f;

        float cx = pillX + padX;

        // Downward-pointing triangle emblem
        const ImVec2 t0(cx, midY - triH * 0.5f);
        const ImVec2 t1(cx + triW, midY - triH * 0.5f);
        const ImVec2 t2(cx + triW * 0.5f, midY + triH * 0.5f);
        dl->AddTriangleFilled(t0, t1, t2, kColHotPinkFull);
        cx += triW + triGap;

        // VM
        dl->AddText(fontBold, fontBoldSize, ImVec2(cx, boldY), whiteCol, "VM");
        cx += vmSz.x;

        auto drawSep = [&]() {
            cx += sepGap;
            dl->AddText(fontReg, fontRegSize, ImVec2(cx, textY), sepCol, sepText);
            cx += sepSz.x + sepGap;
        };

        // | <FPS> FPS
        drawSep();
        dl->AddText(fontBold, fontBoldSize, ImVec2(cx, boldY), kColHotPinkFull, fpsText);
        cx += fpsSz.x;

        // | <FRAME_MS> ms [MINI_SPARKLINE]
        drawSep();
        dl->AddText(fontBold, fontBoldSize, ImVec2(cx, boldY), kColCyan, msText);
        cx += msSz.x + sparkGap;

        constexpr size_t kMiniFrames = 20;
        const size_t ringCount = telemetry.GetRingCount();
        const size_t sampleCount = std::min(ringCount, kMiniFrames);
        const float ceilingMs = ComputeDynamicCeilingMs(telemetry, 120);
        const float sparkTop = midY - sparkH * 0.5f;
        const float sparkBottom = sparkTop + sparkH;
        const float slotW = sparkW / static_cast<float>(kMiniFrames);
        const float barW = std::max(S(1.0f), slotW - S(0.6f));
        const size_t startSlot = kMiniFrames - sampleCount;

        for (size_t i = 0; i < sampleCount; ++i) {
            const float ftMs = telemetry.GetRecentFrameTimeMs(i, sampleCount);
            const float norm = std::clamp(ftMs / ceilingMs, 0.05f, 1.0f);
            const float barH = std::max(S(1.5f), norm * sparkH);
            const float bx0 = cx + static_cast<float>(startSlot + i) * slotW;
            const float bx1 = bx0 + barW;
            const float by0 = sparkBottom - barH;
            const ImU32 barCol = GetFrameBarColor(ftMs, ringCount, snap.rollingAvgFrameMs);
            dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, sparkBottom), barCol);
        }
        cx += sparkW;

        // | 1%L <1_LOW>
        drawSep();
        dl->AddText(fontBold, fontBoldSize, ImVec2(cx, boldY), kColCyan, lowText);
        cx += lowSz.x;

        // | H: <HITCH_COUNT>
        drawSep();
        dl->AddText(
            fontReg,
            fontRegSize,
            ImVec2(cx, textY),
            snap.hitchCount > 0 ? kColHotPinkFull : mutedGrayCol,
            hitchText);
        cx += hitchSz.x;

        // Optional | ● REC indicator during active recording
        if (isRecording) {
            drawSep();
            const float pulse = 0.55f + 0.45f * static_cast<float>(std::sin(ImGui::GetTime() * 8.0));
            const ImU32 recCol = IM_COL32(255, 46, 99, static_cast<int>(pulse * 255.0f));
            dl->AddCircleFilled(ImVec2(cx + recDotR, midY), recDotR, recCol);
            cx += recDotR * 2.0f + recDotGap;
            dl->AddText(fontBold, fontRegSize, ImVec2(cx, textY), recCol, "REC");
        }

        if (showCornerFlash) {
            const float flashY = alignBottom
                ? origin.y
                : (pillY + pillH + flashGap);
            const float flashX = alignRight
                ? (origin.x + totalW - flashSz.x)
                : origin.x;
            DrawShadowText(
                dl,
                fontReg,
                flashFontSize,
                ImVec2(flashX, flashY),
                kColSunsetGold,
                g_cornerFlashText.c_str(),
                shadowOff);
        }
    }
    ImGui::End();

    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
}

#if VICEMON_ENABLE_WAYPOINTS
void RenderFullOutrunDeck(
    const Telemetry& telemetry,
    const TelemetrySnapshot& snap,
    const SceneStatusSnapshot& sceneStatus,
    const Config& config,
    float uiScale) {
#else
void RenderFullOutrunDeck(
    const Telemetry& telemetry,
    const TelemetrySnapshot& snap,
    const Config& config,
    float uiScale) {
#endif
    auto S = [uiScale](float v) { return v * uiScale; };
    const float fontRegSize = S(kFontRegularSize);
    const float fontBoldSize = S(kFontBoldSize);

    const int bgAlpha = std::clamp(static_cast<int>(std::lround(config.hudOpacity * 255.0f)), 38, 255);
    ImGui::PushStyleColor(
        ImGuiCol_WindowBg,
        ImVec4(13.0f / 255.0f, 8.0f / 255.0f, 24.0f / 255.0f, static_cast<float>(bgAlpha) / 255.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(4.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoInputs;

    if (ImGui::Begin("##ViceMonOutrunDeck", nullptr, flags)) {
        ImFont* fontBold = g_fontBold ? g_fontBold : ImGui::GetFont();
        ImFont* fontReg = g_fontRegular ? g_fontRegular : ImGui::GetFont();

        const std::string lastStatus = telemetry.GetLastStatusText();
        const bool hasCornerFlash = IsCornerFlashActive();
#if VICEMON_ENABLE_WAYPOINTS
        const bool hasToast = !sceneStatus.toastText.empty();
        const bool showStatusLine = hasToast || !lastStatus.empty() || hasCornerFlash;

        const float panelW = S(516.0f);
#else
        const bool showStatusLine = !lastStatus.empty() || hasCornerFlash;

        const float panelW = S(440.0f);
#endif
        const float padX = S(14.0f);
        const float innerW = panelW - padX * 2.0f;
        const float headerH = S(29.0f);
        const float panelH = (showStatusLine ? S(270.0f) : S(252.0f)) + S(18.0f);  // + the credit line

        const ImVec2 winPos = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(panelW, panelH));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float x0 = winPos.x + padX;
        const float x1 = winPos.x + panelW - padX;

        // 1. Top header strip (magenta-tinted gradient banner)
        dl->AddRectFilledMultiColor(
            winPos,
            ImVec2(winPos.x + panelW, winPos.y + headerH),
            IM_COL32(110, 18, 62, 190),
            IM_COL32(14, 18, 34, 160),
            IM_COL32(10, 13, 24, 160),
            IM_COL32(86, 16, 52, 190));
        dl->AddLine(
            ImVec2(winPos.x, winPos.y + headerH),
            ImVec2(winPos.x + panelW, winPos.y + headerH),
            IM_COL32(255, 42, 133, 175),
            S(1.0f));

        // Left header: mini cyan inverted triangle + hot-pink flamingo silhouette emblem + VICEMON // VICE TELEMETRY
        const float triCy = winPos.y + headerH * 0.5f;
        const ImVec2 emMin(x0, triCy - S(7.0f));
        dl->AddTriangle(
            ImVec2(emMin.x + S(1.0f), emMin.y + S(2.0f)),
            ImVec2(emMin.x + S(13.0f), emMin.y + S(2.0f)),
            ImVec2(emMin.x + S(7.0f), emMin.y + S(13.0f)),
            kColCyan,
            S(1.6f));
        // Stylized mini flamingo S-neck, body, and standing leg inside the triangle
        dl->AddCircleFilled(ImVec2(emMin.x + S(6.5f), emMin.y + S(7.2f)), S(2.3f), kColHotPinkFull);
        dl->AddLine(ImVec2(emMin.x + S(7.5f), emMin.y + S(6.0f)), ImVec2(emMin.x + S(8.5f), emMin.y + S(2.2f)), kColHotPinkFull, S(1.5f));
        dl->AddLine(ImVec2(emMin.x + S(8.5f), emMin.y + S(2.2f)), ImVec2(emMin.x + S(10.5f), emMin.y + S(3.2f)), kColHotPinkFull, S(1.4f));
        dl->AddLine(ImVec2(emMin.x + S(7.0f), emMin.y + S(8.5f)), ImVec2(emMin.x + S(7.0f), emMin.y + S(12.2f)), kColHotPinkFull, S(1.3f));

        const float brandX = x0 + S(18.0f);
        dl->AddText(fontBold, fontBoldSize, ImVec2(brandX, winPos.y + S(6.0f)), kColTitleWhite, "VICEMON");
        const ImVec2 brandSz = CalcTextExtent(fontBold, fontBoldSize, "VICEMON");
        const float subX = brandX + brandSz.x + S(4.0f);
        const char* subtitleText = "// VICE TELEMETRY v" VICEMON_VERSION_STRING;
        dl->AddText(
            fontReg,
            fontRegSize,
            ImVec2(subX, winPos.y + S(7.5f)),
            kColSubtitle,
            subtitleText);
#if VICEMON_ENABLE_WAYPOINTS
        const ImVec2 subSz = CalcTextExtent(fontReg, fontRegSize, subtitleText);

        // Compact Scene status pill next to title
        char sceneTag[48]{};
        ImU32 pillBg = IM_COL32(28, 18, 46, 200);
        ImU32 pillBorder = IM_COL32(120, 96, 150, 140);
        ImU32 pillTextCol = kColLavender;
        if (!sceneStatus.active) {
            std::snprintf(sceneTag, sizeof(sceneTag), "SCENE: OFF");
        } else if (sceneStatus.flythroughActive) {
            std::snprintf(sceneTag, sizeof(sceneTag), "FLYTHROUGH");
            pillBg = IM_COL32(85, 16, 60, 220);
            pillBorder = kColHotPink;
            pillTextCol = kColHotPinkFull;
        } else {
            std::snprintf(sceneTag, sizeof(sceneTag), "SCENE: READY (%zu WP)", sceneStatus.waypointCount);
            pillBg = IM_COL32(8, 52, 58, 210);
            pillBorder = IM_COL32(41, 194, 255, 165);
            pillTextCol = kColCyan;
        }

        const float pillFontSize = S(13.0f);
        const ImVec2 sceneTagSz = CalcTextExtent(fontReg, pillFontSize, sceneTag);
        const float pillX = subX + subSz.x + S(10.0f);
        const float pillY0 = winPos.y + S(5.5f);
        const float pillY1 = winPos.y + headerH - S(5.5f);
        const ImVec2 pillMin(pillX, pillY0);
        const ImVec2 pillMax(pillX + sceneTagSz.x + S(12.0f), pillY1);
        dl->AddRectFilled(pillMin, pillMax, pillBg, S(3.0f));
        dl->AddRect(pillMin, pillMax, pillBorder, S(3.0f), 0, S(1.0f));
        dl->AddText(fontReg, pillFontSize, ImVec2(pillX + S(6.0f), pillY0 + S(2.0f)), pillTextCol, sceneTag);
#endif

        // Right header status badge
        char badgeText[32]{};
        ImU32 badgeCol = kColCyan;
        bool isSavedBadge = false;
        if (snap.benchState == BenchmarkState::Countdown) {
            const int secCeil = std::clamp(static_cast<int>(std::ceil(snap.benchCountdownRemainingSec)), 1, 3);
            std::snprintf(badgeText, sizeof(badgeText), "3..2..1 (%d)", secCeil);
            badgeCol = kColSunsetGold;
        } else if (snap.benchState == BenchmarkState::Recording) {
            std::snprintf(badgeText, sizeof(badgeText), "REC %.1fs", snap.benchElapsedSec);
            const float pulse = 0.55f + 0.45f * static_cast<float>(std::sin(ImGui::GetTime() * 8.0));
            badgeCol = IM_COL32(255, 46, 99, static_cast<int>(pulse * 255.0f));
        } else if (snap.recentlySaved) {
            std::snprintf(badgeText, sizeof(badgeText), "SAVED");
            badgeCol = kColSavedGreen;
            isSavedBadge = true;
        } else {
            std::snprintf(badgeText, sizeof(badgeText), "LIVE");
            badgeCol = kColCyan;
        }

        const ImVec2 badgeSz = CalcTextExtent(fontReg, fontRegSize, badgeText);
        const float badgeTextX = x1 - badgeSz.x;
        dl->AddText(fontReg, fontRegSize, ImVec2(badgeTextX, winPos.y + S(7.5f)), badgeCol, badgeText);
        if (isSavedBadge) {
            DrawCheckmark(dl, ImVec2(badgeTextX - S(15.0f), winPos.y + S(8.5f)), S(11.0f), badgeCol, S(1.8f));
        } else {
            dl->AddCircleFilled(ImVec2(badgeTextX - S(9.0f), triCy), S(3.8f), badgeCol);
        }

        // 2. Primary metrics grid (2 columns)
        const float gridTop = winPos.y + headerH + S(10.0f);
        const float colDividerX = winPos.x + panelW * 0.5f;
        const float col1Left = x0;
        const float col1Right = colDividerX - S(12.0f);
        const float col2Left = colDividerX + S(12.0f);
        const float col2Right = x1;

        dl->AddLine(
            ImVec2(colDividerX, gridTop + S(2.0f)),
            ImVec2(colDividerX, gridTop + S(60.0f)),
            IM_COL32(167, 155, 184, 55),
            S(1.0f));

        char valBuf[32]{};
        float rowY = gridTop;

        // Row 1: FPS | FRAME
        dl->AddText(fontReg, fontRegSize, ImVec2(col1Left, rowY + S(2.0f)), kColLavender, "FPS");
        std::snprintf(valBuf, sizeof(valBuf), "%.1f", snap.instantFps);
        DrawRightAlignedText(dl, fontBold, fontBoldSize, col1Right, rowY, kColHotPinkFull, valBuf);

        dl->AddText(fontReg, fontRegSize, ImVec2(col2Left, rowY + S(2.0f)), kColLavender, "FRAME");
        std::snprintf(valBuf, sizeof(valBuf), "%.2f ms", static_cast<double>(snap.lastFrameMs));
        DrawRightAlignedText(dl, fontReg, fontRegSize, col2Right, rowY + S(2.0f), kColCyan, valBuf);
        rowY += S(22.0f);

        // Row 2: AVG | JITTER
        dl->AddText(fontReg, fontRegSize, ImVec2(col1Left, rowY), kColLavender, "AVG");
        std::snprintf(valBuf, sizeof(valBuf), "%.1f", snap.avgFps);
        DrawRightAlignedText(dl, fontReg, fontRegSize, col1Right, rowY, kColCyan, valBuf);

        dl->AddText(fontReg, fontRegSize, ImVec2(col2Left, rowY), kColLavender, "JITTER");
        std::snprintf(valBuf, sizeof(valBuf), "%.2f ms", snap.jitterMs);
        DrawRightAlignedText(dl, fontReg, fontRegSize, col2Right, rowY, kColCyan, valBuf);
        rowY += S(20.0f);

        // Row 3: 1% LOW | 0.1% LOW
        dl->AddText(fontReg, fontRegSize, ImVec2(col1Left, rowY), kColLavender, "1% LOW");
        std::snprintf(valBuf, sizeof(valBuf), "%.1f", snap.onePctLowFps);
        DrawRightAlignedText(dl, fontReg, fontRegSize, col1Right, rowY, kColCyan, valBuf);

        dl->AddText(fontReg, fontRegSize, ImVec2(col2Left, rowY), kColLavender, "0.1% LOW");
        std::snprintf(valBuf, sizeof(valBuf), "%.1f", snap.pointOnePctLowFps);
        DrawRightAlignedText(dl, fontReg, fontRegSize, col2Right, rowY, kColCyan, valBuf);

        // 3. Frame pacing histogram (LAST 120 FRAMES, scaled height)
        const float histLabelY = gridTop + S(68.0f);
        dl->AddText(fontReg, fontRegSize, ImVec2(x0, histLabelY), kColLavender, "LAST 120 FRAMES");

        char hitchBuf[40]{};
        std::snprintf(hitchBuf, sizeof(hitchBuf), "HITCH (>2x): %llu", static_cast<unsigned long long>(snap.hitchCount));
        DrawRightAlignedText(
            dl,
            fontReg,
            fontRegSize,
            x1,
            histLabelY,
            snap.hitchCount > 0 ? kColHotPinkFull : kColLavender,
            hitchBuf);

        const float histTop = histLabelY + S(19.0f);
        const float histH = S(48.0f);
        const ImVec2 histMin(x0, histTop);
        const ImVec2 histMax(x1, histTop + histH);

        dl->AddRectFilled(histMin, histMax, kColTrackBg, S(2.0f));
        dl->AddRect(histMin, histMax, kColTrackBorder, S(2.0f), 0, S(1.0f));

        constexpr size_t kHistWindow = 120;
        const size_t ringCount = telemetry.GetRingCount();
        const size_t sampleCount = std::min(ringCount, kHistWindow);
        const float ceilingMs = ComputeDynamicCeilingMs(telemetry, kHistWindow);
        const std::array<FrametimeMarker, 2> markers = SelectFrametimeMarkers(ceilingMs);
        const float plotInnerH = histH - S(4.0f);

        // Subtle dashed horizontal threshold lines behind the bars
        constexpr ImU32 kColRefDash = IM_COL32(180, 180, 200, 56);
        constexpr ImU32 kColRefLabel = IM_COL32(175, 168, 196, 195);
        for (const FrametimeMarker& marker : markers) {
            const float refY = histMax.y - S(2.0f) - (marker.ms / ceilingMs) * plotInnerH;
            DrawDashedHLine(
                dl,
                histMin.x + S(1.0f),
                histMax.x - S(1.0f),
                refY,
                kColRefDash,
                S(4.0f),
                S(3.0f),
                S(1.0f));
        }

        const float plotLeft = histMin.x + S(2.0f);
        const float plotW = innerW - S(4.0f);
        const float slotW = plotW / static_cast<float>(kHistWindow);
        const float barW = std::max(1.5f * uiScale, slotW - 0.8f * uiScale);
        const size_t startSlot = kHistWindow - sampleCount;

        for (size_t i = 0; i < sampleCount; ++i) {
            const float ftMs = telemetry.GetRecentFrameTimeMs(i, sampleCount);
            const float norm = std::clamp(ftMs / ceilingMs, 0.04f, 1.0f);
            const float barH = std::max(S(2.0f), norm * plotInnerH);
            const float bx0 = plotLeft + static_cast<float>(startSlot + i) * slotW;
            const float bx1 = bx0 + barW;
            const float by1 = histMax.y - S(2.0f);
            const float by0 = by1 - barH;

            const ImU32 barCol = GetFrameBarColor(ftMs, ringCount, snap.rollingAvgFrameMs);
            dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), barCol);
        }

        // Left-aligned monospace scale labels just above/on each dashed line
        const float labelFontSize = S(10.5f);
        const float labelShadow = std::max(1.0f, std::round(uiScale));
        for (const FrametimeMarker& marker : markers) {
            const float refY = histMax.y - S(2.0f) - (marker.ms / ceilingMs) * plotInnerH;
            const float labelY = std::clamp(
                refY - labelFontSize - S(1.0f),
                histMin.y + S(1.0f),
                histMax.y - labelFontSize - S(1.0f));
            DrawShadowText(
                dl,
                fontReg,
                labelFontSize,
                ImVec2(histMin.x + S(4.0f), labelY),
                kColRefLabel,
                marker.label,
                labelShadow);
        }

        // 4. Local VRAM bar
        const float vramLabelY = histMax.y + S(10.0f);
        char vramLabel[80]{};
        char spillLabel[40]{};
        ImU32 spillCol = kColLavender;
        double vramRatio = 0.0;

        if (snap.vramValid && snap.vramBudgetMiB > 0.0) {
            vramRatio = snap.vramUsedMiB / snap.vramBudgetMiB;
            const uint64_t usedInt = static_cast<uint64_t>(std::llround(snap.vramUsedMiB));
            const uint64_t budgetInt = static_cast<uint64_t>(std::llround(snap.vramBudgetMiB));
            const int pct = static_cast<int>(std::llround(vramRatio * 100.0));
            const std::string usedStr = FormatCommaUInt(usedInt);
            const std::string budgetStr = FormatCommaUInt(budgetInt);
            std::snprintf(
                vramLabel,
                sizeof(vramLabel),
                "LOCAL VRAM  %s / %s MiB (%d%%)",
                usedStr.c_str(),
                budgetStr.c_str(),
                pct);

            if (snap.vramSpillover) {
                const uint64_t spillInt = static_cast<uint64_t>(std::llround(snap.vramSpilloverMiB));
                const std::string spillStr = FormatCommaUInt(spillInt);
                std::snprintf(spillLabel, sizeof(spillLabel), "SPILL: +%s MiB", spillStr.c_str());
                spillCol = kColCrimsonPink;
            } else {
                std::snprintf(spillLabel, sizeof(spillLabel), "SPILL: NONE");
            }
        } else {
            std::snprintf(vramLabel, sizeof(vramLabel), "LOCAL VRAM  N/A");
            std::snprintf(spillLabel, sizeof(spillLabel), "SPILL: N/A");
        }

        dl->AddText(fontReg, fontRegSize, ImVec2(x0, vramLabelY), kColSoftWhite, vramLabel);
        DrawRightAlignedText(dl, fontReg, fontRegSize, x1, vramLabelY, spillCol, spillLabel);

        const float barTop = vramLabelY + S(19.0f);
        const float barH = S(13.0f);
        const ImVec2 barMin(x0, barTop);
        const ImVec2 barMax(x1, barTop + barH);
        dl->AddRectFilled(barMin, barMax, kColTrackBg, S(2.0f));
        dl->AddRect(barMin, barMax, kColTrackBorder, S(2.0f), 0, S(1.0f));

        constexpr int kSegments = 28;
        const float clampedRatio = static_cast<float>(std::clamp(vramRatio, 0.0, 1.0));
        const float segAreaX0 = barMin.x + S(2.0f);
        const float segAreaW = innerW - S(4.0f);
        const float segPitch = segAreaW / static_cast<float>(kSegments);
        const float segW = std::max(S(2.0f), segPitch - S(2.0f));
        const int activeSegs = static_cast<int>(std::lround(clampedRatio * static_cast<float>(kSegments)));

        for (int s = 0; s < kSegments; ++s) {
            const float sx0 = segAreaX0 + static_cast<float>(s) * segPitch;
            const float sx1 = sx0 + segW;
            const float t = static_cast<float>(s) / static_cast<float>(kSegments - 1);
            const ImU32 segCol = (s < activeSegs)
                ? LerpColor(kColSunsetOrange, kColHotPinkFull, t)
                : IM_COL32(34, 22, 52, 130);
            dl->AddRectFilled(ImVec2(sx0, barMin.y + S(2.0f)), ImVec2(sx1, barMax.y - S(2.0f)), segCol, S(1.0f));
        }

        // 5. Footer legend
        const float divY = barMax.y + S(10.0f);
        dl->AddLine(ImVec2(x0, divY), ImVec2(x1, divY), IM_COL32(255, 46, 147, 75), S(1.0f));

        const std::string hkHud = FormatHotkeyUpper(config, config.toggleHudVk);
        const std::string hkBench = FormatHotkeyUpper(config, config.benchmarkVk);
        const std::string hkReset = FormatHotkeyUpper(config, config.resetVk);
        const std::string hkCorner = FormatHotkeyUpper(config, config.cornerVk);

        // The four keys share one modifier chord by default: print it once so the legend fits the panel.
        const std::string mods = hkHud.substr(0, hkHud.rfind('+') + 1);  // "CTRL+SHIFT+", or "" for a bare key
        const auto key = [&](const std::string& hk) { return hk.substr(mods.size()); };
        const bool shared = !mods.empty() && hkBench.rfind(mods, 0) == 0 && hkReset.rfind(mods, 0) == 0 &&
                            hkCorner.rfind(mods, 0) == 0;
        char legend[160]{};
        if (shared) {
            std::snprintf(legend, sizeof(legend), "%s  [%s] Mode  [%s] Record  [%s] Reset  [%s] Corner",
                          mods.c_str(), key(hkHud).c_str(), key(hkBench).c_str(), key(hkReset).c_str(),
                          key(hkCorner).c_str());
        } else {
            std::snprintf(legend, sizeof(legend), "[%s] Mode  [%s] Record  [%s] Reset  [%s] Corner",
                          hkHud.c_str(), hkBench.c_str(), hkReset.c_str(), hkCorner.c_str());
        }

        float legendFontSize = S(12.5f);
        const float minLegendSize = S(9.0f);
        while (legendFontSize > minLegendSize &&
               CalcTextExtent(fontReg, legendFontSize, legend).x > innerW) {
            legendFontSize -= S(0.5f);
        }
        dl->AddText(fontReg, legendFontSize, ImVec2(x0, divY + S(6.0f)), kColLavender, legend);

        if (hasCornerFlash) {
            dl->AddText(fontReg, fontRegSize, ImVec2(x0, divY + S(24.0f)), kColSunsetGold, g_cornerFlashText.c_str());
        } else {
#if VICEMON_ENABLE_WAYPOINTS
            if (hasToast) {
                dl->AddText(fontReg, fontRegSize, ImVec2(x0, divY + S(24.0f)), kColSunsetGold, sceneStatus.toastText.c_str());
            } else if (!lastStatus.empty()) {
                dl->AddText(fontReg, fontRegSize, ImVec2(x0, divY + S(24.0f)), kColCyan, lastStatus.c_str());
            }
#else
            if (!lastStatus.empty()) {
                dl->AddText(fontReg, fontRegSize, ImVec2(x0, divY + S(24.0f)), kColCyan, lastStatus.c_str());
            }
#endif
        }

        // Credit line, under the status line when there is one.
        float creditFontSize = S(11.0f);
        while (creditFontSize > minLegendSize && CalcTextExtent(fontReg, creditFontSize, pev::kBanner).x > innerW) {
            creditFontSize -= S(0.5f);
        }
        dl->AddText(fontReg, creditFontSize, ImVec2(x0, divY + S(showStatusLine ? 42.0f : 24.0f)), kColLavender,
                    pev::kBanner);

        // 6. Outer glowing hot-pink border
        const ImVec2 rectMin = ImGui::GetWindowPos();
        const ImVec2 rectMax(rectMin.x + ImGui::GetWindowSize().x, rectMin.y + ImGui::GetWindowSize().y);
        dl->PushClipRectFullScreen();
        dl->AddRect(
            ImVec2(rectMin.x - S(0.5f), rectMin.y - S(0.5f)),
            ImVec2(rectMax.x + S(0.5f), rectMax.y + S(0.5f)),
            kColHotPinkGlow,
            S(4.0f),
            0,
            S(3.0f));
        dl->AddRect(rectMin, rectMax, kColHotPink, S(3.0f), 0, S(1.0f));
        dl->PopClipRect();
    }
    ImGui::End();

    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
}

} // namespace

void InitOverlayStyle() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 3.0f;
    style.FrameRounding = 3.0f;
    style.WindowBorderSize = 0.0f;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(10.0f / 255.0f, 13.0f / 255.0f, 24.0f / 255.0f, 0.88f);  // #0A0D18
}

void LoadOverlayFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    std::error_code ec;
    constexpr char kConsolaRegular[] = "C:\\Windows\\Fonts\\consola.ttf";
    constexpr char kConsolaBold[] = "C:\\Windows\\Fonts\\consolab.ttf";

    if (std::filesystem::exists(kConsolaRegular, ec)) {
        g_fontRegular = io.Fonts->AddFontFromFileTTF(kConsolaRegular, kFontRegularSize);
    }
    if (!g_fontRegular) {
        g_fontRegular = io.Fonts->AddFontDefault();
    }

    if (std::filesystem::exists(kConsolaBold, ec)) {
        g_fontBold = io.Fonts->AddFontFromFileTTF(kConsolaBold, kFontBoldSize);
    } else if (std::filesystem::exists(kConsolaRegular, ec)) {
        g_fontBold = io.Fonts->AddFontFromFileTTF(kConsolaRegular, kFontBoldSize);
    }
    if (!g_fontBold) {
        g_fontBold = g_fontRegular;
    }

    io.FontDefault = g_fontRegular;
}

void ShutdownOverlay() {
    g_fontRegular = nullptr;
    g_fontBold = nullptr;
    g_cornerFlashUntilTick = 0;
    g_cornerFlashText.clear();
}

void NotifyCornerChanged(HudCorner corner) {
    g_cornerFlashText = CornerDisplayLabel(corner);
    g_cornerFlashUntilTick = GetTickCount64() + 2000ULL;
}

#if VICEMON_ENABLE_WAYPOINTS
void RenderOverlay(
    const Telemetry& telemetry,
    const SceneStatusSnapshot& sceneStatus,
    const Config& config,
    HudMode mode,
    uint32_t backbufferWidth,
    uint32_t backbufferHeight) {
#else
void RenderOverlay(
    const Telemetry& telemetry,
    const Config& config,
    HudMode mode,
    uint32_t backbufferWidth,
    uint32_t backbufferHeight) {
#endif
    if (mode == HudMode::Hidden || backbufferWidth == 0 || backbufferHeight == 0) {
        return;
    }

    const float uiScale = std::max(1.0f, static_cast<float>(backbufferHeight) / 1080.0f);
    ImGui::GetStyle().FontScaleMain = uiScale;
    const float margin = 18.0f * uiScale;
    const float bbW = static_cast<float>(backbufferWidth);
    const float bbH = static_cast<float>(backbufferHeight);

    ImVec2 anchorPos(margin, margin);
    ImVec2 anchorPivot(0.0f, 0.0f);
    switch (config.hudCorner) {
        case HudCorner::TopRight:
            anchorPos = ImVec2(bbW - margin, margin);
            anchorPivot = ImVec2(1.0f, 0.0f);
            break;
        case HudCorner::BottomLeft:
            anchorPos = ImVec2(margin, bbH - margin);
            anchorPivot = ImVec2(0.0f, 1.0f);
            break;
        case HudCorner::BottomRight:
            anchorPos = ImVec2(bbW - margin, bbH - margin);
            anchorPivot = ImVec2(1.0f, 1.0f);
            break;
        case HudCorner::TopLeft:
        default:
            anchorPos = ImVec2(margin, margin);
            anchorPivot = ImVec2(0.0f, 0.0f);
            break;
    }

    ImGui::SetNextWindowPos(anchorPos, ImGuiCond_Always, anchorPivot);

    const TelemetrySnapshot snap = telemetry.GetSnapshot();
    if (mode == HudMode::Minimal) {
        RenderStealthMinimal(telemetry, snap, config, uiScale, config.hudCorner);
        return;
    }

#if VICEMON_ENABLE_WAYPOINTS
    RenderFullOutrunDeck(telemetry, snap, sceneStatus, config, uiScale);
#else
    RenderFullOutrunDeck(telemetry, snap, config, uiScale);
#endif
}

} // namespace fb
