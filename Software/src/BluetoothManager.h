#ifndef BLUETOOTHMANAGER_H
#define BLUETOOTHMANAGER_H

#include <Arduino.h>
#include <vector>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_gap_bt_api.h" // For GAP events and types
#include "BluetoothA2DPSource.h"

class MusicPlayer; // Forward declaration

// Represents a discovered Bluetooth device
struct BluetoothDevice {
    String name;
    esp_bd_addr_t address;
};

// Events posted from Bluetooth stack callbacks (BT task context) and
// processed later in loop() context. BT callbacks run on a small task stack
// (BtAppT, ~3KB) and must never do heavy work such as SD access or decoding
// setup: they only enqueue one of these events.
enum class BtEventType : uint8_t {
    CONNECTED,
    DISCONNECTED,
    TRACK_FINISHED,
    AVRC_COMMAND
};

struct BtEvent {
    BtEventType type;
    uint8_t key; // AVRC passthrough key (only for AVRC_COMMAND)
};

// Thin extension of the library's A2DP source. The application drives the
// connection flow itself (user picks a device from a list), so we expose a
// few controls over the library's internal state machine:
//  - restartDiscovery(): lightweight re-scan. Calling start() again would
//    re-run the full stack initialisation (blocks the BT task for 10s and
//    leaks a timer).
//  - stopDiscoveryNow(): always stops scanning, also in the short window in
//    which the library is about to auto-restart an inquiry.
//  - connectNow(): connects to a peer and records it as the library target.
//  - disableLibraryReconnect(): the library's heart-beat otherwise retries
//    esp_a2d_connect(peer_bd_addr) every 10s after any failed/closed
//    connection, which made the UI bounce between "Connecting" and the list.
//  - set_volume() override: the library calls set_volume() when the sink
//    acknowledges an absolute-volume command, and the base implementation
//    then sends a NEW command whenever the acked value differs from the
//    current one. With several commands in flight (fast key presses) the
//    values ping-pong forever, flooding the BT stack until the task watchdog
//    resets the chip. Here set_volume() only updates the local state;
//    commands are sent exclusively by sendVolume().
class A2DPSource : public BluetoothA2DPSource {
public:
    void restartDiscovery() {
        is_end = false; // allow the library to keep re-scanning
        esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
    }
    void stopDiscoveryNow() {
        is_end = true;  // prevent the library from restarting the inquiry
        esp_bt_gap_cancel_discovery();
    }
    bool connectNow(const esp_bd_addr_t addr) {
        memcpy(peer_bd_addr, addr, ESP_BD_ADDR_LEN);
        return connect_to(peer_bd_addr);
    }
    void disableLibraryReconnect() {
        is_target_status_active = false;
    }
    void set_volume(uint8_t volume) override {
        volume_value = volume > 0x7F ? 0x7F : volume;
        volume_control()->set_volume(volume_value);
        volume_control()->set_enabled(true);
        is_volume_used = true;
    }
    void sendVolume(uint8_t volume) {
        set_volume(volume);
        if (is_connected()) {
            esp_avrc_ct_send_set_absolute_volume_cmd(0, volume_value);
        }
    }
};

class BluetoothManager {
public:
    BluetoothManager();

    // Must be called regularly from loop(): executes the work requested by
    // the Bluetooth callbacks in a safe (large stack) context.
    void processEvents();
    
    void setMusicPlayer(MusicPlayer* player);
    bool initialize(const String& local_name = "ESP32_MP3_Player");
    
    // --- Discovery ---
    void startDiscovery();
    void stopDiscovery();
    bool isDiscovering() const;
    // Thread-safe snapshot of the discovered devices (the list is filled
    // from the Bluetooth task while the UI reads it from loop()).
    std::vector<BluetoothDevice> getDiscoveredDevices() const;
    size_t getDiscoveredDeviceCount() const;

    // --- Connection ---
    bool connect(const BluetoothDevice& device);
    void disconnect();
    bool isConnected() const;
    bool isConnecting() const;
    String getConnectedDeviceName() const;
    String getConnectingDeviceName() const;
    bool hasConnectionEvent() const;
    void consumeConnectionEvent();

    // --- Volume Control ---
    void setVolume(uint8_t volume);
    uint8_t getVolume() const;
    void volumeUp(uint8_t step = 10);
    void volumeDown(uint8_t step = 10);
    bool hasVolumeChanged();
    void consumeVolumeChangeEvent();

    // --- Playback Position Tracking ---
    void resetPlaybackPosition();       // Call when track changes
    uint32_t getPlaybackSeconds() const; // Get elapsed playback time from PCM bytes sent

    // --- Static Callbacks (for A2DP Library hooks) ---
    // Callback for A2DP audio data
    static int32_t audioDataCallback(uint8_t* data, int32_t len);
    // Callback for A2DP connection state changes
    static void connectionStateCallback(esp_a2d_connection_state_t state, void* ptr);
    // Callback for AVRC commands (e.g., play, pause from remote)
    static void avrcCommandCallback(uint8_t key, bool isReleased);
    // Callback for when a device is discovered by the A2DP library
    static bool ssid_callback(const char* ssid, esp_bd_addr_t address, int rssi);
    // Callback for when the discovery process starts or stops
    static void discovery_mode_callback(esp_bt_gap_discovery_state_t state);

private:
    static void postEvent(BtEventType type, uint8_t key = 0);

    A2DPSource a2dp_source;
    // Connection request flow: connect() first stops the inquiry, then
    // processEvents() opens the connection once scanning has really stopped
    // (inquiry and paging compete for the radio and make connections fail).
    volatile bool connect_pending; // read by the BT callback
    uint32_t connect_requested_ms;
    uint32_t connect_attempt_ms;  // 0 = no outgoing attempt in progress
    uint32_t last_cancel_ms;
    uint8_t connect_retries_left;  // automatic retries after a page timeout
    void serviceConnection();
    // Volume commands are coalesced and rate limited (see serviceVolume())
    bool volume_send_pending;
    uint32_t last_volume_send_ms;
    void serviceVolume();
    void abortConnection(const char* reason);
    bool stack_started;                  // a2dp_source.start() already called
    mutable SemaphoreHandle_t devices_mutex; // protects discovered_devices
    QueueHandle_t event_queue;
    std::atomic<bool> track_end_pending; // avoid flooding TRACK_FINISHED events
    MusicPlayer* music_player;
    volatile bool connected;
    volatile bool discovering;
    volatile bool connecting;
    BluetoothDevice connected_device;
    BluetoothDevice connecting_device; // Temporarily store device info during connection attempt
    volatile bool _connection_event_pending;

    // --- Volume State ---
    uint8_t _cached_volume;
    uint8_t _last_polled_volume;
    bool _volume_change_pending;

    // --- Playback Position Tracking ---
    // PCM frames (4 bytes each, 16-bit stereo) sent via A2DP. Written by the
    // BT task, read by loop(): 32-bit atomic, ~27h before overflow.
    std::atomic<uint32_t> pcm_frames_sent;
    static const uint32_t SAMPLE_RATE = 44100;  // Standard A2DP sample rate

    std::vector<BluetoothDevice> discovered_devices;
    
    static BluetoothManager* instance; // For static callbacks
};

#endif // BLUETOOTHMANAGER_H