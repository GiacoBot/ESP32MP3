#include "Maintenance.h"

#include <SD.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <rom/crc.h>

#include <functional>

#include "settings.h"

// Arduino confirms a new firmware before setup() even runs, which would make
// the rollback useless. Returning true here postpones that decision to
// confirmWhenHealthy().
extern "C" bool verifyRollbackLater() { return true; }

namespace {

const char MAGIC[] = "MAINT";
const size_t CHUNK_SIZE = 4096;               // one flash sector
const size_t RX_BUFFER_SIZE = 3 * CHUNK_SIZE;
const uint32_t CHUNK_TIMEOUT_MS = 1500;
const uint32_t IDLE_TIMEOUT_MS = 60000;
const uint32_t HEALTHY_AFTER_MS = 15000;
const int MAX_CHUNK_RETRIES = 10;

// Reads a line into buf, without the terminator. False on timeout.
bool readLine(char* buf, size_t size, uint32_t timeout_ms) {
    size_t len = 0;
    const uint32_t start = millis();
    while (millis() - start < timeout_ms) {
        const int c = Serial.read();
        if (c < 0) {
            delay(1);
            continue;
        }
        if (c == '\r') continue;
        if (c == '\n') {
            buf[len] = '\0';
            return true;
        }
        if (len < size - 1) buf[len++] = (char)c;
    }
    return false;
}

bool readExact(uint8_t* buf, size_t len, uint32_t timeout_ms) {
    size_t got = 0;
    uint32_t last_rx = millis();
    while (got < len) {
        const int available = Serial.available();
        if (available > 0) {
            got += Serial.read(buf + got, min((size_t)available, len - got));
            last_rx = millis();
        } else if (millis() - last_rx > timeout_ms) {
            return false;
        } else {
            delay(1);
        }
    }
    return true;
}

// The receive buffer can only be resized while the port is closed
void reopenSerial(uint32_t baud, size_t rx_buffer_size) {
    Serial.flush();
    Serial.end();
    Serial.setRxBufferSize(rx_buffer_size);
    Serial.begin(baud);
}

// Discards what is still arriving. Bounded, so that a host that keeps sending
// cannot hold the board here.
void drainInput() {
    const uint32_t start = millis();
    uint32_t last_rx = start;
    while (millis() - last_rx < 50 && millis() - start < 300) {
        if (Serial.read() >= 0) {
            last_rx = millis();
        } else {
            delay(1);
        }
    }
}

void printInfo() {
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
    Serial.printf("INFO fw=%s slot=%s next=%s max=%u flash=%u psram=%u pending=%d\n",
                  Maintenance::firmwareId(), running->label, next ? next->label : "none",
                  next ? (unsigned)next->size : 0u, (unsigned)ESP.getFlashChipSize(),
                  (unsigned)ESP.getPsramSize(), Maintenance::isPendingVerify());
}

// Each chunk is <data><crc32 little endian>, answered with K (stored) or R
// (send again). store() returns false to give up.
bool receiveChunks(size_t size, const std::function<bool(uint8_t*, size_t)>& store) {
    static uint8_t chunk[CHUNK_SIZE + 4];
    // The empty line closes the noise of the speed change
    Serial.printf("\nOK SEND %u\n", (unsigned)CHUNK_SIZE);

    size_t received = 0;
    int retries = 0;
    while (received < size) {
        const size_t len = min(CHUNK_SIZE, size - received);
        uint32_t expected = 0;
        bool ok = readExact(chunk, len + 4, CHUNK_TIMEOUT_MS);
        if (ok) {
            memcpy(&expected, chunk + len, 4);
            ok = crc32_le(0, chunk, len) == expected;
        }
        if (!ok) {
            if (++retries > MAX_CHUNK_RETRIES) {
                Serial.println("\nERR transfer");
                return false;
            }
            drainInput();
            Serial.write('R');
            continue;
        }
        retries = 0;
        if (!store(chunk, len)) return false;
        received += len;
        Serial.write('K');
    }
    return true;
}

// The whole image is checked against its MD5 before the boot slot is
// switched, so an interrupted transfer never leaves a broken board.
void receiveUpdate(size_t size, const char* md5) {
    if (!Update.begin(size, U_FLASH) || !Update.setMD5(md5)) {
        Serial.printf("ERR begin: %s\n", Update.errorString());
        Update.abort();
        return;
    }
    const bool ok = receiveChunks(size, [](uint8_t* data, size_t len) {
        if (Update.write(data, len) == len) return true;
        Serial.printf("\nERR write: %s\n", Update.errorString());
        return false;
    });
    if (!ok) {
        Update.abort();
        return;
    }
    if (!Update.end()) {
        Serial.printf("\nERR verify: %s\n", Update.errorString());
        return;
    }
    Serial.println("\nOK DONE");
    Serial.flush();
    delay(100);
    ESP.restart();
}

}  // namespace

