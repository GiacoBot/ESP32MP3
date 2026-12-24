// Decodes a file with the firmware code and writes raw 16 bit samples:
//   decode <file> <output> [input buffer size]
#include <cstdio>
#include <cstdlib>

#include "PcFile.h"
#include "audio/Decoder.h"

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
