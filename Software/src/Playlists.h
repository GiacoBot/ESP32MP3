#ifndef PLAYLISTS_H
#define PLAYLISTS_H

#include <Arduino.h>

#include <vector>

#include "TrackLibrary.h"
#include "lists/Catalog.h"

// The favorites, changed from the player, and the .m3u files of the card,
// made on a computer. Number 0 is always the favorites.
class Playlists {
public:
    explicit Playlists(const TrackLibrary& track_library) : library(track_library) {}

    // Call after reading the library
    void load();

    int count() const { return 1 + files.size(); }
    const char* name(int index) const { return index == 0 ? "Favorites" : files[index - 1].name.c_str(); }
    // The file is read the first time. Valid until another playlist is asked.
    TrackSpan tracks(int index);

    // The path identifies a playlist between restarts
    const char* path(int index) const;
    int indexOf(const char* path) const;  // -1 if there is not

    bool isFavorite(int track) const;
    // Changes the file on the card. False if it cannot be written.
    bool setFavorite(int track, bool favorite);

private:
    struct PlaylistFile {
        String path;
        String name;
    };
    // `missing` receives the lines that are not in the library
    std::vector<int> read(const char* path, std::vector<String>* missing) const;
    bool saveFavorites() const;

    const TrackLibrary& library;
    std::vector<PlaylistFile> files;
    std::vector<int> favorites;
    std::vector<String> missing_favorites;  // kept: the songs may come back
    std::vector<int> opened_tracks;
    int opened = -1;
};

#endif  // PLAYLISTS_H
