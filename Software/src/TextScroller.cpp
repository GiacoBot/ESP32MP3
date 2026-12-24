#include "TextScroller.h"

#include "settings.h"

int TextScroller::update(int text_width, int available_width) {
    const int distance = text_width - available_width;
    if (distance <= 0) return 0;
    const uint32_t scroll_ms = distance * MENU_SCROLL_SPEED;
    const uint32_t elapsed = (millis() - start_ms) % (scroll_ms + 2 * MENU_SCROLL_DELAY);
    if (elapsed <= MENU_SCROLL_DELAY) return 0;
    return min(distance, (int)((elapsed - MENU_SCROLL_DELAY) / MENU_SCROLL_SPEED));
}
