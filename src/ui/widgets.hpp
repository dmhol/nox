#pragma once

#include "features/module.hpp"
#include "ui/theme.hpp"
#include <nanovg.h>
#include <string>
#include <string_view>

namespace nox::ui {

enum class TextFont {
    Standard,
    Monospace,
    Navigation,
    NavigationEmphasis,
};

void SetTextFontIds(int standard_id, int monospace_id, int navigation_id, int navigation_emphasis_id);
void BindTextFont(NVGcontext* vg, TextFont font = TextFont::Standard);

void DrawRectFill(NVGcontext* vg, float x, float y, float w, float h, NVGcolor color);
void DrawRectStroke(NVGcontext* vg, float x, float y, float w, float h, float width, NVGcolor color);
// Call once at the start of every frame: advances the focus-ring animation clock.
void FocusRingBeginFrame();
// Animated focus ring (glide + pop + teal shimmer + breathing glow). `slot` keeps independent
// animation state: 0 lists/grids, 1 buttons, 2 modal buttons, 3 progress screen.
void DrawFocusFrame(NVGcontext* vg, float x, float y, float w, float h, bool outset = true, int slot = 0);
void DrawLine(NVGcontext* vg, float x1, float y1, float x2, float y2, float width, NVGcolor color);

void DrawText(NVGcontext* vg, float x, float y, float size, NVGcolor color, const char* text,
              int align = NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, TextFont font = TextFont::Standard);
void DrawTextTruncated(NVGcontext* vg, float x, float y, float max_w, float size, NVGcolor color, std::string_view text,
                       int align = NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, TextFont font = TextFont::Standard);

enum class ButtonStyle {
    Default,
    Selected,
    Accent,
    Danger,
};

void DrawButton(NVGcontext* vg, const Rect& r, const char* label, ButtonStyle style, bool focused = false, int ring_slot = 1);
void DrawProgressBar(NVGcontext* vg, float x, float y, float w, float h, float ratio);

} // namespace nox::ui
