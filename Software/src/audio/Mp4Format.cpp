#include "Mp4Format.h"

#include <string.h>

static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

bool readMp4Box(InputBuffer& in, uint32_t pos, uint32_t end, Mp4Box& box) {
    if (pos + 8 > end || !in.seek(pos) || !in.ensure(8)) return false;
    uint64_t size = be32(in.data());
    box.type = be32(in.data() + 4);
    box.content = pos + 8;
    if (size == 1) {
        if (!in.ensure(16)) return false;
        size = (uint64_t)be32(in.data() + 8) << 32 | be32(in.data() + 12);
        box.content = pos + 16;
    } else if (size == 0) {
        size = end - pos;
    }
    if (size < box.content - pos || size > end - pos) return false;
    box.end = pos + (uint32_t)size;
    return true;
}

// MPEG-4 descriptors: a tag and a length of up to 4 bytes with 7 bits each
static const uint8_t* findDescriptor(const uint8_t* p, const uint8_t* end, uint8_t tag, int* size) {
    while (p + 2 <= end) {
        const uint8_t t = *p++;
        int len = 0;
        for (int i = 0; i < 4 && p < end; i++) {
            const uint8_t b = *p++;
            len = len << 7 | (b & 0x7F);
            if (!(b & 0x80)) break;
        }
        if (t == tag) {
            *size = len <= end - p ? len : end - p;
            return p;
        }
        if (t == 0x03) p += 3;        // ES descriptor: look inside
        else if (t == 0x04) p += 13;  // decoder configuration: look inside
        else p += len;
    }
    return nullptr;
}

static void readSampleEntry(InputBuffer& in, const Mp4Box& stsd, Mp4Info& info) {
    Mp4Box entry;
    if (!readMp4Box(in, stsd.content + 8, stsd.end, entry)) return;
    info.codec = entry.type;
    if (entry.type != fourcc('m', 'p', '4', 'a') || !in.seek(entry.content) || !in.ensure(28)) return;
    // Fixed fields of an audio entry; QuickTime versions 1 and 2 have more
    const int version = in.data()[8] << 8 | in.data()[9];
    uint32_t pos = entry.content + 28 + (version == 1 ? 16 : version == 2 ? 36 : 0);

    Mp4Box box;
    for (; readMp4Box(in, pos, entry.end, box); pos = box.end) {
        uint32_t esds = box.content;
        if (box.type == fourcc('w', 'a', 'v', 'e')) {
            Mp4Box inner;
            uint32_t p = box.content;
            while (readMp4Box(in, p, box.end, inner) && inner.type != fourcc('e', 's', 'd', 's')) p = inner.end;
            if (inner.type != fourcc('e', 's', 'd', 's')) continue;
            esds = inner.content;
            box.end = inner.end;
        } else if (box.type != fourcc('e', 's', 'd', 's')) {
            continue;
        }
        uint32_t len = box.end - esds;
        if (len > 256) len = 256;
        if (len < 5 || !in.seek(esds) || !in.ensure(len)) return;
        int size = 0;
        const uint8_t* config = findDescriptor(in.data() + 4, in.data() + len, 0x05, &size);
        if (!config) return;
        info.audio_config_size = size > (int)sizeof(info.audio_config) ? sizeof(info.audio_config) : size;
        memcpy(info.audio_config, config, info.audio_config_size);
        return;
    }
}

// Walks the boxes that lead to the sample tables. The first audio track wins.
static void walk(InputBuffer& in, uint32_t pos, uint32_t end, int depth, Mp4Info& info, bool* audio) {
    Mp4Box box;
    for (; depth < 8 && readMp4Box(in, pos, end, box); pos = box.end) {
        switch (box.type) {
            case fourcc('t', 'r', 'a', 'k'): {
                Mp4Info track;
                bool is_audio = false;
                if (info.codec) break;
                walk(in, box.content, box.end, depth + 1, track, &is_audio);
                if (is_audio) {
                    track.tags_pos = info.tags_pos;
                    track.tags_end = info.tags_end;
                    info = track;
                }
                break;
            }
            case fourcc('m', 'o', 'o', 'v'):
            case fourcc('m', 'd', 'i', 'a'):
            case fourcc('m', 'i', 'n', 'f'):
            case fourcc('s', 't', 'b', 'l'):
            case fourcc('u', 'd', 't', 'a'):
            case fourcc('e', 'd', 't', 's'):
                walk(in, box.content, box.end, depth + 1, info, audio);
                break;
            case fourcc('m', 'e', 't', 'a'): {
                // 4 bytes of version and flags, missing in QuickTime files
                Mp4Box first;
                const bool full = !readMp4Box(in, box.content, box.end, first) ||
                                  first.type != fourcc('h', 'd', 'l', 'r');
                walk(in, box.content + (full ? 4 : 0), box.end, depth + 1, info, nullptr);
                break;
            }
            case fourcc('i', 'l', 's', 't'):
                info.tags_pos = box.content;
                info.tags_end = box.end;
                break;
            case fourcc('h', 'd', 'l', 'r'):
                if (audio && in.seek(box.content) && in.ensure(12)) {
                    *audio = be32(in.data() + 8) == fourcc('s', 'o', 'u', 'n');
                }
                break;
            case fourcc('m', 'd', 'h', 'd'):
                if (in.seek(box.content) && in.ensure(32)) {
                    const uint8_t* d = in.data();
                    if (d[0] == 1) {
                        info.timescale = be32(d + 20);
                        info.duration = (uint64_t)be32(d + 24) << 32 | be32(d + 28);
                    } else {
                        info.timescale = be32(d + 12);
                        info.duration = be32(d + 16);
                    }
                }
                break;
            case fourcc('e', 'l', 's', 't'):
                if (in.seek(box.content) && in.ensure(28)) {
                    const uint8_t* d = in.data();
                    const uint32_t time = d[0] == 1 ? be32(d + 20) : be32(d + 12);
                    const bool simple = be32(d + 4) == 1 && (d[0] == 0 || be32(d + 16) == 0);
                    if (simple && time < 0x80000000) info.start_time = time;
                }
                break;
            case fourcc('s', 't', 's', 'd'):
                readSampleEntry(in, box, info);
                break;
            case fourcc('s', 't', 's', 'z'):
                if (in.seek(box.content) && in.ensure(12)) {
                    info.fixed_sample_size = be32(in.data() + 4);
                    info.sample_count = be32(in.data() + 8);
                    info.sizes_pos = box.content + 12;
                }
                break;
            case fourcc('s', 't', 's', 'c'):
                if (in.seek(box.content) && in.ensure(8)) {
                    info.chunk_map_count = be32(in.data() + 4);
                    info.chunk_map_pos = box.content + 8;
                }
                break;
            case fourcc('s', 't', 'c', 'o'):
            case fourcc('c', 'o', '6', '4'):
                if (in.seek(box.content) && in.ensure(8)) {
                    info.chunk_count = be32(in.data() + 4);
                    info.chunk_offsets_pos = box.content + 8;
                    info.offsets_64bit = box.type == fourcc('c', 'o', '6', '4');
                }
                break;
        }
    }
}

bool readMp4Info(InputBuffer& in, Mp4Info& info) {
    info = Mp4Info();
    if (!in.ensure(8) || memcmp(in.data() + 4, "ftyp", 4)) return false;
    walk(in, 0, in.end(), 0, info, nullptr);
    return info.codec != 0 && info.timescale != 0;
}
