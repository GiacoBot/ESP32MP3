#ifndef BLUETOOTHMANAGER_H
#define BLUETOOTHMANAGER_H

#include <Arduino.h>
#include <esp_a2dp_api.h>
#include <esp_avrc_api.h>
#include <esp_gap_bt_api.h>

#include <atomic>
#include <vector>

#include "settings.h"

class AudioEngine;
class MusicPlayer;

// A speaker or headphones found by the discovery
struct BluetoothDevice {
    char name[64];  // the address, until the real name is known
    bool named;
    uint8_t name_requests;
    esp_bd_addr_t address;
    int rssi;
};

// Bluetooth audio source, directly on the Espressif stack.
//
// The stack calls us from its own task (BTC_TASK), the one that keeps the
// connection alive: the callbacks only copy audio or put an event in a queue.
// Everything else happens in loop(), inside update().
class BluetoothManager {
public:
    BluetoothManager(AudioEngine& engine, MusicPlayer& player);
    bool initialize(const char* local_name);

    // Calls the last speaker used, or looks for a new one if there is none
    void start();

    // Call from loop()
    void update();

    // --- Discovery ---
    void startDiscovery();
    void stopDiscovery();
    bool isDiscovering() const { return scan_wanted; }
    // The last speaker used is always the first, even if it does not answer
    // to the scan: most headphones do that only while pairing
    std::vector<BluetoothDevice> getDevices() const;

    // --- Connection ---
    bool connect(const BluetoothDevice& device);
    void disconnect();
    bool isConnected() const { return link == Link::CONNECTED; }
    bool isConnecting() const { return link == Link::STOPPING_SCAN || link == Link::CONNECTING; }
    bool isStreaming() const { return media == Media::STREAMING; }
    const char* getPeerName() const { return peer.name; }
    // True once after every new connection
    bool consumeConnectionEvent();

    // --- Last speaker used ---
    // It is called from time to time until it answers, unless the connection
    // was closed from here
    bool hasLastSpeaker() const { return has_last; }
    void forgetLastSpeaker();
    // No calls meanwhile: they stop the scan
    void holdReconnection(bool hold) { reconnection_held = hold; }

    // --- Volume (0-127) ---
    void setVolume(uint8_t volume);
    uint8_t getVolume() const { return volume; }
    void volumeUp(uint8_t step = 10) { setVolume(min(volume + step, 127)); }
    void volumeDown(uint8_t step = 10) { setVolume(max(volume - step, 0)); }
    // True if the volume is applied by the speaker itself
    bool hasRemoteVolume() const { return remote_volume; }

private:
    enum class Link : uint8_t { IDLE, STOPPING_SCAN, CONNECTING, CONNECTED };
    enum class Media : uint8_t { STOPPED, CHECKING, STARTING, STREAMING };

    struct Event {
        enum Type : uint8_t {
            SCAN_STOPPED,
            NAME_RECEIVED,  // or not: the device did not answer
            CONNECTION,     // value = esp_a2d_connection_state_t
            AUDIO_STATE,    // value = esp_a2d_audio_state_t
            MEDIA_ACK,      // value = esp_a2d_media_ctrl_t, ok
            VOLUME_SUPPORT, // ok = the speaker has its own volume
            REMOTE_VOLUME,  // value = 0-127
            VOLUME_ACK,     // value = 0-127
            BUTTON          // value = AVRCP key
        };
        Type type;
        uint8_t value;
        bool ok;
        esp_bd_addr_t address;
    };

    static void onGap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t* param);
    static void onA2dp(esp_a2d_cb_event_t event, esp_a2d_cb_param_t* param);
    static void onAvrcController(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t* param);
    static void onAvrcTarget(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t* param);
    static int32_t onAudioData(uint8_t* data, int32_t len);
    static void post(Event::Type type, uint8_t value = 0, bool ok = true,
                     const uint8_t* address = nullptr);

    void addDevice(const esp_bt_gap_cb_param_t* param);
    void setDeviceName(const uint8_t* address, const char* name);
    void continueDiscovery();
    void handle(const Event& event);
    void handleConnection(const Event& event);
    void handleButton(uint8_t key);
    void updateLink();
    void updateMedia();
    void updateVolume();
    void sendVolume(uint8_t value);
    void open(const BluetoothDevice& device, uint8_t retries);
    void rememberPeer();
    void openLink();
    void linkLost(const char* reason);

    static BluetoothManager* instance;

    AudioEngine& audio_engine;
    MusicPlayer& music_player;
    QueueHandle_t events = nullptr;
    mutable SemaphoreHandle_t devices_lock = nullptr;
    std::vector<BluetoothDevice> devices;

    bool scan_wanted = false;
    std::atomic<bool> scanning{false};  // the radio is really scanning
    bool asking_name = false;
    uint32_t asking_since_ms = 0;

    Link link = Link::IDLE;
    uint32_t link_since_ms = 0;
    uint32_t scan_cancel_ms = 0;
    uint8_t retries_left = 0;
    BluetoothDevice peer = {};
    bool connection_event = false;

    BluetoothDevice last = {};
    bool has_last = false;
    bool reconnect = false;
    bool reconnection_held = false;
    uint32_t next_call_ms = 0;

    Media media = Media::STOPPED;
    uint32_t media_since_ms = 0;

    uint8_t volume = DEFAULT_VOLUME;
    bool remote_volume = false;
    bool volume_dirty = true;  // to be sent to the speaker
    bool volume_nudge = false;  // to be changed once, now that the audio has started
    uint32_t volume_sent_ms = 0;
};

#endif  // BLUETOOTHMANAGER_H
