#pragma once

#include <nanovg.h>

namespace nox::theme {

// Screen coordinates (Switch standard 720p logical canvas)
inline constexpr float SCREEN_W = 1280.0f;
inline constexpr float SCREEN_H = 720.0f;

// Layout constants — exact polished Hekate Nyx dimensions
inline constexpr float TOP_BAR_H    = 48.0f;
inline constexpr float FOOTER_H     = 30.0f;
inline constexpr float PAD_X        = 28.0f;
inline constexpr float PAD_Y        = 20.0f;
inline constexpr float FOCUS_BORDER = 4.0f;  // Thicker crisp cyan active border, 0 radius everywhere
inline constexpr float FOCUS_GAP    = 3.0f;  // Dark separator border between card and cyan focus frame

// Hekate Nyx matte graphite + signature cyan palette
inline NVGcolor Bg()          { return nvgRGB(0x1B, 0x1B, 0x1B); }
inline NVGcolor BarBg()       { return nvgRGB(0x16, 0x16, 0x16); }
inline NVGcolor CardBg()      { return nvgRGB(0x22, 0x22, 0x22); }
inline NVGcolor CardHover()   { return nvgRGB(0x27, 0x27, 0x27); }
inline NVGcolor ArtBg()       { return nvgRGB(0x15, 0x15, 0x15); }
inline NVGcolor ModalBg()     { return nvgRGB(0x1E, 0x1E, 0x1E); }
inline NVGcolor Scrim()       { return nvgRGBA(0x00, 0x00, 0x00, 190); }

inline NVGcolor Border()      { return nvgRGB(0x2E, 0x2E, 0x2E); }
inline NVGcolor BorderStrong(){ return nvgRGB(0x3D, 0x3D, 0x3D); }
inline NVGcolor Divider()     { return nvgRGB(0x2A, 0x2A, 0x2A); }

inline NVGcolor Accent()      { return nvgRGB(0x1B, 0xD7, 0xC4); }
inline NVGcolor AccentBg()    { return nvgRGB(0x1D, 0x28, 0x27); }
inline NVGcolor FocusGap()    { return nvgRGB(0x12, 0x12, 0x12); }
inline NVGcolor TextDark()    { return nvgRGB(0x11, 0x11, 0x11); }

inline NVGcolor Text()        { return nvgRGB(0xF0, 0xF0, 0xF0); }
inline NVGcolor TextTab()     { return nvgRGB(0xB8, 0xB8, 0xB8); } // Higher contrast inactive tabs
inline NVGcolor TextMuted()   { return nvgRGB(0x8C, 0x8C, 0x8C); }

inline NVGcolor Amber()       { return nvgRGB(0xE5, 0xB5, 0x67); }
inline NVGcolor AmberBg()     { return nvgRGB(0x26, 0x21, 0x15); }
inline NVGcolor AmberBorder() { return nvgRGB(0x6B, 0x57, 0x28); }

inline NVGcolor Danger()      { return nvgRGB(0xF2, 0x8B, 0x82); }
inline NVGcolor DangerBg()    { return nvgRGB(0x29, 0x1D, 0x1D); }
inline NVGcolor DangerBorder(){ return nvgRGB(0x7A, 0x38, 0x38); }

} // namespace nox::theme
