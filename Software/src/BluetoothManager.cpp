#include "BluetoothManager.h"
#include "MusicPlayer.h"
#include "AudioProcessor.h"

// Static variable for callbacks
BluetoothManager* BluetoothManager::instance = nullptr;

// External references
extern AudioProcessor audio_processor;

// Size of the BT -> loop() event queue
static const UBaseType_t BT_EVENT_QUEUE_LEN = 16;
// Stack size for the library's BtAppT task (default is only 3072 bytes)
static const int BT_APP_TASK_STACK_SIZE = 8192;

BluetoothManager::BluetoothManager() :
    event_queue(nullptr),
    track_end_pending(false),
    music_player(nullptr),
    connected(false),
    discovering(false),
    connecting(false),
    _connection_event_pending(false),
    _cached_volume(64),      // Default to ~50% (64/127)
    _last_polled_volume(64),
    _volume_change_pending(false),
    pcm_bytes_sent(0) {
    instance = this; // For static callbacks
    // NOTE: BluetoothDevice contains a String: never memset() it.
    memset(connected_device.address, 0, ESP_BD_ADDR_LEN);
    memset(connecting_device.address, 0, ESP_BD_ADDR_LEN);
}

void BluetoothManager::setMusicPlayer(MusicPlayer* player) {
    music_player = player;
}

bool BluetoothManager::initialize(const String& local_name) {
    if (!music_player) {
        Serial.println("Error: MusicPlayer not set in BluetoothManager");
        return false;
    }
    
    Serial.println("Initializing Bluetooth...");
    if (!event_queue) {
        event_queue = xQueueCreate(BT_EVENT_QUEUE_LEN, sizeof(BtEvent));
        if (!event_queue) {
            Serial.println("Error: cannot create Bluetooth event queue");
            return false;
        }
    }
    // Extra safety margin for the library's callback task
    a2dp_source.set_event_stack_size(BT_APP_TASK_STACK_SIZE);
    a2dp_source.set_local_name(local_name.c_str());
    a2dp_source.set_data_callback(audioDataCallback);
    a2dp_source.set_on_connection_state_changed(connectionStateCallback);
    a2dp_source.set_avrc_passthru_command_callback(avrcCommandCallback);
    a2dp_source.set_ssid_callback(ssid_callback);
    a2dp_source.set_discovery_mode_callback(discovery_mode_callback);
    
    Serial.println("Bluetooth initialized successfully.");
    return true;
}

void BluetoothManager::startDiscovery() {
    // Do not start a new discovery if already connected, connecting, or discovering
    if (connected || connecting || discovering) {
        return;
    }
    Serial.println("Starting Bluetooth device discovery...");
    discovered_devices.clear();
    std::vector<const char*> empty_list;
    a2dp_source.start(empty_list);
}

void BluetoothManager::stopDiscovery() {
    if (discovering) {
        Serial.println("Stopping Bluetooth device discovery...");
        a2dp_source.cancel_discovery();
    }
}

bool BluetoothManager::isDiscovering() const {
    return discovering;
}

const std::vector<BluetoothDevice>& BluetoothManager::getDiscoveredDevices() const {
    return discovered_devices;
}

bool BluetoothManager::connect(const BluetoothDevice& device) {
    Serial.printf("Connecting to device: %s\n", device.name.c_str());
    if (discovering) {
        stopDiscovery();
    }
    connecting = true;
    connecting_device = device;
    a2dp_source.connect_to(const_cast<uint8_t*>(device.address));
    return true;
}

void BluetoothManager::disconnect() {
    if (connected) {
        Serial.printf("Disconnecting from %s...\n", connected_device.name.c_str());
        a2dp_source.set_connected(false);
    }
}

bool BluetoothManager::isConnected() const {
    return connected;
}

bool BluetoothManager::isConnecting() const {
    return connecting;
}

String BluetoothManager::getConnectedDeviceName() const {
    return connected_device.name;
}

String BluetoothManager::getConnectingDeviceName() const {
    return connecting_device.name;
}

bool BluetoothManager::hasConnectionEvent() const {
    return _connection_event_pending;
}

void BluetoothManager::consumeConnectionEvent() {
    _connection_event_pending = false;
}

