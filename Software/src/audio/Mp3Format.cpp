#include "Mp3Format.h"

#include <string.h>

// Delay of the decoder itself, on top of the one declared by the encoder
static const uint32_t DECODER_DELAY = 529;

static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

bool Mp3FrameHeader::parse(const uint8_t* d) {
    static const uint16_t BITRATES[2][15] = {
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160}};
    static const uint16_t SAMPLE_RATES[3] = {44100, 48000, 32000};

    if (d[0] != 0xFF || (d[1] & 0xE0) != 0xE0) return false;
    const int version = (d[1] >> 3) & 3;  // 0 = MPEG2.5, 2 = MPEG2, 3 = MPEG1
    const int layer = (d[1] >> 1) & 3;    // 1 = layer III
    const int bitrate_index = d[2] >> 4;
    const int rate_index = (d[2] >> 2) & 3;
    if (version == 1 || layer != 1 || bitrate_index == 0 || bitrate_index == 15 ||
        rate_index == 3) {
        return false;
    }
    mpeg1 = version == 3;
    bitrate = BITRATES[mpeg1 ? 0 : 1][bitrate_index] * 1000;
    sample_rate = SAMPLE_RATES[rate_index] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    channels = (d[3] >> 6) == 3 ? 1 : 2;
    samples = mpeg1 ? 1152 : 576;
    size = samples / 8 * bitrate / sample_rate + ((d[2] >> 1) & 1);
    return true;
}

bool skipId3v2(InputBuffer& in) {
    while (in.ensure(10) && memcmp(in.data(), "ID3", 3) == 0) {
        const uint8_t* d = in.data();
        uint32_t size = (uint32_t)(d[6] & 0x7F) << 21 | (uint32_t)(d[7] & 0x7F) << 14 |
                        (uint32_t)(d[8] & 0x7F) << 7 | (d[9] & 0x7F);
        size += 10;
        if (d[5] & 0x10) size += 10;  // footer
        if (!in.skip(size)) return false;
    }
    return true;
}

bool findMp3Frame(InputBuffer& in, Mp3FrameHeader& header, uint32_t max_distance) {
    const uint32_t start = in.position();
    while (in.position() - start <= max_distance && in.ensure(4)) {
        if (header.parse(in.data())) {
            // A random 0xFF is common in the data: trust it only if the next
            // frame is where it should be, or if this is the last one
            const uint32_t next = in.position() + header.size;
            if (!in.ensure(header.size + 4)) {
                if (next <= in.end() && in.end() - next < 4) return true;
            } else {
                Mp3FrameHeader other;
                if (other.parse(in.data() + header.size) &&
                    other.sample_rate == header.sample_rate && other.mpeg1 == header.mpeg1) {
                    return true;
                }
            }
        }
        in.consume(1);
    }
    return false;
}

// Leaves out the tags that may follow the audio
static void trimTrailingTags(InputBuffer& in) {
    const uint32_t back = in.position();
    uint32_t end = in.end();
    if (end > 128 && in.seek(end - 128) && in.ensure(3) && memcmp(in.data(), "TAG", 3) == 0) {
        end -= 128;
    }
    if (end > 32 && in.seek(end - 32) && in.ensure(16) &&
        memcmp(in.data(), "APETAGEX", 8) == 0) {
        const uint8_t* s = in.data() + 12;
        const uint32_t size = s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24;
        if (size < end) end -= size;
    }
    in.seek(back);
    in.setEnd(end);
}

bool readMp3StreamInfo(InputBuffer& in, Mp3StreamInfo& info) {
    memset(&info, 0, sizeof(info));
    if (!skipId3v2(in)) return false;
    trimTrailingTags(in);
    if (!findMp3Frame(in, info.first, 65536)) return false;

    const Mp3FrameHeader& h = info.first;
    info.audio_start = in.position();
    info.audio_end = in.end();
    in.ensure(h.size);
    const uint8_t* frame = in.data();
    const size_t len = in.available() < (size_t)h.size ? in.available() : h.size;

    uint32_t mp3_frames = 0;
    uint32_t delay = 0, padding = 0;
    bool has_header_frame = false;
    const size_t side_info = h.mpeg1 ? (h.channels == 1 ? 17 : 32) : (h.channels == 1 ? 9 : 17);
    const uint8_t* xing = frame + 4 + side_info;
    if (len >= 4 + side_info + 16 && (!memcmp(xing, "Xing", 4) || !memcmp(xing, "Info", 4))) {
        has_header_frame = true;
        const uint32_t flags = be32(xing + 4);
        const uint8_t* p = xing + 8;
        if (flags & 1) { mp3_frames = be32(p); p += 4; }
        if (flags & 2) p += 4;
        if (flags & 4) p += 100;
        if (flags & 8) p += 4;
        // Encoder name (9 bytes) followed by 12 bytes, then delay and padding
        if (p + 24 <= frame + len && (!memcmp(p, "LAME", 4) || !memcmp(p, "Lav", 3))) {
            delay = (uint32_t)p[21] << 4 | p[22] >> 4;
            padding = (uint32_t)(p[22] & 0x0F) << 8 | p[23];
        }
    } else if (len >= 36 + 18 && !memcmp(frame + 36, "VBRI", 4)) {
        has_header_frame = true;
        mp3_frames = be32(frame + 36 + 14);
    }

    if (has_header_frame) {
        info.audio_start += h.size;
        in.seek(info.audio_start);
    }
    if (mp3_frames > 0) {
        info.exact = true;
        info.total_frames = mp3_frames * h.samples;
    } else {
        // Not declared: with a constant bitrate the file size is enough.
        // Otherwise this is an estimate from the beginning of the file.
        uint32_t bits = 0;
        int count = 0;
        bool constant = true;
        Mp3FrameHeader f;
        while (count < 100 && in.ensure(4) && f.parse(in.data())) {
            constant = constant && f.bitrate == h.bitrate;
            bits += f.bitrate / 1000;
            count++;
            if (!in.skip(f.size)) break;
        }
        in.seek(info.audio_start);
        const uint64_t bytes = info.audio_end - info.audio_start;
        const uint32_t kbps = count ? bits / count : h.bitrate / 1000;
        info.total_frames = (uint32_t)(bytes * 8 * h.sample_rate / (kbps * 1000));
        info.exact = constant;
    }
    if (delay || padding) {
        info.skip_frames = delay + DECODER_DELAY;
        if (info.exact && info.total_frames > delay + padding) info.total_frames -= delay + padding;
    }
    return true;
}

uint32_t countMp3Frames(InputBuffer& in, const Mp3StreamInfo& info) {
    if (!in.seek(info.audio_start)) return 0;
    uint32_t frames = 0;
    Mp3FrameHeader h;
    while (in.ensure(4)) {
        if (!h.parse(in.data()) || h.sample_rate != info.first.sample_rate) {
            if (!findMp3Frame(in, h, 65536)) break;
        }
        frames += h.samples;
        if (!in.skip(h.size)) break;
    }
    return frames;
}
