#ifndef USER_INTERFACE_H
#define USER_INTERFACE_H

#include <vector>

#include "BluetoothManager.h"
#include "DisplayManager.h"
#include "InputManager.h"
#include "MusicLists.h"
#include "MusicPlayer.h"

// The screens and what the buttons do in each of them.
//
// Now Playing is the home. Holding ENTER opens the menu, and every page of
// the menu goes on top of the previous one: LEFT goes back, held it returns
// home. The README has the whole map.
class UserInterface {
public:
    UserInterface(DisplayManager& display, InputManager& input, BluetoothManager& bluetooth,
                  MusicPlayer& player, MusicLists& lists)
        : display(display), input(input), bluetooth(bluetooth), player(player), lists(lists) {}

    // Reads the SD card, showing the progress on the display
    bool loadLibrary();

    // Chooses the first screen. Call when Bluetooth has started.
    void start();

    // Call from loop()
    void update();

private:
    enum class PageType : uint8_t { MENU, ARTISTS, ALBUMS, PLAYLISTS, ARTIST, TRACKS, OPTIONS, BLUETOOTH };
    struct Page {
        PageType type;
        ListId list;  // ARTIST, TRACKS, and where the track of OPTIONS comes from
        int track;    // only for OPTIONS
        ListState state;
    };

    bool isHome() const { return pages.empty(); }
    void open(PageType type, ListId list = {ListId::SONGS, 0}, int track = -1);
    void openTracks(ListId list);
    void openArtist(int artist);
    void goBack() { pages.pop_back(); }
    void goHome() { pages.clear(); }

    void handle(const InputEvent& event);
    void handleHome(const InputEvent& event);
    void confirm();
    void confirmBluetooth(int selected);
    void confirmOption(const Page& page);
    void play(ListId list, int position);
    void toggleFavorite(int track);
    static void moveSelection(ListState& list, int count, const InputEvent& event);

    int itemCount(const Page& page);
    const char* itemText(const Page& page, int item);
    void draw();
    void drawHome();
    void drawPage(Page& page);

    DisplayManager& display;
    InputManager& input;
    BluetoothManager& bluetooth;
    MusicPlayer& player;
    MusicLists& lists;

    std::vector<Page> pages;  // from the menu to the visible one, empty = Now Playing
    std::vector<BluetoothDevice> devices;
    uint32_t last_draw_ms = 0;
    uint32_t last_button_ms = 0;
    int shown_volume = -1;
    uint32_t volume_shown_ms = 0;
};

#endif  // USER_INTERFACE_H
