#include "Decoder.h"

#include <string.h>
#include <strings.h>

#include "AacDecoder.h"
#include "FlacDecoder.h"
#include "Mp3Decoder.h"
#include "WavDecoder.h"

enum class FileType { UNKNOWN, MP3, WAV, FLAC, AAC };

static FileType fileType(const char* path) {
    const char* ext = strrchr(path, '.');
    if (!ext) return FileType::UNKNOWN;
    ext++;
    if (!strcasecmp(ext, "mp3")) return FileType::MP3;
    if (!strcasecmp(ext, "wav")) return FileType::WAV;
    if (!strcasecmp(ext, "flac")) return FileType::FLAC;
    if (!strcasecmp(ext, "m4a") || !strcasecmp(ext, "aac")) return FileType::AAC;
    return FileType::UNKNOWN;
}

bool isSupportedAudioFile(const char* path) { return fileType(path) != FileType::UNKNOWN; }

Decoder* createDecoder(const char* path) {
    switch (fileType(path)) {
        case FileType::MP3:  return new Mp3Decoder();
        case FileType::WAV:  return new WavDecoder();
        case FileType::FLAC: return new FlacDecoder();
        case FileType::AAC:  return new AacDecoder();
        default:             return nullptr;
    }
}
