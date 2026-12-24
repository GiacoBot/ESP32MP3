#include "Catalog.h"

#include <algorithm>

#include "TextOrder.h"

// Like compareText(), with the empty names at the end
static int compareNames(const char* a, const char* b) {
    if (!*a || !*b) return !*a - !*b;
    return compareText(a, b);
}

void Catalog::build(int count, const std::function<Tags(int)>& tags) {
    songs_.resize(count);
    for (int i = 0; i < count; i++) songs_[i] = i;
    by_album_ = songs_;
    album_of_.assign(count, -1);
    artists_.clear();
    albums_.clear();

    // Where the tags say nothing the order of the files remains
    std::sort(songs_.begin(), songs_.end(), [&tags](int a, int b) {
        const int order = compareNames(tags(a).title, tags(b).title);
        return order ? order < 0 : a < b;
    });
    std::sort(by_album_.begin(), by_album_.end(), [&tags](int a, int b) {
        const Tags x = tags(a), y = tags(b);
        int order = compareNames(x.artist, y.artist);
        if (!order) order = compareNames(x.album, y.album);
        if (!order) order = x.number - y.number;
        return order ? order < 0 : a < b;
    });

    for (int i = 0; i < count; i++) {
        const Tags t = tags(by_album_[i]);
        const bool new_artist = artists_.empty() || compareNames(artists_.back().name, t.artist) != 0;
        if (new_artist) artists_.push_back({t.artist, i, 0, (int)albums_.size(), 0});
        Artist& artist = artists_.back();
        if (new_artist || compareNames(albums_.back().name, t.album) != 0) {
            albums_.push_back({t.album, (int)artists_.size() - 1, i, 0});
            artist.album_count++;
        }
        artist.count++;
        albums_.back().count++;
        album_of_[by_album_[i]] = albums_.size() - 1;
    }

    albums_by_name_.resize(albums_.size());
    for (size_t i = 0; i < albums_.size(); i++) albums_by_name_[i] = i;
    std::sort(albums_by_name_.begin(), albums_by_name_.end(), [this](int a, int b) {
        const int order = compareNames(albums_[a].name, albums_[b].name);
        return order ? order < 0 : a < b;
    });
}

const char* Catalog::artistName(int artist) const {
    return *artists_[artist].name ? artists_[artist].name : "Unknown artist";
}

const char* Catalog::albumName(int album) const {
    return *albums_[album].name ? albums_[album].name : "Unknown album";
}

TrackSpan Catalog::artistTracks(int artist) const {
    return {by_album_.data() + artists_[artist].first, artists_[artist].count};
}

TrackSpan Catalog::albumTracks(int album) const {
    return {by_album_.data() + albums_[album].first, albums_[album].count};
}

int Catalog::findAlbum(int track) const {
    return track >= 0 && track < (int)album_of_.size() ? album_of_[track] : -1;
}

int Catalog::findArtist(int track) const {
    const int album = findAlbum(track);
    return album < 0 ? -1 : albums_[album].artist;
}
