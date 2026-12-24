#include "InputManager.h"

#include "settings.h"

static const struct {
    uint8_t pin;
    Button button;
} BUTTONS[] = {{BTN_UP, Button::UP},
               {BTN_DOWN, Button::DOWN},
               {BTN_LEFT, Button::LEFT},
               {BTN_RIGHT, Button::RIGHT},
               {BTN_ENTER, Button::ENTER}};

void InputManager::initialize() {
    for (const auto& b : BUTTONS) pinMode(b.pin, INPUT_PULLUP);
}

InputEvent InputManager::read() {
    if (injected_ != Button::NONE) {
        const InputEvent event = {injected_, 0};
        injected_ = Button::NONE;
        return event;
    }
    const uint32_t now = millis();
    for (int i = 0; i < COUNT; i++) {
        State& s = states_[i];
        const bool pressed = digitalRead(BUTTONS[i].pin) == LOW;
        // React to the first contact, then ignore the bounces
        if (pressed != s.pressed && now - s.changed_ms >= DEBOUNCE_DELAY) {
            s.pressed = pressed;
            s.changed_ms = now;
            s.repeat_ms = now + LONG_PRESS_DURATION;
            s.repeats = 0;
            if (pressed) return {BUTTONS[i].button, 0};
        }
        const bool repeats = BUTTONS[i].button == Button::UP || BUTTONS[i].button == Button::DOWN;
        if (repeats && s.pressed && (int32_t)(now - s.repeat_ms) >= 0) {
            s.repeat_ms = now + LONG_PRESS_REPEAT_DELAY;
            return {BUTTONS[i].button, ++s.repeats};
        }
    }
    return {Button::NONE, 0};
}
