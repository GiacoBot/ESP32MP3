#include "DisplayManager.h"

#define MAIN_FONT u8g2_font_boutique_bitmap_9x9_t_all
#define ICON_FONT u8g2_font_open_iconic_play_1x_t

static const int HEADER_Y = 12;  // text positions are baselines
static const int LIST_Y = 29;
static const int LINE_HEIGHT = 11;
static const int VISIBLE_ITEMS = 4;
static const int SCROLLBAR_WIDTH = 4;
static const int ICON_SIZE = 8;
static const int TEXT_X = 11;  // to the right of an icon

// Person and record, 8x8 (XBM format)
static const uint8_t ARTIST_ICON[] PROGMEM = {0x18, 0x24, 0x24, 0x18, 0x18, 0x66, 0x42, 0x3c};
static const uint8_t ALBUM_ICON[] PROGMEM = {0x3c, 0x42, 0x99, 0xa5, 0xa5, 0x99, 0x42, 0x3c};
// Crossed arrows, heart and loudspeaker
static const uint8_t SHUFFLE_ICON[] PROGMEM = {0x40, 0xe3, 0x54, 0x08, 0x54, 0xe3, 0x40, 0x00};
static const uint8_t FAVORITE_ICON[] PROGMEM = {0x36, 0x7f, 0x7f, 0x7f, 0x3e, 0x1c, 0x08, 0x00};
static const uint8_t VOLUME_ICON[] PROGMEM = {0x08, 0x2c, 0x4f, 0x4f, 0x4f, 0x2c, 0x08, 0x00};

DisplayManager::DisplayManager() : u8g2(U8G2_CONSTRUCTOR_ARGS) {}

bool DisplayManager::initialize() {
    const bool ok = u8g2.begin();
    setDimmed(false);
    return ok;
}

void DisplayManager::setDimmed(bool dimmed) {
    const int wanted = dimmed ? max(DISPLAY_DIM_BRIGHTNESS, brightness - DISPLAY_FADE_STEP) : DISPLAY_BRIGHTNESS;
    if (wanted == brightness) return;
    brightness = wanted;
    u8g2.setContrast(brightness);
}

void DisplayManager::dump(Print& out) { u8g2.writeBufferPBM(out); }

// --- Building blocks ---

void DisplayManager::begin(const char* header) {
    u8g2.clearBuffer();
    u8g2.setFont(MAIN_FONT);
    if (header) drawHeader(header, SCREEN_WIDTH);
}

// Cut before `right`, where something else is drawn
void DisplayManager::drawHeader(const char* text, int right) {
    u8g2.setClipWindow(0, 0, right, HEADER_Y + 3);
    u8g2.drawUTF8(0, HEADER_Y, text);
    u8g2.setMaxClipWindow();
}

void DisplayManager::drawCentered(int y, const char* text) {
    u8g2.drawUTF8(max(0, (SCREEN_WIDTH - (int)u8g2.getUTF8Width(text)) / 2), y, text);
}

// From x to the right edge
void DisplayManager::drawScrolling(int x, int y, const char* text, TextScroller& scroller) {
    const int offset = scroller.update(u8g2.getUTF8Width(text), SCREEN_WIDTH - x);
    u8g2.setClipWindow(x, y - LINE_HEIGHT, SCREEN_WIDTH, y + 3);
    u8g2.drawUTF8(x - offset, y, text);
    u8g2.setMaxClipWindow();
}

void DisplayManager::drawBar(int x, int y, int width, int height, float level) {
    u8g2.drawFrame(x, y, width, height);
    const int fill = (width - 2) * constrain(level, 0.0f, 1.0f);
    if (fill > 0) u8g2.drawBox(x + 1, y + 1, fill, height - 2);
}

// --- Screens ---

