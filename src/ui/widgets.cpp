#include "ui/widgets.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <switch.h>

namespace nox::ui {
namespace {

std::array g_font_ids{-1, -1, -1, -1};

// ---------------------------------------------------------------------------------------------
// Animated focus ring (Onyx Shell geometry + Switch 2 style shimmer, in Nox teal palette)
// ---------------------------------------------------------------------------------------------

// Damped spring: reaches the target quickly with a slight overshoot and bounce.
struct Spring {
    float x = 0.0f;
    float v = 0.0f;

    void Step(float target, float dt, float freq, float damping) {
        const float w = 2.0f * static_cast<float>(M_PI) * freq;
        if (std::fabs(x - target) < 0.0005f && std::fabs(v) < 0.001f) {
            x = target;
            v = 0.0f;
            return;
        }
        const int n = std::max(1, static_cast<int>(std::ceil(dt / 0.004f)));
        const float h = dt / static_cast<float>(n);
        for (int i = 0; i < n; ++i) {
            v += (-w * w * (x - target) - 2.0f * damping * w * v) * h;
            x += v * h;
        }
    }
};

struct RingSlot {
    bool live = false;
    u64 last_frame = 0;
    float tx = 0.0f, ty = 0.0f, tw = 0.0f, th = 0.0f; // Last target rect
    Spring sx, sy, sw, sh;                            // Glide toward the target rect
    Spring pop{1.0f, 0.0f};                           // Pop-in bounce on target change
};

constexpr int RING_SLOTS = 4;
constexpr float RING_GLIDE_FREQ = 8.0f;
constexpr float RING_GLIDE_DAMPING = 0.82f;
constexpr float RING_POP_FREQ = 7.0f;
constexpr float RING_POP_DAMPING = 0.42f;
constexpr float RING_POP_START = 1.06f;
constexpr float RING_POP_PX = 50.0f; // Pop scale -> pixels of growth per side
constexpr float RING_SHIMMER_SPEED = 0.9f;
constexpr float RING_SPAN = 1.35f;

std::array<RingSlot, RING_SLOTS> g_ring_slots{};
u64 g_frame = 1;
float g_time = 0.0f;
float g_dt = 1.0f / 60.0f;
u64 g_last_tick_ns = 0;

// Teal shimmer palette: main gradient drifts between cyan-blue and green-teal; a lighter highlight sweeps over it.
NVGcolor ShimmerA0(float a) { return nvgRGBAf(0x1B / 255.0f, 0xA6 / 255.0f, 0xD7 / 255.0f, a); }
NVGcolor ShimmerA1(float a) { return nvgRGBAf(0x1B / 255.0f, 0xD7 / 255.0f, 0x9B / 255.0f, a); }
NVGcolor ShimmerH0(float a) { return nvgRGBAf(0x8C / 255.0f, 0xF5 / 255.0f, 0xFF / 255.0f, a); }
NVGcolor ShimmerH1(float a) { return nvgRGBAf(0x7D / 255.0f, 0xFF / 255.0f, 0xD6 / 255.0f, a); }

void AddStrokeRects(NVGcontext* vg, float x, float y, float w, float h, float t) {
    const float inner_h = h - t * 2.0f;
    nvgRect(vg, x, y, w, t);
    nvgRect(vg, x, y + h - t, w, t);
    if (inner_h > 0.0f) {
        nvgRect(vg, x, y + t, t, inner_h);
        nvgRect(vg, x + w - t, y + t, t, inner_h);
    }
}

// One rotating gradient pass over the border. The angle is measured in fractions of the sides,
// so the colour travels as an even wave on any aspect ratio (wide rows, square tiles, buttons).
void ShimmerPass(NVGcontext* vg, float x, float y, float w, float h, float t, NVGcolor c0, NVGcolor c1, float angle) {
    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float gx = std::cos(angle) * 2.0f / w;
    const float gy = std::sin(angle) * 2.0f / h;
    const float k = RING_SPAN / (gx * gx + gy * gy);
    nvgBeginPath(vg);
    AddStrokeRects(vg, x, y, w, h, t);
    nvgFillPaint(vg, nvgLinearGradient(vg, cx - gx * k, cy - gy * k, cx + gx * k, cy + gy * k, c0, c1));
    nvgFill(vg);
}

void DrawShimmerBorder(NVGcontext* vg, float x, float y, float w, float h, float t) {
    const float an = g_time * RING_SHIMMER_SPEED;
    ShimmerPass(vg, x, y, w, h, t, ShimmerA0(1.0f), ShimmerA1(1.0f), an);
    ShimmerPass(vg, x, y, w, h, t, ShimmerH0(0.55f), ShimmerH1(0.0f), an + static_cast<float>(M_PI) * 0.5f);
}

// Soft breathing glow around the ring.
void DrawRingGlow(NVGcontext* vg, float x, float y, float w, float h) {
    constexpr float REACH = 16.0f;
    const float breathe = 0.5f + 0.5f * std::sin(g_time * 2.4f);
    const float alpha = 0.10f + 0.12f * breathe;
    NVGcolor inner = theme::Accent();
    inner.a = alpha;
    NVGcolor outer = theme::Accent();
    outer.a = 0.0f;
    nvgBeginPath(vg);
    nvgRect(vg, x - REACH, y - REACH, w + REACH * 2.0f, h + REACH * 2.0f);
    nvgRect(vg, x, y, w, h);
    nvgPathWinding(vg, NVG_HOLE);
    nvgFillPaint(vg, nvgBoxGradient(vg, x, y, w, h, 0.0f, REACH, inner, outer));
    nvgFill(vg);
}

} // namespace

void FocusRingBeginFrame() {
    const u64 now_ns = armTicksToNs(armGetSystemTick());
    if (g_last_tick_ns != 0) {
        g_dt = std::clamp(static_cast<float>(now_ns - g_last_tick_ns) * 1e-9f, 0.001f, 0.05f);
    }
    g_last_tick_ns = now_ns;
    g_time += g_dt;
    ++g_frame;
}

void SetTextFontIds(int standard_id, int monospace_id, int navigation_id, int navigation_emphasis_id) {
    g_font_ids = {standard_id, monospace_id, navigation_id, navigation_emphasis_id >= 0 ? navigation_emphasis_id : navigation_id};
}

void BindTextFont(NVGcontext* vg, TextFont font) {
    const int requested_id = g_font_ids[static_cast<size_t>(font)];
    const int id = requested_id >= 0 ? requested_id : g_font_ids[static_cast<size_t>(TextFont::Standard)];
    if (id >= 0) {
        nvgFontFaceId(vg, id);
    } else {
        nvgFontFace(vg, "Standard");
    }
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

void DrawFocusFrame(NVGcontext* vg, float x, float y, float w, float h, bool outset, int slot) {
    const float b = theme::FOCUS_BORDER;
    const float g = theme::FOCUS_GAP;
    RingSlot& s = g_ring_slots[static_cast<size_t>(std::clamp(slot, 0, RING_SLOTS - 1))];

    // Rect the ring is drawn around (glided), and its pop growth in px per side.
    float ix = x, iy = y, iw = w, ih = h;
    float grow = 0.0f;

    // A slot already drawn this frame (e.g. a module button under a modal) is drawn statically.
    if (!(s.live && s.last_frame == g_frame)) {
        const bool fresh = !s.live || g_frame - s.last_frame > 1;
        if (fresh) {
            s.sx = {x, 0.0f};
            s.sy = {y, 0.0f};
            s.sw = {w, 0.0f};
            s.sh = {h, 0.0f};
            s.pop = {RING_POP_START, 0.0f};
        } else {
            const float moved = std::fabs(x - s.tx) + std::fabs(y - s.ty) + std::fabs(w - s.tw) + std::fabs(h - s.th);
            if (moved > 2.0f && std::fabs(s.pop.x - 1.0f) < 0.02f) {
                s.pop.x = RING_POP_START;
            }
        }
        s.tx = x;
        s.ty = y;
        s.tw = w;
        s.th = h;
        s.sx.Step(x, g_dt, RING_GLIDE_FREQ, RING_GLIDE_DAMPING);
        s.sy.Step(y, g_dt, RING_GLIDE_FREQ, RING_GLIDE_DAMPING);
        s.sw.Step(w, g_dt, RING_GLIDE_FREQ, RING_GLIDE_DAMPING);
        s.sh.Step(h, g_dt, RING_GLIDE_FREQ, RING_GLIDE_DAMPING);
        s.pop.Step(1.0f, g_dt, RING_POP_FREQ, RING_POP_DAMPING);
        s.live = true;
        s.last_frame = g_frame;

        ix = s.sx.x;
        iy = s.sy.x;
        iw = std::max(1.0f, s.sw.x);
        ih = std::max(1.0f, s.sh.x);
        grow = (s.pop.x - 1.0f) * RING_POP_PX;
    }

    if (outset) {
        // Ring outer edge = item + gap + border (+ pop growth). Dark gap sits between item and ring.
        const float out = g + b + grow;
        const float ox = ix - out;
        const float oy = iy - out;
        const float ow = iw + out * 2.0f;
        const float oh = ih + out * 2.0f;

        DrawRingGlow(vg, ox, oy, ow, oh);

        nvgBeginPath(vg);
        nvgRect(vg, ox + b, oy + b, ow - b * 2.0f, oh - b * 2.0f);
        nvgRect(vg, ix, iy, iw, ih);
        nvgPathWinding(vg, NVG_HOLE);
        nvgFillColor(vg, theme::FocusGap());
        nvgFill(vg);

        DrawShimmerBorder(vg, ox, oy, ow, oh, b);
    } else {
        const float ox = ix - grow;
        const float oy = iy - grow;
        const float ow = iw + grow * 2.0f;
        const float oh = ih + grow * 2.0f;

        DrawRingGlow(vg, ox, oy, ow, oh);

        constexpr float ig = 2.0f;
        DrawRectStroke(vg, ox + b, oy + b, ow - b * 2.0f, oh - b * 2.0f, ig, theme::FocusGap());
        DrawShimmerBorder(vg, ox, oy, ow, oh, b);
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

void DrawText(NVGcontext* vg, float x, float y, float size, NVGcolor color, const char* text, int align, TextFont font) {
    BindTextFont(vg, font);
    nvgFontSize(vg, size);
    nvgTextAlign(vg, align);
    nvgFillColor(vg, color);
    nvgText(vg, x, y, text, nullptr);
}

// Zero-allocation O(log N) binary-search UTF-8 truncation on a stack buffer.
void DrawTextTruncated(NVGcontext* vg, float x, float y, float max_w, float size, NVGcolor color, std::string_view text,
                       int align, TextFont font) {
    BindTextFont(vg, font);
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

void DrawButton(NVGcontext* vg, const Rect& r, const char* label, ButtonStyle style, bool focused, int ring_slot) {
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
        DrawFocusFrame(vg, r.x, r.y, r.w, r.h, false, ring_slot);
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
