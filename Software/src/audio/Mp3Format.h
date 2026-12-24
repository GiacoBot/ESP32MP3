#ifndef MP3_FORMAT_H
#define MP3_FORMAT_H

#include <stdint.h>

#include "ByteSource.h"

// Header of an MPEG layer III frame
struct Mp3FrameHeader {
    bool mpeg1;
    int bitrate;  // bits per second
    int sample_rate;
    int channels;
    int samples;  // PCM frames it decodes to
    int size;     // bytes, header included

    bool parse(const uint8_t* data);
};

struct Mp3StreamInfo {
    Mp3FrameHeader first;
    uint32_t audio_start;   // first frame to decode
    uint32_t audio_end;
    uint32_t total_frames;  // PCM frames, without encoder delay and padding
    uint32_t skip_frames;   // decoded frames to drop at the beginning
    bool exact;             // false: total_frames is an estimate
};

// Skips any ID3v2 tag at the current position
bool skipId3v2(InputBuffer& in);

// Moves to the next frame header, checking that another frame follows it
bool findMp3Frame(InputBuffer& in, Mp3FrameHeader& header, uint32_t max_distance);

// Reads the stream properties and leaves `in` at audio_start
bool readMp3StreamInfo(InputBuffer& in, Mp3StreamInfo& info);

// Counts the PCM frames by walking all the frame headers. Slow: it reads the
// whole file. Only useful when the info is not exact.
uint32_t countMp3Frames(InputBuffer& in, const Mp3StreamInfo& info);

#endif  // MP3_FORMAT_H
