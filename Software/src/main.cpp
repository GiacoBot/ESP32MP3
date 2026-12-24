#include <Arduino.h>
#include <SPI.h>

#include "AudioEngine.h"
#include "BluetoothManager.h"
#include "DisplayManager.h"
#include "InputManager.h"
#include "Maintenance.h"
#include "MusicLists.h"
#include "MusicPlayer.h"
#include "SerialConsole.h"
#include "TrackLibrary.h"
#include "UserInterface.h"
#include "settings.h"

TrackLibrary library;
AudioEngine audio_engine;
MusicLists music_lists(library);
MusicPlayer music_player(audio_engine, music_lists);
BluetoothManager bluetooth_manager(audio_engine, music_player);
InputManager input_manager;
DisplayManager display_manager;
UserInterface user_interface(display_manager, input_manager, bluetooth_manager, music_player, music_lists);

void setup() {
    Serial.begin(SERIAL_BAUD_RATE);

    // Must stay first: keeps the board updatable even if something below breaks
    if (Maintenance::requestedAtBoot()) Maintenance::run();

    Serial.printf("ESP32MP3 starting, firmware %s\n", Maintenance::firmwareId());
    SPI.begin(SPI_SCK, SPI_MISO, SPI_MOSI);
    input_manager.initialize();
    if (!display_manager.initialize()) Serial.println("Error: display not ready");

    const uint32_t splash_start = millis();
    if (SHOW_SPLASH_SCREEN) display_manager.drawSplash();

    // Each part works without the others, so go on after an error
    user_interface.loadLibrary();
    if (!audio_engine.begin()) Serial.println("Error: audio engine not started");
    if (!bluetooth_manager.initialize(BLUETOOTH_NAME)) Serial.println("Error: Bluetooth not started");
    bluetooth_manager.start();
    user_interface.start();

    while (SHOW_SPLASH_SCREEN && millis() - splash_start < SPLASH_SCREEN_DURATION) delay(10);
    Serial.println("System ready!");
}

void loop() {
    Maintenance::confirmWhenHealthy();
    SerialConsole::poll();
    bluetooth_manager.update();
    music_player.update();
    user_interface.update();
    delay(5);
}
