#include "SerialConsole.h"

#include <Arduino.h>
#include <SD.h>
#include <esp_ota_ops.h>

#include "AudioEngine.h"
#include "BluetoothManager.h"
#include "DisplayManager.h"
#include "InputManager.h"
#include "Maintenance.h"
#include "MusicLists.h"
#include "MusicPlayer.h"
#include "SdFileSource.h"

extern MusicPlayer music_player;
extern MusicLists music_lists;
extern TrackLibrary library;
extern InputManager input_manager;
extern DisplayManager display_manager;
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
    const int track = music_player.getCurrentTrackIndex();
    // BTC_TASK also runs the A2DP audio callback
    Serial.printf("stack free loop=%u audio=%u BTC_TASK=%u\n",
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr), audio.stack_free,
                  stackFree("BTC_TASK"));
    Serial.printf("bt=%s device=\"%s\" streaming=%d volume=%u%s\n", bt,
                  bluetooth_manager.getPeerName(), bluetooth_manager.isStreaming(),
                  bluetooth_manager.getVolume(), bluetooth_manager.hasRemoteVolume() ? " (speaker)" : "");
    Serial.printf("player=%s track=%d/%d pos=%.1f/%.1f title=\"%s\" artist=\"%s\"\n", player,
                  track, library.count(),
                  music_player.getPositionMs() / 1000.0, library.durationMs(track) / 1000.0, library.title(track),
                  library.artist(track));
    const uint32_t sd_ms = SdFileSource::totalUs() / 1000;
    Serial.printf("list=\"%s\" place=%d/%d shuffle=%d favorite=%d brightness=%d\n", music_lists.name(music_player.getList()),
                  music_player.getQueuePosition(), music_player.getQueue().count(), music_player.isShuffled(),
                  music_lists.playlists.isFavorite(track), display_manager.getBrightness());
    Serial.printf("card used=%u of %u MB, %u MHz, retries=%u\n", (unsigned)(SD.usedBytes() >> 20), (unsigned)(SD.totalBytes() >> 20),
                  sdCardMHz(), sdCardRetries());
    Serial.printf("audio rate=%u cpu=%u%% card=%u%% buffer=%ums lowest=%ums underruns=%u | sd %u KB at %u KB/s\n",
                  audio.sample_rate, audio.cpu_percent, audio.card_percent, audio.buffered_ms, audio.min_buffer_ms,
                  audio.underruns, SdFileSource::totalKBytes(),
                  sd_ms ? (uint32_t)((uint64_t)SdFileSource::totalKBytes() * 1000 / sd_ms) : 0);
}

