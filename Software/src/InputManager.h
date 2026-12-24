#ifndef INPUT_MANAGER_H
#define INPUT_MANAGER_H

#include <Arduino.h>

enum class Button : uint8_t { NONE, UP, DOWN, LEFT, RIGHT, ENTER };

struct InputEvent {
    Button button;
    int repeats;  // 0 when pressed, then grows while UP or DOWN are held
};

// Reads the five buttons, removing the contact bounces
class InputManager {
public:
    void initialize();

    // Call from loop(). One event at a time, Button::NONE if nothing happened.
    InputEvent read();

    // Simulates a press (serial console)
    void inject(Button button) { injected_ = button; }

private:
    static const int COUNT = 5;
    struct State {
        bool pressed = false;
        uint32_t changed_ms = 0;  // last accepted change
        uint32_t repeat_ms = 0;   // next repetition
        int repeats = 0;
    };
    State states_[COUNT];
    Button injected_ = Button::NONE;
};

#endif  // INPUT_MANAGER_H
