#include "Resampler.h"

#include <math.h>
#include <string.h>

#include "AudioMemory.h"

static const int BASE_TAPS = 32;
static const int MAX_TAPS = 160;
static const int MAX_PHASES = 512;
static const float KAISER_BETA = 6.5f;
static const float BANDWIDTH = 0.92f;  // of the lower Nyquist frequency

static uint32_t gcd(uint32_t a, uint32_t b) {
    while (b) {
        const uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

static float bessel0(float x) {
    float sum = 1, term = 1;
    for (int k = 1; k < 20; k++) {
        term *= (x / (2 * k)) * (x / (2 * k));
        sum += term;
    }
    return sum;
}

Resampler::~Resampler() { release(); }

void Resampler::release() {
    audioFree(table_);
    audioFree(history_);
    table_ = history_ = nullptr;
    in_rate_ = out_rate_ = 0;
}

bool Resampler::configure(uint32_t in_rate, uint32_t out_rate) {
    if (in_rate == in_rate_ && out_rate == out_rate_) return true;
    release();
    if (in_rate == 0 || out_rate == 0) return false;
    if (in_rate == out_rate) {
        in_rate_ = in_rate;
        out_rate_ = out_rate;
        return true;
    }

    // All the common rates give a small number of phases (147 for 48 kHz).
    // Odd ones are rounded: the pitch error is far below what can be heard.
    phases_ = out_rate / gcd(in_rate, out_rate);
    if (phases_ > MAX_PHASES) phases_ = MAX_PHASES;
    const uint32_t step = (uint32_t)(((uint64_t)in_rate * phases_ + out_rate / 2) / out_rate);
    step_whole_ = step / phases_;
    step_phase_ = step % phases_;

    const float ratio = (float)in_rate / out_rate;
    taps_ = ratio > 1 ? (int)(BASE_TAPS * ratio + 1) & ~1 : BASE_TAPS;
    if (taps_ > MAX_TAPS) taps_ = MAX_TAPS;
    const float cutoff = BANDWIDTH / (ratio > 1 ? ratio : 1);

    table_ = (int16_t*)audioMallocFast(phases_ * taps_ * sizeof(int16_t));
    history_ = (int16_t*)audioMallocFast(taps_ * 2 * 2 * sizeof(int16_t));
    if (!table_ || !history_) {
        release();
        return false;
    }
    memset(history_, 0, taps_ * 2 * 2 * sizeof(int16_t));

    const float half = taps_ / 2.0f;
    const float window_scale = 1.0f / bessel0(KAISER_BETA);
    float row[MAX_TAPS];
    for (int p = 0; p < phases_; p++) {
        float sum = 0;
        for (int t = 0; t < taps_; t++) {
            const float x = t - (taps_ / 2 - 1) - (float)p / phases_;
            const float w = x / half;
            const float arg = (float)M_PI * x * cutoff;
            const float sinc = fabsf(arg) < 1e-5f ? 1 : sinf(arg) / arg;
            row[t] = fabsf(w) >= 1 ? 0
                                   : sinc * bessel0(KAISER_BETA * sqrtf(1 - w * w)) * window_scale;
            sum += row[t];
        }
        for (int t = 0; t < taps_; t++) {
            const float c = row[t] / sum * 32768.0f;
            table_[p * taps_ + t] = c >= 32767 ? 32767 : (int16_t)lrintf(c);
        }
    }

    in_rate_ = in_rate;
    out_rate_ = out_rate;
    phase_ = 0;
    write_ = 0;
    // Preload half a filter, so that the output is not delayed
    pending_ = taps_ / 2 + 1;
    return true;
}

int Resampler::process(const int16_t* in, int in_frames, int* used, int16_t* out,
                       int out_capacity) {
    int consumed = 0;
    int produced = 0;
    while (produced < out_capacity) {
        while (pending_ > 0 && consumed < in_frames) {
            const int16_t l = in[consumed * 2];
            const int16_t r = in[consumed * 2 + 1];
            int16_t* h = history_ + write_ * 2;
            h[0] = l;
            h[1] = r;
            h[taps_ * 2] = l;
            h[taps_ * 2 + 1] = r;
            if (++write_ == taps_) write_ = 0;
            consumed++;
            pending_--;
        }
        if (pending_ > 0) break;

        const int16_t* h = history_ + write_ * 2;  // oldest frame
        const int16_t* c = table_ + phase_ * taps_;
        int32_t l = 1 << 14;
        int32_t r = 1 << 14;
        for (int t = taps_ / 2; t > 0; t--) {
            const int32_t c0 = c[0];
            const int32_t c1 = c[1];
            l += c0 * h[0] + c1 * h[2];
            r += c0 * h[1] + c1 * h[3];
            h += 4;
            c += 2;
        }
        l >>= 15;
        r >>= 15;
        out[0] = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
        out[1] = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
        out += 2;
        produced++;

        pending_ = step_whole_;
        phase_ += step_phase_;
        if (phase_ >= phases_) {
            phase_ -= phases_;
            pending_++;
        }
    }
    *used = consumed;
    return produced;
}
