// Prints the tags of a file as the firmware reads them:  tags <file>
#include <cstdio>

#include "PcFile.h"
#include "audio/TrackInfo.h"

int main(int, char** argv) {
    PcFile file(argv[1]);
    InputBuffer in;
    if (!file.f || !in.allocate(8192)) return 2;
    in.attach(&file);
    static TrackInfo t;
    if (!readTrackInfo(in, argv[1], t)) return 1;
    printf("%s|%s|%s|%s|%d|%d|%u", t.title, t.artist, t.album, t.album_artist, t.disc, t.track, t.duration_ms);
}
