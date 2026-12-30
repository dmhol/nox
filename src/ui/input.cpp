#include "ui/input.hpp"
#include <cmath>

namespace nox::ui {
namespace {

constexpr u64 STICK_PSEUDO_MASK =
    HidNpadButton_StickLLeft | HidNpadButton_StickLRight | HidNpadButton_StickLUp | HidNpadButton_StickLDown |
    HidNpadButton_StickRLeft | HidNpadButton_StickRRight | HidNpadButton_StickRUp | HidNpadButton_StickRDown;

constexpr u64 REPEAT_INITIAL_NS = 380'000'000ULL;
constexpr u64 REPEAT_RATE_NS    =  90'000'000ULL;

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

    // Replace raw HOS stick pseudo-buttons with a 4-way filtered latch (Onyx Shell / qlaunch style):
    // strict activation deadzone, narrow vertical cone, and axis locking with hysteresis to prevent
    // accidental diagonal jumps or stick release snapback.
    u64 stick_held = 0;
    for (int s = 0; s < 2; ++s) {
        const HidAnalogStickState st_pos = padGetStickPos(&m_pad, s);
        const float fx = static_cast<float>(st_pos.x) / static_cast<float>(JOYSTICK_MAX);
        const float fy = static_cast<float>(st_pos.y) / static_cast<float>(JOYSTICK_MAX);
        const float ax = std::fabs(fx);
        const float ay = std::fabs(fy);

        const u64 bL = (s == 0) ? HidNpadButton_StickLLeft  : HidNpadButton_StickRLeft;
        const u64 bR = (s == 0) ? HidNpadButton_StickLRight : HidNpadButton_StickRRight;
        const u64 bU = (s == 0) ? HidNpadButton_StickLUp    : HidNpadButton_StickRUp;
        const u64 bD = (s == 0) ? HidNpadButton_StickLDown  : HidNpadButton_StickRDown;

        u64 cur = m_stick_latch[s];
        if (cur == bL || cur == bR) {
            const bool keep_x = (cur == bL) ? (fx <= -0.36f) : (fx >= 0.36f);
            if (ay >= 0.72f && ay > ax * 2.2f) {
                cur = (fy > 0.0f) ? bU : bD; // explicit strict vertical switch
            } else if (!keep_x) {
                cur = (fx <= -0.56f && ax > ay * 1.45f) ? bL
                    : (fx >=  0.56f && ax > ay * 1.45f) ? bR : 0;
            }
        } else if (cur == bU || cur == bD) {
            const bool keep_y = (cur == bU) ? (fy >= 0.38f) : (fy <= -0.38f);
            if (ax >= 0.68f && ax > ay * 2.0f) {
                cur = (fx > 0.0f) ? bR : bL; // explicit strict horizontal switch
            } else if (!keep_y) {
                cur = (fy >=  0.60f && ay > ax * 1.75f) ? bU
                    : (fy <= -0.60f && ay > ax * 1.75f) ? bD : 0;
            }
        } else if (fx * fx + fy * fy >= 0.58f * 0.58f) {
            if (ax >= 0.54f && ax > ay * 1.45f) {
                cur = (fx > 0.0f) ? bR : bL;
            } else if (ay >= 0.60f && ay > ax * 1.75f) {
                cur = (fy > 0.0f) ? bU : bD;
            }
        }

        m_stick_latch[s] = cur;
        stick_held |= cur;
    }

    const u64 stick_down = stick_held & ~m_stick_prev;
    m_stick_prev = stick_held;

    const u64 raw_down_clean = (padGetButtonsDown(&m_pad) & ~STICK_PSEUDO_MASK) | stick_down;
    const u64 raw_held_clean = (padGetButtons(&m_pad)     & ~STICK_PSEUDO_MASK) | stick_held;

    InputState st{};
    const u64 raw_down = NormalizeDir(raw_down_clean);
    const u64 raw_held = NormalizeDir(raw_held_clean);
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
            st.down |= (m_repeat_dir & dir_held);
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
