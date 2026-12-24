#include "FlacDecoder.h"

#include <string.h>

#include "AudioMemory.h"
#include "Mp3Format.h"  // skipId3v2: some programs add ID3 tags to FLAC too

static const int MAX_BLOCK_SIZE = 16384;
static const uint32_t MAX_GARBAGE = 256 * 1024;

FlacDecoder::~FlacDecoder() {
    audioFree(samples_[0]);
    audioFree(samples_[1]);
}

// --- Bit reader ---

void FlacDecoder::startBits() {
    p_ = in_->data();
    p_end_ = p_ + in_->available();
    cache_ = 0;
    cache_bits_ = 0;
    overrun_ = false;
}

void FlacDecoder::finishBits() {
    in_->consume((p_ - in_->data()) - cache_bits_ / 8);
    cache_bits_ = 0;
}

bool FlacDecoder::moreData() {
    // The cache can hold up to 4 bytes that belong to the next frame: keep
    // them in the buffer, finishBits() goes back to them
    const size_t read = p_ - in_->data();
    const size_t keep = read < 4 ? read : 4;
    in_->consume(read - keep);
    const bool ok = in_->ensure(keep + 1);
    p_ = in_->data() + keep;
    p_end_ = in_->data() + in_->available();
    return ok;
}

inline void FlacDecoder::refill() {
    while (cache_bits_ <= 24) {
        if (p_ == p_end_ && !moreData()) return;
        cache_ |= (uint32_t)*p_++ << (24 - cache_bits_);
        cache_bits_ += 8;
    }
}

inline uint32_t FlacDecoder::bits(int n) {
    if (n == 0) return 0;
    if (n > 24) {
        const uint32_t high = bits(n - 16);
        return high << 16 | bits(16);
    }
    if (cache_bits_ < n) {
        refill();
        if (cache_bits_ < n) {
            overrun_ = true;
            return 0;
        }
    }
    const uint32_t v = cache_ >> (32 - n);
    cache_ <<= n;
    cache_bits_ -= n;
    return v;
}

inline int32_t FlacDecoder::signedBits(int n) {
    if (n == 0) return 0;
    return (int32_t)(bits(n) << (32 - n)) >> (32 - n);
}

inline uint32_t FlacDecoder::unary() {
    uint32_t count = 0;
    for (;;) {
        if (cache_ != 0) {
            const int zeros = __builtin_clz(cache_);
            cache_ = zeros == 31 ? 0 : cache_ << (zeros + 1);
            cache_bits_ -= zeros + 1;
            return count + zeros;
        }
        count += cache_bits_;
        cache_bits_ = 0;
        refill();
        if (cache_bits_ == 0) {
            overrun_ = true;
            return 0;
        }
    }
}

void FlacDecoder::alignToByte() {
    const int extra = cache_bits_ & 7;
    cache_ <<= extra;
    cache_bits_ -= extra;
}

// --- Stream ---

bool FlacDecoder::open(InputBuffer& in) {
    in_ = &in;
    block_size_ = block_pos_ = 0;
    if (!skipId3v2(in) || !in.ensure(4) || memcmp(in.data(), "fLaC", 4)) return false;
    in.consume(4);

    bool last = false;
    int max_block = 0;
    while (!last) {
        if (!in.ensure(4)) return false;
        const uint8_t* h = in.data();
        last = h[0] & 0x80;
        const int type = h[0] & 0x7F;
        const uint32_t size = (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
        in.consume(4);
        if (type == 0) {
            if (size < 34 || !in.ensure(34)) return false;
            const uint8_t* d = in.data();
            max_block = d[2] << 8 | d[3];
            format_.sample_rate = (uint32_t)d[10] << 12 | (uint32_t)d[11] << 4 | d[12] >> 4;
            format_.channels = ((d[12] >> 1) & 7) + 1;
            stream_bps_ = ((d[12] & 1) << 4 | d[13] >> 4) + 1;
            format_.total_frames =
                (uint32_t)d[14] << 24 | (uint32_t)d[15] << 16 | (uint32_t)d[16] << 8 | d[17];
        }
        if (!in.skip(size)) return false;
    }
    if (max_block < 16 || max_block > MAX_BLOCK_SIZE || format_.channels > MAX_CHANNELS ||
        format_.sample_rate == 0 || format_.sample_rate > MAX_SAMPLE_RATE || stream_bps_ > 24) {
        return false;
    }
    if (max_block > capacity_) {
        // The usual blocks of 4096 samples fit in the fast memory
        for (int c = 0; c < 2; c++) audioFree(samples_[c]);
        for (int c = 0; c < 2; c++) {
            const size_t size = max_block * sizeof(int32_t);
            samples_[c] = (int32_t*)(max_block <= 4608 ? audioMallocFast(size) : nullptr);
            if (!samples_[c]) samples_[c] = (int32_t*)audioMallocLarge(size);
        }
        capacity_ = samples_[0] && samples_[1] ? max_block : 0;
    }
    return capacity_ > 0;
}

static uint8_t crc8(const uint8_t* data, int len) {
    uint8_t crc = 0;
    while (len--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++) crc = crc & 0x80 ? crc << 1 ^ 0x07 : crc << 1;
    }
    return crc;
}

