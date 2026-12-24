#include "MusicLists.h"

bool MusicLists::load(const TrackLibrary::Progress& progress) {
    const bool found = library.load(progress);
    catalog.build(library.count(), [this](int i) {
        return Catalog::Tags{library.title(i), library.albumArtist(i), library.album(i), library.number(i)};
    });
    playlists.load();
    return found;
}

TrackSpan MusicLists::tracks(ListId list) {
    switch (list.type) {
        case ListId::ARTIST:   return catalog.artistTracks(list.index);
        case ListId::ALBUM:    return catalog.albumTracks(list.index);
        case ListId::PLAYLIST: return playlists.tracks(list.index);
        case ListId::SONGS:    break;
    }
    return catalog.songs();
}

const char* MusicLists::name(ListId list) const {
    switch (list.type) {
        case ListId::ARTIST:   return catalog.artistName(list.index);
        case ListId::ALBUM:    return catalog.albumName(list.index);
        case ListId::PLAYLIST: return playlists.name(list.index);
        case ListId::SONGS:    break;
    }
    return "Songs";
}

int MusicLists::find(ListId list, int track) {
    const TrackSpan span = tracks(list);
    for (int i = 0; i < span.count; i++) {
        if (span[i] == track) return i;
    }
    return -1;
}
