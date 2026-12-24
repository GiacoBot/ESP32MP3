#include "AacDecoder.h"

#include <string.h>

#include "Mp3Format.h"
#include "libhelix-aac/aacdec.h"

static const uint32_t SAMPLE_RATES[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                          22050, 16000, 12000, 11025, 8000,  7350};
static const int MAX_CONSECUTIVE_ERRORS = 50;

AacDecoder::~AacDecoder() {
    if (helix_) AACFreeDecoder(helix_);
}

bool AacDecoder::open(InputBuffer& in) {
    in_ = &in;
    errors_ = 0;
    started_ = false;
    if (!helix_) helix_ = AACInitDecoder();
    if (!helix_ || !in.ensure(8)) return false;
    AACFlushCodec(helix_);
    mp4_ = !memcmp(in.data() + 4, "ftyp", 4);
    return mp4_ ? openMp4(in) : openAdts(in);
}

bool AacDecoder::openMp4(InputBuffer& in) {
    if (!readMp4Info(in, info_) || info_.codec != fourcc('m', 'p', '4', 'a') ||
        info_.audio_config_size < 2 || info_.sample_count == 0 || info_.chunk_count == 0) {
        return false;
    }
    const uint8_t* c = info_.audio_config;
    const int object_type = c[0] >> 3;
    const int rate_index = (c[0] & 7) << 1 | c[1] >> 7;
    const int channels = (c[1] >> 3) & 15;
    // 5 and 29 are HE-AAC: the core is AAC-LC and the decoder finds the rest
    if ((object_type != 2 && object_type != 5 && object_type != 29) || rate_index > 12 ||
        channels < 1 || channels > 2) {
        return false;
    }

    AACFrameInfo raw;
    memset(&raw, 0, sizeof(raw));
    raw.nChans = channels;
    raw.sampRateCore = SAMPLE_RATES[rate_index];
    raw.profile = AAC_PROFILE_LC;
    if (AACSetRawBlockParams(helix_, 0, &raw) != ERR_AAC_NONE) return false;

    format_.sample_rate = raw.sampRateCore;
    format_.channels = channels;
    sample_ = chunk_ = left_in_chunk_ = map_index_ = map_next_chunk_ = map_samples_ = 0;

    // With HE-AAC the rate doubles after the first frame, and this with it
    if (info_.start_time > info_.duration) info_.start_time = 0;
    format_.total_frames = toFrames(info_.duration - info_.start_time);
    return true;
}

uint32_t AacDecoder::toFrames(uint64_t time) const {
    return (uint32_t)(time * format_.sample_rate / info_.timescale);
}

bool AacDecoder::openAdts(InputBuffer& in) {
    if (!skipId3v2(in)) return false;
    // Look for a header followed by another one
    for (uint32_t tries = 0; tries < 65536 && in.ensure(7); tries++, in.consume(1)) {
        const uint8_t* d = in.data();
        if (d[0] != 0xFF || (d[1] & 0xF6) != 0xF0) continue;
        const int rate_index = (d[2] >> 2) & 15;
        const int channels = (d[2] & 1) << 2 | d[3] >> 6;
        const int size = (d[3] & 3) << 11 | d[4] << 3 | d[5] >> 5;
        if (rate_index > 12 || size < 7 || channels < 1 || channels > 2) continue;
        if (in.ensure(size + 2) && (in.data()[size] != 0xFF || (in.data()[size + 1] & 0xF6) != 0xF0)) continue;
        format_.sample_rate = SAMPLE_RATES[rate_index];
        format_.channels = channels;
        // Estimated from the first frames: there is no index in these files
        uint32_t frames = 0;
        const uint32_t start = in.position();
        while (frames < 100 && in.ensure(7) && in.data()[0] == 0xFF) {
            const uint8_t* h = in.data();
            const int len = (h[3] & 3) << 11 | h[4] << 3 | h[5] >> 5;
            if (len < 7) break;
            in.skip(len);
            frames++;
        }
        const uint32_t bytes = in.position() - start;
        if (bytes) format_.total_frames = (uint64_t)(in.end() - start) * frames * 1024 / bytes;
        return in.seek(start);
    }
    return false;
}

bool AacDecoder::readTable(uint32_t base, uint32_t index, int width, uint32_t* values, int count) {
    if (!in_->seek(base + index * width) || !in_->ensure(count * width)) return false;
    const uint8_t* p = in_->data();
    for (int i = 0; i < count; i++, p += width) {
        const uint8_t* v = p + width - 4;  // low half of 64 bit offsets
        values[i] = (uint32_t)v[0] << 24 | (uint32_t)v[1] << 16 | (uint32_t)v[2] << 8 | v[3];
    }
    return true;
}

