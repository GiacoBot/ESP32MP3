#include "BluetoothManager.h"

#include <esp_bt.h>
#include <esp_bt_device.h>
#include <esp_bt_main.h>

#include "AudioEngine.h"
#include "MusicPlayer.h"
#include "SavedState.h"

// Arduino frees the Bluetooth memory at boot unless this returns true
extern "C" bool btInUse() { return true; }

static const uint8_t SCAN_LENGTH = 10;  // units of 1.28 s, then it starts again
// Scanning and connecting use the same radio: wait for the scan to stop
static const uint32_t SCAN_STOP_TIMEOUT_MS = 3000;
static const uint32_t SCAN_CANCEL_RETRY_MS = 500;
static const uint32_t NAME_TIMEOUT_MS = 8000;
static const uint32_t CONNECT_TIMEOUT_MS = 20000;
static const uint8_t CONNECT_RETRIES = 2;
// Let the speaker finish its own setup before starting the audio
static const uint32_t MEDIA_SETTLE_MS = 500;
static const uint32_t MEDIA_TIMEOUT_MS = 3000;
static const uint32_t VOLUME_INTERVAL_MS = 150;
// Answers to our own commands arrive late and carry old values
static const uint32_t VOLUME_ECHO_MS = 1000;

enum { TL_CAPABILITIES, TL_VOLUME_CHANGE, TL_SET_VOLUME };

BluetoothManager* BluetoothManager::instance = nullptr;

BluetoothManager::BluetoothManager(AudioEngine& engine, MusicPlayer& player)
    : audio_engine(engine), music_player(player) {
    instance = this;
}

static bool check(esp_err_t err, const char* what) {
    if (err != ESP_OK) Serial.printf("Bluetooth error: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

bool BluetoothManager::initialize(const char* local_name) {
    events = xQueueCreate(24, sizeof(Event));
    devices_lock = xSemaphoreCreateMutex();
    if (!events || !devices_lock) return false;

    // Classic Bluetooth only: about 30 KB of RAM come back from BLE
    esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
    esp_bt_controller_config_t config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    config.mode = ESP_BT_MODE_CLASSIC_BT;
    if (!check(esp_bt_controller_init(&config), "controller init") ||
        !check(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT), "controller enable") ||
        !check(esp_bluedroid_init(), "stack init") ||
        !check(esp_bluedroid_enable(), "stack enable")) {
        return false;
    }

    esp_bt_dev_set_device_name(local_name);
    esp_bt_gap_register_callback(onGap);

    // No screen or keyboard for the pairing, and the usual PIN for old devices
    esp_bt_io_cap_t io = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &io, sizeof(io));
    esp_bt_pin_code_t pin = {'0', '0', '0', '0'};
    esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, 4, pin);

    // AVRCP must be ready before A2DP
    esp_avrc_ct_register_callback(onAvrcController);
    esp_avrc_tg_register_callback(onAvrcTarget);
    if (!check(esp_avrc_ct_init(), "remote control init") ||
        !check(esp_avrc_tg_init(), "remote target init")) {
        return false;
    }
    // The stack drops the buttons that are not declared here
    esp_avrc_psth_bit_mask_t buttons = {};
    for (const auto key : {ESP_AVRC_PT_CMD_PLAY, ESP_AVRC_PT_CMD_PAUSE, ESP_AVRC_PT_CMD_STOP,
                           ESP_AVRC_PT_CMD_FORWARD, ESP_AVRC_PT_CMD_BACKWARD, ESP_AVRC_PT_CMD_VOL_UP,
                           ESP_AVRC_PT_CMD_VOL_DOWN}) {
        esp_avrc_psth_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &buttons, key);
    }
    check(esp_avrc_tg_set_psth_cmd_filter(ESP_AVRC_PSTH_FILTER_SUPPORTED_CMD, &buttons), "remote buttons");

    esp_a2d_register_callback(onA2dp);
    esp_a2d_source_register_data_callback(onAudioData);
    if (!check(esp_a2d_source_init(), "audio source init")) return false;
    esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    return true;
}

