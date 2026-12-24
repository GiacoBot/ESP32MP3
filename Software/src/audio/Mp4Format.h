#ifndef MP4_FORMAT_H
#define MP4_FORMAT_H

#include <stdint.h>

#include "ByteSource.h"

// The parts of an MP4/M4A file needed to play its first audio track
struct Mp4Info {
    uint32_t codec = 0;           // sample entry type, e.g. 'mp4a'
    uint8_t audio_config[16];     // AudioSpecificConfig
    int audio_config_size = 0;
    uint32_t timescale = 0;       // duration unit
    uint64_t duration = 0;
    uint32_t start_time = 0;      // where the music begins, after the encoder delay
    uint32_t sample_count = 0;    // compressed frames
    uint32_t fixed_sample_size = 0;
    uint32_t sizes_pos = 0;       // file offsets of the tables
    uint32_t chunk_map_pos = 0;
    uint32_t chunk_map_count = 0;
    uint32_t chunk_offsets_pos = 0;
    uint32_t chunk_count = 0;
    bool offsets_64bit = false;
    uint32_t tags_pos = 0;        // content of the 'ilst' box
    uint32_t tags_end = 0;
};

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return (uint32_t)(uint8_t)a << 24 | (uint32_t)(uint8_t)b << 16 | (uint32_t)(uint8_t)c << 8 |
           (uint8_t)d;
}

struct Mp4Box {
    uint32_t type;
    uint32_t content;  // file offset of the content
    uint32_t end;
};

// Reads the box at pos, inside a parent that finishes at end
bool readMp4Box(InputBuffer& in, uint32_t pos, uint32_t end, Mp4Box& box);
bool readMp4Info(InputBuffer& in, Mp4Info& info);

#endif  // MP4_FORMAT_H