bool parseAddress(const char* text, uint8_t* address) {
    unsigned v[6];
    if (!text || sscanf(text, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
    for (int i = 0; i < 6; i++) address[i] = v[i];
    return true;
}

bool pressKey(const char* name) {
    const bool held = name && !strncmp(name, "hold ", 5);
    if (held) name += 5;
    static const struct {
        const char* name;
        Button button;
    } KEYS[] = {{"up", Button::UP}, {"down", Button::DOWN}, {"left", Button::LEFT},
                {"right", Button::RIGHT}, {"enter", Button::ENTER}};
    for (const auto& key : KEYS) {
        if (name && !strcmp(name, key.name)) {
            input_manager.inject(key.button, held);
            return true;
        }
    }
    return false;
}

// Files for the tests live in their own hidden folder, away from the music
bool test(char* arg) {
    static const char DIR[] = "/.test";
    char name[40], path[64];
    unsigned size = 0, baud = 0;
    const bool put = sscanf(arg, "put %u %u %39s", &size, &baud, name) == 3;
    if (put || sscanf(arg, "play %39s", name) == 1) {
        if (strchr(name, '/')) return false;
        snprintf(path, sizeof(path), "%s/%s", DIR, name);
        if (put) return Maintenance::receiveFile(path, size, baud);
        audio_engine.play(path, -1);
        return true;
    }
    if (strcmp(arg, "clean")) return false;
    File dir = SD.open(DIR);
    while (File file = dir.openNextFile()) {
        const String full = file.path();
        file.close();
        if (!SD.remove(full)) return false;
    }
    dir.close();
    return SD.rmdir(DIR);
}

void execute(char* line) {
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = '\0';
    const int number = arg ? atoi(arg) : -1;
    bool ok = true;

    if (!strcmp(line, "help")) {
        Serial.println("status | play [n] | pause | next | prev | vol <0-127> | shuffle <0-1> |\n"
                       "ls [from] | queue | scan | devices | connect <n or address> | disconnect |\n"
                       "forget (the last speaker) | reboot | key [hold] up|down|left|right|enter | screen |\n"
                       "test put <size> <baud> <name> | test play <name> | test clean");
    } else if (!strcmp(line, "status")) {
        printStatus();
    } else if (!strcmp(line, "play")) {
        const ListId songs = {ListId::SONGS, 0};
        ok = number >= 0 ? music_player.play(songs, music_lists.find(songs, number))
                         : music_player.executeCommand(PlayerCommand::PLAY);
    } else if (!strcmp(line, "pause")) {
        ok = music_player.executeCommand(PlayerCommand::PAUSE);
    } else if (!strcmp(line, "next")) {
        ok = music_player.executeCommand(PlayerCommand::NEXT_TRACK);
    } else if (!strcmp(line, "prev")) {
        ok = music_player.executeCommand(PlayerCommand::PREV_TRACK);
    } else if (!strcmp(line, "vol") && number >= 0 && number <= 127) {
        bluetooth_manager.setVolume((uint8_t)number);
    } else if (!strcmp(line, "shuffle") && number >= 0) {
        music_player.setShuffle(number > 0);
    } else if (!strcmp(line, "queue")) {
        const PlayQueue& queue = music_player.getQueue();
        for (int i = 0; i < min(queue.count(), 20); i++) {
            Serial.printf("%s%d %s\n", i == music_player.getQueuePosition() ? "> " : "  ", i, library.title(queue.track(i)));
        }
    } else if (!strcmp(line, "ls")) {
        const int from = max(number, 0);
        const int to = min(from + 20, library.count());
        for (int i = from; i < to; i++) {
            Serial.printf("%d %.1fs%s %s | %s | %s | %s | %s | %d\n", i, library.durationMs(i) / 1000.0,
                          library.isDurationExact(i) ? "" : "~", library.path(i), library.title(i),
                          library.artist(i), library.albumArtist(i), library.album(i), library.number(i));
        }
    } else if (!strcmp(line, "scan")) {
        bluetooth_manager.startDiscovery();
    } else if (!strcmp(line, "devices")) {
        int i = 0;
        for (const auto& device : bluetooth_manager.getDevices()) {
            const uint8_t* a = device.address;
            Serial.printf("%d %02x:%02x:%02x:%02x:%02x:%02x %d dBm %s\n", i++, a[0], a[1], a[2], a[3], a[4],
                          a[5], device.rssi, device.name);
        }
    } else if (!strcmp(line, "connect")) {
        const auto devices = bluetooth_manager.getDevices();
        BluetoothDevice device = {};
        if (parseAddress(arg, device.address)) {
            strlcpy(device.name, arg, sizeof(device.name));
            ok = bluetooth_manager.connect(device);
        } else {
            ok = number >= 0 && number < (int)devices.size() && bluetooth_manager.connect(devices[number]);
        }
    } else if (!strcmp(line, "disconnect")) {
        bluetooth_manager.disconnect();
    } else if (!strcmp(line, "forget")) {
        bluetooth_manager.forgetLastSpeaker();
    } else if (!strcmp(line, "key")) {
        ok = pressKey(arg);
    } else if (!strcmp(line, "screen")) {
        display_manager.dump(Serial);
    } else if (!strcmp(line, "test")) {
        ok = arg && test(arg);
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
