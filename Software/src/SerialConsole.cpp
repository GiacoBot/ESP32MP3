#include "SerialConsole.h"

#include <Arduino.h>
#include <esp_ota_ops.h>

#include "AudioEngine.h"
#include "BluetoothManager.h"
#include "Maintenance.h"
#include "MusicPlayer.h"
#include "PlaylistManager.h"

extern MusicPlayer music_player;
extern PlaylistManager playlist_manager;
extern BluetoothManager bluetooth_manager;
extern AudioEngine audio_engine;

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
    const AudioEngine::Stats audio = audio_engine.stats();
    // BTC_TASK also runs the A2DP audio callback
    Serial.printf("stack free loop=%u audio=%u BTC_TASK=%u\n",
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr), audio.stack_free,
                  stackFree("BTC_TASK"));
    Serial.printf("bt=%s device=\"%s\" streaming=%d volume=%u%s\n", bt,
                  bluetooth_manager.getPeerName().c_str(), bluetooth_manager.isStreaming(),
                  bluetooth_manager.getVolume(), bluetooth_manager.hasRemoteVolume() ? " (speaker)" : "");
    Serial.printf("player=%s track=%d/%u pos=%.1f/%.1f title=\"%s\" artist=\"%s\"\n", player,
                  music_player.getCurrentTrackIndex(), (unsigned)playlist_manager.getTrackCount(),
                  music_player.getPositionMs() / 1000.0, music_player.getDurationMs() / 1000.0,
                  music_player.getCurrentInfo().title, music_player.getCurrentInfo().artist);
    const uint32_t sd_ms = SdFileSource::totalMs();
    Serial.printf("audio rate=%u cpu=%u%% buffer=%ums lowest=%ums underruns=%u | sd %u KB at %u KB/s\n",
                  audio.sample_rate, audio.cpu_percent, audio.buffered_ms, audio.min_buffer_ms,
                  audio.underruns, SdFileSource::totalKBytes(),
                  sd_ms ? (uint32_t)((uint64_t)SdFileSource::totalKBytes() * 1000 / sd_ms) : 0);
}

bool parseAddress(const char* text, uint8_t* address) {
    unsigned v[6];
    if (!text || sscanf(text, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
    for (int i = 0; i < 6; i++) address[i] = v[i];
    return true;
}

void execute(char* line) {
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = '\0';
    const int number = arg ? atoi(arg) : -1;
    bool ok = true;

    if (!strcmp(line, "help")) {
        Serial.println("status | play [n] | pause | next | prev | vol <0-127> | ls [from] |\n"
                       "scan | devices | connect <n or address> | disconnect | reboot");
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
            const uint8_t* a = device.address;
            Serial.printf("%d %02x:%02x:%02x:%02x:%02x:%02x %d dBm %s\n", i++, a[0], a[1], a[2], a[3], a[4],
                          a[5], device.rssi, device.name.c_str());
        }
    } else if (!strcmp(line, "connect")) {
        const auto devices = bluetooth_manager.getDiscoveredDevices();
        BluetoothDevice device;
        if (parseAddress(arg, device.address)) {
            device.name = arg;
            ok = bluetooth_manager.connect(device);
        } else {
            ok = number >= 0 && number < (int)devices.size() && bluetooth_manager.connect(devices[number]);
        }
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
