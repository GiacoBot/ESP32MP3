#ifndef SAVED_STATE_H
#define SAVED_STATE_H

#include <Arduino.h>

// What the player remembers when it is switched off. In the internal flash,
// so it does not depend on the SD card.
namespace SavedState {

struct Playback {
    String track;     // path on the card
    uint8_t list;     // ListId::Type
    String playlist;  // path, only for playlists
    bool shuffle;
};
bool load(Playback& playback);
void save(const Playback& playback);

struct Speaker {
    uint8_t address[6];
    char name[64];  // empty = unknown
};
bool load(Speaker& speaker);
void save(const Speaker& speaker);
void forgetSpeaker();

}  // namespace SavedState

#endif  // SAVED_STATE_H
