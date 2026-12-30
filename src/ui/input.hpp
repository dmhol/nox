#pragma once

#include <switch.h>

namespace nox::ui {

struct InputState {
    u64 down{0};       // newly pressed or repeated directional
    u64 down_raw{0};   // strictly newly pressed (no repeat)
    u64 held{0};

    bool touch_down{false};
    bool touch_tap{false};
    float touch_x{0.0f};
    float touch_y{0.0f};

    bool Pressed(u64 mask) const { return (down & mask) != 0; }
    bool PressedOnce(u64 mask) const { return (down_raw & mask) != 0; }
};

class InputManager {
public:
    void Init();
    InputState Poll();

private:
    PadState m_pad{};
    u64 m_stick_latch[2]{0, 0};
    u64 m_stick_prev{0};
    u64 m_repeat_dir{0};
    u64 m_repeat_next_ns{0};

    bool m_was_touching{false};
    float m_touch_start_x{0.0f};
    float m_touch_start_y{0.0f};
    float m_touch_last_x{0.0f};
    float m_touch_last_y{0.0f};
};

} // namespace nox::ui
