#ifndef SD_FILE_SOURCE_H
#define SD_FILE_SOURCE_H

#include "audio/ByteSource.h"

// Mounts the card, or the one inserted in its place
bool mountSdCard();
uint32_t sdCardMHz();
uint32_t sdCardRetries();  // operations repeated since boot

// File on the SD card. Goes straight to the file system: the Arduino File
// class adds a small buffer that splits every read into tiny pieces.
class SdFileSource : public ByteSource {
public:
    ~SdFileSource() override { close(); }
    bool open(const char* path);
    void close();
    bool isOpen() const { return fd_ >= 0; }

    int read(void* dst, size_t len) override;
    bool seek(uint32_t pos) override;
    uint32_t size() const override { return size_; }

    // Totals since boot, to measure the card speed
    static uint32_t totalKBytes() { return (uint32_t)(total_bytes_ / 1024); }
    static uint64_t totalUs() { return total_us_; }

private:
    int fd_ = -1;
    uint32_t size_ = 0;
    static uint64_t total_bytes_;
    static uint64_t total_us_;
};

#endif  // SD_FILE_SOURCE_H
