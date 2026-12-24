#ifndef MP3_DECODER_H
#define MP3_DECODER_H

#include "Decoder.h"
#include "Mp3Format.h"

// MPEG 1/2 layer III (16 to 48 kHz), on top of the Helix fixed point decoder
class Mp3Decoder : public Decoder {
public:
    static const int MIN_SAMPLE_RATE = 16000;  // Helix does not accept MPEG 2.5

    ~Mp3Decoder() override;
    bool open(InputBuffer& in) override;
    int decode(int16_t* out) override;

private:
    InputBuffer* in_ = nullptr;
    void* helix_ = nullptr;
    uint32_t skip_ = 0;       // encoder delay still to drop
    uint32_t remaining_ = 0;  // frames left to output, if the length is exact
    bool limited_ = false;
};

#endif  // MP3_DECODER_H
