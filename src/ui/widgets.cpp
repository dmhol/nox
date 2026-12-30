#include "ui/widgets.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace nox::ui {
namespace {

int g_default_font_id = -1;

inline void BindDefaultFont(NVGcontext* vg) {
    if (g_default_font_id >= 0) {
        nvgFontFaceId(vg, g_default_font_id);
    } else {
        nvgFontFace(vg, "Standard");
    }
}

} // namespace

void SetDefaultFontId(int font_id) {
    g_default_font_id = font_id;
}

int DefaultFontId() {
    return g_default_font_id;
}

void DrawRectFill(NVGcontext* vg, float x, float y, float w, float h, NVGcolor color) {
    nvgBeginPath(vg);
    nvgRect(vg, x, y, w, h);
    nvgFillColor(vg, color);
    nvgFill(vg);
}

// Renders axis-aligned 0px-radius borders as 4 non-overlapping filled rectangles in a single path:
// ~3-4x fewer NanoVG stroke vertices and pixel-sharp edges with zero miter-join artifacts.
void DrawRectStroke(NVGcontext* vg, float x, float y, float w, float h, float width, NVGcolor color) {
    if (width <= 0.0f || w <= 0.0f || h <= 0.0f) {
        return;
    }
    const float t = std::min(width, std::min(w, h) * 0.5f);
    const float inner_h = h - t * 2.0f;

    nvgBeginPath(vg);
    nvgRect(vg, x, y, w, t);                         // Top
    nvgRect(vg, x, y + h - t, w, t);                 // Bottom
    if (inner_h > 0.0f) {
        nvgRect(vg, x, y + t, t, inner_h);           // Left
        nvgRect(vg, x + w - t, y + t, t, inner_h);   // Right
    }
    nvgFillColor(vg, color);
    nvgFill(vg);
}

void DrawFocusFrame(NVGcontext* vg, float x, float y, float w, float h, bool outset) {
    const float b = theme::FOCUS_BORDER;
    const float g = theme::FOCUS_GAP;
    if (outset) {
        DrawRectStroke(vg, x - g, y - g, w + g * 2.0f, h + g * 2.0f, g, theme::FocusGap());
        const float out = g + b;
        DrawRectStroke(vg, x - out, y - out, w + out * 2.0f, h + out * 2.0f, b, theme::Accent());
    } else {
        DrawRectStroke(vg, x, y, w, h, b, theme::Accent());
        const float ig = 2.0f;
        DrawRectStroke(vg, x + b, y + b, w - b * 2.0f, h - b * 2.0f, ig, theme::FocusGap());
    }
}

void DrawLine(NVGcontext* vg, float x1, float y1, float x2, float y2, float width, NVGcolor color) {
    // Fast pixel-aligned path for horizontal/vertical UI dividers
    if (std::fabs(y1 - y2) < 0.01f) {
        const float lx = std::min(x1, x2);
        DrawRectFill(vg, lx, y1 - width * 0.5f, std::fabs(x2 - x1), width, color);
        return;
    }
    if (std::fabs(x1 - x2) < 0.01f) {
        const float ly = std::min(y1, y2);
        DrawRectFill(vg, x1 - width * 0.5f, ly, width, std::fabs(y2 - y1), color);
        return;
    }
    nvgBeginPath(vg);
    nvgMoveTo(vg, x1, y1);
    nvgLineTo(vg, x2, y2);
    nvgStrokeWidth(vg, width);
    nvgStrokeColor(vg, color);
    nvgStroke(vg);
}

void DrawText(NVGcontext* vg, float x, float y, float size, NVGcolor color, const char* text, int align) {
    BindDefaultFont(vg);
    nvgFontSize(vg, size);
    nvgTextAlign(vg, align);
    nvgFillColor(vg, color);
    nvgText(vg, x, y, text, nullptr);
}