namespace Maintenance {

bool requestedAtBoot(uint32_t window_ms) {
    const size_t magic_len = sizeof(MAGIC) - 1;
    size_t matched = 0;
    const uint32_t start = millis();
    while (millis() - start < window_ms) {
        const int c = Serial.read();
        if (c < 0) {
            delay(1);
            continue;
        }
        if (c == MAGIC[matched]) {
            if (++matched == magic_len) return true;
        } else {
            matched = (c == MAGIC[0]) ? 1 : 0;
        }
    }
    return false;
}

void run() {
    reopenSerial(SERIAL_BAUD_RATE, RX_BUFFER_SIZE);
    // Do not wait for silence here: the host repeats the magic line until it
    // sees this answer.
    Serial.println("\nMAINT READY 1");

    char line[96];
    while (readLine(line, sizeof(line), IDLE_TIMEOUT_MS)) {
        unsigned size = 0;
        unsigned long baud = 0;
        char md5[33] = "";
        if (sscanf(line, "UPDATE %u %32s", &size, md5) == 2 && strlen(md5) == 32) {
            receiveUpdate(size, md5);
        } else if (sscanf(line, "BAUD %lu", &baud) == 1 && baud >= 9600 && baud <= 2000000) {
            Serial.printf("OK BAUD %lu\n", baud);
            Serial.flush();
            Serial.updateBaudRate(baud);
        } else if (strcmp(line, "INFO") == 0) {
            printInfo();
        } else if (strcmp(line, "REBOOT") == 0) {
            Serial.println("OK REBOOT");
            break;
        } else if (line[0] != '\0' && strcmp(line, MAGIC) != 0) {
            Serial.println("ERR unknown command");
        }
    }
    Serial.flush();
    ESP.restart();
    for (;;) {}  // not reached
}

bool receiveFile(const char* path, size_t size, uint32_t baud) {
    File file = SD.open(path, FILE_WRITE, true);
    if (!file) return false;
    Serial.println("OK BAUD");
    reopenSerial(baud, RX_BUFFER_SIZE);
    delay(100);  // the host changes speed too
    const bool ok = receiveChunks(size, [&file](uint8_t* data, size_t len) { return file.write(data, len) == len; });
    file.close();
    Serial.flush();
    delay(100);
    reopenSerial(SERIAL_BAUD_RATE, 256);
    delay(100);
    Serial.println();  // closes the noise of the speed change
    return ok;
}

bool isPendingVerify() {
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

void confirmWhenHealthy() {
    static bool done = false;
    if (done || millis() < HEALTHY_AFTER_MS) return;
    done = true;
    if (isPendingVerify()) {
        esp_ota_mark_app_valid_cancel_rollback();
        Serial.printf("[ota] firmware %s confirmed\n", firmwareId());
    }
}

const char* firmwareId() {
    static char id[17] = "";
    if (id[0] == '\0') esp_ota_get_app_elf_sha256(id, sizeof(id));
    return id;
}

}  // namespace Maintenance
