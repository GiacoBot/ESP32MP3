#include "ByteSource.h"

#include <string.h>

#include "AudioMemory.h"

static const size_t SECTOR = 512;

InputBuffer::~InputBuffer() { audioFree(buffer_); }

bool InputBuffer::allocate(size_t capacity) {
    if (!buffer_) {
        buffer_ = (uint8_t*)audioMallocFast(capacity);
        capacity_ = buffer_ ? capacity : 0;
    }
    return buffer_ != nullptr;
}

void InputBuffer::attach(ByteSource* source) {
    source_ = source;
    head_ = tail_ = 0;
    next_ = 0;
    end_ = source ? source->size() : 0;
    failed_ = false;
    if (source_ && !source_->seek(0)) failed_ = true;
}

bool InputBuffer::ensure(size_t n) {
    if (available() >= n) return true;
    if (!source_ || n > capacity_) return false;

    if (head_ > 0) {
        memmove(buffer_, buffer_ + head_, available());
        tail_ -= head_;
        head_ = 0;
    }
    while (tail_ < n && next_ < end_ && !failed_) {
        size_t len = capacity_ - tail_;
        const size_t excess = (next_ + len) % SECTOR;
        if (len > excess) len -= excess;
        if (len > end_ - next_) len = end_ - next_;
        const int got = source_->read(buffer_ + tail_, len);
        if (got < 0) failed_ = true;
        if (got <= 0) break;
        tail_ += got;
        next_ += got;
    }
    return available() >= n;
}

bool InputBuffer::seek(uint32_t pos) {
    if (!source_) return false;
    const uint32_t start = position();
    if (pos >= start && pos <= next_) {
        head_ += pos - start;
        return true;
    }
    if (pos > end_) return false;
    head_ = tail_ = 0;
    next_ = pos;
    if (!source_->seek(pos)) failed_ = true;
    return !failed_;
}
