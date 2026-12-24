#include "SdFileSource.h"

#include <SD.h>
#include <esp_timer.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "settings.h"

static const char MOUNT_POINT[] = "/sd";

static uint32_t card_mhz = 0;

uint32_t sdCardMHz() { return card_mhz; }

// The faster the better: large files need a lot of data. The lower speeds are
// for cards or wiring that do not keep up.
bool mountSdCard() {
    for (const uint32_t hz : {SD_FREQUENCIES}) {
        SD.end();
        if (SD.begin(SD_CS_PIN, SPI, hz, MOUNT_POINT)) {
            card_mhz = hz / 1000000;
            Serial.printf("SD card ready at %u MHz\n", card_mhz);
            return true;
        }
    }
    Serial.println("SD card not found");
    return false;
}

uint64_t SdFileSource::total_bytes_ = 0;
uint64_t SdFileSource::total_us_ = 0;

bool SdFileSource::open(const char* path) {
    close();
    char full[300];
    if (snprintf(full, sizeof(full), "%s%s", MOUNT_POINT, path) >= (int)sizeof(full)) return false;
    fd_ = ::open(full, O_RDONLY);
    if (fd_ < 0) return false;
    struct stat st;
    if (fstat(fd_, &st) != 0) {
        close();
        return false;
    }
    size_ = st.st_size;
    return true;
}

void SdFileSource::close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    size_ = 0;
}

int SdFileSource::read(void* dst, size_t len) {
    const int64_t start = esp_timer_get_time();
    const int got = ::read(fd_, dst, len);
    total_us_ += esp_timer_get_time() - start;
    if (got > 0) total_bytes_ += got;
    return got;
}

bool SdFileSource::seek(uint32_t pos) { return lseek(fd_, pos, SEEK_SET) >= 0; }