// --- Volume Control ---

void BluetoothManager::setVolume(uint8_t volume) {
    if (volume > 127) volume = 127;
    _cached_volume = volume;
    a2dp_source.set_volume(volume);
    Serial.printf("Volume set to: %d (%d%%)\n", volume, (volume * 100) / 127);
}

uint8_t BluetoothManager::getVolume() const {
    return _cached_volume;
}

void BluetoothManager::volumeUp(uint8_t step) {
    int new_volume = _cached_volume + step;
    if (new_volume > 127) new_volume = 127;
    setVolume((uint8_t)new_volume);
}

void BluetoothManager::volumeDown(uint8_t step) {
    int new_volume = _cached_volume - step;
    if (new_volume < 0) new_volume = 0;
    setVolume((uint8_t)new_volume);
}

bool BluetoothManager::hasVolumeChanged() {
    // Only poll volume when connected, otherwise get_volume() returns 0
    if (!connected) {
        return _volume_change_pending;
    }

    uint8_t current_volume = a2dp_source.get_volume();
    if (current_volume != _last_polled_volume) {
        _last_polled_volume = current_volume;
        if (current_volume != _cached_volume) {
            _cached_volume = current_volume;
            _volume_change_pending = true;
            Serial.printf("Remote volume change detected: %d (%d%%)\n", current_volume, (current_volume * 100) / 127);
        }
    }
    return _volume_change_pending;
}

void BluetoothManager::consumeVolumeChangeEvent() {
    _volume_change_pending = false;
}

// --- Playback Position Tracking ---

void BluetoothManager::resetPlaybackPosition() {
    pcm_bytes_sent = 0;
}

uint32_t BluetoothManager::getPlaybackSeconds() const {
    // PCM: 16-bit stereo = 4 bytes per sample
    // seconds = (pcm_bytes / 4) / sample_rate
    return (uint32_t)((pcm_bytes_sent / 4) / SAMPLE_RATE);
}

// --- Library Callback Implementations ---

bool BluetoothManager::ssid_callback(const char* ssid, esp_bd_addr_t address, int rssi) {
    if (!instance || ssid == nullptr || strlen(ssid) == 0) {
        return false;
    }

    for (const auto& dev : instance->discovered_devices) {
        if (memcmp(dev.address, address, ESP_BD_ADDR_LEN) == 0) {
            return false; // Already in the list
        }
    }

    Serial.printf("Found Device: %s, RSSI: %d\n", ssid, rssi);
    BluetoothDevice new_device;
    new_device.name = String(ssid);
    memcpy(new_device.address, address, ESP_BD_ADDR_LEN);
    instance->discovered_devices.push_back(new_device);

    return false;
}

void BluetoothManager::discovery_mode_callback(esp_bt_gap_discovery_state_t state) {
    if (!instance) return;
    if (state == ESP_BT_GAP_DISCOVERY_STOPPED) {
        Serial.println("Bluetooth discovery stopped.");
        instance->discovering = false;
    } else {
        Serial.println("Bluetooth discovery started.");
        instance->discovering = true;
    }
}

void BluetoothManager::connectionStateCallback(esp_a2d_connection_state_t state, void* ptr) {
    if (!instance) return;

    Serial.print("A2DP connection state: ");
    switch (state) {
        case ESP_A2D_CONNECTION_STATE_DISCONNECTED:
            Serial.println("DISCONNECTED");
            instance->connected = false;
            instance->connecting = false;
            postEvent(BtEventType::DISCONNECTED);
            break;
        case ESP_A2D_CONNECTION_STATE_CONNECTING:
            Serial.println("CONNECTING");
            instance->connecting = true;
            instance->connected = false;
            break;
        case ESP_A2D_CONNECTION_STATE_CONNECTED:
            Serial.println("CONNECTED");
            instance->connecting = false;
            instance->connected = true;
            postEvent(BtEventType::CONNECTED);
            break;
        case ESP_A2D_CONNECTION_STATE_DISCONNECTING:
            Serial.println("DISCONNECTING");
            instance->connecting = true; // Treat disconnecting as a form of "connecting" state for UI feedback
            instance->connected = false;
            break;
    }
}

