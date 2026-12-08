#include "overlay.h"

#include <imgui.h>

#include <algorithm>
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

// Outrun / Vice Neon palette
constexpr ImU32 kColCyan = IM_COL32(0, 245, 212, 255);        // #00F5D4
constexpr ImU32 kColLavender = IM_COL32(167, 155, 184, 255);  // #A79BB8
constexpr ImU32 kColHotPink = IM_COL32(255, 46, 147, 235);    // #FF2E93
constexpr ImU32 kColHotPinkFull = IM_COL32(255, 46, 147, 255);
constexpr ImU32 kColHotPinkGlow = IM_COL32(255, 46, 147, 55);
constexpr ImU32 kColSunsetOrange = IM_COL32(255, 158, 0, 255); // #FF9E00
constexpr ImU32 kColSunsetGold = IM_COL32(255, 176, 32, 255);  // #FFB020
constexpr ImU32 kColCrimsonPink = IM_COL32(255, 46, 99, 255); // #FF2E63
constexpr ImU32 kColSavedGreen = IM_COL32(46, 204, 113, 255);  // #2ECC71
constexpr ImU32 kColTitleWhite = IM_COL32(255, 240, 248, 255);
constexpr ImU32 kColSubtitle = IM_COL32(213, 180, 224, 255);
constexpr ImU32 kColSoftWhite = IM_COL32(232, 226, 240, 255);
constexpr ImU32 kColTrackBg = IM_COL32(8, 5, 16, 215);
constexpr ImU32 kColTrackBorder = IM_COL32(95, 58, 128, 155);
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