// Decodes the next frame into samples_. False at the end of the stream.
bool FlacDecoder::decodeFrame() {
    static const uint8_t SAMPLE_SIZES[8] = {0, 8, 12, 0, 16, 20, 24, 0};
    uint32_t garbage = 0;

    for (;; in_->consume(1), garbage++) {
        if (garbage > MAX_GARBAGE || !in_->ensure(6)) return false;
        const uint8_t* h = in_->data();
        if (h[0] != 0xFF || (h[1] & 0xFE) != 0xF8) continue;
        in_->ensure(16);
        h = in_->data();

        const int size_code = h[2] >> 4;
        const int rate_code = h[2] & 15;
        const int channel_code = h[3] >> 4;
        const int bps_code = (h[3] >> 1) & 7;
        if (size_code == 0 || rate_code == 15 || channel_code > 10 || (h[3] & 1)) continue;

        int n = 4;  // frame or sample number, coded like UTF-8
        for (uint8_t lead = h[4]; lead & 0x80; lead <<= 1) n++;
        n += n == 4 ? 1 : 0;
        if (size_code == 6) {
            block_size_ = h[n] + 1;
            n += 1;
        } else if (size_code == 7) {
            block_size_ = (h[n] << 8 | h[n + 1]) + 1;
            n += 2;
        } else {
            block_size_ = size_code == 1 ? 192 : size_code < 6 ? 576 << (size_code - 2) : 256 << (size_code - 8);
        }
        if (rate_code == 12) n += 1;
        if (rate_code == 13 || rate_code == 14) n += 2;
        if ((size_t)n >= in_->available() || crc8(h, n) != h[n]) continue;

        const int channels = channel_code < 8 ? channel_code + 1 : 2;
        block_bps_ = bps_code == 0 ? stream_bps_ : SAMPLE_SIZES[bps_code];
        if (block_size_ > capacity_ || channels != format_.channels || block_bps_ == 0) continue;

        in_->consume(n + 1);
        startBits();
        bool ok = true;
        for (int c = 0; c < channels && ok; c++) {
            // The difference channel has one more bit
            const bool side = (channel_code == 8 && c == 1) || (channel_code == 9 && c == 0) ||
                              (channel_code == 10 && c == 1);
            ok = decodeSubframe(samples_[c], block_size_, block_bps_ + (side ? 1 : 0));
        }
        alignToByte();
        bits(16);  // CRC of the frame
        finishBits();
        if (!ok || overrun_) {
            if (!in_->ensure(6)) return false;
            // Damaged frame: keep the timing with silence and look for the next
            for (int c = 0; c < channels; c++) memset(samples_[c], 0, block_size_ * sizeof(int32_t));
            return true;
        }

        int32_t* a = samples_[0];
        int32_t* b = samples_[1];
        if (channel_code == 8) {
            for (int i = 0; i < block_size_; i++) b[i] = a[i] - b[i];
        } else if (channel_code == 9) {
            for (int i = 0; i < block_size_; i++) a[i] += b[i];
        } else if (channel_code == 10) {
            for (int i = 0; i < block_size_; i++) {
                const int32_t side = b[i];
                const int32_t mid = (uint32_t)a[i] << 1 | (side & 1);
                a[i] = (mid + side) >> 1;
                b[i] = (mid - side) >> 1;
            }
        }
        return true;
    }
}

