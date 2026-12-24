#include "TrackLibrary.h"

#include <SD.h>
#include <ff.h>

#include <algorithm>
#include <utility>

#include "SdFileSource.h"
#include "audio/AudioMemory.h"
#include "audio/Decoder.h"
#include "audio/TrackInfo.h"
#include "lists/TextOrder.h"
#include "settings.h"

static const char INDEX_DIR[] = "/.playlist";
static const char INDEX_FILE[] = "/.playlist/library.idx";
static const char INDEX_TEMP[] = "/.playlist/library.new";
static const uint32_t MAGIC = 0x4C4D5345;  // "ESML"
static const uint32_t VERSION = 2;
static const size_t MAX_PATH = 255;  // longest path accepted by AudioEngine
static const int MAX_DEPTH = 10;
static const size_t MAX_PLAYLISTS = 100;

// compareText(), but never 0 for different paths ("01.mp3" and "1.mp3")
static int compareUnique(const char* a, const char* b) {
    const int order = compareText(a, b);
    return order ? order : strcmp(a, b);
}

static bool isPlaylist(const char* name) {
    const char* dot = strrchr(name, '.');
    return dot && (!strcasecmp(dot, ".m3u") || !strcasecmp(dot, ".m3u8"));
}

// Grows an array in PSRAM. False when memory is finished: the content stays.
template <typename T, typename N>
static bool grow(T*& data, N used, N& capacity, N wanted) {
    if (wanted <= capacity) return true;
    const N bigger = std::max<N>(wanted, capacity * 2);
    T* moved = (T*)audioMallocLarge(bigger * sizeof(T));
    if (!moved) return false;
    if (used) memcpy(moved, data, used * sizeof(T));
    audioFree(data);
    data = moved;
    capacity = bigger;
    return true;
}

void TrackLibrary::clear() {
    audioFree(entries_);
    audioFree(text_);
    *this = TrackLibrary();
}

uint32_t TrackLibrary::addText(const char* s) {
    const uint32_t len = strlen(s) + 1;
    if (text_size_ == 0) {
        if (!grow(text_, 0u, text_capacity_, 4096u)) return 0;
        text_[text_size_++] = '\0';
    }
    if (len == 1) return 0;
    if (!grow(text_, text_size_, text_capacity_, text_size_ + len)) {
        full_ = true;
        return 0;
    }
    memcpy(text_ + text_size_, s, len);
    text_size_ += len;
    return text_size_ - len;
}

bool TrackLibrary::addEntry(const Entry& entry) {
    if (entry.path == 0 || !grow(entries_, total_, entry_capacity_, std::max(total_ + 1, 64))) {
        full_ = true;
        return false;
    }
    entries_[total_++] = entry;
    return true;
}

// Adds the audio files of a folder and its subfolders. FatFs gives name, size
// and date in one go: with the Arduino functions every file must be opened.
void TrackLibrary::scan(char* path, size_t length, int depth, void* file_info) {
    FF_DIR dir;
    if (f_opendir(&dir, length ? path : "/") != FR_OK) return;
    FILINFO& file = *(FILINFO*)file_info;  // shared, too big for a recursive function
    while (!full_ && f_readdir(&dir, &file) == FR_OK && file.fname[0]) {
        // Names starting with a dot: our index and the leftovers of macOS
        if (file.fname[0] == '.' || (file.fattrib & (AM_HID | AM_SYS))) continue;
        const size_t name = strlen(file.fname);
        if (length + 1 + name > MAX_PATH) continue;
        path[length] = '/';
        memcpy(path + length + 1, file.fname, name + 1);
        if (file.fattrib & AM_DIR) {
            if (depth < MAX_DEPTH) scan(path, length + 1 + name, depth + 1, file_info);
        } else if (isPlaylist(file.fname)) {
            if (playlists_.size() < MAX_PLAYLISTS) playlists_.push_back(path);
        } else if (isSupportedAudioFile(path)) {
            Entry entry = {};
            entry.path = addText(path);
            entry.size = file.fsize;
            entry.modified = (uint32_t)file.fdate << 16 | file.ftime;
            addEntry(entry);
        }
    }
    path[length] = '\0';
    f_closedir(&dir);
}

