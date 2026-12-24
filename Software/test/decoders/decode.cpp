// Decodes a file with the firmware code and writes raw 16 bit samples:
//   decode <file> <output> [input buffer size]
#include <cstdio>
#include <cstdlib>

#include "audio/Decoder.h"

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

int main(int argc, char** argv) {
    PcFile file(argv[1]);
    FILE* out = fopen(argv[2], "wb");
    InputBuffer in;
    if (!file.f || !out || !in.allocate(argc > 3 ? atoi(argv[3]) : 8192)) return 2;
    in.attach(&file);
    Decoder* decoder = createDecoder(argv[1]);
    static int16_t block[Decoder::MAX_BLOCK_FRAMES * Decoder::MAX_CHANNELS];
    int result = 1;
    if (decoder && decoder->open(in)) {
        int frames;
        while ((frames = decoder->decode(block)) > 0) {
            fwrite(block, 2 * decoder->format().channels, frames, out);
        }
        result = frames < 0;
    }
    delete decoder;
    fclose(out);
    return result;
}
