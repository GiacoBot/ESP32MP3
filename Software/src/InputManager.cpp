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
    if (injected_.button != Button::NONE) {
        const InputEvent event = injected_;
        injected_.button = Button::NONE;
        return event;
    }
    const uint32_t now = millis();
    for (int i = 0; i < COUNT; i++) {
        State& s = states_[i];
        const Button button = BUTTONS[i].button;
        const bool pressed = digitalRead(BUTTONS[i].pin) == LOW;
        // React to the first contact, then ignore the bounces
        if (pressed != s.pressed && now - s.changed_ms >= DEBOUNCE_DELAY) {
            const bool was_held = s.held;
            s.pressed = pressed;
            s.changed_ms = now;
            s.repeat_ms = now + LONG_PRESS_DURATION;
            s.repeats = 0;
            s.held = false;
            if (button == Button::ENTER ? !pressed && !was_held : pressed) return {button, 0, false};
        }
        if (!s.pressed || (int32_t)(now - s.repeat_ms) < 0) continue;
        if (button == Button::UP || button == Button::DOWN) {
            s.repeat_ms = now + LONG_PRESS_REPEAT_DELAY;
            return {button, ++s.repeats, false};
        }
        if ((button == Button::ENTER || button == Button::LEFT) && !s.held) {
            s.held = true;
            return {button, 0, true};
        }
    }
    return {Button::NONE, 0, false};
}