// Zero-allocation O(log N) binary-search UTF-8 truncation on a stack buffer.
void DrawTextTruncated(NVGcontext* vg, float x, float y, float max_w, float size, NVGcolor color, std::string_view text, int align) {
    BindDefaultFont(vg);
    nvgFontSize(vg, size);
    nvgTextAlign(vg, align);
    nvgFillColor(vg, color);

    if (text.empty()) {
        return;
    }

    const float full_w = nvgTextBounds(vg, 0, 0, text.data(), text.data() + text.size(), nullptr);
    if (full_w <= max_w || text.size() <= 4) {
        nvgText(vg, x, y, text.data(), text.data() + text.size());
        return;
    }

    // Collect UTF-8 codepoint boundary offsets into stack array (capped at 250 bytes for display)
    constexpr size_t MAX_BYTES = 248;
    const size_t limit = std::min(text.size(), MAX_BYTES);
    size_t boundaries[MAX_BYTES + 1];
    size_t num_cp = 0;
    for (size_t i = 0; i < limit; ) {
        boundaries[num_cp++] = i;
        const unsigned char c = static_cast<unsigned char>(text[i]);
        size_t step = 1;
        if ((c & 0xE0) == 0xC0) step = 2;
        else if ((c & 0xF0) == 0xE0) step = 3;
        else if ((c & 0xF8) == 0xF0) step = 4;
        i = std::min(limit, i + step);
    }
    boundaries[num_cp] = limit;

    char buf[MAX_BYTES + 4];
    size_t lo = 0;
    size_t hi = num_cp;
    size_t best_len = 0;

    while (lo < hi) {
        const size_t mid = lo + (hi - lo + 1) / 2;
        const size_t byte_len = boundaries[mid];
        std::memcpy(buf, text.data(), byte_len);
        buf[byte_len]     = '.';
        buf[byte_len + 1] = '.';
        buf[byte_len + 2] = '.';
        const float w = nvgTextBounds(vg, 0, 0, buf, buf + byte_len + 3, nullptr);
        if (w <= max_w) {
            best_len = byte_len;
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }

    std::memcpy(buf, text.data(), best_len);
    buf[best_len]     = '.';
    buf[best_len + 1] = '.';
    buf[best_len + 2] = '.';
    nvgText(vg, x, y, buf, buf + best_len + 3);
}

void DrawButton(NVGcontext* vg, const Rect& r, const char* label, ButtonStyle style, bool focused) {
    NVGcolor bg = theme::CardBg();
    NVGcolor border = theme::BorderStrong();
    NVGcolor fg = theme::Text();
    float stroke = 1.0f;

    switch (style) {
        case ButtonStyle::Default:
            break;
        case ButtonStyle::Selected:
            bg = theme::AccentBg();
            border = theme::Accent();
            fg = theme::Accent();
            stroke = 2.0f;
            break;
        case ButtonStyle::Accent:
            bg = theme::Accent();
            border = theme::Accent();
            fg = theme::TextDark();
            stroke = 2.0f;
            break;
        case ButtonStyle::Danger:
            bg = theme::DangerBg();
            border = theme::DangerBorder();
            fg = theme::Danger();
            stroke = 1.5f;
            break;
    }

    DrawRectFill(vg, r.x, r.y, r.w, r.h, bg);
    if (focused) {
        DrawFocusFrame(vg, r.x, r.y, r.w, r.h, false);
    } else {
        DrawRectStroke(vg, r.x, r.y, r.w, r.h, stroke, border);
    }
    DrawTextTruncated(vg, r.x + r.w * 0.5f, r.y + r.h * 0.5f, r.w - 16.0f, 16.0f, fg, label, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
}

void DrawProgressBar(NVGcontext* vg, float x, float y, float w, float h, float ratio) {
    const float clamped = std::clamp(ratio, 0.0f, 1.0f);
    DrawRectFill(vg, x, y, w, h, nvgRGB(0x2D, 0x2D, 0x2D));
    if (clamped > 0.0f) {
        DrawRectFill(vg, x, y, w * clamped, h, theme::Accent());
    }
}

} // namespace nox::ui