bool AacDecoder::nextSample(uint32_t* pos, uint32_t* size) {
    if (sample_ >= info_.sample_count) return false;

    if (info_.fixed_sample_size) {
        *size = info_.fixed_sample_size;
    } else {
        const int slot = sample_ % CACHE;
        if (slot == 0) {
            const uint32_t left = info_.sample_count - sample_;
            if (!readTable(info_.sizes_pos, sample_, 4, sizes_, left < CACHE ? left : CACHE)) return false;
        }
        *size = sizes_[slot];
    }

    if (left_in_chunk_ == 0) {
        if (chunk_ >= info_.chunk_count) return false;
        // Each entry of the map: first chunk (from 1), samples per chunk, id
        while (map_index_ <= info_.chunk_map_count && chunk_ + 1 >= map_next_chunk_) {
            uint32_t entry[6];
            const bool more = map_index_ + 1 < info_.chunk_map_count;
            if (map_index_ >= info_.chunk_map_count ||
                !readTable(info_.chunk_map_pos, map_index_ * 3, 4, entry, more ? 6 : 3)) {
                return false;
            }
            map_samples_ = entry[1];
            map_next_chunk_ = more ? entry[3] : 0xFFFFFFFF;
            map_index_++;
        }
        const int slot = chunk_ % CACHE;
        if (slot == 0) {
            const uint32_t left = info_.chunk_count - chunk_;
            if (!readTable(info_.chunk_offsets_pos, chunk_, info_.offsets_64bit ? 8 : 4, offsets_,
                           left < CACHE ? left : CACHE)) {
                return false;
            }
        }
        sample_pos_ = offsets_[slot];
        left_in_chunk_ = map_samples_;
        chunk_++;
        if (left_in_chunk_ == 0) return false;
    }

    *pos = sample_pos_;
    sample_pos_ += *size;
    left_in_chunk_--;
    sample_++;
    return true;
}

// Returns the frames decoded, or -1 on a damaged block
int AacDecoder::decodeFrame(const uint8_t* data, int size, int16_t* out) {
    unsigned char* p = const_cast<unsigned char*>(data);
    int left = size;
    if (AACDecode(helix_, &p, &left, out) != ERR_AAC_NONE) return -1;
    AACFrameInfo info;
    AACGetLastFrameInfo(helix_, &info);
    if (info.nChans < 1 || info.nChans > MAX_CHANNELS || info.sampRateOut <= 0) return -1;
    format_.channels = info.nChans;
    format_.sample_rate = info.sampRateOut;
    return info.outputSamps / info.nChans;
}

int AacDecoder::decode(int16_t* out) {
    while (errors_ < MAX_CONSECUTIVE_ERRORS) {
        int frames;
        if (mp4_) {
            uint32_t pos, size;
            if (!nextSample(&pos, &size)) return 0;
            if (!in_->seek(pos) || !in_->ensure(size)) return 0;
            frames = decodeFrame(in_->data(), size, out);
            in_->consume(size);
        } else {
            if (!in_->ensure(7)) return 0;
            const uint8_t* d = in_->data();
            const int size = (d[3] & 3) << 11 | d[4] << 3 | d[5] >> 5;
            if (d[0] != 0xFF || (d[1] & 0xF6) != 0xF0 || size < 7) {
                in_->consume(1);
                continue;
            }
            if (!in_->ensure(size)) return 0;
            frames = decodeFrame(in_->data(), size, out);
            in_->consume(size);
        }
        if (frames <= 0) {
            errors_++;
            continue;
        }
        errors_ = 0;
        if (!mp4_) return frames;

        if (!started_) {
            started_ = true;
            skip_ = toFrames(info_.start_time);
            remaining_ = format_.total_frames = toFrames(info_.duration - info_.start_time);
        }
        const int drop = skip_ < (uint32_t)frames ? skip_ : frames;
        skip_ -= drop;
        frames -= drop;
        if ((uint32_t)frames > remaining_) frames = remaining_;
        remaining_ -= frames;
        if (frames == 0) {
            if (remaining_ == 0) return 0;
            continue;
        }
        if (drop) {
            memmove(out, out + drop * format_.channels, frames * format_.channels * sizeof(int16_t));
        }
        return frames;
    }
    return -1;
}