bool FlacDecoder::decodeSubframe(int32_t* out, int count, int bps) {
    if (bits(1)) return false;
    const int type = bits(6);
    int wasted = 0;
    if (bits(1)) wasted = unary() + 1;
    bps -= wasted;
    if (bps < 1) return false;

    if (type == 0) {  // constant
        const int32_t v = signedBits(bps);
        for (int i = 0; i < count; i++) out[i] = v;
    } else if (type == 1) {  // verbatim
        for (int i = 0; i < count; i++) out[i] = signedBits(bps);
    } else if (type >= 8 && type <= 12) {  // fixed predictor
        const int order = type - 8;
        if (order > count) return false;
        for (int i = 0; i < order; i++) out[i] = signedBits(bps);
        if (!decodeResidual(out, count, order)) return false;
        switch (order) {
            case 1: for (int i = 1; i < count; i++) out[i] += out[i - 1]; break;
            case 2: for (int i = 2; i < count; i++) out[i] += 2 * out[i - 1] - out[i - 2]; break;
            case 3: for (int i = 3; i < count; i++) out[i] += 3 * (out[i - 1] - out[i - 2]) + out[i - 3]; break;
            case 4:
                for (int i = 4; i < count; i++) {
                    out[i] += 4 * (out[i - 1] + out[i - 3]) - 6 * out[i - 2] - out[i - 4];
                }
                break;
        }
    } else if (type >= 32) {  // linear predictor
        const int order = type - 31;
        if (order > count) return false;
        for (int i = 0; i < order; i++) out[i] = signedBits(bps);
        const int precision = bits(4) + 1;
        const int shift = signedBits(5);
        if (precision == 16 || shift < 0) return false;
        int32_t coefs[32];  // in the order of the samples, oldest first
        for (int i = order - 1; i >= 0; i--) coefs[i] = signedBits(precision);
        if (!decodeResidual(out, count, order)) return false;

        int order_bits = 0;
        while ((1 << order_bits) < order) order_bits++;
        if (bps + precision + order_bits <= 32) {
            for (int i = order; i < count; i++) {
                const int32_t* s = out + i - order;
                int32_t sum = 0;
                for (int k = 0; k < order; k++) sum += coefs[k] * s[k];
                out[i] += sum >> shift;
            }
        } else {
            for (int i = order; i < count; i++) {
                const int32_t* s = out + i - order;
                int64_t sum = 0;
                for (int k = 0; k < order; k++) sum += (int64_t)coefs[k] * s[k];
                out[i] += (int32_t)(sum >> shift);
            }
        }
    } else {
        return false;
    }

    if (wasted) {
        for (int i = 0; i < count; i++) out[i] = (int32_t)((uint32_t)out[i] << wasted);
    }
    return !overrun_;
}

// Values coded as: quotient in unary, then k bits. Nearly all the work of the
// decoder is here, so the common case, a value that fits in the cache, works
// on local variables.
int FlacDecoder::decodeRice(int32_t* out, int i, int end, int k) {
    while (i < end && !overrun_) {
        uint32_t cache = cache_;
        int left = cache_bits_;
        const uint8_t* p = p_;
        const uint8_t* const data_end = p_end_;
        while (i < end && data_end - p >= 4) {
            while (left <= 24) {
                cache |= (uint32_t)*p++ << (24 - left);
                left += 8;
            }
            if (cache == 0) break;
            const int zeros = __builtin_clz(cache);
            if (zeros + 1 + k > left) break;
            cache = cache << zeros << 1;
            uint32_t v = zeros << k;
            if (k) v |= cache >> (32 - k);
            cache <<= k;
            left -= zeros + 1 + k;
            out[i++] = (int32_t)(v >> 1) ^ -(int32_t)(v & 1);
        }
        cache_ = cache;
        cache_bits_ = left;
        p_ = p;
        if (i < end) {
            uint32_t v = unary() << k;
            v |= bits(k);
            out[i++] = (int32_t)(v >> 1) ^ -(int32_t)(v & 1);
        }
    }
    return i;
}

bool FlacDecoder::decodeResidual(int32_t* out, int count, int order) {
    const int method = bits(2);
    if (method > 1) return false;
    const int param_bits = method == 0 ? 4 : 5;
    const int partition_order = bits(4);
    const int partition_size = count >> partition_order;
    if ((partition_size << partition_order) != count || partition_size < order) return false;

    int i = order;
    for (int p = 0; p < 1 << partition_order; p++) {
        const int end = (p + 1) * partition_size;
        const int k = bits(param_bits);
        if (k == (1 << param_bits) - 1) {  // not compressed
            const int raw = bits(5);
            for (; i < end; i++) out[i] = signedBits(raw);
        } else {
            i = decodeRice(out, i, end, k);
        }
        if (overrun_) return false;
    }
    return true;
}

int FlacDecoder::decode(int16_t* out) {
    if (block_pos_ >= block_size_) {
        block_pos_ = block_size_ = 0;
        if (!decodeFrame()) {
            block_size_ = 0;
            return 0;
        }
    }
    int frames = block_size_ - block_pos_;
    if (frames > MAX_BLOCK_FRAMES) frames = MAX_BLOCK_FRAMES;

    const int channels = format_.channels;
    const int down = block_bps_ > 16 ? block_bps_ - 16 : 0;
    const int up = block_bps_ < 16 ? 16 - block_bps_ : 0;
    const int32_t round = down ? 1 << (down - 1) : 0;
    for (int c = 0; c < channels; c++) {
        const int32_t* s = samples_[c] + block_pos_;
        int16_t* d = out + c;
        for (int i = 0; i < frames; i++, d += channels) {
            const int32_t v = ((s[i] + round) >> down) * (1 << up);
            *d = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        }
    }
    block_pos_ += frames;
    return frames;
}