void DisplayManager::drawSplash() {
    u8g2.clearBuffer();
    u8g2.drawXBM((SCREEN_WIDTH - LOGO_WIDTH) / 2, (SCREEN_HEIGHT - LOGO_HEIGHT) / 2, LOGO_WIDTH, LOGO_HEIGHT,
                 splash_screen_logo);
    u8g2.sendBuffer();
}

void DisplayManager::drawLoading(int done, int total) {
    char text[32];
    begin("New music found");
    snprintf(text, sizeof(text), "Reading %d of %d", done + 1, total);
    drawCentered(32, text);
    drawBar(10, 42, SCREEN_WIDTH - 20, 8, (float)done / total);
    u8g2.sendBuffer();
}

void DisplayManager::drawList(const char* header, ListState& list, int count,
                              const std::function<const char*(int)>& text, const char* empty_text, int playing) {
    begin(nullptr);
    if (count == 0) {
        drawHeader(header, SCREEN_WIDTH);
        const char* second = strchr(empty_text, '\n');
        const String first = second ? String(empty_text).substring(0, second - empty_text) : String(empty_text);
        u8g2.drawUTF8(0, 32, first.c_str());
        if (second) u8g2.drawUTF8(0, 32 + LINE_HEIGHT, second + 1);
        u8g2.sendBuffer();
        return;
    }

    // The list can shrink, and the selection can move by any amount
    list.selected = constrain(list.selected, 0, count - 1);
    list.first_visible = constrain(list.first_visible, list.selected - VISIBLE_ITEMS + 1, list.selected);
    list.first_visible = constrain(list.first_visible, 0, max(0, count - VISIBLE_ITEMS));
    if (list.scrolled_item != list.selected) {
        list.scrolled_item = list.selected;
        list.scroller.reset();
    }

    char position[16];
    snprintf(position, sizeof(position), "%d/%d", list.selected + 1, count);
    const int position_x = SCREEN_WIDTH - u8g2.getUTF8Width(position);
    u8g2.drawUTF8(position_x, HEADER_Y, position);
    drawHeader(header, position_x - 4);

    const bool scrollbar = count > VISIBLE_ITEMS;
    const int width = scrollbar ? SCREEN_WIDTH - SCROLLBAR_WIDTH : SCREEN_WIDTH;
    for (int i = list.first_visible; i < min(count, list.first_visible + VISIBLE_ITEMS); i++) {
        const int y = LIST_Y + (i - list.first_visible) * LINE_HEIGHT;
        const char* item = text(i);
        const int x = i == playing ? 9 : 2;
        int offset = 0;
        u8g2.setClipWindow(0, y - LINE_HEIGHT + 2, width, y + 2);
        if (i == list.selected) {
            offset = list.scroller.update(u8g2.getUTF8Width(item), width - 2 - x);
            u8g2.drawBox(0, y - LINE_HEIGHT + 2, width, LINE_HEIGHT);
            u8g2.setDrawColor(0);
        }
        if (i == playing) {
            for (int column = 0; column < 4; column++) u8g2.drawVLine(2 + column, y - 7 + column, 7 - 2 * column);
            u8g2.setClipWindow(x, y - LINE_HEIGHT + 2, width, y + 2);
        }
        u8g2.drawUTF8(x - offset, y, item);
        u8g2.setDrawColor(1);
        u8g2.setMaxClipWindow();
    }

    if (scrollbar) {
        const int top = LIST_Y - LINE_HEIGHT + 2;
        const int height = SCREEN_HEIGHT - top;
        const int handle = max(4, height * VISIBLE_ITEMS / count);
        const int y = (height - handle) * list.first_visible / (count - VISIBLE_ITEMS);
        u8g2.drawVLine(SCREEN_WIDTH - 2, top, height);
        u8g2.drawBox(SCREEN_WIDTH - 3, top + y, 3, handle);
    }
    u8g2.sendBuffer();
}

