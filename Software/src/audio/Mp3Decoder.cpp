#include "Mp3Decoder.h"

#include <string.h>

#include "libhelix-mp3/mp3dec.h"

// Give up if no frame is found for this many bytes
static const uint32_t MAX_GARBAGE = 256 * 1024;

Mp3Decoder::~Mp3Decoder() {
    if (helix_) MP3FreeDecoder(helix_);
}

bool Mp3Decoder::open(InputBuffer& in) {
    in_ = &in;
    Mp3StreamInfo info;
    if (!readMp3StreamInfo(in, info)) return false;
    if (info.first.sample_rate < MIN_SAMPLE_RATE) return false;
    // A new instance is the only way to clear the state of the last track
    if (helix_) MP3FreeDecoder(helix_);
    helix_ = MP3InitDecoder();
    if (!helix_) return false;

    format_.sample_rate = info.first.sample_rate;
    format_.channels = info.first.channels;
    format_.total_frames = info.total_frames;
    skip_ = info.skip_frames;
    limited_ = info.exact && info.skip_frames > 0;
    remaining_ = info.total_frames;
    return true;
}

int Mp3Decoder::decode(int16_t* out) {
    if (limited_ && remaining_ == 0) return 0;
    for (;;) {
        Mp3FrameHeader header;
        if (!in_->ensure(4)) return 0;
        if (!header.parse(in_->data()) && !findMp3Frame(*in_, header, MAX_GARBAGE)) {
            return in_->ensure(4) ? -1 : 0;
        }
        if (!in_->ensure(header.size)) return 0;  // truncated last frame

        unsigned char* data = const_cast<unsigned char*>(in_->data());
        int left = header.size;
        const int err = MP3Decode(helix_, &data, &left, out, 0);
        in_->consume(header.size);

        int frames = header.samples;
        if (err != ERR_MP3_NONE) {
            // Usually a frame that refers to data we do not have (start of a
            // cut file, damaged frame): keep the timing with silence
            memset(out, 0, frames * format_.channels * sizeof(int16_t));
        } else {
            MP3FrameInfo info;
            MP3GetLastFrameInfo(helix_, &info);
            if (info.nChans != format_.channels || info.samprate != (int)format_.sample_rate) {
                continue;  // stray frame of another stream
            }
            frames = info.outputSamps / info.nChans;
        }

        if (skip_ > 0) {
            const int drop = skip_ < (uint32_t)frames ? skip_ : frames;
            skip_ -= drop;
            frames -= drop;
            if (frames == 0) continue;
            memmove(out, out + drop * format_.channels,
                    frames * format_.channels * sizeof(int16_t));
        }
        if (limited_) {
            if ((uint32_t)frames > remaining_) frames = remaining_;
            remaining_ -= frames;
        }
        return frames;
    }
}
