#include <Arduino.h>
#include <SPI.h>
#include <SD.h>

#include "settings.h"
#include "MusicPlayer.h"
#include "PlaylistManager.h" 
#include "BluetoothManager.h"
#include "AudioEngine.h"
#include "InputManager.h"
#include "DisplayManager.h"
#include "AppState.h"
#include "InputEvents.h"
#include "Maintenance.h"
#include "SerialConsole.h"

// --- Global Objects ---
MusicPlayer music_player;
PlaylistManager playlist_manager(MUSIC_ROOT);
BluetoothManager bluetooth_manager;
AudioEngine audio_engine;
InputManager input_manager;
DisplayManager display_manager;

// --- Global UI State ---
AppScreen current_screen = AppScreen::SCREEN_BLUETOOTH_SELECTION;
int bt_menu_selected = 0;
int bt_menu_offset = 0;
int playlist_menu_selected = 0;
int playlist_menu_offset = 0;

// The faster the card, the better: big files need a lot of data. Slower
// speeds are for cards or wiring that do not keep up.
static bool mountCard() {
    for (uint32_t hz : {SD_FREQUENCIES}) {
        if (SD.begin(SD_CS_PIN, SPI, hz)) {
            Serial.printf("SD card ready at %u MHz\n", hz / 1000000);
            return true;
        }
        SD.end();
    }
    return false;
}

void setup() {
    Serial.begin(SERIAL_BAUD_RATE);
    while (!Serial) {}

    // Must stay first: keeps the board updatable even if something below breaks
    if (Maintenance::requestedAtBoot()) Maintenance::run();

    Serial.printf("ESP32 Bluetooth MP3 Player Starting... (firmware %s)\n", Maintenance::firmwareId());
    
    SPI.begin(SPI_SCK, SPI_MISO, SPI_MOSI);
    SPI.setFrequency(10e6);
    SPI.setDataMode(SPI_MODE0);

    display_manager.initialize();
    display_manager.setMusicPlayer(&music_player);
    display_manager.setBluetoothManager(&bluetooth_manager);
    display_manager.setPlaylistManager(&playlist_manager);
    
    if (!mountCard()) {
        Serial.println("SD card initialization failed!");
        return;
    }
    
    if (!playlist_manager.scanForMP3Files() || playlist_manager.getTrackCount() == 0) {
        Serial.println("No MP3 files found on SD card!");
    }
    
    if (!audio_engine.begin()) return;
    music_player.initialize(&audio_engine, &playlist_manager);
    bluetooth_manager.setMusicPlayer(&music_player);
    bluetooth_manager.setAudioEngine(&audio_engine);
    if (!bluetooth_manager.initialize("ESP32_MP3_Player")) {
        Serial.println("Failed to initialize Bluetooth");
        return;
    }
    
    input_manager.initialize();
    
    Serial.println("System ready! Starting Bluetooth discovery...");
    bluetooth_manager.startDiscovery();
}

