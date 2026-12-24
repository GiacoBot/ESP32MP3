#ifndef FLAC_DECODER_H
#define FLAC_DECODER_H

#include "Decoder.h"

// Native FLAC files, up to 24 bit and two channels
class FlacDecoder : public Decoder {
public:
    ~FlacDecoder() override;
    bool open(InputBuffer& in) override;
    int decode(int16_t* out) override;

private:
    // Bit reader. Works on the InputBuffer data directly.
    void startBits();
    void finishBits();  // gives the unread whole bytes back to the InputBuffer
    bool moreData();
    void refill();
    uint32_t bits(int n);
    int32_t signedBits(int n);
    uint32_t unary();
    void alignToByte();

    bool decodeFrame();
    bool decodeSubframe(int32_t* out, int count, int bps);
    int decodeRice(int32_t* out, int i, int end, int k);
    bool decodeResidual(int32_t* out, int count, int order);

    InputBuffer* in_ = nullptr;
    const uint8_t* p_ = nullptr;
    const uint8_t* p_end_ = nullptr;
    uint32_t cache_ = 0;  // unread bits, left aligned
    int cache_bits_ = 0;
    bool overrun_ = false;

    int32_t* samples_[2] = {nullptr, nullptr};
    int capacity_ = 0;  // samples per channel
    int stream_bps_ = 0;
    int block_size_ = 0;
    int block_pos_ = 0;
    int block_bps_ = 0;
};

#endif  // FLAC_DECODER_H
