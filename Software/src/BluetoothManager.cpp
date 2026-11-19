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
// Max wait for the inquiry to stop before connecting anyway
static const uint32_t DISCOVERY_STOP_TIMEOUT_MS = 3000;
// Re-issue the cancel request while waiting (covers inquiry auto-restarts)
static const uint32_t DISCOVERY_CANCEL_RETRY_MS = 500;
// Give up an outgoing connection attempt after this time
static const uint32_t CONNECT_TIMEOUT_MS = 20000;
// Automatic retries when the sink does not answer the page (page timeout)
static const uint8_t CONNECT_RETRIES = 2;
// Min interval between two absolute-volume commands sent to the sink
static const uint32_t VOLUME_SEND_INTERVAL_MS = 150;
// Ignore volume read-back for this long after sending (acks of older values)
static const uint32_t VOLUME_ECHO_GUARD_MS = 1000;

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
    stack_started(false),
    connect_pending(false),
    connect_requested_ms(0),
    connect_attempt_ms(0),
    last_cancel_ms(0),
    connect_retries_left(0),
    volume_send_pending(false),
    last_volume_send_ms(0),
    devices_mutex(nullptr),
    pcm_frames_sent(0) {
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
    if (!devices_mutex) {
        devices_mutex = xSemaphoreCreateMutex();
        if (!devices_mutex) {
            Serial.println("Error: cannot create Bluetooth device mutex");
            return false;
        }
    }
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
    // The app manages (re)connections itself: no hidden library retries
    a2dp_source.set_auto_reconnect(false);
    a2dp_source.disableLibraryReconnect();
    
    Serial.println("Bluetooth initialized successfully.");
    return true;
}

void BluetoothManager::startDiscovery() {
    // Do not start a new discovery if already connected, connecting, or discovering
    if (connected || connecting || discovering) {
        return;
    }
    Serial.println("Starting Bluetooth device discovery...");
    if (devices_mutex && xSemaphoreTake(devices_mutex, portMAX_DELAY) == pdTRUE) {
        discovered_devices.clear();
        xSemaphoreGive(devices_mutex);
    }
    if (!stack_started) {
        // First call: full stack initialisation (starts discovery by itself)
        stack_started = true;
        a2dp_source.start();
    } else {
        // Stack already running: just scan again
        a2dp_source.restartDiscovery();
    }
}

void BluetoothManager::stopDiscovery() {
    // Unconditional: even if 'discovering' is false the library may be about
    // to restart an inquiry, so always block that and cancel.
    Serial.println("Stopping Bluetooth device discovery...");
    a2dp_source.stopDiscoveryNow();
    last_cancel_ms = millis();
}

bool BluetoothManager::isDiscovering() const {
    return discovering;
}

std::vector<BluetoothDevice> BluetoothManager::getDiscoveredDevices() const {
    std::vector<BluetoothDevice> snapshot;
    if (devices_mutex && xSemaphoreTake(devices_mutex, portMAX_DELAY) == pdTRUE) {
        snapshot = discovered_devices;
        xSemaphoreGive(devices_mutex);
    }
    return snapshot;
}

size_t BluetoothManager::getDiscoveredDeviceCount() const {
    size_t count = 0;
    if (devices_mutex && xSemaphoreTake(devices_mutex, portMAX_DELAY) == pdTRUE) {
        count = discovered_devices.size();
        xSemaphoreGive(devices_mutex);
    }
    return count;
}

bool BluetoothManager::connect(const BluetoothDevice& device) {
    if (connected || connecting) return false;
    Serial.printf("Connection requested: %s\n", device.name.c_str());
    connecting_device = device;
    connecting = true;
    // Step 1: stop scanning. Step 2 (actual connect) happens in
    // serviceConnection() once the inquiry has stopped.
    stopDiscovery();
    connect_pending = true;
    connect_requested_ms = millis();
    connect_attempt_ms = 0;
    connect_retries_left = CONNECT_RETRIES;
    return true;
}

// Called from processEvents() (loop context)
void BluetoothManager::serviceConnection() {
    const uint32_t now = millis();

    if (connect_pending) {
        const bool timed_out = (now - connect_requested_ms) >= DISCOVERY_STOP_TIMEOUT_MS;
        if (discovering && !timed_out) {
            // Inquiry still running (or auto-restarted): ask again
            if (now - last_cancel_ms >= DISCOVERY_CANCEL_RETRY_MS) stopDiscovery();
            return;
        }
        connect_pending = false;
        connect_attempt_ms = now ? now : 1;
        Serial.printf("Connecting to device: %s\n", connecting_device.name.c_str());
        if (!a2dp_source.connectNow(connecting_device.address)) {
            abortConnection("connect request rejected");
        }
        return;
    }

    if (connect_attempt_ms != 0 && !connected &&
        (now - connect_attempt_ms) >= CONNECT_TIMEOUT_MS) {
        abortConnection("timeout");
    }
}

