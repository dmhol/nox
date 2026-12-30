#pragma once

#include "features/module.hpp"
#include "ui/theme.hpp"
#include <nanovg.h>
#include <string>
#include <string_view>

namespace nox::ui {

void SetDefaultFontId(int font_id);
int DefaultFontId();

void DrawRectFill(NVGcontext* vg, float x, float y, float w, float h, NVGcolor color);
void DrawRectStroke(NVGcontext* vg, float x, float y, float w, float h, float width, NVGcolor color);
void DrawFocusFrame(NVGcontext* vg, float x, float y, float w, float h, bool outset = true);
void DrawLine(NVGcontext* vg, float x1, float y1, float x2, float y2, float width, NVGcolor color);

void DrawText(NVGcontext* vg, float x, float y, float size, NVGcolor color, const char* text, int align = NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
void DrawTextTruncated(NVGcontext* vg, float x, float y, float max_w, float size, NVGcolor color, std::string_view text, int align = NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);

enum class ButtonStyle {
    Default,
    Selected,
    Accent,
    Danger,
};

void DrawButton(NVGcontext* vg, const Rect& r, const char* label, ButtonStyle style, bool focused = false);
void DrawProgressBar(NVGcontext* vg, float x, float y, float w, float h, float ratio);

} // namespace nox::ui
