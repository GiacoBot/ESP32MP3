#ifndef AUDIO_ENGINE_H
#define AUDIO_ENGINE_H

#include <Arduino.h>

#include <atomic>

#include "SdFileSource.h"
#include "audio/Decoder.h"
#include "audio/Resampler.h"

// Plays files as 44.1 kHz stereo, the format sent over Bluetooth.
//
// A task on core 1 reads the SD card, decodes, converts and fills a ring
// buffer of about 3 seconds. The Bluetooth stack takes the samples with
// read(), which only copies memory: a slow card or a heavy file never delay
// the task that keeps the connection alive.
//
// All the methods are for loop(), except read().
class AudioEngine {
public:
    static const uint32_t OUTPUT_RATE = 44100;

    enum class EventType : uint8_t {
        NONE,
        STARTED,    // the track is now what the listener hears
        NEED_NEXT,  // the track is fully decoded: enqueue() the next one
        FAILED      // the track cannot be played
    };
    struct Event {
        EventType type;
        int id;
        uint32_t measured_ms;  // only for NEED_NEXT: real length, 0 if interrupted
    };

    struct Stats {
        uint32_t buffered_ms;
        uint32_t underruns;     // times the listener heard a gap
        uint32_t min_buffer_ms; // lowest level while playing, since the last play()
        uint32_t cpu_percent;   // core time needed by the current track...
        uint32_t card_percent;  // ...and time spent waiting for the SD card
        uint32_t sample_rate;   // of the current file
        uint32_t stack_free;
    };

    bool begin();

    // Plays now, dropping what is in the buffer
    void play(const char* path, int id);
    // Plays right after the current track, without a gap
    void enqueue(const char* path, int id);
    void stop();
    void setPaused(bool paused) { paused_ = paused; }
    // 0-127. The curve follows the ear, not the amplitude.
    void setVolume(uint8_t volume);

    // Returns one event at a time, NONE when there are no more
    Event poll();

    uint32_t positionMs() const;
    Stats stats() const;

    // Bluetooth task. Always fills the buffer, with silence if needed.
    void read(int16_t* out, size_t frames);

private:
    enum class RequestType : uint8_t { NONE, PLAY, ENQUEUE, STOP };
    struct Request {
        RequestType type;
        int id;
        uint32_t session;
        char path[256];
    };
    struct InternalEvent {
        Event event;
        uint32_t session;
    };
    // Where a track begins in the stream of output frames
    struct Marker {
        uint32_t frame;
        int id;
        uint32_t session;
    };

    static void taskEntry(void* self);
    void task();
    void post(RequestType type, const char* path, int id);
    void handle(const Request& request);
    bool openTrack(const Request& request);
    void closeTrack();
    bool decodeBlock();
    bool pushBlock();
    void flush();
    void notify(EventType type, int id, uint32_t measured_ms = 0);
    uint32_t buffered() const { return written_ - consumed_; }

    TaskHandle_t task_ = nullptr;
    QueueHandle_t events_ = nullptr;
    QueueHandle_t markers_ = nullptr;
    SemaphoreHandle_t request_lock_ = nullptr;
    Request request_ = {};
    uint32_t session_ = 0;  // changes at every play() and stop()

    // Ring buffer. The counters only grow (and wrap): their difference is
    // the content. written_ belongs to the task, consumed_ to read().
    int16_t* ring_ = nullptr;
    uint32_t capacity_ = 0;  // frames, power of two
    std::atomic<uint32_t> written_{0};
    std::atomic<uint32_t> consumed_{0};
    SemaphoreHandle_t flush_lock_ = nullptr;
    std::atomic<bool> buffering_{true};
    std::atomic<bool> ended_{true};  // nothing more to decode

    // Used by the task only
    SdFileSource file_;
    InputBuffer input_;
    Decoder* decoder_ = nullptr;
    char decoder_path_[8] = "";  // extension the decoder was made for
    bool track_open_ = false;
    int track_id_ = -1;
    uint32_t task_session_ = 0;
    Resampler resampler_;
    int16_t* block_ = nullptr;
    int block_frames_ = 0;
    int block_pos_ = 0;

    // Used by loop() only
    Marker current_ = {};

    // Used by read() only
    int32_t gain_ = 0;
    std::atomic<int32_t> volume_gain_{32768};
    std::atomic<bool> paused_{false};

    std::atomic<uint32_t> underruns_{0};
    std::atomic<uint32_t> min_buffer_{0};
    std::atomic<uint32_t> busy_us_{0};
    std::atomic<uint32_t> card_us_{0};
    std::atomic<uint32_t> busy_frames_{0};
    std::atomic<uint32_t> file_rate_{0};
};

#endif  // AUDIO_ENGINE_H
