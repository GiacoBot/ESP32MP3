#include "AudioEngine.h"

#include <esp_timer.h>
#include <string.h>

#include "audio/AudioMemory.h"
#include "settings.h"

static const uint32_t MS_TO_FRAMES = AudioEngine::OUTPUT_RATE / 1000;
static const uint32_t PREBUFFER_FRAMES = AUDIO_PREBUFFER_MS * MS_TO_FRAMES;
static const uint32_t RELAXED_FRAMES = 500 * MS_TO_FRAMES;
static const int32_t GAIN_ONE = 32768;
static const int32_t GAIN_STEP = GAIN_ONE / 256;  // fade of 6 ms: no clicks

bool AudioEngine::begin() {
    const size_t frame_size = 2 * sizeof(int16_t);
    capacity_ = AUDIO_BUFFER_FRAMES;
    if (!psramFound()) capacity_ = AUDIO_BUFFER_FRAMES_NO_PSRAM;
    ring_ = (int16_t*)audioMallocLarge(capacity_ * frame_size);
    block_ = (int16_t*)audioMallocFast(Decoder::MAX_BLOCK_FRAMES * frame_size);
    events_ = xQueueCreate(8, sizeof(InternalEvent));
    markers_ = xQueueCreate(4, sizeof(Marker));
    request_lock_ = xSemaphoreCreateMutex();
    flush_lock_ = xSemaphoreCreateMutex();
    if (!ring_ || !block_ || !events_ || !markers_ || !request_lock_ || !flush_lock_ ||
        !input_.allocate(AUDIO_INPUT_BUFFER_SIZE)) {
        Serial.println("Error: not enough memory for the audio engine");
        return false;
    }
    current_.id = -1;
    return xTaskCreatePinnedToCore(taskEntry, "audio", AUDIO_TASK_STACK, this,
                                   AUDIO_TASK_PRIORITY, &task_, 1) == pdPASS;
}

// --- loop() side ---

void AudioEngine::post(RequestType type, const char* path, int id) {
    if (!task_) return;
    xSemaphoreTake(request_lock_, portMAX_DELAY);
    // A request not yet served is replaced: when skipping tracks quickly
    // only the last one gets opened
    if (type != RequestType::ENQUEUE) session_++;
    request_.type = type;
    request_.id = id;
    request_.session = session_;
    strlcpy(request_.path, path, sizeof(request_.path));
    xSemaphoreGive(request_lock_);
    xTaskNotifyGive(task_);
}

void AudioEngine::play(const char* path, int id) { post(RequestType::PLAY, path, id); }
void AudioEngine::enqueue(const char* path, int id) { post(RequestType::ENQUEUE, path, id); }
void AudioEngine::stop() {
    post(RequestType::STOP, "", -1);
    current_ = {};
    current_.id = -1;
}

void AudioEngine::setVolume(uint8_t volume) {
    if (volume > 127) volume = 127;
    volume_gain_ = (int32_t)volume * volume * GAIN_ONE / (127 * 127);
}

AudioEngine::Event AudioEngine::poll() {
    Marker marker;
    while (markers_ && xQueuePeek(markers_, &marker, 0) == pdTRUE) {
        const bool stale = marker.session != session_;
        if (!stale && (int32_t)(consumed_ - marker.frame) < 0) break;  // not heard yet
        xQueueReceive(markers_, &marker, 0);
        if (stale) continue;
        current_ = marker;
        return {EventType::STARTED, marker.id, 0};
    }
    InternalEvent e;
    while (events_ && xQueueReceive(events_, &e, 0) == pdTRUE) {
        if (e.session == session_) return e.event;
    }
    return {EventType::NONE, -1, 0};
}

uint32_t AudioEngine::positionMs() const {
    if (current_.id < 0 || current_.session != session_) return 0;
    return (uint64_t)(uint32_t)(consumed_ - current_.frame) * 1000 / OUTPUT_RATE;
}

