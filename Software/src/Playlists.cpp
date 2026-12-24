#include "Playlists.h"

#include <SD.h>

#include <algorithm>

#include "audio/AudioMemory.h"
#include "lists/M3u.h"
#include "lists/TextOrder.h"

static const char FAVORITES_FILE[] = "/.playlist/favorites.m3u";
static const char FAVORITES_TEMP[] = "/.playlist/favorites.new";
static const size_t MAX_FILE_SIZE = 512 * 1024;

void Playlists::load() {
    files.clear();
    for (const String& path : library.playlists()) {
        files.push_back({path, path.substring(path.lastIndexOf('/') + 1, path.lastIndexOf('.'))});
    }
    std::sort(files.begin(), files.end(), [](const PlaylistFile& a, const PlaylistFile& b) {
        return compareText(a.name.c_str(), b.name.c_str()) < 0;
    });
    opened = -1;
    opened_tracks.clear();

    // Power lost while saving, between deleting the old file and the rename
    if (!SD.exists(FAVORITES_FILE) && SD.exists(FAVORITES_TEMP)) SD.rename(FAVORITES_TEMP, FAVORITES_FILE);
    missing_favorites.clear();
    favorites = read(FAVORITES_FILE, &missing_favorites);
    Serial.printf("Playlists: %d files, %d favorites\n", (int)files.size(), (int)favorites.size());
}

std::vector<int> Playlists::read(const char* path, std::vector<String>* missing) const {
    std::vector<int> tracks;
    if (!SD.exists(path)) return tracks;
    File file = SD.open(path);
    const size_t size = file ? file.size() : 0;
    char* text = size > 0 && size <= MAX_FILE_SIZE ? (char*)audioMallocLarge(size) : nullptr;
    if (text && file.read((uint8_t*)text, size) == size) {
        std::string line, folder(path, strrchr(path, '/') - path);
        for (const char* pos = text; M3u::next(pos, text + size, line);) {
            int track = -1;
            for (const std::string& place : M3u::places(line, folder)) {
                track = library.indexOf(place.c_str());
                if (track >= 0) break;
            }
            if (track >= 0) tracks.push_back(track);
            else if (missing) missing->push_back(line.c_str());
            else Serial.printf("Not on the card: %s\n", line.c_str());
        }
    }
    audioFree(text);
    return tracks;
}

TrackSpan Playlists::tracks(int index) {
    if (index == 0) return {favorites.data(), (int)favorites.size()};
    if (opened != index) {
        opened = index;
        opened_tracks = read(files[index - 1].path.c_str(), nullptr);
    }
    return {opened_tracks.data(), (int)opened_tracks.size()};
}

const char* Playlists::path(int index) const {
    return index == 0 ? FAVORITES_FILE : files[index - 1].path.c_str();
}

int Playlists::indexOf(const char* wanted) const {
    for (int i = 0; i < count(); i++) {
        if (!strcmp(path(i), wanted)) return i;
    }
    return -1;
}

bool Playlists::isFavorite(int track) const {
    return std::find(favorites.begin(), favorites.end(), track) != favorites.end();
}

bool Playlists::setFavorite(int track, bool favorite) {
    if (!library.isValid(track) || favorite == isFavorite(track)) return library.isValid(track);
    const std::vector<int> before = favorites;
    if (favorite) favorites.push_back(track);
    else favorites.erase(std::remove(favorites.begin(), favorites.end(), track), favorites.end());
    if (saveFavorites()) return true;
    Serial.println("Cannot write the favorites");
    favorites = before;
    return false;
}

bool Playlists::saveFavorites() const {
    SD.mkdir("/.playlist");
    File file = SD.open(FAVORITES_TEMP, FILE_WRITE);
    if (!file) return false;
    String text = "#EXTM3U\n";
    bool ok = true;
    const auto flush = [&]() {
        ok = ok && file.print(text) == text.length();
        text = "";
    };
    for (const int track : favorites) {
        text += library.path(track);
        text += '\n';
        if (text.length() > 2000) flush();
    }
    for (const String& path : missing_favorites) text += path + '\n';
    flush();
    file.close();
    if (!ok) return false;
    // A new file and then the rename: a copy is always on the card
    if (SD.exists(FAVORITES_FILE) && !SD.remove(FAVORITES_FILE)) return false;
    return SD.rename(FAVORITES_TEMP, FAVORITES_FILE);
}