// --- Callbacks: Bluetooth task, never block here ---

void BluetoothManager::post(Event::Type type, uint8_t value, bool ok, const uint8_t* address) {
    if (!instance || !instance->events) return;
    Event e = {};
    e.type = type;
    e.value = value;
    e.ok = ok;
    if (address) memcpy(e.address, address, ESP_BD_ADDR_LEN);
    if (xQueueSend(instance->events, &e, 0) != pdTRUE) {
        ESP_LOGW("BT", "event queue full, %d dropped", (int)type);
    }
}

void BluetoothManager::onGap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t* param) {
    switch (event) {
        case ESP_BT_GAP_DISC_RES_EVT:
            instance->addDevice(param);
            break;
        case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
            instance->scanning = param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STARTED;
            if (!instance->scanning) post(Event::SCAN_STOPPED);
            break;
        case ESP_BT_GAP_READ_REMOTE_NAME_EVT:
            if (param->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS) {
                instance->setDeviceName(param->read_rmt_name.bda, (const char*)param->read_rmt_name.rmt_name);
            }
            post(Event::NAME_RECEIVED);
            break;
        case ESP_BT_GAP_CFM_REQ_EVT:
            esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
            break;
        case ESP_BT_GAP_AUTH_CMPL_EVT:
            if (param->auth_cmpl.stat != ESP_BT_STATUS_SUCCESS) {
                ESP_LOGW("BT", "pairing failed, status %d", param->auth_cmpl.stat);
            }
            break;
        default:
            break;
    }
}

