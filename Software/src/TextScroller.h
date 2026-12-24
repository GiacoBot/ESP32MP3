#ifndef TEXT_SCROLLER_H
#define TEXT_SCROLLER_H

#include <Arduino.h>

// Slides a text that is wider than the screen: wait, scroll to the end, wait,
// start again.
class TextScroller {
public:
    // Call when the text changes
    void reset() { start_ms = millis(); }

    // Pixels to move the text to the left. Both widths are in pixels.
    int update(int text_width, int available_width);

private:
    uint32_t start_ms = 0;
};

#endif  // TEXT_SCROLLER_H
