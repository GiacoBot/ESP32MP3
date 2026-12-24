#ifndef AAC_DECODER_H
#define AAC_DECODER_H

#include "Decoder.h"
#include "Mp4Format.h"

// AAC-LC and HE-AAC, in raw .aac files (ADTS) or in .m4a containers
class AacDecoder : public Decoder {
public:
    ~AacDecoder() override;
    bool open(InputBuffer& in) override;
    int decode(int16_t* out) override;

private:
    bool openMp4(InputBuffer& in);
    bool openAdts(InputBuffer& in);
    bool readTable(uint32_t base, uint32_t index, int width, uint32_t* values, int count);
    bool nextSample(uint32_t* pos, uint32_t* size);
    uint32_t toFrames(uint64_t time) const;
    int decodeFrame(const uint8_t* data, int size, int16_t* out);

    static const int CACHE = 128;

    InputBuffer* in_ = nullptr;
    void* helix_ = nullptr;
    bool mp4_ = false;
    Mp4Info info_;
    // Position in the sample tables. They are far from the audio data in the
    // file: read many entries at once, not to seek at every frame.
    uint32_t sizes_[CACHE];
    uint32_t offsets_[CACHE];
    uint32_t sample_ = 0;
    uint32_t chunk_ = 0;          // next chunk, from 0
    uint32_t left_in_chunk_ = 0;
    uint32_t sample_pos_ = 0;
    uint32_t map_index_ = 0;
    uint32_t map_next_chunk_ = 0;
    uint32_t map_samples_ = 0;
    int errors_ = 0;
    bool started_ = false;
    uint32_t skip_ = 0;       // encoder delay still to drop
    uint32_t remaining_ = 0;  // frames left to output, only for MP4
};

#endif  // AAC_DECODER_H
