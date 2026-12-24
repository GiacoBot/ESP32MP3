#ifndef BYTE_SOURCE_H
#define BYTE_SOURCE_H

#include <stddef.h>
#include <stdint.h>

// A seekable file. The audio code only knows this interface, so it can be
// built and tested on a PC too.
class ByteSource {
public:
    virtual ~ByteSource() {}
    // Returns the bytes read, 0 at the end of the file, -1 on error.
    virtual int read(void* dst, size_t len) = 0;
    virtual bool seek(uint32_t pos) = 0;
    virtual uint32_t size() const = 0;
};

// Read-ahead buffer over a ByteSource. Reads end on sector boundaries, so
// the SD card is always asked for whole sectors.
class InputBuffer {
public:
    ~InputBuffer();
    bool allocate(size_t capacity);

    void attach(ByteSource* source);
    // Data past this offset is ignored (e.g. tags at the end of the file)
    void setEnd(uint32_t end) { end_ = end; }
    uint32_t end() const { return end_; }

    const uint8_t* data() const { return buffer_ + head_; }
    size_t available() const { return tail_ - head_; }
    // File offset of data()
    uint32_t position() const { return next_ - available(); }

    // Makes at least n bytes available. False if the file ends before.
    bool ensure(size_t n);
    void consume(size_t n) { head_ += n < available() ? n : available(); }
    bool seek(uint32_t pos);
    bool skip(uint32_t n) { return seek(position() + n); }
    // True if the source reported a read error (e.g. SD card removed)
    bool failed() const { return failed_; }

private:
    ByteSource* source_ = nullptr;
    uint8_t* buffer_ = nullptr;
    size_t capacity_ = 0;
    size_t head_ = 0;
    size_t tail_ = 0;
    uint32_t next_ = 0;  // file offset of the next read
    uint32_t end_ = 0;
    bool failed_ = false;
};

#endif  // BYTE_SOURCE_H
