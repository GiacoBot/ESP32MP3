// Checks of the code in src/lists. Built and started by run.py.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "lists/Catalog.h"
#include "lists/M3u.h"
#include "lists/PlayQueue.h"
#include "lists/TextOrder.h"

static int failed = 0;
#define CHECK(x) \
    if (!(x)) failed++, printf("line %d: %s\n", __LINE__, #x)

static uint32_t randomNumber() { return rand(); }

static std::vector<int> all(const TrackSpan& s) { return std::vector<int>(s.data, s.data + s.count); }
typedef std::vector<int> Ints;
typedef std::vector<std::string> Texts;

static void testOrder() {
    CHECK(compareText("Track 2", "track 10") < 0);
    CHECK(compareText("ABC", "abc") == 0);
    CHECK(compareText("/a/z.mp3", "/a b/a.mp3") < 0);
}

static void testCatalog() {
    // title, album artist, album, number
    const std::vector<Catalog::Tags> tags = {
        {"Zeta", "Beatles", "Help!", 2},    {"alfa", "Beatles", "Help!", 1},
        {"Loose", "beatles", "", 0},        {"One", "ABBA", "Greatest Hits", 1},
        {"Two", "Queen", "Greatest Hits", 1}, {"No tags", "", "", 0},
        {"Side B", "Queen", "greatest hits", 1002}, {"Side A", "Queen", "Greatest Hits", 1001},
    };
    Catalog c;
    c.build(tags.size(), [&tags](int i) { return tags[i]; });
    CHECK(all(c.songs()) == Ints({1, 2, 5, 3, 7, 6, 4, 0}));
    CHECK(c.artistCount() == 4);
    CHECK(!strcmp(c.artistName(0), "ABBA") && !strcmp(c.artistName(1), "Beatles"));
    CHECK(!strcmp(c.artistName(2), "Queen") && !strcmp(c.artistName(3), "Unknown artist"));
    CHECK(all(c.artistTracks(1)) == Ints({1, 0, 2}));  // the one without album at the end
    CHECK(c.artistAlbumCount(1) == 2);
    CHECK(!strcmp(c.albumName(c.albumOf(1, 1)), "Unknown album"));
    // Two albums with the same name by different artists
    CHECK(c.albumCount() == 5);
    CHECK(c.findAlbum(3) != c.findAlbum(4));
    CHECK(all(c.albumTracks(c.findAlbum(4))) == Ints({4, 7, 6}));
    CHECK(!strcmp(c.albumName(c.albumByName(0)), "Greatest Hits"));
    CHECK(!strcmp(c.albumName(c.albumByName(2)), "Help!"));
    CHECK(c.findArtist(2) == 1 && c.findArtist(-1) == -1 && c.findArtist(99) == -1);

    c.build(0, [&tags](int i) { return tags[i]; });
    CHECK(c.artistCount() == 0 && c.albumCount() == 0 && c.songs().count == 0);
}

static void testQueue() {
    PlayQueue q;
    int current = 0, next = -1;
    CHECK(q.step(0, 1) == -1 && q.track(0) == -1);
    q.shuffle(true, current, next, randomNumber);

    const Ints one = {7};
    q.set({one.data(), 1});
    next = 0;  // it plays again after itself
    q.shuffle(true, current, next, randomNumber);
    CHECK(current == 0 && next == 0 && q.step(0, 1) == 0 && q.step(0, -1) == 0 && q.track(0) == 7);

    // Track 5 is there twice, as it can happen in a playlist
    const Ints tracks = {5, 6, 5, 8, 9, 10, 11, 12};
    for (int round = 0; round < 2000; round++) {
        q.set({tracks.data(), (int)tracks.size()});
        const int start = rand() % 8, after = rand() % 3 ? (start + 1) % 8 : -1;
        current = start;
        next = after;
        q.shuffle(true, current, next, randomNumber);
        CHECK(current == 0 && q.track(current) == tracks[start]);
        CHECK(after < 0 ? next == -1 : next == 1 && q.track(next) == tracks[after]);
        Ints seen;
        for (int i = 0, p = current; i < 8; i++, p = q.step(p, 1)) seen.push_back(q.track(p));
        std::sort(seen.begin(), seen.end());
        CHECK(seen == Ints({5, 5, 6, 8, 9, 10, 11, 12}));
        q.shuffle(false, current, next, randomNumber);
        CHECK(current == start && next == after && q.track(3) == 8);
    }
}

static Texts read(const std::string& text) {
    Texts out;
    std::string path;
    const char* pos = text.data();
    while (M3u::next(pos, text.data() + text.size(), path)) out.push_back(path);
    return out;
}

static void testM3u() {
    CHECK(read("\xEF\xBB\xBF#EXTM3U\r\n#EXTINF:12,A - B\r\nMusic\\A b.mp3\r\n\r\n  /c.flac \n") ==
          Texts({"Music/A b.mp3", "/c.flac"}));
    CHECK(read("Perch\xE9.mp3") == Texts({"Perch\xC3\xA9.mp3"}));      // Windows
    CHECK(read("Perch\xC3\xA9.mp3") == Texts({"Perch\xC3\xA9.mp3"}));  // UTF-8
    CHECK(read("") == Texts() && read("#only a comment") == Texts());

    CHECK(M3u::places("a.mp3", "") == Texts({"/a.mp3", "/a.mp3"}));
    CHECK(M3u::places("../Music/a.mp3", "/Playlists") ==
          Texts({"/Music/a.mp3", "/Music/a.mp3", "/a.mp3", "/Playlists/a.mp3"}));
    CHECK(M3u::places("D:/Music/X/a.mp3", "/Lists") ==
          Texts({"/Music/X/a.mp3", "/X/a.mp3", "/a.mp3", "/Lists/a.mp3"}));
    CHECK(M3u::places("/X/./a.mp3", "") == Texts({"/X/a.mp3", "/a.mp3"}));
    CHECK(M3u::places("../../..", "/Lists") == Texts({""}));
}

int main() {
    testOrder();
    testCatalog();
    testQueue();
    testM3u();
    printf(failed ? "%d checks failed\n" : "All the checks passed\n", failed);
    return failed > 0;
}