void BluetoothManager::abortConnection(const char* reason) {
    Serial.printf("Connection to %s aborted (%s)\n", connecting_device.name.c_str(), reason);
    if (connect_attempt_ms != 0) {
        esp_a2d_source_disconnect(connecting_device.address);
    }
    connect_pending = false;
    connect_attempt_ms = 0;
    connecting = false;
    startDiscovery();
}

void BluetoothManager::disconnect() {
    // The library's disconnect() targets its internal "last connection"
    // address, which is never set when connecting via connect_to(): address
    // the peer explicitly instead.
    if (connected) {
        Serial.printf("Disconnecting from %s...\n", connected_device.name.c_str());
        esp_a2d_source_disconnect(connected_device.address);
    } else if (connecting) {
        abortConnection("cancelled by user");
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
    // Sent by serviceVolume(): fast key presses collapse into few commands
    volume_send_pending = true;
    Serial.printf("Volume set to: %d (%d%%)\n", volume, (volume * 100) / 127);
}

// Called from processEvents() (loop context)
void BluetoothManager::serviceVolume() {
    if (!volume_send_pending) return;
    const uint32_t now = millis();
    if (!connected) {
        a2dp_source.set_volume(_cached_volume); // local only, sent on connect
        volume_send_pending = false;
        return;
    }
    if (now - last_volume_send_ms < VOLUME_SEND_INTERVAL_MS) return;
    a2dp_source.sendVolume(_cached_volume);
    _last_polled_volume = _cached_volume;
    last_volume_send_ms = now;
    volume_send_pending = false;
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
    // Only poll volume when connected, otherwise get_volume() returns 0.
    // Skip while our own commands are pending/being acknowledged: those acks
    // carry older values and are not real remote changes.
    if (!connected || volume_send_pending ||
        (millis() - last_volume_send_ms) < VOLUME_ECHO_GUARD_MS) {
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
    pcm_frames_sent = 0;
}

uint32_t BluetoothManager::getPlaybackSeconds() const {
    return pcm_frames_sent.load() / SAMPLE_RATE;
}

// --- Library Callback Implementations ---

bool BluetoothManager::ssid_callback(const char* ssid, esp_bd_addr_t address, int rssi) {
    if (!instance || ssid == nullptr || strlen(ssid) == 0) {
        return false;
    }

    if (!instance->devices_mutex ||
        xSemaphoreTake(instance->devices_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return false; // UI is holding the list: the device will be seen again
    }

    bool known = false;
    for (const auto& dev : instance->discovered_devices) {
        if (memcmp(dev.address, address, ESP_BD_ADDR_LEN) == 0) {
            known = true;
            break;
        }
    }
    if (!known) {
        BluetoothDevice new_device;
        new_device.name = String(ssid);
        memcpy(new_device.address, address, ESP_BD_ADDR_LEN);
        instance->discovered_devices.push_back(new_device);
    }
    xSemaphoreGive(instance->devices_mutex);

    if (!known) Serial.printf("Found Device: %s, RSSI: %d\n", ssid, rssi);
    // false = never let the library auto-connect: the user picks the device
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
            // A stale DISCONNECTED must not hide a connection we are about
            // to open (see serviceConnection())
            if (!instance->connect_pending) instance->connecting = false;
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

    // Track PCM frames sent for playback position (4 bytes per frame)
    instance->pcm_frames_sent += (uint32_t)result / 4;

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
    serviceConnection();
    serviceVolume();
    BtEvent ev;
    while (xQueueReceive(event_queue, &ev, 0) == pdTRUE) {
        switch (ev.type) {
            case BtEventType::CONNECTED:
                connect_pending = false;
                connect_attempt_ms = 0;
                // Make sure no inquiry runs while streaming
                a2dp_source.stopDiscoveryNow();
                connected_device = connecting_device;
                Serial.printf("Stored connected device: %s\n", connected_device.name.c_str());
                setVolume(_cached_volume); // Restore last used volume
                track_end_pending = false;
                if (music_player) music_player->notifyConnectionStateChanged(true);
                _connection_event_pending = true; // Signal the UI
                break;

            case BtEventType::DISCONNECTED:
                if (connect_pending) {
                    // Stale event from a previous link while we are still
                    // waiting to start a new connection: ignore it
                    break;
                }
                if (connect_attempt_ms != 0 && connect_retries_left > 0) {
                    // Outgoing attempt failed (typically a page timeout):
                    // retry instead of going back to the device list
                    connect_retries_left--;
                    Serial.printf("Connection failed, retrying (%u left)...\n",
                                  (unsigned)connect_retries_left);
                    connecting = true;
                    connect_pending = true;
                    connect_requested_ms = millis();
                    connect_attempt_ms = 0;
                    break;
                }
                connect_attempt_ms = 0;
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
