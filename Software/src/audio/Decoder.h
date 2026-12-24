#ifndef DECODER_H
#define DECODER_H

#include <stdint.h>

#include "ByteSource.h"

struct AudioFormat {
    uint32_t sample_rate = 0;
    uint8_t channels = 0;
    uint32_t total_frames = 0;  // 0 = unknown
};

// Turns a file into 16 bit PCM, one block at a time.
class Decoder {
public:
    // Size of the output buffer passed to decode()
    static const int MAX_BLOCK_FRAMES = 2048;
    static const int MAX_CHANNELS = 2;
    static const uint32_t MAX_SAMPLE_RATE = 96000;  // more is too heavy for the ESP32

    virtual ~Decoder() {}

    // Reads the headers. `in` must stay valid while decoding.
    virtual bool open(InputBuffer& in) = 0;

    // Writes interleaved samples. Returns the frames written, 0 at the end
    // of the track, -1 if the rest of the file cannot be decoded.
    virtual int decode(int16_t* out) = 0;

    // May change after a call to decode(): check it at every block
    const AudioFormat& format() const { return format_; }

protected:
    AudioFormat format_;
};

// Decoder for a file name, or nullptr if the extension is not supported.
Decoder* createDecoder(const char* path);
bool isSupportedAudioFile(const char* path);

#endif  // DECODER_H
