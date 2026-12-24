#ifndef PC_FILE_H
#define PC_FILE_H

#include <cstdio>

#include "audio/ByteSource.h"

// A file of the PC for the code of the firmware
struct PcFile : ByteSource {
    FILE* f;
    uint32_t length = 0;
    explicit PcFile(const char* path) : f(fopen(path, "rb")) {
        if (!f) return;
        fseek(f, 0, SEEK_END);
        length = ftell(f);
    }
    int read(void* dst, size_t len) override { return fread(dst, 1, len, f); }
    bool seek(uint32_t pos) override { return fseek(f, pos, SEEK_SET) == 0; }
    uint32_t size() const override { return length; }
};

#endif  // PC_FILE_H
