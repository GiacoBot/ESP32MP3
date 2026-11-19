#ifndef AUDIOPROCESSOR_H
#define AUDIOPROCESSOR_H

#include <Arduino.h>
#include <SD.h>
#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecMP3Helix.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// Owns the MP3 file and decoder.
// Thread model: openFile()/closeFile() are called from loop(), while
// readAudioData() is called from the Bluetooth task. A mutex guarantees that
// the file/decoder are never swapped while a read is in progress.

class AudioProcessor {
private:
    File current_file;
    MP3DecoderHelix mp3;
    EncodedAudioStream decoder;
    SemaphoreHandle_t mutex;
    bool decoder_ready;         // decoder.begin() succeeded, not yet ended

    // Duration/position tracking
    size_t file_size;           // Total file size in bytes
    size_t bytes_read;          // Bytes read so far
    int bitrate_kbps;           // Bitrate from first frame (kbps)
    bool duration_valid;        // True if bitrate has been detected

public:
    AudioProcessor();

    bool openFile(const String& filepath);
    void closeFile();

    // Called from the Bluetooth task. Never blocks: if a track is being
    // (re)opened it returns silence. Returns 0 only at end of track.
    int32_t readAudioData(uint8_t* buffer, int32_t len);

    // Duration and position accessors
    uint32_t getDurationSeconds() const;
    uint32_t getPositionSeconds() const;
    float getProgress() const;  // Returns 0.0 - 1.0
    bool hasDurationInfo() const { return duration_valid; }
};

#endif
