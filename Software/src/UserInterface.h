#ifndef USER_INTERFACE_H
#define USER_INTERFACE_H

#include "BluetoothManager.h"
#include "DisplayManager.h"
#include "InputManager.h"
#include "MusicPlayer.h"
#include "TrackLibrary.h"

// The four screens and what the buttons do in each of them.
// LEFT and RIGHT move between: Bluetooth - Tracks - Now playing - Volume.
class UserInterface {
public:
    UserInterface(DisplayManager& display, InputManager& input, BluetoothManager& bluetooth,
                  MusicPlayer& player, TrackLibrary& library)
        : display(display), input(input), bluetooth(bluetooth), player(player), library(library) {}

    // Call from loop()
    void update();

    // Reads the SD card, showing the progress on the display
    bool loadLibrary();

private:
    enum class Screen { BLUETOOTH, TRACKS, NOW_PLAYING, VOLUME, COUNT };

    void handle(const InputEvent& event);
    void draw();
    static void moveSelection(ListState& list, int count, const InputEvent& event);

    DisplayManager& display;
    InputManager& input;
    BluetoothManager& bluetooth;
    MusicPlayer& player;
    TrackLibrary& library;

    Screen screen = Screen::BLUETOOTH;
    ListState device_list;
    ListState track_list;
    uint32_t last_draw_ms = 0;
};

#endif  // USER_INTERFACE_H