AudioEngine::Stats AudioEngine::stats() const {
    Stats s;
    s.buffered_ms = buffered() / MS_TO_FRAMES;
    s.underruns = underruns_;
    s.min_buffer_ms = min_buffer_ / MS_TO_FRAMES;
    const uint32_t frames = busy_frames_;
    const uint32_t card = card_us_;
    s.cpu_percent = frames ? (uint64_t)(busy_us_ - card) * OUTPUT_RATE / frames / 10000 : 0;
    s.card_percent = frames ? (uint64_t)card * OUTPUT_RATE / frames / 10000 : 0;
    s.sample_rate = file_rate_;
    s.stack_free = task_ ? uxTaskGetStackHighWaterMark(task_) : 0;
    return s;
}

// --- Bluetooth side ---

void AudioEngine::read(int16_t* out, size_t frames) {
    // The lock is only busy for the instant in which a new track replaces
    // the buffer content
    if (!flush_lock_ || xSemaphoreTake(flush_lock_, 0) != pdTRUE) {
        memset(out, 0, frames * 4);
        return;
    }
    const bool paused = paused_;
    const bool ended = ended_;
    const uint32_t available = buffered();
    if (buffering_ && (available >= PREBUFFER_FRAMES || (ended && available > 0))) buffering_ = false;

    size_t done = 0;
    if (!buffering_ && !(paused && gain_ == 0)) {
        const size_t n = min((uint32_t)frames, available);
        if (!ended && available < min_buffer_) min_buffer_ = available;
        const int32_t target = paused ? 0 : volume_gain_.load();
        uint32_t pos = consumed_ & (capacity_ - 1);
        for (; done < n; done++) {
            if (gain_ != target) {
                if (gain_ < target) gain_ = min(gain_ + GAIN_STEP, target);
                else gain_ = max(gain_ - GAIN_STEP, target);
                if (gain_ == 0 && paused) break;  // faded out: keep the rest for later
            }
            const int16_t* s = ring_ + pos * 2;
            out[done * 2] = (s[0] * gain_) >> 15;
            out[done * 2 + 1] = (s[1] * gain_) >> 15;
            pos = (pos + 1) & (capacity_ - 1);
        }
        consumed_ += done;
        if (done < frames && !(paused && gain_ == 0)) {
            // Empty: normal at the end of the music, otherwise wait until
            // there is some margin instead of stuttering
            if (!ended) underruns_++;
            buffering_ = true;
            gain_ = 0;
        }
    }
    xSemaphoreGive(flush_lock_);
    if (done < frames) memset(out + done * 2, 0, (frames - done) * 4);
}

// --- Decoding task ---

void AudioEngine::taskEntry(void* self) { static_cast<AudioEngine*>(self)->task(); }