void DisplayManager::drawPrompt(const char* header, const char* line, const char* name, const char* button) {
    begin(header);
    drawCentered(30, line);
    drawCentered(42, name);
    u8g2.drawButtonUTF8(SCREEN_WIDTH / 2, SCREEN_HEIGHT - 6, U8G2_BTN_INV | U8G2_BTN_HCENTER | U8G2_BTN_BW1, 0, 5, 2,
                        button);
    u8g2.sendBuffer();
}

static int formatTime(char* out, size_t size, uint32_t seconds) {
    if (seconds >= 3600) return snprintf(out, size, "%u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
    return snprintf(out, size, "%u:%02u", seconds / 60, seconds % 60);
}

void DisplayManager::drawNowPlaying(const NowPlaying& view) {
    begin(nullptr);
    if (view.count == 0) {
        drawHeader(view.header, SCREEN_WIDTH);
        drawCentered(38, "No music found");
        u8g2.sendBuffer();
        return;
    }
    if (now_playing_track != view.track) {
        now_playing_track = view.track;
        title_scroller.reset();
        artist_scroller.reset();
        album_scroller.reset();
    }

    // Header, icons and place in the queue
    char text[32];
    int x = SCREEN_WIDTH;
    if (!view.only_header) {
        const int icon_y = HEADER_Y - ICON_SIZE + 1;
        snprintf(text, sizeof(text), "%d/%d", view.position + 1, view.count);
        x -= u8g2.getUTF8Width(text);
        u8g2.drawUTF8(x, HEADER_Y, text);
        if (view.shuffled) u8g2.drawXBMP(x -= ICON_SIZE + 2, icon_y, ICON_SIZE, ICON_SIZE, SHUFFLE_ICON);
        if (view.favorite) u8g2.drawXBMP(x -= ICON_SIZE + 2, icon_y, ICON_SIZE, ICON_SIZE, FAVORITE_ICON);
        x -= 4;
    }
    drawHeader(view.header, x);

    drawScrolling(TEXT_X, 26, view.title, title_scroller);
    if (view.artist[0]) {
        u8g2.drawXBMP(0, 38 - ICON_SIZE + 2, ICON_SIZE, ICON_SIZE, ARTIST_ICON);
        drawScrolling(TEXT_X, 38, view.artist, artist_scroller);
    }
    if (view.album[0]) {
        u8g2.drawXBMP(0, 50 - ICON_SIZE + 2, ICON_SIZE, ICON_SIZE, ALBUM_ICON);
        drawScrolling(TEXT_X, 50, view.album, album_scroller);
    }

    if (view.volume >= 0) {
        u8g2.drawXBMP(0, SCREEN_HEIGHT - ICON_SIZE, ICON_SIZE, ICON_SIZE, VOLUME_ICON);
        snprintf(text, sizeof(text), "%d%%", view.volume);
        const int right = SCREEN_WIDTH - u8g2.getUTF8Width("100%");
        u8g2.drawUTF8(SCREEN_WIDTH - u8g2.getUTF8Width(text), SCREEN_HEIGHT - 2, text);
        drawBar(TEXT_X, SCREEN_HEIGHT - 9, right - 4 - TEXT_X, 8, view.volume / 100.0f);
    } else {
        int length = formatTime(text, sizeof(text), view.position_s);
        if (view.duration_s) {
            text[length++] = '/';
            formatTime(text + length, sizeof(text) - length, view.duration_s);
        }
        const int time_x = SCREEN_WIDTH - u8g2.getUTF8Width(text);
        u8g2.drawUTF8(time_x, SCREEN_HEIGHT - 2, text);
        drawBar(0, SCREEN_HEIGHT - 8, time_x - 4, 6, view.duration_s ? (float)view.position_s / view.duration_s : 0);
    }

    u8g2.setFont(ICON_FONT);
    const uint16_t icon = view.state == PlayerState::PLAYING ? 0x45 : view.state == PlayerState::PAUSED ? 0x44 : 0x4E;
    u8g2.drawGlyph(0, 28, icon);
    u8g2.sendBuffer();
}
