#ifndef MUSIC_LISTS_H
#define MUSIC_LISTS_H

#include "Playlists.h"
#include "TrackLibrary.h"
#include "lists/Catalog.h"
#include "lists/ListId.h"

// All the lists of songs: by title, artist and album, and the playlists
class MusicLists {
public:
    explicit MusicLists(TrackLibrary& track_library) : library(track_library), playlists(track_library) {}

    // Reads the SD card. False if there is no music.
    bool load(const TrackLibrary::Progress& progress);

    TrackSpan tracks(ListId list);
    const char* name(ListId list) const;
    // Place of a track in a list, -1 if it is not there
    int find(ListId list, int track);

    TrackLibrary& library;
    Catalog catalog;
    Playlists playlists;
};

#endif  // MUSIC_LISTS_H
