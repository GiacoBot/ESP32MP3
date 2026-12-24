#include "TrackInfo.h"

#include <string.h>
#include <strings.h>

#include "Decoder.h"
#include "Mp3Decoder.h"
#include "Mp4Format.h"

static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static uint32_t be24(const uint8_t* p) { return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]; }
static uint32_t le32(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint32_t synchsafe(const uint8_t* p) {
    return (uint32_t)(p[0] & 0x7F) << 21 | (uint32_t)(p[1] & 0x7F) << 14 |
           (uint32_t)(p[2] & 0x7F) << 7 | (p[3] & 0x7F);
}

// --- Text ---

// Fills a fixed size UTF-8 field without cutting a character in half
class TextWriter {
public:
    TextWriter(char* dst, size_t size) : dst_(dst), size_(size) { dst_[0] = '\0'; }

    void add(uint32_t c) {
        if (c < 0x20) c = ' ';
        char out[4];
        int n;
        if (c < 0x80) {
            out[0] = c;
            n = 1;
        } else if (c < 0x800) {
            out[0] = 0xC0 | c >> 6;
            out[1] = 0x80 | (c & 0x3F);
            n = 2;
        } else if (c < 0x10000) {
            out[0] = 0xE0 | c >> 12;
            out[1] = 0x80 | (c >> 6 & 0x3F);
            out[2] = 0x80 | (c & 0x3F);
            n = 3;
        } else {
            out[0] = 0xF0 | (c >> 18 & 7);
            out[1] = 0x80 | (c >> 12 & 0x3F);
            out[2] = 0x80 | (c >> 6 & 0x3F);
            out[3] = 0x80 | (c & 0x3F);
            n = 4;
        }
        if (full_ || len_ + n >= size_) {
            full_ = true;
            return;
        }
        memcpy(dst_ + len_, out, n);
        len_ += n;
        dst_[len_] = '\0';
    }

    void trim() {
        while (len_ > 0 && dst_[len_ - 1] == ' ') dst_[--len_] = '\0';
    }

private:
    char* dst_;
    size_t size_;
    size_t len_ = 0;
    bool full_ = false;
};

enum class Encoding { LATIN1, UTF16_BOM, UTF16BE, UTF8 };

static void setText(char* dst, size_t size, const uint8_t* s, size_t len, Encoding encoding) {
    TextWriter out(dst, size);
    const uint8_t* end = s + len;
    if (encoding == Encoding::LATIN1) {
        while (s < end && *s) out.add(*s++);
    } else if (encoding == Encoding::UTF8) {
        while (s < end && *s) {
            uint32_t c = *s++;
            int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
            if (more) c &= 0x3F >> more;
            while (more-- > 0 && s < end && (*s & 0xC0) == 0x80) c = c << 6 | (*s++ & 0x3F);
            out.add(c);
        }
    } else {
        bool little = false;
        if (len >= 2 && ((s[0] == 0xFF && s[1] == 0xFE) || (s[0] == 0xFE && s[1] == 0xFF))) {
            little = s[0] == 0xFF;
            s += 2;
        }
        uint32_t high = 0;
        for (; s + 1 < end; s += 2) {
            uint32_t c = little ? s[0] | s[1] << 8 : s[0] << 8 | s[1];
            if (c == 0) break;
            if (c >= 0xD800 && c < 0xDC00) {
                high = c;
                continue;
            }
            if (c >= 0xDC00 && c < 0xE000) {
                if (!high) continue;
                c = 0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00);
            }
            high = 0;
            out.add(c);
        }
    }
    out.trim();
}

// Finds the field for a tag, or nullptr if it is not one we keep
struct Field {
    char* text;
    size_t size;
};
enum { TITLE, ARTIST, ALBUM, NONE };
static Field field(TrackInfo& info, int which) {
    switch (which) {
        case TITLE:  return {info.title, sizeof(info.title)};
        case ARTIST: return {info.artist, sizeof(info.artist)};
        case ALBUM:  return {info.album, sizeof(info.album)};
        default:     return {nullptr, 0};
    }
}
static void store(TrackInfo& info, int which, const uint8_t* s, size_t len, Encoding encoding) {
    const Field f = field(info, which);
    if (f.text && f.text[0] == '\0') setText(f.text, f.size, s, len, encoding);
}

// Longest value read from a file: more than any field can hold
static const uint32_t MAX_VALUE = 512;

// --- Tag formats ---

