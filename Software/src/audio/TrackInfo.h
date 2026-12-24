#ifndef TRACK_INFO_H
#define TRACK_INFO_H

#include <stdint.h>

#include "ByteSource.h"

// Tags and length of a track. Text is UTF-8, empty when missing.
struct TrackInfo {
    char title[96];
    char artist[64];
    char album[64];
    char album_artist[64];  // never empty if artist is known: see readTrackInfo()
    uint16_t disc;          // 0 = unknown
    uint16_t track;         // 0 = unknown
    uint32_t duration_ms;  // 0 = unknown
    bool duration_exact;   // false: estimated from the bitrate
};

// Reads the headers only. False if the file is not playable.
bool readTrackInfo(InputBuffer& in, const char* path, TrackInfo& info);

// Counts the frames of a file with an estimated duration (reads all of it)
bool measureDuration(InputBuffer& in, const char* path, TrackInfo& info);

#endif  // TRACK_INFO_H
