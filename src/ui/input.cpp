#include "ui/input.hpp"
#include <cmath>

namespace nox::ui {
namespace {

constexpr u64 DIR_MASK = HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right |
                         HidNpadButton_StickLUp | HidNpadButton_StickLDown | HidNpadButton_StickLLeft | HidNpadButton_StickLRight;

constexpr u64 REPEAT_INITIAL_NS = 320'000'000ULL;
constexpr u64 REPEAT_RATE_NS    =  85'000'000ULL;

u64 NormalizeDir(u64 mask) {
    u64 out = mask;
    if (mask & HidNpadButton_StickLUp)    out |= HidNpadButton_Up;
    if (mask & HidNpadButton_StickLDown)  out |= HidNpadButton_Down;
    if (mask & HidNpadButton_StickLLeft)  out |= HidNpadButton_Left;
    if (mask & HidNpadButton_StickLRight) out |= HidNpadButton_Right;
    return out;
}

} // namespace

void InputManager::Init() {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&m_pad);
    hidInitializeTouchScreen();
}

InputState InputManager::Poll() {
    padUpdate(&m_pad);

    InputState st{};
    const u64 raw_down = NormalizeDir(padGetButtonsDown(&m_pad));
    const u64 raw_held = NormalizeDir(padGetButtons(&m_pad));
    st.down_raw = raw_down;
    st.held = raw_held;
    st.down = raw_down;

    // Smooth D-pad / stick key repeat
    const u64 now_ns = armTicksToNs(armGetSystemTick());
    const u64 dir_down = raw_down & (HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right);
    const u64 dir_held = raw_held & (HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right);

    if (dir_down) {
        m_repeat_dir = dir_down;
        m_repeat_next_ns = now_ns + REPEAT_INITIAL_NS;
    } else if (m_repeat_dir && (dir_held & m_repeat_dir)) {
        if (now_ns >= m_repeat_next_ns) {
            st.down |= m_repeat_dir;
            m_repeat_next_ns = now_ns + REPEAT_RATE_NS;
        }
    } else {
        m_repeat_dir = 0;
    }

    // Touch screen tap detection
    HidTouchScreenState touch{};
    if (hidGetTouchScreenStates(&touch, 1) && touch.count > 0) {
        const float tx = static_cast<float>(touch.touches[0].x);
        const float ty = static_cast<float>(touch.touches[0].y);
        st.touch_down = true;
        st.touch_x = tx;
        st.touch_y = ty;
        if (!m_was_touching) {
            m_was_touching = true;
            m_touch_start_x = tx;
            m_touch_start_y = ty;
        }
        m_touch_last_x = tx;
        m_touch_last_y = ty;
    } else if (m_was_touching) {
        m_was_touching = false;
        const float dx = m_touch_last_x - m_touch_start_x;
        const float dy = m_touch_last_y - m_touch_start_y;
        if (std::fabs(dx) < 24.0f && std::fabs(dy) < 24.0f) {
            st.touch_tap = true;
            st.touch_x = m_touch_last_x;
            st.touch_y = m_touch_last_y;
        }
    }

    return st;
}

} // namespace nox::ui