static void readId3v2(InputBuffer& in, TrackInfo& info) {
    if (!in.ensure(10) || memcmp(in.data(), "ID3", 3)) return;
    const int version = in.data()[3];
    const uint8_t flags = in.data()[5];
    const uint32_t end = in.position() + 10 + synchsafe(in.data() + 6);
    if (version < 2 || version > 4) return;
    in.consume(10);
    if ((flags & 0x40) && version > 2) {  // extended header
        if (!in.ensure(4)) return;
        in.skip(version == 4 ? synchsafe(in.data()) : be32(in.data()) + 4);
    }
    const bool unsync = flags & 0x80;
    const int header = version == 2 ? 6 : 10;

    while (in.position() + header < end && in.ensure(header)) {
        const uint8_t* h = in.data();
        if (h[0] == 0) break;  // padding
        uint32_t size;
        int which = NONE;
        if (version == 2) {
            size = be24(h + 3);
            if (!memcmp(h, "TT2", 3)) which = TITLE;
            else if (!memcmp(h, "TP1", 3)) which = ARTIST;
            else if (!memcmp(h, "TAL", 3)) which = ALBUM;
        } else {
            size = version == 4 ? synchsafe(h + 4) : be32(h + 4);
            if (!memcmp(h, "TIT2", 4)) which = TITLE;
            else if (!memcmp(h, "TPE1", 4)) which = ARTIST;
            else if (!memcmp(h, "TALB", 4)) which = ALBUM;
            if (h[9] & (version == 4 ? 0x0C : 0xC0)) which = NONE;  // compressed, encrypted
        }
        in.consume(header);
        const uint32_t next = in.position() + size;
        if (size > end || next > end) break;
        if (which != NONE && size > 1) {
            const uint32_t len = size < MAX_VALUE ? size : MAX_VALUE;
            if (!in.ensure(len)) return;
            uint8_t value[MAX_VALUE];
            size_t n = 0;
            for (uint32_t i = 1; i < len; i++) {
                const uint8_t b = in.data()[i];
                // "Unsynchronisation" adds a zero after every 0xFF
                if (unsync && b == 0 && in.data()[i - 1] == 0xFF && i > 1) continue;
                value[n++] = b;
            }
            const uint8_t encoding = in.data()[0];
            if (encoding <= 3) store(info, which, value, n, (Encoding)encoding);
        }
        if (info.title[0] && info.artist[0] && info.album[0]) break;
        if (!in.seek(next)) return;
    }
}

static void readId3v1(InputBuffer& in, TrackInfo& info) {
    if (in.end() < 128 || !in.seek(in.end() - 128) || !in.ensure(128) || memcmp(in.data(), "TAG", 3)) return;
    store(info, TITLE, in.data() + 3, 30, Encoding::LATIN1);
    store(info, ARTIST, in.data() + 33, 30, Encoding::LATIN1);
    store(info, ALBUM, in.data() + 63, 30, Encoding::LATIN1);
}

static void readFlacTags(InputBuffer& in, TrackInfo& info) {
    if (!skipId3v2(in) || !in.ensure(4) || memcmp(in.data(), "fLaC", 4)) return;
    in.consume(4);
    for (bool last = false; !last && in.ensure(4);) {
        last = in.data()[0] & 0x80;
        const int type = in.data()[0] & 0x7F;
        const uint32_t next = in.position() + 4 + be24(in.data() + 1);
        in.consume(4);
        if (type == 4 && in.ensure(4)) {
            if (!in.skip(4 + le32(in.data())) || !in.ensure(4)) return;  // encoder name
            uint32_t count = le32(in.data());
            in.consume(4);
            while (count-- > 0 && in.position() + 4 <= next && in.ensure(4)) {
                const uint32_t size = le32(in.data());
                in.consume(4);
                const uint32_t after = in.position() + size;
                if (size > next || after > next) return;
                const uint32_t len = size < MAX_VALUE ? size : MAX_VALUE;
                if (!in.ensure(len)) return;
                const char* s = (const char*)in.data();
                const uint8_t* v = in.data();
                if (len > 6 && !strncasecmp(s, "TITLE=", 6)) store(info, TITLE, v + 6, len - 6, Encoding::UTF8);
                else if (len > 7 && !strncasecmp(s, "ARTIST=", 7)) store(info, ARTIST, v + 7, len - 7, Encoding::UTF8);
                else if (len > 6 && !strncasecmp(s, "ALBUM=", 6)) store(info, ALBUM, v + 6, len - 6, Encoding::UTF8);
                if (!in.seek(after)) return;
            }
            return;
        }
        if (!in.seek(next)) return;
    }
}