void RenderStealthMinimal(const TelemetrySnapshot& snap, float uiScale, bool alignRight) {
    auto S = [uiScale](float v) { return v * uiScale; };
    const float fontRegSize = S(kFontRegularSize);
    const float fontBoldSize = S(kFontBoldSize);
    const float shadowOff = std::max(1.0f, std::round(uiScale));

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(4.0f), S(4.0f)));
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

        char line1[64]{};
        std::snprintf(
            line1,
            sizeof(line1),
            "%.1f FPS | %.1f ms",
            snap.instantFps,
            static_cast<double>(snap.lastFrameMs));

        char line2[64]{};
        std::snprintf(
            line2,
            sizeof(line2),
            "1%% %.1f | 0.1%% %.1f",
            snap.onePctLowFps,
            snap.pointOnePctLowFps);

        char line3[64]{};
        if (snap.vramValid && snap.vramBudgetMiB > 0.0) {
            std::snprintf(
                line3,
                sizeof(line3),
                "VRAM %.2f / %.2f GB",
                snap.vramUsedMiB / 1024.0,
                snap.vramBudgetMiB / 1024.0);
        } else {
            std::snprintf(line3, sizeof(line3), "VRAM N/A");
        }

        const ImVec2 sz1 = CalcTextExtent(fontBold, fontBoldSize, line1);
        const ImVec2 sz2 = CalcTextExtent(fontReg, fontRegSize, line2);
        const ImVec2 sz3 = CalcTextExtent(fontReg, fontRegSize, line3);

        float recBadgeW = 0.0f;
        if (snap.benchState == BenchmarkState::Recording) {
            recBadgeW = S(54.0f);
        }
        const bool showCornerFlash = IsCornerFlashActive();
        const ImVec2 cornerSz = showCornerFlash
            ? CalcTextExtent(fontReg, fontRegSize, g_cornerFlashText.c_str())
            : ImVec2(0.0f, 0.0f);
        const float boxW = std::max({ sz1.x + recBadgeW, sz2.x, sz3.x, cornerSz.x }) + S(4.0f);
        const float boxH = fontBoldSize + fontRegSize * 2.0f + S(10.0f) +
            (showCornerFlash ? (fontRegSize + S(3.0f)) : 0.0f);

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(boxW, boxH));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float leftX = origin.x;
        const float rightX = origin.x + boxW;
        float y = origin.y;

        if (alignRight) {
            // Line 1: optional red REC dot + FPS | ms
            DrawRightAlignedText(dl, fontBold, fontBoldSize, rightX, y, kColCyan, line1, true, shadowOff);
            if (snap.benchState == BenchmarkState::Recording) {
                const float pulse = 0.55f + 0.45f * static_cast<float>(std::sin(ImGui::GetTime() * 8.0));
                const ImU32 recCol = IM_COL32(255, 46, 99, static_cast<int>(pulse * 255.0f));
                const float recRightX = rightX - sz1.x - S(8.0f);
                const ImVec2 recSz = CalcTextExtent(fontReg, fontRegSize, "REC");
                DrawShadowText(dl, fontReg, fontRegSize, ImVec2(recRightX - recSz.x, y + S(1.0f)), recCol, "REC", shadowOff);
                dl->AddCircleFilled(ImVec2(recRightX - recSz.x - S(8.0f), y + fontBoldSize * 0.5f), S(4.0f), recCol);
            }
            y += fontBoldSize + S(4.0f);

            // Line 2: 1% | 0.1%
            DrawRightAlignedText(dl, fontReg, fontRegSize, rightX, y, kColSoftWhite, line2, true, shadowOff);
            y += fontRegSize + S(3.0f);

            // Line 3: VRAM GB
            ImU32 vramCol = kColSoftWhite;
            if (snap.vramValid && snap.vramBudgetMiB > 0.0) {
                const double ratio = snap.vramUsedMiB / snap.vramBudgetMiB;
                if (ratio > 1.0) {
                    vramCol = kColCrimsonPink;
                } else if (ratio > 0.85) {
                    vramCol = kColSunsetOrange;
                }
            }
            DrawRightAlignedText(dl, fontReg, fontRegSize, rightX, y, vramCol, line3, true, shadowOff);
            if (showCornerFlash) {
                y += fontRegSize + S(3.0f);
                DrawRightAlignedText(
                    dl,
                    fontReg,
                    fontRegSize,
                    rightX,
                    y,
                    kColSunsetGold,
                    g_cornerFlashText.c_str(),
                    true,
                    shadowOff);
            }
        } else {
            // Line 1: FPS | ms + optional red REC dot
            DrawShadowText(dl, fontBold, fontBoldSize, ImVec2(leftX, y), kColCyan, line1, shadowOff);
            if (snap.benchState == BenchmarkState::Recording) {
                const float pulse = 0.55f + 0.45f * static_cast<float>(std::sin(ImGui::GetTime() * 8.0));
                const ImU32 recCol = IM_COL32(255, 46, 99, static_cast<int>(pulse * 255.0f));
                const float dotX = leftX + sz1.x + S(12.0f);
                dl->AddCircleFilled(ImVec2(dotX, y + fontBoldSize * 0.5f), S(4.0f), recCol);
                DrawShadowText(dl, fontReg, fontRegSize, ImVec2(dotX + S(8.0f), y + S(1.0f)), recCol, "REC", shadowOff);
            }
            y += fontBoldSize + S(4.0f);

            // Line 2: 1% | 0.1%
            DrawShadowText(dl, fontReg, fontRegSize, ImVec2(leftX, y), kColSoftWhite, line2, shadowOff);
            y += fontRegSize + S(3.0f);

            // Line 3: VRAM GB
            ImU32 vramCol = kColSoftWhite;
            if (snap.vramValid && snap.vramBudgetMiB > 0.0) {
                const double ratio = snap.vramUsedMiB / snap.vramBudgetMiB;
                if (ratio > 1.0) {
                    vramCol = kColCrimsonPink;
                } else if (ratio > 0.85) {
                    vramCol = kColSunsetOrange;
                }
            }
            DrawShadowText(dl, fontReg, fontRegSize, ImVec2(leftX, y), vramCol, line3, shadowOff);
            if (showCornerFlash) {
                y += fontRegSize + S(3.0f);
                DrawShadowText(dl, fontReg, fontRegSize, ImVec2(leftX, y), kColSunsetGold, g_cornerFlashText.c_str(), shadowOff);
            }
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
        const float panelH = showStatusLine ? S(270.0f) : S(252.0f);

        const ImVec2 winPos = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(panelW, panelH));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float x0 = winPos.x + padX;
        const float x1 = winPos.x + panelW - padX;

        // 1. Top header strip (magenta-tinted gradient banner)
        dl->AddRectFilledMultiColor(
            winPos,
            ImVec2(winPos.x + panelW, winPos.y + headerH),
            IM_COL32(115, 18, 84, 185),
            IM_COL32(36, 10, 52, 150),
            IM_COL32(28, 8, 44, 150),
            IM_COL32(90, 14, 68, 185));
        dl->AddLine(
            ImVec2(winPos.x, winPos.y + headerH),
            ImVec2(winPos.x + panelW, winPos.y + headerH),
            IM_COL32(255, 46, 147, 175),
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
        dl->AddText(
            fontReg,
            fontRegSize,
            ImVec2(subX, winPos.y + S(7.5f)),
            kColSubtitle,
            "// VICE TELEMETRY");
#if VICEMON_ENABLE_WAYPOINTS
        const ImVec2 subSz = CalcTextExtent(fontReg, fontRegSize, "// VICE TELEMETRY");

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
            pillBorder = IM_COL32(0, 245, 212, 165);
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
        DrawRightAlignedText(dl, fontBold, fontBoldSize, col1Right, rowY, kColCyan, valBuf);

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
        float peakMs = 33.3f;
        for (size_t i = 0; i < sampleCount; ++i) {
            peakMs = std::max(peakMs, telemetry.GetRecentFrameTimeMs(i, sampleCount));
        }
        const float scaleMax = std::clamp(std::max(50.0f, peakMs * 1.15f), 50.0f, 120.0f);

        // Subtle horizontal 16.67ms & 33.33ms reference guides
        const float ref16Y = histMax.y - (16.67f / scaleMax) * (histH - S(4.0f)) - S(2.0f);
        const float ref33Y = histMax.y - (33.33f / scaleMax) * (histH - S(4.0f)) - S(2.0f);
        dl->AddLine(ImVec2(histMin.x + S(1.0f), ref16Y), ImVec2(histMax.x - S(1.0f), ref16Y), IM_COL32(0, 245, 212, 30), S(1.0f));
        dl->AddLine(ImVec2(histMin.x + S(1.0f), ref33Y), ImVec2(histMax.x - S(1.0f), ref33Y), IM_COL32(255, 158, 0, 38), S(1.0f));

        const float plotLeft = histMin.x + S(2.0f);
        const float plotW = innerW - S(4.0f);
        const float slotW = plotW / static_cast<float>(kHistWindow);
        const float barW = std::max(1.5f * uiScale, slotW - 0.8f * uiScale);
        const size_t startSlot = kHistWindow - sampleCount;

        for (size_t i = 0; i < sampleCount; ++i) {
            const float ftMs = telemetry.GetRecentFrameTimeMs(i, sampleCount);
            const float norm = std::clamp(ftMs / scaleMax, 0.04f, 1.0f);
            const float barH = std::max(S(2.0f), norm * (histH - S(4.0f)));
            const float bx0 = plotLeft + static_cast<float>(startSlot + i) * slotW;
            const float bx1 = bx0 + barW;
            const float by1 = histMax.y - S(2.0f);
            const float by0 = by1 - barH;

            ImU32 barCol = kColCyan;
            if (ringCount >= Telemetry::kHitchMinBaselineFrames && snap.rollingAvgFrameMs > 0.001) {
                const float hitchCutoff = static_cast<float>(Telemetry::kHitchMultiplier * snap.rollingAvgFrameMs);
                const float warnCutoff = static_cast<float>(1.5 * snap.rollingAvgFrameMs);
                if (ftMs > hitchCutoff) {
                    barCol = kColHotPinkFull;
                } else if (ftMs > warnCutoff) {
                    barCol = kColSunsetOrange;
                }
            }
            dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), barCol);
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

        char legend[160]{};
        std::snprintf(
            legend,
            sizeof(legend),
            "[%s] Mode  [%s] Record  [%s] Reset  [%s] Corner",
            hkHud.c_str(),
            hkBench.c_str(),
            hkReset.c_str(),
            hkCorner.c_str());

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

        // 6. Outer glowing hot-pink border
        const ImVec2 rectMin = ImGui::GetWindowPos();
        const ImVec2 rectMax(rectMin.x + ImGui::GetWindowSize().x, rectMin.y + ImGui::GetWindowSize().y);
        dl->PushClipRectFullScreen();
        dl->AddRect(
            ImVec2(rectMin.x - S(0.5f), rectMin.y - S(0.5f)),
            ImVec2(rectMax.x + S(0.5f), rectMax.y + S(0.5f)),
            kColHotPinkGlow,
            S(5.0f),
            0,
            S(3.0f));
        dl->AddRect(rectMin, rectMax, kColHotPink, S(4.0f), 0, S(1.5f));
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
    style.WindowRounding = 4.0f;
    style.FrameRounding = 3.0f;
    style.WindowBorderSize = 0.0f;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(13.0f / 255.0f, 8.0f / 255.0f, 24.0f / 255.0f, 0.85f);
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
        const bool alignRight = (config.hudCorner == HudCorner::TopRight || config.hudCorner == HudCorner::BottomRight);
        RenderStealthMinimal(snap, uiScale, alignRight);
        return;
    }

#if VICEMON_ENABLE_WAYPOINTS
    RenderFullOutrunDeck(telemetry, snap, sceneStatus, config, uiScale);
#else
    RenderFullOutrunDeck(telemetry, snap, config, uiScale);
#endif
}

} // namespace fb
