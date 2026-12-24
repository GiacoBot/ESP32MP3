#ifndef DISPLAY_MANAGER_H
#define DISPLAY_MANAGER_H

#include <U8g2lib.h>

#include <functional>

#include "MusicPlayer.h"
#include "TextScroller.h"
#include "settings.h"

// What a list remembers between two frames
struct ListState {
    int selected = 0;
    int first_visible = 0;
    int scrolled_item = -1;  // item the scroller refers to
    TextScroller scroller;
};

struct NowPlaying {
    PlayerState state;
    const char* header;
    bool only_header;  // no icons and place in the queue: they would cut it
    int position;      // in the queue
    int count;         // 0 = no music
    int track;         // the scrolling texts start again when it changes
    const char* title;
    const char* artist;
    const char* album;
    uint32_t position_s;
    uint32_t duration_s;  // 0 = unknown
    bool shuffled;
    bool favorite;
    int volume;  // percent, instead of the progress bar. -1 = not shown
};

// Draws the screens on the OLED. Every function draws a whole frame.
class DisplayManager {
public:
    DisplayManager();
    bool initialize();

    void drawSplash();
    void drawLoading(int done, int total);
    // Shows empty_text, which can have two lines, when count is 0. A small
    // arrow marks the item number `playing`, -1 = none.
    void drawList(const char* header, ListState& list, int count,
                  const std::function<const char*(int)>& text, const char* empty_text, int playing = -1);
    void drawPrompt(const char* header, const char* line, const char* name, const char* button);
    void drawNowPlaying(const NowPlaying& view);

    // Call at every refresh: full brightness comes back at once, while the
    // light goes down little by little
    void setDimmed(bool dimmed);
    int getBrightness() const { return brightness; }

    // Prints the last frame as a PBM image (serial console)
    void dump(Print& out);

private:
    void begin(const char* header);
    void drawCentered(int y, const char* text);
    void drawScrolling(int x, int y, const char* text, TextScroller& scroller);
    void drawBar(int x, int y, int width, int height, float level);
    void drawHeader(const char* text, int right);

    U8G2_DISPLAY_TYPE u8g2;
    int brightness = 0;
    int now_playing_track = -1;
    TextScroller title_scroller;
    TextScroller artist_scroller;
    TextScroller album_scroller;
};

#endif  // DISPLAY_MANAGER_H