// --- Audio Data Callback ---
int32_t BluetoothManager::audioDataCallback(uint8_t* data, int32_t len) {
    if (!data || len <= 0) return 0;
    if (!instance || !instance->music_player) {
        memset(data, 0, len);
        return 0;
    }

    if (instance->music_player->isBusy()) {
        memset(data, 0, len);
        return len;
    }

    PlayerState state = instance->music_player->getState();
    if (state == PlayerState::STOPPED || state == PlayerState::PAUSED) {
        memset(data, 0, len);
        return len;
    }

    int32_t result = audio_processor.readAudioData(data, len);

    if (result == 0) {
        // End of track: ask loop() to open the next one (only once)
        if (!instance->track_end_pending.exchange(true)) {
            postEvent(BtEventType::TRACK_FINISHED);
        }
        memset(data, 0, len);
        return len;
    }

    // Track PCM bytes sent for playback position
    instance->pcm_bytes_sent += result;

    return result;
}

void BluetoothManager::avrcCommandCallback(uint8_t key, bool isReleased) {
    if (!instance || !isReleased) return;
    postEvent(BtEventType::AVRC_COMMAND, key);
}

// --- Deferred event processing (runs in loop() context) ---

void BluetoothManager::postEvent(BtEventType type, uint8_t key) {
    if (!instance || !instance->event_queue) return;
    BtEvent ev{type, key};
    // Never block inside a Bluetooth callback
    if (xQueueSend(instance->event_queue, &ev, 0) != pdTRUE) {
        // Queue full: drop the event (logged with ESP_LOG to stay lightweight)
        ESP_LOGW("BTM", "BT event queue full, event %d dropped", (int)type);
    }
}

void BluetoothManager::processEvents() {
    if (!event_queue) return;
    BtEvent ev;
    while (xQueueReceive(event_queue, &ev, 0) == pdTRUE) {
        switch (ev.type) {
            case BtEventType::CONNECTED:
                connected_device = connecting_device;
                Serial.printf("Stored connected device: %s\n", connected_device.name.c_str());
                setVolume(_cached_volume); // Restore last used volume
                track_end_pending = false;
                if (music_player) music_player->notifyConnectionStateChanged(true);
                _connection_event_pending = true; // Signal the UI
                break;

            case BtEventType::DISCONNECTED:
                connected_device = BluetoothDevice();
                memset(connected_device.address, 0, ESP_BD_ADDR_LEN);
                if (music_player) music_player->notifyConnectionStateChanged(false);
                startDiscovery();
                break;

            case BtEventType::TRACK_FINISHED:
                if (music_player) music_player->notifyTrackFinished();
                track_end_pending = false;
                break;

            case BtEventType::AVRC_COMMAND: {
                if (!music_player) break;
                Serial.print("AVRC Command: ");
                switch (ev.key) {
                    case ESP_AVRC_PT_CMD_PLAY:     Serial.println("PLAY");        music_player->executeCommand(PlayerCommand::PLAY); break;
                    case ESP_AVRC_PT_CMD_PAUSE:    Serial.println("PAUSE");       music_player->executeCommand(PlayerCommand::PAUSE); break;
                    case ESP_AVRC_PT_CMD_STOP:     Serial.println("STOP");        music_player->executeCommand(PlayerCommand::STOP); break;
                    case ESP_AVRC_PT_CMD_FORWARD:  Serial.println("NEXT");        music_player->executeCommand(PlayerCommand::NEXT_TRACK); break;
                    case ESP_AVRC_PT_CMD_BACKWARD: Serial.println("PREVIOUS");    music_player->executeCommand(PlayerCommand::PREV_TRACK); break;
                    case ESP_AVRC_PT_CMD_VOL_UP:   Serial.println("VOLUME UP");   music_player->executeCommand(PlayerCommand::VOLUME_UP); break;
                    case ESP_AVRC_PT_CMD_VOL_DOWN: Serial.println("VOLUME DOWN"); music_player->executeCommand(PlayerCommand::VOLUME_DOWN); break;
                    default: Serial.printf("Unknown: 0x%02X\n", ev.key); break;
                }
                break;
            }
        }
    }
}
