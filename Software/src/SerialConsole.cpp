#include "SerialConsole.h"

#include <Arduino.h>
#include <esp_ota_ops.h>

#include "BluetoothManager.h"
#include "Maintenance.h"
#include "MusicPlayer.h"
#include "PlaylistManager.h"

extern MusicPlayer music_player;
extern PlaylistManager playlist_manager;
extern BluetoothManager bluetooth_manager;

namespace {

// Minimum free stack ever seen on a task, in bytes (0 = task not running)
unsigned stackFree(const char* task_name) {
    TaskHandle_t task = xTaskGetHandle(task_name);
    return task ? (unsigned)uxTaskGetStackHighWaterMark(task) : 0u;
}

void printStatus() {
    const char* player = "stopped";
    if (music_player.getState() == PlayerState::PLAYING) player = "playing";
    if (music_player.getState() == PlayerState::PAUSED) player = "paused";
    const char* bt = bluetooth_manager.isConnected()     ? "connected"
                     : bluetooth_manager.isConnecting()  ? "connecting"
                     : bluetooth_manager.isDiscovering() ? "scanning"
                                                         : "idle";

    Serial.printf("fw=%s slot=%s pending=%d reset=%d uptime=%lu\n", Maintenance::firmwareId(),
                  esp_ota_get_running_partition()->label, Maintenance::isPendingVerify(),
                  (int)esp_reset_reason(), millis() / 1000);
    Serial.printf("heap free=%u min=%u largest=%u | psram size=%u free=%u\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)ESP.getPsramSize(), (unsigned)ESP.getFreePsram());
    // BTC_TASK also runs the A2DP audio callback
    Serial.printf("stack free loop=%u BTC_TASK=%u BtAppT=%u\n",
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr), stackFree("BTC_TASK"),
                  stackFree("BtAppT"));
    Serial.printf("bt=%s device=\"%s\" volume=%u\n", bt,
                  bluetooth_manager.getConnectedDeviceName().c_str(),
                  bluetooth_manager.getVolume());
    Serial.printf("player=%s track=%d/%d pos=%u title=\"%s\"\n", player,
                  music_player.getCurrentTrackIndex(), music_player.getTrackCount(),
                  (unsigned)bluetooth_manager.getPlaybackSeconds(),
                  music_player.getCurrentTrackName().c_str());
}

void execute(char* line) {
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = '\0';
    const int number = arg ? atoi(arg) : -1;
    bool ok = true;

    if (!strcmp(line, "help")) {
        Serial.println("status | play [n] | pause | next | prev | vol <0-127> | ls [from] |\n"
                       "scan | devices | connect <n> | disconnect | reboot");
    } else if (!strcmp(line, "status")) {
        printStatus();
    } else if (!strcmp(line, "play")) {
        ok = number >= 0 ? music_player.executeCommand(PlayerCommand::PLAY_TRACK, number)
                         : music_player.executeCommand(PlayerCommand::PLAY);
    } else if (!strcmp(line, "pause")) {
        ok = music_player.executeCommand(PlayerCommand::PAUSE);
    } else if (!strcmp(line, "next")) {
        ok = music_player.executeCommand(PlayerCommand::NEXT_TRACK);
    } else if (!strcmp(line, "prev")) {
        ok = music_player.executeCommand(PlayerCommand::PREV_TRACK);
    } else if (!strcmp(line, "vol") && number >= 0 && number <= 127) {
        bluetooth_manager.setVolume((uint8_t)number);
    } else if (!strcmp(line, "ls")) {
        const int from = max(number, 0);
        const int to = min(from + 20, (int)playlist_manager.getTrackCount());
        for (int i = from; i < to; i++) {
            Serial.printf("%d %s\n", i, playlist_manager.getTrackPath(i).c_str());
        }
    } else if (!strcmp(line, "scan")) {
        bluetooth_manager.startDiscovery();
    } else if (!strcmp(line, "devices")) {
        int i = 0;
        for (const auto& device : bluetooth_manager.getDiscoveredDevices()) {
            Serial.printf("%d %s\n", i++, device.name.c_str());
        }
    } else if (!strcmp(line, "connect")) {
        const auto devices = bluetooth_manager.getDiscoveredDevices();
        ok = number >= 0 && number < (int)devices.size() &&
             bluetooth_manager.connect(devices[number]);
    } else if (!strcmp(line, "disconnect")) {
        bluetooth_manager.disconnect();
    } else if (!strcmp(line, "reboot")) {
        Serial.println("ok");
        Serial.flush();
        ESP.restart();
    } else {
        ok = false;
    }
    Serial.println(ok ? "ok" : "error");
}

}  // namespace

namespace SerialConsole {

void poll() {
    static char line[96];
    static size_t len = 0;
    while (Serial.available() > 0) {
        const char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            line[len] = '\0';
            if (len > 0) execute(line);
            len = 0;
        } else if (len < sizeof(line) - 1) {
            line[len++] = c;
        }
    }
}

}  // namespace SerialConsole