void AudioEngine::task() {
    static Request request;
    uint32_t last_pause_ms = millis();
    for (;;) {
        xSemaphoreTake(request_lock_, portMAX_DELAY);
        request.type = request_.type;
        if (request.type != RequestType::NONE) request = request_;
        request_.type = RequestType::NONE;
        xSemaphoreGive(request_lock_);
        if (request.type != RequestType::NONE) handle(request);

        if (block_pos_ < block_frames_) {
            // Buffer full: about 20 ms of space every 20 ms
            if (!pushBlock()) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
        } else if (track_open_) {
            decodeBlock();
            // loop() has a lower priority. Let it run after every block when
            // there is plenty of music ready, and from time to time anyway.
            if (buffered() > RELAXED_FRAMES || millis() - last_pause_ms > 20) {
                vTaskDelay(2);
                last_pause_ms = millis();
            }
        } else {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
    }
}

void AudioEngine::handle(const Request& request) {
    task_session_ = request.session;
    if (request.type != RequestType::ENQUEUE) {
        closeTrack();
        flush();
    }
    if (request.type == RequestType::STOP) return;
    if (openTrack(request)) {
        ended_ = false;
    } else {
        Serial.printf("Cannot play %s\n", request.path);
        closeTrack();
        notify(EventType::FAILED, request.id);
    }
}

// Drops the buffered audio
void AudioEngine::flush() {
    xSemaphoreTake(flush_lock_, portMAX_DELAY);
    consumed_ = written_.load();
    buffering_ = true;
    ended_ = true;
    gain_ = 0;
    xSemaphoreGive(flush_lock_);
    min_buffer_ = capacity_;
}

bool AudioEngine::openTrack(const Request& request) {
    // Memory is reused as long as the format does not change
    const char* ext = strrchr(request.path, '.');
    if (!decoder_ || !ext || strcasecmp(ext, decoder_path_) != 0) {
        delete decoder_;
        decoder_ = createDecoder(request.path);
        strlcpy(decoder_path_, ext ? ext : "", sizeof(decoder_path_));
    }
    if (!decoder_ || !file_.open(request.path)) return false;
    input_.attach(&file_);
    if (!decoder_->open(input_)) return false;

    const AudioFormat& f = decoder_->format();
    if (!resampler_.configure(f.sample_rate, OUTPUT_RATE)) return false;
    file_rate_ = f.sample_rate;
    busy_us_ = 0;
    card_us_ = 0;
    busy_frames_ = 0;
    track_id_ = request.id;
    track_open_ = true;
    block_frames_ = block_pos_ = 0;

    Marker marker;
    marker.frame = written_;
    marker.id = request.id;
    marker.session = request.session;
    xQueueSend(markers_, &marker, 0);
    return true;
}

void AudioEngine::closeTrack() {
    track_open_ = false;
    block_frames_ = block_pos_ = 0;
    file_.close();
}

bool AudioEngine::decodeBlock() {
    const int64_t start = esp_timer_get_time();
    const uint64_t card_start = SdFileSource::totalUs();
    const int frames = decoder_->decode(block_);
    card_us_ += SdFileSource::totalUs() - card_start;
    if (frames <= 0) {
        const bool failed = frames < 0 || input_.failed();
        closeTrack();
        ended_ = true;
        if (failed) Serial.println("Track interrupted by a read or decoding error");
        notify(EventType::NEED_NEXT, track_id_, failed ? 0 : (uint64_t)busy_frames_ * 1000 / OUTPUT_RATE);
        return false;
    }
    const AudioFormat& f = decoder_->format();
    if (f.sample_rate != file_rate_) {
        // HE-AAC tells its real rate only after the first block
        file_rate_ = f.sample_rate;
        if (!resampler_.configure(f.sample_rate, OUTPUT_RATE)) {
            closeTrack();
            ended_ = true;
            notify(EventType::FAILED, track_id_);
            return false;
        }
    }
    if (f.channels == 1) {
        for (int i = frames - 1; i >= 0; i--) block_[i * 2] = block_[i * 2 + 1] = block_[i];
    }
    block_pos_ = 0;
    block_frames_ = frames;
    busy_us_ += esp_timer_get_time() - start;
    busy_frames_ += (uint64_t)frames * OUTPUT_RATE / f.sample_rate;
    return true;
}

// Moves the decoded block into the ring. False if the ring is full.
bool AudioEngine::pushBlock() {
    const uint32_t space = capacity_ - buffered();
    if (space < 64) return false;
    const uint32_t pos = written_ & (capacity_ - 1);
    const int room = min(space, capacity_ - pos);
    const int16_t* src = block_ + block_pos_ * 2;
    const int left = block_frames_ - block_pos_;
    int used, produced;
    const int64_t start = esp_timer_get_time();
    if (resampler_.active()) {
        produced = resampler_.process(src, left, &used, ring_ + pos * 2, room);
    } else {
        used = produced = min(left, room);
        memcpy(ring_ + pos * 2, src, produced * 4);
    }
    busy_us_ += esp_timer_get_time() - start;
    block_pos_ += used;
    written_ += produced;
    return true;
}

void AudioEngine::notify(EventType type, int id, uint32_t measured_ms) {
    const InternalEvent e = {{type, id, measured_ms}, task_session_};
    xQueueSend(events_, &e, pdMS_TO_TICKS(100));
}
