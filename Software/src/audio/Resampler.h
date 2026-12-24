#ifndef RESAMPLER_H
#define RESAMPLER_H

#include <stdint.h>

// Stereo sample rate converter (polyphase windowed sinc filter)
class Resampler {
public:
    ~Resampler();

    // Returns false if there is not enough memory. Keeps the state when the
    // rates do not change, so that consecutive tracks join without a click.
    bool configure(uint32_t in_rate, uint32_t out_rate);
    bool active() const { return in_rate_ != out_rate_; }

    // Converts interleaved stereo frames. Stops when either buffer is used
    // up: `used` tells how many input frames were consumed.
    int process(const int16_t* in, int in_frames, int* used, int16_t* out, int out_capacity);

private:
    void release();

    uint32_t in_rate_ = 0;
    uint32_t out_rate_ = 0;
    int16_t* table_ = nullptr;    // phases x taps coefficients, Q15
    int16_t* history_ = nullptr;  // last frames, written twice to stay contiguous
    int phases_ = 0;
    int taps_ = 0;
    int step_whole_ = 0;  // input advance per output frame: whole frames...
    int step_phase_ = 0;  // ...plus this many phases
    int phase_ = 0;
    int pending_ = 0;     // input frames to load before the next output
    int write_ = 0;
};

#endif  // RESAMPLER_H
