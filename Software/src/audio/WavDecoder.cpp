#include "WavDecoder.h"

#include <string.h>

static uint16_t le16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t* p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

bool WavDecoder::open(InputBuffer& in) {
    in_ = &in;
    if (!in.ensure(12) || memcmp(in.data(), "RIFF", 4) || memcmp(in.data() + 8, "WAVE", 4)) {
        return false;
    }
    in.consume(12);

    int block_align = 0;
    while (in.ensure(8)) {
        const bool is_format = !memcmp(in.data(), "fmt ", 4);
        const bool is_data = !memcmp(in.data(), "data", 4);
        const uint32_t size = le32(in.data() + 4);
        in.consume(8);
        if (is_format) {
            if (size < 16 || !in.ensure(size < 40 ? size : 40)) return false;
            const uint8_t* f = in.data();
            uint16_t codec = le16(f);
            if (codec == 0xFFFE && size >= 26) codec = le16(f + 24);  // extensible
            file_channels_ = le16(f + 2);
            format_.sample_rate = le32(f + 4);
            block_align = le16(f + 12);
            bytes_per_sample_ = (le16(f + 14) + 7) / 8;
            is_float_ = codec == 3;
            if ((codec != 1 && codec != 3) || (is_float_ && bytes_per_sample_ != 4)) return false;
        }
        if (is_data) {
            if (file_channels_ < 1 || file_channels_ > 8 || bytes_per_sample_ < 1 ||
                bytes_per_sample_ > 4 || block_align != file_channels_ * bytes_per_sample_ ||
                format_.sample_rate == 0 || format_.sample_rate > MAX_SAMPLE_RATE) {
                return false;
            }
            // Recorders that were interrupted leave a wrong size here
            const uint32_t left = in.end() - in.position();
            const uint32_t bytes = size < left ? size : left;
            in.setEnd(in.position() + bytes);
            format_.channels = file_channels_ == 1 ? 1 : 2;
            format_.total_frames = bytes / block_align;
            return true;
        }
        if (!in.skip(size + (size & 1))) return false;
    }
    return false;
}

int WavDecoder::decode(int16_t* out) {
    const int block = file_channels_ * bytes_per_sample_;
    in_->ensure(block * 64);
    int frames = in_->available() / block;
    if (frames > MAX_BLOCK_FRAMES) frames = MAX_BLOCK_FRAMES;
    if (frames == 0) return 0;

    const uint8_t* src = in_->data();
    const int channels = format_.channels;  // extra channels are ignored
    for (int i = 0; i < frames; i++, src += block) {
        for (int c = 0; c < channels; c++) {
            const uint8_t* s = src + c * bytes_per_sample_;
            int16_t v;
            if (is_float_) {
                float f;
                memcpy(&f, s, 4);
                f *= 32768.0f;
                v = f >= 32767.0f ? 32767 : f <= -32768.0f ? -32768 : (int16_t)f;
            } else if (bytes_per_sample_ == 1) {
                v = (int16_t)((s[0] - 128) << 8);
            } else {
                v = (int16_t)le16(s + bytes_per_sample_ - 2);
            }
            *out++ = v;
        }
    }
    in_->consume(frames * block);
    return frames;
}