void TrackLibrary::sort() {
    const char* text = text_;
    std::sort(entries_, entries_ + total_, [text](const Entry& a, const Entry& b) {
        if ((a.flags ^ b.flags) & PLAYABLE) return (a.flags & PLAYABLE) != 0;
        return compareUnique(text + a.path, text + b.path) < 0;
    });
    playable_ = 0;
    while (playable_ < total_ && (entries_[playable_].flags & PLAYABLE)) playable_++;
}

const TrackLibrary::Entry* TrackLibrary::find(const char* path) const {
    const std::pair<int, int> parts[] = {{0, playable_}, {playable_, total_}};
    for (const auto& part : parts) {
        int low = part.first, high = part.second;
        while (low < high) {
            const int middle = (low + high) / 2;
            const int order = compareUnique(text_ + entries_[middle].path, path);
            if (order == 0) return &entries_[middle];
            if (order < 0) low = middle + 1;
            else high = middle;
        }
    }
    return nullptr;
}

int TrackLibrary::indexOf(const char* path) const {
    // First the exact name, then without looking at the capital letters: for
    // the card they are the same file
    const Entry* exact = find(path);
    if (exact) return exact - entries_ < playable_ ? exact - entries_ : -1;
    const char* text = text_;
    const Entry* end = entries_ + playable_;
    const Entry* e = std::lower_bound(entries_, entries_ + playable_, path, [text](const Entry& entry, const char* p) {
        return compareText(text + entry.path, p) < 0;
    });
    for (; e < end && compareText(text + e->path, path) == 0; e++) {
        if (!strcasecmp(text + e->path, path)) return e - entries_;
    }
    return -1;
}

void TrackLibrary::readTags(Entry& entry, InputBuffer& in) {
    static TrackInfo info;
    SdFileSource file;
    const char* path = text_ + entry.path;
    if (!file.open(path)) return;
    in.attach(&file);
    if (!readTrackInfo(in, path, info)) {
        Serial.printf("Not playable: %s\n", path);
        return;
    }
    entry.title = addText(info.title);
    entry.artist = addText(info.artist);
    entry.album = addText(info.album);
    // Most of the times it is the same text
    entry.album_artist = strcmp(info.album_artist, info.artist) ? addText(info.album_artist) : entry.artist;
    entry.number = info.disc * 1000 + info.track;
    entry.duration_ms = info.duration_ms;
    entry.flags = PLAYABLE | (info.duration_exact ? EXACT : 0);
}

bool TrackLibrary::load(const Progress& progress) {
    const uint32_t start = millis();
    clear();
    TrackLibrary old;
    old.readIndex();

    char path[MAX_PATH + 1] = "";
    FILINFO* file_info = (FILINFO*)malloc(sizeof(FILINFO));
    if (file_info) scan(path, 0, 0, file_info);
    free(file_info);

    // First what is already known, then the slow part: opening the new files
    int unknown = 0;
    for (int i = 0; i < total_; i++) {
        Entry& entry = entries_[i];
        const Entry* known = old.find(text_ + entry.path);
        if (!known || known->size != entry.size || known->modified != entry.modified) {
            unknown++;
            continue;
        }
        entry.title = addText(old.text_ + known->title);
        entry.artist = addText(old.text_ + known->artist);
        entry.album = addText(old.text_ + known->album);
        entry.album_artist = known->album_artist == known->artist ? entry.artist
                                                                  : addText(old.text_ + known->album_artist);
        entry.number = known->number;
        entry.duration_ms = known->duration_ms;
        entry.flags = known->flags | KNOWN;
    }
    const bool changed = unknown > 0 || total_ != old.total_;
    old.clear();

    InputBuffer in;
    if (unknown > 0 && in.allocate(AUDIO_INPUT_BUFFER_SIZE)) {
        int done = 0;
        for (int i = 0; i < total_ && !full_; i++) {
            if (entries_[i].flags & KNOWN) continue;
            progress(done++, unknown);
            readTags(entries_[i], in);
        }
    }
    for (int i = 0; i < total_; i++) entries_[i].flags &= ~KNOWN;
    sort();
    if (full_) Serial.println("Not enough memory for all the tracks");
    if (changed && !full_) writeIndex();
    Serial.printf("Library: %d tracks, %d new, %d not playable, %u KB, read in %lu ms\n", playable_, unknown,
                  total_ - playable_, (unsigned)((total_ * sizeof(Entry) + text_size_) / 1024), millis() - start);
    return playable_ > 0;
}