static void readMp4Tags(InputBuffer& in, const Mp4Info& mp4, TrackInfo& info) {
    Mp4Box item, data;
    for (uint32_t pos = mp4.tags_pos; readMp4Box(in, pos, mp4.tags_end, item); pos = item.end) {
        int which = NONE;
        if (item.type == fourcc('\xA9', 'n', 'a', 'm')) which = TITLE;
        else if (item.type == fourcc('\xA9', 'A', 'R', 'T')) which = ARTIST;
        else if (item.type == fourcc('\xA9', 'a', 'l', 'b')) which = ALBUM;
        if (which == NONE || !readMp4Box(in, item.content, item.end, data) ||
            data.type != fourcc('d', 'a', 't', 'a') || data.end < data.content + 8) {
            continue;
        }
        uint32_t len = data.end - data.content - 8;  // after type and locale
        if (len > MAX_VALUE) len = MAX_VALUE;
        if (in.seek(data.content + 8) && in.ensure(len)) store(info, which, in.data(), len, Encoding::UTF8);
    }
}

static void readWavTags(InputBuffer& in, TrackInfo& info) {
    if (!in.ensure(12)) return;
    in.consume(12);
    while (in.ensure(8)) {
        const uint32_t size = le32(in.data() + 4);
        const uint32_t next = in.position() + 8 + size + (size & 1);
        const bool list = !memcmp(in.data(), "LIST", 4);
        in.consume(8);
        if (list && in.ensure(4) && !memcmp(in.data(), "INFO", 4)) {
            in.consume(4);
            while (in.position() + 8 < next && in.ensure(8)) {
                const uint8_t* h = in.data();
                int which = NONE;
                if (!memcmp(h, "INAM", 4)) which = TITLE;
                else if (!memcmp(h, "IART", 4)) which = ARTIST;
                else if (!memcmp(h, "IPRD", 4)) which = ALBUM;
                const uint32_t n = le32(h + 4);
                in.consume(8);
                const uint32_t after = in.position() + n + (n & 1);
                const uint32_t len = n < MAX_VALUE ? n : MAX_VALUE;
                if (which != NONE && in.ensure(len)) store(info, which, in.data(), len, Encoding::UTF8);
                if (after > next || !in.seek(after)) return;
            }
            return;
        }
        if (!in.seek(next)) return;
    }
}

// Title from the file name, for files without tags
static void titleFromPath(const char* path, TrackInfo& info) {
    const char* name = strrchr(path, '/');
    name = name ? name + 1 : path;
    const char* dot = strrchr(name, '.');
    store(info, TITLE, (const uint8_t*)name, dot && dot > name ? dot - name : strlen(name), Encoding::UTF8);
}

// --- Public functions ---

static bool hasExtension(const char* path, const char* ext) {
    const char* dot = strrchr(path, '.');
    return dot && !strcasecmp(dot + 1, ext);
}

static uint32_t toMs(uint32_t frames, uint32_t rate) {
    return rate ? (uint32_t)((uint64_t)frames * 1000 / rate) : 0;
}

bool readTrackInfo(InputBuffer& in, const char* path, TrackInfo& info) {
    memset(&info, 0, sizeof(info));
    info.duration_exact = true;
    bool ok = false;

    if (hasExtension(path, "mp3")) {
        readId3v2(in, info);
        if (!info.title[0]) readId3v1(in, info);
        Mp3StreamInfo mp3;
        ok = in.seek(0) && readMp3StreamInfo(in, mp3) &&
             mp3.first.sample_rate >= Mp3Decoder::MIN_SAMPLE_RATE;
        if (ok) {
            info.duration_ms = toMs(mp3.total_frames, mp3.first.sample_rate);
            info.duration_exact = mp3.exact;
        }
    } else if (hasExtension(path, "m4a")) {
        Mp4Info mp4;
        ok = readMp4Info(in, mp4) && mp4.codec == fourcc('m', 'p', '4', 'a');
        if (ok) {
            info.duration_ms = (uint32_t)((mp4.duration - mp4.start_time) * 1000 / mp4.timescale);
            readMp4Tags(in, mp4, info);
        }
    } else {
        if (hasExtension(path, "flac")) readFlacTags(in, info);
        if (hasExtension(path, "wav")) readWavTags(in, info);
        if (hasExtension(path, "aac")) readId3v2(in, info);
        Decoder* decoder = createDecoder(path);
        ok = decoder && in.seek(0) && decoder->open(in);
        if (ok) info.duration_ms = toMs(decoder->format().total_frames, decoder->format().sample_rate);
        if (hasExtension(path, "aac")) info.duration_exact = false;
        delete decoder;
    }
    titleFromPath(path, info);
    return ok;
}

bool measureDuration(InputBuffer& in, const char* path, TrackInfo& info) {
    Mp3StreamInfo mp3;
    if (!hasExtension(path, "mp3") || !in.seek(0) || !readMp3StreamInfo(in, mp3)) return false;
    info.duration_ms = toMs(countMp3Frames(in, mp3), mp3.first.sample_rate);
    info.duration_exact = true;
    return true;
}