static void copyName(char* dst, size_t size, const char* src, size_t len) {
    if (len >= size) {
        len = size - 1;
        while (len > 0 && (src[len] & 0xC0) == 0x80) len--;  // not in the middle of a UTF-8 character
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

// Shown in place of the name until it is known
static void addressAsName(BluetoothDevice& device) {
    const uint8_t* a = device.address;
    snprintf(device.name, sizeof(device.name), "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
    device.named = false;
}

void BluetoothManager::addDevice(const esp_bt_gap_cb_param_t* param) {
    BluetoothDevice found = {};
    memcpy(found.address, param->disc_res.bda, ESP_BD_ADDR_LEN);
    found.rssi = -127;
    uint32_t cod = 0;
    for (int i = 0; i < param->disc_res.num_prop; i++) {
        const esp_bt_gap_dev_prop_t& p = param->disc_res.prop[i];
        if (p.type == ESP_BT_GAP_DEV_PROP_COD) {
            cod = *(uint32_t*)p.val;
        } else if (p.type == ESP_BT_GAP_DEV_PROP_RSSI) {
            found.rssi = *(int8_t*)p.val;
        } else if (p.type == ESP_BT_GAP_DEV_PROP_BDNAME || p.type == ESP_BT_GAP_DEV_PROP_EIR) {
            const char* text = (const char*)p.val;
            uint8_t len = p.len;
            if (p.type == ESP_BT_GAP_DEV_PROP_EIR) {
                uint8_t* eir = (uint8_t*)p.val;
                text = (const char*)esp_bt_gap_resolve_eir_data(eir, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &len);
                if (!text) text = (const char*)esp_bt_gap_resolve_eir_data(eir, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &len);
            }
            if (text && len > 0 && !found.named) {
                copyName(found.name, sizeof(found.name), text, len);
                found.named = true;
            }
        }
    }

    const bool plays_audio = esp_bt_gap_is_valid_cod(cod) &&
                             (esp_bt_gap_get_cod_major_dev(cod) == ESP_BT_COD_MAJOR_DEV_AV ||
                              (esp_bt_gap_get_cod_srvc(cod) & (ESP_BT_COD_SRVC_RENDERING | ESP_BT_COD_SRVC_AUDIO)));

    if (xSemaphoreTake(devices_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;  // seen again soon
    BluetoothDevice* known = nullptr;
    for (auto& d : devices) {
        if (memcmp(d.address, found.address, ESP_BD_ADDR_LEN) == 0) known = &d;
    }
    if (known) {
        known->rssi = found.rssi;
        if (found.named) {
            memcpy(known->name, found.name, sizeof(found.name));
            known->named = true;
        }
    } else if (plays_audio) {
        if (!found.named) addressAsName(found);
        devices.push_back(found);
    }
    xSemaphoreGive(devices_lock);
}

void BluetoothManager::onA2dp(esp_a2d_cb_event_t event, esp_a2d_cb_param_t* param) {
    switch (event) {
        case ESP_A2D_CONNECTION_STATE_EVT:
            post(Event::CONNECTION, param->conn_stat.state, true, param->conn_stat.remote_bda);
            break;
        case ESP_A2D_AUDIO_STATE_EVT:
            post(Event::AUDIO_STATE, param->audio_stat.state);
            break;
        case ESP_A2D_MEDIA_CTRL_ACK_EVT:
            post(Event::MEDIA_ACK, param->media_ctrl_stat.cmd,
                 param->media_ctrl_stat.status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS);
            break;
        default:
            break;
    }
}

int32_t BluetoothManager::onAudioData(uint8_t* data, int32_t len) {
    if (!data || len <= 0) return 0;
    instance->audio_engine.read((int16_t*)data, len / 4);
    return len;
}

void BluetoothManager::onAvrcController(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t* param) {
    switch (event) {
        case ESP_AVRC_CT_CONNECTION_STATE_EVT:
            if (param->conn_stat.connected) {
                esp_avrc_ct_send_get_rn_capabilities_cmd(TL_CAPABILITIES);
            } else {
                post(Event::VOLUME_SUPPORT, 0, false);
            }
            break;
        case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT:
            if (esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &param->get_rn_caps_rsp.evt_set,
                                                   ESP_AVRC_RN_VOLUME_CHANGE)) {
                esp_avrc_ct_send_register_notification_cmd(TL_VOLUME_CHANGE, ESP_AVRC_RN_VOLUME_CHANGE, 0);
                post(Event::VOLUME_SUPPORT, 0, true);
            }
            break;
        case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
            if (param->change_ntf.event_id == ESP_AVRC_RN_VOLUME_CHANGE) {
                post(Event::REMOTE_VOLUME, param->change_ntf.event_parameter.volume);
                // A notification is sent only once: ask for the next one
                esp_avrc_ct_send_register_notification_cmd(TL_VOLUME_CHANGE, ESP_AVRC_RN_VOLUME_CHANGE, 0);
            }
            break;
        case ESP_AVRC_CT_SET_ABSOLUTE_VOLUME_RSP_EVT:
            post(Event::VOLUME_ACK, param->set_volume_rsp.volume);
            break;
        default:
            break;
    }
}

void BluetoothManager::onAvrcTarget(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t* param) {
    // Buttons on the headphones. Act when they are released.
    if (event == ESP_AVRC_TG_PASSTHROUGH_CMD_EVT && param->psth_cmd.key_state == 1) {
        post(Event::BUTTON, param->psth_cmd.key_code);
    }
}

// --- loop() ---

void BluetoothManager::update() {
    if (!events) return;
    Event e;
    while (xQueueReceive(events, &e, 0) == pdTRUE) handle(e);
    updateLink();
    updateMedia();
    updateVolume();
}

void BluetoothManager::handle(const Event& e) {
    switch (e.type) {
        case Event::NAME_RECEIVED:
            asking_name = false;
            continueDiscovery();
            break;
        case Event::SCAN_STOPPED:
            continueDiscovery();
            break;
        case Event::CONNECTION:
            handleConnection(e);
            break;
        case Event::AUDIO_STATE:
            if (link != Link::CONNECTED) break;
            media = e.value == ESP_A2D_AUDIO_STATE_STARTED ? Media::STREAMING : Media::STOPPED;
            media_since_ms = millis();
            volume_nudge = isStreaming();
            Serial.printf("Bluetooth audio %s\n", isStreaming() ? "started" : "stopped");
            break;
        case Event::MEDIA_ACK:
            if (e.value == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY && media == Media::CHECKING) {
                media = e.ok ? Media::STARTING : Media::STOPPED;
                media_since_ms = millis();
                if (e.ok) esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START);
            } else if (e.value == ESP_A2D_MEDIA_CTRL_START && media == Media::STARTING && !e.ok) {
                media = Media::STOPPED;
                media_since_ms = millis();
            }
            break;
        case Event::VOLUME_SUPPORT:
            remote_volume = e.ok;
            volume_dirty = true;
            Serial.printf("The speaker %s its own volume\n", e.ok ? "has" : "does not have");
            break;
        case Event::VOLUME_ACK:
        case Event::REMOTE_VOLUME:
            Serial.printf("Volume %d %s by the speaker\n", e.value, e.type == Event::VOLUME_ACK ? "accepted" : "reported");
            // Ignore the echo of our own commands, or two values in flight
            // could chase each other forever
            if (volume_dirty || millis() - volume_sent_ms < VOLUME_ECHO_MS) break;
            if (e.type == Event::REMOTE_VOLUME && e.value != volume) {
                volume = e.value;
                Serial.printf("Volume changed on the speaker: %d\n", volume);
            }
            break;
        case Event::BUTTON:
            handleButton(e.value);
            break;
    }
}

// --- Discovery ---

void BluetoothManager::startDiscovery() {
    if (link != Link::IDLE || scan_wanted) return;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    devices.clear();
    xSemaphoreGive(devices_lock);
    scan_wanted = true;
    Serial.println("Bluetooth scan started");
    continueDiscovery();
}

// Between two scans, asks the name to the devices that did not announce it
void BluetoothManager::continueDiscovery() {
    if (!scan_wanted || link != Link::IDLE || scanning || asking_name) return;
    esp_bd_addr_t address;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    for (auto& d : devices) {
        if (!d.named && d.name_requests < 2) {
            d.name_requests++;
            memcpy(address, d.address, ESP_BD_ADDR_LEN);
            asking_name = true;
            break;
        }
    }
    xSemaphoreGive(devices_lock);
    if (asking_name) {
        asking_since_ms = millis();
        if (esp_bt_gap_read_remote_name(address) == ESP_OK) return;
        asking_name = false;
    }
    esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, SCAN_LENGTH, 0);
}

void BluetoothManager::setDeviceName(const uint8_t* address, const char* name) {
    if (!name[0] || xSemaphoreTake(devices_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;
    for (auto& d : devices) {
        if (memcmp(d.address, address, ESP_BD_ADDR_LEN) == 0) {
            copyName(d.name, sizeof(d.name), name, strlen(name));
            d.named = true;
        }
    }
    xSemaphoreGive(devices_lock);
}

void BluetoothManager::stopDiscovery() {
    scan_wanted = false;
    scan_cancel_ms = millis();
    if (scanning) esp_bt_gap_cancel_discovery();
}

std::vector<BluetoothDevice> BluetoothManager::getDevices() const {
    std::vector<BluetoothDevice> list;
    if (has_last) list.push_back(last);
    if (!devices_lock) return list;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    for (const auto& d : devices) {
        if (!has_last || memcmp(d.address, last.address, ESP_BD_ADDR_LEN) != 0) list.push_back(d);
        else if (d.named) list[0] = d;  // the name may have been unknown, or changed
    }
    xSemaphoreGive(devices_lock);
    return list;
}

// --- Connection ---

bool BluetoothManager::connect(const BluetoothDevice& device) {
    if (link != Link::IDLE) return false;
    reconnect = false;
    // Who chooses a speaker wants to hear it, even after a pause
    music_player.executeCommand(PlayerCommand::PLAY);
    open(device, CONNECT_RETRIES);
    return true;
}

void BluetoothManager::open(const BluetoothDevice& device, uint8_t retries) {
    peer = device;
    retries_left = retries;
    stopDiscovery();
    link = Link::STOPPING_SCAN;
    link_since_ms = millis();
}

void BluetoothManager::disconnect() {
    reconnect = false;
    if (link == Link::IDLE) return;
    Serial.printf("Disconnecting from %s\n", peer.name);
    const bool was_connected = link == Link::CONNECTED;
    if (link != Link::STOPPING_SCAN) esp_a2d_source_disconnect(peer.address);
    // When connected, wait for the confirmation of the stack
    if (!was_connected) linkLost("cancelled");
}

bool BluetoothManager::consumeConnectionEvent() {
    const bool pending = connection_event;
    connection_event = false;
    return pending;
}

void BluetoothManager::openLink() {
    Serial.printf("Connecting to %s\n", peer.name);
    link = Link::CONNECTING;
    link_since_ms = millis();
    if (esp_a2d_source_connect(peer.address) != ESP_OK) linkLost("request refused");
}

void BluetoothManager::linkLost(const char* reason) {
    Serial.printf("Not connected to %s: %s\n", peer.name, reason);
    const bool was_connected = link == Link::CONNECTED;
    link = Link::IDLE;
    media = Media::STOPPED;
    remote_volume = false;
    peer = {};
    next_call_ms = millis() + RECONNECT_INTERVAL_MS;
    if (was_connected) music_player.onDisconnected();
    startDiscovery();
}

void BluetoothManager::handleConnection(const Event& e) {
    if (link == Link::IDLE || memcmp(e.address, peer.address, ESP_BD_ADDR_LEN) != 0) {
        // Nobody asked for this link
        if (e.value == ESP_A2D_CONNECTION_STATE_CONNECTED) {
            esp_bd_addr_t address;
            memcpy(address, e.address, sizeof(address));
            esp_a2d_source_disconnect(address);
        }
        return;
    }
    if (e.value == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        Serial.printf("Connected to %s\n", peer.name);
        link = Link::CONNECTED;
        link_since_ms = media_since_ms = millis();
        media = Media::STOPPED;
        volume_dirty = true;
        connection_event = true;
        rememberPeer();
        music_player.onConnected();
    } else if (e.value == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        if (link == Link::STOPPING_SCAN) return;  // from the previous link
        if (link == Link::CONNECTING && retries_left > 0) {
            // Often the speaker just does not answer the first call
            retries_left--;
            link = Link::STOPPING_SCAN;
            link_since_ms = millis();
            return;
        }
        linkLost(link == Link::CONNECTED ? "link closed" : "no answer");
    }
}

void BluetoothManager::updateLink() {
    const uint32_t now = millis();
    if (link == Link::IDLE && reconnect && !reconnection_held && (int32_t)(now - next_call_ms) >= 0) {
        open(last, 0);
    }
    if (asking_name && now - asking_since_ms > NAME_TIMEOUT_MS) {
        asking_name = false;
        continueDiscovery();
    }
    if (link == Link::STOPPING_SCAN) {
        if ((!scanning && !asking_name) || now - link_since_ms > SCAN_STOP_TIMEOUT_MS) {
            openLink();
        } else if (now - scan_cancel_ms > SCAN_CANCEL_RETRY_MS) {
            stopDiscovery();
        }
    } else if (link == Link::CONNECTING && now - link_since_ms > CONNECT_TIMEOUT_MS) {
        esp_a2d_source_disconnect(peer.address);
        linkLost("timeout");
    }
}

// --- Last speaker used ---

void BluetoothManager::start() {
    SavedState::Speaker saved;
    has_last = reconnect = SavedState::load(saved);
    if (has_last) {
        memcpy(last.address, saved.address, ESP_BD_ADDR_LEN);
        strlcpy(last.name, saved.name, sizeof(last.name));
        last.named = last.name[0] != '\0';
        if (!last.named) addressAsName(last);
        open(last, CONNECT_RETRIES);
    } else {
        startDiscovery();
    }
}

void BluetoothManager::rememberPeer() {
    const bool same = has_last && !memcmp(last.address, peer.address, ESP_BD_ADDR_LEN);
    if (same && !peer.named) peer = last;  // connected by address: the name is known
    last = peer;
    has_last = reconnect = true;
    SavedState::Speaker speaker = {};
    memcpy(speaker.address, last.address, ESP_BD_ADDR_LEN);
    if (last.named) strlcpy(speaker.name, last.name, sizeof(speaker.name));
    SavedState::save(speaker);
}

void BluetoothManager::forgetLastSpeaker() {
    has_last = reconnect = false;
    SavedState::forgetSpeaker();
}

// Keeps the audio stream running while connected. During a pause it carries
// silence: many speakers switch off or click when the stream stops.
void BluetoothManager::updateMedia() {
    if (link != Link::CONNECTED) return;
    const uint32_t elapsed = millis() - media_since_ms;
    if (media == Media::STOPPED && elapsed > MEDIA_SETTLE_MS) {
        media = Media::CHECKING;
        media_since_ms = millis();
        esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
    } else if ((media == Media::CHECKING || media == Media::STARTING) && elapsed > MEDIA_TIMEOUT_MS) {
        media = Media::STOPPED;
        media_since_ms = millis();
    }
}

// --- Volume ---

void BluetoothManager::setVolume(uint8_t value) {
    volume = value > 127 ? 127 : value;
    volume_dirty = true;
}

void BluetoothManager::updateVolume() {
    // Quick presses become a single command
    if (remote_volume && millis() - volume_sent_ms < VOLUME_INTERVAL_MS) return;
    if (volume_nudge && remote_volume) {
        // Some headphones (Lenovo LP40) ignore the volume received while they
        // connect, and stay silent until it changes with the audio running.
        // One step down and back is too short to be heard.
        volume_nudge = false;
        volume_dirty = true;
        if (volume >= VOLUME_STEP) {
            sendVolume(volume - VOLUME_STEP);
            return;
        }
    }
    if (!volume_dirty) return;
    volume_dirty = false;
    if (remote_volume) sendVolume(volume);
    // Either the speaker or this board lowers the volume, never both
    audio_engine.setVolume(remote_volume ? 127 : volume);
}

void BluetoothManager::sendVolume(uint8_t value) {
    volume_sent_ms = millis();
    esp_avrc_ct_send_set_absolute_volume_cmd(TL_SET_VOLUME, value);
    Serial.printf("Volume %d sent to the speaker\n", value);
}

void BluetoothManager::handleButton(uint8_t key) {
    switch (key) {
        case ESP_AVRC_PT_CMD_PLAY:     music_player.executeCommand(PlayerCommand::PLAY); break;
        case ESP_AVRC_PT_CMD_PAUSE:    music_player.executeCommand(PlayerCommand::PAUSE); break;
        case ESP_AVRC_PT_CMD_STOP:     music_player.executeCommand(PlayerCommand::STOP); break;
        case ESP_AVRC_PT_CMD_FORWARD:  music_player.executeCommand(PlayerCommand::NEXT_TRACK); break;
        case ESP_AVRC_PT_CMD_BACKWARD: music_player.executeCommand(PlayerCommand::PREV_TRACK); break;
        case ESP_AVRC_PT_CMD_VOL_UP:   volumeUp(); break;
        case ESP_AVRC_PT_CMD_VOL_DOWN: volumeDown(); break;
        default: Serial.printf("Unknown remote key 0x%02X\n", key); break;
    }
}
