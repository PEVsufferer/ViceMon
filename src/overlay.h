// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.h"
#if VICEMON_ENABLE_WAYPOINTS
#include "scene_control.h"
#endif
#include "telemetry.h"

namespace fb {

void InitOverlayStyle();
void LoadOverlayFonts();
void ShutdownOverlay();
void NotifyCornerChanged(HudCorner corner);
#if VICEMON_ENABLE_WAYPOINTS
void RenderOverlay(
    const Telemetry& telemetry,
    const SceneStatusSnapshot& sceneStatus,
    const Config& config,
    HudMode mode,
    uint32_t backbufferWidth,
    uint32_t backbufferHeight);
#else
void RenderOverlay(
    const Telemetry& telemetry,
    const Config& config,
    HudMode mode,
    uint32_t backbufferWidth,
    uint32_t backbufferHeight);
#endif

} // namespace fb