void TrackLibrary::setDuration(int index, uint32_t ms) {
    if (!isValid(index)) return;
    entries_[index].duration_ms = ms;
    entries_[index].flags |= EXACT;
    // Only this entry changes in the file
    File file = SD.open(INDEX_FILE, "r+");
    if (!file) return;
    if (file.seek(sizeof(Header) + index * sizeof(Entry))) file.write((const uint8_t*)&entries_[index], sizeof(Entry));
    file.close();
}

bool TrackLibrary::readIndex() {
    if (!SD.exists(INDEX_FILE)) return false;
    File file = SD.open(INDEX_FILE);
    if (!file) return false;
    Header h;
    bool ok = file.read((uint8_t*)&h, sizeof(h)) == sizeof(h) && h.magic == MAGIC && h.version == VERSION &&
              h.playable <= h.total && h.total < 100000 && h.text_size > 0 && h.text_size < 32000000 &&
              file.size() == sizeof(h) + h.total * sizeof(Entry) + h.text_size;
    if (ok) {
        const size_t size = h.total * sizeof(Entry);
        ok = grow(entries_, 0, entry_capacity_, (int)h.total) && grow(text_, 0u, text_capacity_, h.text_size) &&
             file.read((uint8_t*)entries_, size) == size && file.read((uint8_t*)text_, h.text_size) == h.text_size &&
             text_[h.text_size - 1] == '\0';
        for (uint32_t i = 0; ok && i < h.total; i++) {
            const Entry& e = entries_[i];
            ok = std::max({e.path, e.title, e.artist, e.album, e.album_artist}) < h.text_size;
        }
    }
    file.close();
    if (!ok) {
        clear();
        return false;
    }
    total_ = h.total;
    playable_ = h.playable;
    text_size_ = h.text_size;
    return true;
}

bool TrackLibrary::writeIndex() const {
    // Track lists of the previous firmware versions
    char name[32];
    for (int i = 0; snprintf(name, sizeof(name), "%s/all.%04d", INDEX_DIR, i) && SD.exists(name); i++) SD.remove(name);

    SD.mkdir(INDEX_DIR);
    // A new file and then the rename: never half an index
    File file = SD.open(INDEX_TEMP, FILE_WRITE);
    if (!file) return false;
    const Header h = {MAGIC, VERSION, (uint32_t)total_, (uint32_t)playable_, text_size_};
    const size_t size = total_ * sizeof(Entry);
    const bool ok = file.write((const uint8_t*)&h, sizeof(h)) == sizeof(h) &&
                    file.write((const uint8_t*)entries_, size) == size &&
                    file.write((const uint8_t*)text_, text_size_) == text_size_;
    file.close();
    if (!ok) {
        Serial.println("Cannot write the track index");
        return false;
    }
    if (SD.exists(INDEX_FILE)) SD.remove(INDEX_FILE);
    return SD.rename(INDEX_TEMP, INDEX_FILE);
}