void loop() {
    Maintenance::confirmWhenHealthy();
    SerialConsole::poll();

    bluetooth_manager.update();
    music_player.update();

    InputEvent event = input_manager.handleInputs();

    // --- State Machine Logic ---
    switch (current_screen) {
        case AppScreen::SCREEN_BLUETOOTH_SELECTION: {
            // --- Logic for this screen depends on connection state ---
            if (bluetooth_manager.isConnecting()) {
                // --- CONNECTING STATE ---
                // While connecting, the screen is non-interactive. Only allow screen switching and ENTER to cancel.
                switch (event) {
                    case InputEvent::INPUT_EVENT_ENTER:
                        bluetooth_manager.disconnect(); // Disconnecting aborts the connection attempt
                        break;
                    case InputEvent::INPUT_EVENT_RIGHT:
                        current_screen = AppScreen::SCREEN_TRACK_SELECTION;
                        break;
                    case InputEvent::INPUT_EVENT_LEFT:
                        current_screen = AppScreen::SCREEN_VOLUME_CONTROL;
                        break;
                    default: break;
                }
            } else if (bluetooth_manager.isConnected()) {
                // --- CONNECTED STATE ---
                // In this state, there's only one option: Disconnect.
                bt_menu_selected = 0; // Always select the "Disconnect" button
                
                switch (event) {
                    case InputEvent::INPUT_EVENT_ENTER:
                        bluetooth_manager.disconnect();
                        // After disconnecting, discovery will start automatically (handled in BluetoothManager)
                        break;
                    // In connected state, other navigation buttons do nothing for this screen
                    case InputEvent::INPUT_EVENT_RIGHT:
                        current_screen = AppScreen::SCREEN_TRACK_SELECTION;
                        break;
                    case InputEvent::INPUT_EVENT_LEFT:
                        current_screen = AppScreen::SCREEN_VOLUME_CONTROL;
                        break;
                    default: break;
                }
            } else {
                // --- DISCONNECTED STATE ---
                // In this state, we are browsing the list of discovered devices
                int device_count = (int)bluetooth_manager.getDiscoveredDeviceCount();
                if (device_count > 0 && bt_menu_selected >= device_count) {
                    bt_menu_selected = device_count - 1; // list was cleared/shrunk
                }
                switch (event) {
                    case InputEvent::INPUT_EVENT_UP:
                    case InputEvent::INPUT_EVENT_UP_LONG_PRESS:
                    case InputEvent::INPUT_EVENT_UP_REPEAT:
                        if (device_count > 0) {
                            bt_menu_selected = (bt_menu_selected > 0) ? bt_menu_selected - 1 : device_count - 1;
                        }
                        break;
                    case InputEvent::INPUT_EVENT_DOWN:
                    case InputEvent::INPUT_EVENT_DOWN_LONG_PRESS:
                    case InputEvent::INPUT_EVENT_DOWN_REPEAT:
                        if (device_count > 0) {
                            bt_menu_selected = (bt_menu_selected < device_count - 1) ? bt_menu_selected + 1 : 0;
                        }
                        break;
                    case InputEvent::INPUT_EVENT_RIGHT:
                        current_screen = AppScreen::SCREEN_TRACK_SELECTION;
                        break;
                    case InputEvent::INPUT_EVENT_LEFT:
                        current_screen = AppScreen::SCREEN_VOLUME_CONTROL;
                        break;
                    case InputEvent::INPUT_EVENT_ENTER: {
                        // Take a snapshot: the BT task may modify the list meanwhile
                        const auto devices = bluetooth_manager.getDiscoveredDevices();
                        if (bt_menu_selected >= 0 && bt_menu_selected < (int)devices.size()) {
                            bluetooth_manager.connect(devices[bt_menu_selected]);
                            // Screen will change to "Connecting..." automatically on next display update
                        }
                        break;
                    }
                    default: break;
                }
            }
            // Update the display manager with the current selection state
            display_manager.setBluetoothMenuState(bt_menu_selected, bt_menu_offset);
            break;
        }

        case AppScreen::SCREEN_TRACK_SELECTION: {
            int track_count = playlist_manager.getTrackCount();
            switch (event) {
                case InputEvent::INPUT_EVENT_UP:
                case InputEvent::INPUT_EVENT_UP_LONG_PRESS:
                case InputEvent::INPUT_EVENT_UP_REPEAT:
                    if (track_count > 0) {
                        playlist_menu_selected = (playlist_menu_selected > 0) ? playlist_menu_selected - 1 : track_count - 1;
                    }
                    break;
                case InputEvent::INPUT_EVENT_DOWN:
                case InputEvent::INPUT_EVENT_DOWN_LONG_PRESS:
                case InputEvent::INPUT_EVENT_DOWN_REPEAT:
                    if (track_count > 0) {
                        playlist_menu_selected = (playlist_menu_selected < track_count - 1) ? playlist_menu_selected + 1 : 0;
                    }
                    break;
                case InputEvent::INPUT_EVENT_RIGHT:
                    current_screen = AppScreen::SCREEN_NOW_PLAYING;
                    break;
                case InputEvent::INPUT_EVENT_LEFT:
                    current_screen = AppScreen::SCREEN_BLUETOOTH_SELECTION;
                    break;
                case InputEvent::INPUT_EVENT_ENTER:
                    if (track_count > 0 && playlist_menu_selected < track_count) {
                        music_player.executeCommand(PlayerCommand::PLAY_TRACK, playlist_menu_selected);
                        current_screen = AppScreen::SCREEN_NOW_PLAYING;
                    }
                    break;
                default: break;
            }
            display_manager.setPlaylistMenuState(playlist_menu_selected, playlist_menu_offset);
            break;
        }

        case AppScreen::SCREEN_NOW_PLAYING: {
            switch (event) {
                case InputEvent::INPUT_EVENT_UP:
                case InputEvent::INPUT_EVENT_UP_LONG_PRESS:
                case InputEvent::INPUT_EVENT_UP_REPEAT:
                    music_player.executeCommand(PlayerCommand::PREV_TRACK);
                    break;
                case InputEvent::INPUT_EVENT_DOWN:
                case InputEvent::INPUT_EVENT_DOWN_LONG_PRESS:
                case InputEvent::INPUT_EVENT_DOWN_REPEAT:
                    music_player.executeCommand(PlayerCommand::NEXT_TRACK);
                    break;
                case InputEvent::INPUT_EVENT_RIGHT:
                    current_screen = AppScreen::SCREEN_VOLUME_CONTROL;
                    break;
                case InputEvent::INPUT_EVENT_LEFT:
                    current_screen = AppScreen::SCREEN_TRACK_SELECTION;
                    break;
                case InputEvent::INPUT_EVENT_ENTER:
                case InputEvent::INPUT_EVENT_ENTER_LONG_PRESS:
                    if (music_player.getState() == PlayerState::PLAYING) {
                        music_player.executeCommand(PlayerCommand::PAUSE);
                    } else {
                        music_player.executeCommand(PlayerCommand::PLAY);
                    }
                    break;
                default: break;
            }
            break;
        }

        case AppScreen::SCREEN_VOLUME_CONTROL: {
            switch (event) {
                case InputEvent::INPUT_EVENT_UP:
                case InputEvent::INPUT_EVENT_UP_LONG_PRESS:
                case InputEvent::INPUT_EVENT_UP_REPEAT:
                    bluetooth_manager.volumeUp();
                    break;
                case InputEvent::INPUT_EVENT_DOWN:
                case InputEvent::INPUT_EVENT_DOWN_LONG_PRESS:
                case InputEvent::INPUT_EVENT_DOWN_REPEAT:
                    bluetooth_manager.volumeDown();
                    break;
                case InputEvent::INPUT_EVENT_RIGHT:
                    current_screen = AppScreen::SCREEN_BLUETOOTH_SELECTION;
                    break;
                case InputEvent::INPUT_EVENT_LEFT:
                    current_screen = AppScreen::SCREEN_NOW_PLAYING;
                    break;
                case InputEvent::INPUT_EVENT_ENTER:
                    current_screen = AppScreen::SCREEN_NOW_PLAYING;
                    break;
                default: break;
            }
            break;
        }
    }

    // Check for Bluetooth connection event to trigger screen transition
    if (bluetooth_manager.consumeConnectionEvent() &&
        current_screen == AppScreen::SCREEN_BLUETOOTH_SELECTION) {
        current_screen = AppScreen::SCREEN_NOW_PLAYING;
    }

    static uint32_t last_draw_ms = 0;
    if (millis() - last_draw_ms >= DISPLAY_REFRESH_MS) {
        last_draw_ms = millis();
        display_manager.update(current_screen);
    }
    delay(5);
}
