#ifndef CATALOG_H
#define CATALOG_H

#include <functional>
#include <vector>

// Some tracks of the library in the order they are shown and played
struct TrackSpan {
    const int* data;
    int count;
    int operator[](int i) const { return data[i]; }
};

// The songs of the library sorted by title, by artist and by album.
// Lives in memory: it is quick to make again at every boot.
class Catalog {
public:
    struct Tags {
        const char* title;
        const char* artist;  // of the whole album
        const char* album;
        int number;  // place in the album
    };
    // The texts must stay valid until the next call
    void build(int count, const std::function<Tags(int)>& tags);

    TrackSpan songs() const { return {songs_.data(), (int)songs_.size()}; }

    // Sorted by name. The tracks without a tag go at the end.
    int artistCount() const { return artists_.size(); }
    const char* artistName(int artist) const;
    TrackSpan artistTracks(int artist) const;
    // The albums of an artist are albumOf(artist, 0 ... count - 1)
    int artistAlbumCount(int artist) const { return artists_[artist].album_count; }
    int albumOf(int artist, int i) const { return artists_[artist].first_album + i; }

    // Album numbers follow the artists: use albumByName() for a sorted list
    int albumCount() const { return albums_.size(); }
    int albumByName(int i) const { return albums_by_name_[i]; }
    const char* albumName(int album) const;
    TrackSpan albumTracks(int album) const;

    // Where a track is, -1 if it is not valid
    int findArtist(int track) const;
    int findAlbum(int track) const;

private:
    struct Artist {
        const char* name;
        int first, count;  // in by_album_
        int first_album, album_count;
    };
    struct Album {
        const char* name;
        int artist;
        int first, count;  // in by_album_
    };

    std::vector<int> songs_;
    std::vector<int> by_album_;  // artist, album, place in the album
    std::vector<int> album_of_;  // for every track
    std::vector<int> albums_by_name_;
    std::vector<Artist> artists_;
    std::vector<Album> albums_;
};

#endif  // CATALOG_H
