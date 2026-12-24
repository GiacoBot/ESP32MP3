#ifndef WAV_DECODER_H
#define WAV_DECODER_H

#include "Decoder.h"

// Uncompressed WAV: 8, 16, 24, 32 bit integer and 32 bit float
class WavDecoder : public Decoder {
public:
    bool open(InputBuffer& in) override;
    int decode(int16_t* out) override;

private:
    InputBuffer* in_ = nullptr;
    int file_channels_ = 0;
    int bytes_per_sample_ = 0;
    bool is_float_ = false;
};

#endif  // WAV_DECODER_H
