#include "UserInterface.h"

#include "SdFileSource.h"
#include "settings.h"

void UserInterface::update() {
    const InputEvent event = input.read();
    if (event.button != Button::NONE) handle(event);
    if (bluetooth.consumeConnectionEvent() && screen == Screen::BLUETOOTH) screen = Screen::NOW_PLAYING;

    // Answer to a button at once, otherwise a steady refresh is enough
    if (event.button != Button::NONE || millis() - last_draw_ms >= DISPLAY_REFRESH_MS) {
        last_draw_ms = millis();
        draw();
    }
}

bool UserInterface::loadLibrary() {
    return mountSdCard() &&
           library.load([this](int done, int total) { display.drawLoading(done, total); });
}

void UserInterface::handle(const InputEvent& event) {
    if (event.button == Button::LEFT || event.button == Button::RIGHT) {
        const int count = (int)Screen::COUNT;
        screen = (Screen)(((int)screen + (event.button == Button::RIGHT ? 1 : count - 1)) % count);
        if (screen == Screen::TRACKS && player.getCurrentTrackIndex() >= 0) {
            track_list.selected = player.getCurrentTrackIndex();
        }
        return;
    }

    switch (screen) {
        case Screen::BLUETOOTH:
            if (bluetooth.isConnected() || bluetooth.isConnecting()) {
                if (event.button == Button::ENTER) bluetooth.disconnect();  // or cancel
            } else if (event.button == Button::ENTER) {
                const auto devices = bluetooth.getDiscoveredDevices();
                if (device_list.selected < (int)devices.size()) bluetooth.connect(devices[device_list.selected]);
            } else {
                moveSelection(device_list, bluetooth.getDiscoveredDeviceCount(), event);
            }
            break;

        case Screen::TRACKS:
            if (event.button != Button::ENTER) {
                moveSelection(track_list, library.count(), event);
            } else if (library.count() == 0) {
                loadLibrary();  // the card may have been inserted now
            } else if (player.executeCommand(PlayerCommand::PLAY_TRACK, track_list.selected)) {
                screen = Screen::NOW_PLAYING;
            }
            break;

        case Screen::NOW_PLAYING:
            if (event.button == Button::UP) {
                player.executeCommand(PlayerCommand::PREV_TRACK);
            } else if (event.button == Button::DOWN) {
                player.executeCommand(PlayerCommand::NEXT_TRACK);
            } else {
                const bool playing = player.getState() == PlayerState::PLAYING;
                player.executeCommand(playing ? PlayerCommand::PAUSE : PlayerCommand::PLAY);
            }
            break;

        case Screen::VOLUME:
            if (event.button == Button::UP) bluetooth.volumeUp(VOLUME_STEP);
            else if (event.button == Button::DOWN) bluetooth.volumeDown(VOLUME_STEP);
            else screen = Screen::NOW_PLAYING;
            break;

        case Screen::COUNT:
            break;
    }
}

// Long lists scroll faster when the button is held. They stop at the ends
// while scrolling, and wrap around with a new press.
void UserInterface::moveSelection(ListState& list, int count, const InputEvent& event) {
    if (count == 0) return;
    const int step = event.repeats > 30 ? 10 : event.repeats > 10 ? 3 : 1;
    int selected = list.selected + (event.button == Button::DOWN ? step : -step);
    if (event.repeats == 0) selected = (selected + count) % count;
    list.selected = constrain(selected, 0, count - 1);
}

void UserInterface::draw() {
    switch (screen) {
        case Screen::BLUETOOTH:
            if (bluetooth.isConnecting()) {
                display.drawPrompt("Bluetooth", "Connecting to:", bluetooth.getPeerName().c_str(), "Cancel");
            } else if (bluetooth.isConnected()) {
                display.drawPrompt("Bluetooth", "Connected to:", bluetooth.getPeerName().c_str(), "Disconnect");
            } else {
                const auto devices = bluetooth.getDiscoveredDevices();
                display.drawList("Bluetooth", device_list, devices.size(),
                                 [&devices](int i) { return devices[i].name.c_str(); },
                                 "Looking for speakers...");
            }
            break;

        case Screen::TRACKS:
            display.drawList("Tracks", track_list, library.count(),
                             [this](int i) { return library.title(i); },
                             "No music found.\nENTER: read SD again");
            break;

        case Screen::NOW_PLAYING: {
            const int track = player.getCurrentTrackIndex();
            NowPlaying view;
            view.state = player.getState();
            view.track = track;
            view.count = library.count();
            view.title = library.title(track);
            view.artist = library.artist(track);
            view.album = library.album(track);
            view.position_s = player.getPositionMs() / 1000;
            view.duration_s = library.durationMs(track) / 1000;
            view.connected = bluetooth.isConnected();
            display.drawNowPlaying(view);
            break;
        }

        case Screen::VOLUME:
            display.drawVolume(bluetooth.getVolume() * 100 / 127);
            break;

        case Screen::COUNT:
            break;
    }
}
