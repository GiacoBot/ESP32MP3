#ifndef TRACK_LIBRARY_H
#define TRACK_LIBRARY_H

#include <Arduino.h>

#include <functional>
#include <vector>

#include "audio/ByteSource.h"

// All the songs on the SD card, with title, artist, album and length.
//
// The list lives in memory (PSRAM) sorted by path, so menus and playback
// never wait for the card. An index file keeps it between restarts: at boot
// only new or modified files are opened to read their tags.
class TrackLibrary {
public:
    // Called while reading the tags of new files
    typedef std::function<void(int done, int total)> Progress;

    // False if there is no track. Can be called again to read another card.
    bool load(const Progress& progress);

    int count() const { return playable_; }
    bool isValid(int index) const { return index >= 0 && index < playable_; }

    // An empty string if the index is not valid or the tag is missing
    const char* path(int index) const { return isValid(index) ? text_ + entries_[index].path : ""; }
    const char* title(int index) const { return isValid(index) ? text_ + entries_[index].title : ""; }
    const char* artist(int index) const { return isValid(index) ? text_ + entries_[index].artist : ""; }
    const char* album(int index) const { return isValid(index) ? text_ + entries_[index].album : ""; }

    // The artist of the whole album, without the guests of the single track
    const char* albumArtist(int index) const { return isValid(index) ? text_ + entries_[index].album_artist : ""; }
    // Order inside the album: disc * 1000 + track
    int number(int index) const { return isValid(index) ? entries_[index].number : 0; }

    // -1 if there is no such file, or it is not playable
    int indexOf(const char* path) const;

    // Paths of the .m3u files found on the card
    const std::vector<String>& playlists() const { return playlists_; }

    // 0 if unknown
    uint32_t durationMs(int index) const { return isValid(index) ? entries_[index].duration_ms : 0; }
    // Some files do not tell their length. It is estimated, and corrected
    // here once the track has been decoded until the end.
    bool isDurationExact(int index) const { return !isValid(index) || (entries_[index].flags & EXACT); }
    void setDuration(int index, uint32_t ms);

private:
    enum : uint32_t { EXACT = 1, PLAYABLE = 2, KNOWN = 4 };  // KNOWN: only inside load()

    // Texts are offsets into text_. Offset 0 is the empty string.
    struct Entry {
        uint32_t path, title, artist, album, album_artist;
        uint32_t number;
        uint32_t size;
        uint32_t modified;  // FAT date and time
        uint32_t duration_ms;
        uint32_t flags;
    };
    struct Header {
        uint32_t magic;
        uint32_t version;
        uint32_t total;
        uint32_t playable;
        uint32_t text_size;
    };

    void clear();
    uint32_t addText(const char* s);
    bool addEntry(const Entry& entry);
    void scan(char* path, size_t length, int depth, void* file_info);
    const Entry* find(const char* path) const;
    void readTags(Entry& entry, InputBuffer& in);
    void sort();
    bool readIndex();
    bool writeIndex() const;

    Entry* entries_ = nullptr;
    int total_ = 0;     // playable tracks first, then the files to ignore
    int playable_ = 0;
    int entry_capacity_ = 0;
    char* text_ = nullptr;
    uint32_t text_size_ = 0;
    uint32_t text_capacity_ = 0;
    std::vector<String> playlists_;
    bool full_ = false;
};

#endif  // TRACK_LIBRARY_H
