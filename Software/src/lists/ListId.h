#ifndef LIST_ID_H
#define LIST_ID_H

#include <stdint.h>

// Names one of the lists that can be shown and played. The index says which
// artist, album or playlist, and changes when the card is read again.
struct ListId {
    enum Type : uint8_t { SONGS, ARTIST, ALBUM, PLAYLIST };
    Type type;
    int index;

    bool operator==(const ListId& other) const { return type == other.type && index == other.index; }
};

#endif  // LIST_ID_H
