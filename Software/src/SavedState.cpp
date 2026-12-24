#include "SavedState.h"

#include <Preferences.h>

static const char SPACE[] = "player";

bool SavedState::load(Playback& playback) {
    Preferences store;
    if (!store.begin(SPACE)) return false;
    playback.track = store.isKey("track") ? store.getString("track") : String();
    playback.list = store.getUChar("list", 0);
    playback.playlist = store.isKey("playlist") ? store.getString("playlist") : String();
    playback.shuffle = store.getBool("shuffle", false);
    store.end();
    return playback.track.length() > 0;
}

void SavedState::save(const Playback& playback) {
    Preferences store;
    if (!store.begin(SPACE)) return;
    // Only what changes is written: the flash wears out
    if (!store.isKey("track") || store.getString("track") != playback.track) store.putString("track", playback.track);
    if (store.getUChar("list", 255) != playback.list) store.putUChar("list", playback.list);
    if (!store.isKey("playlist") || store.getString("playlist") != playback.playlist) {
        store.putString("playlist", playback.playlist);
    }
    if (!store.isKey("shuffle") || store.getBool("shuffle") != playback.shuffle) {
        store.putBool("shuffle", playback.shuffle);
    }
    store.end();
}

bool SavedState::load(Speaker& speaker) {
    Preferences store;
    if (!store.begin(SPACE)) return false;
    const bool found = store.isKey("speaker") && store.getBytes("speaker", &speaker, sizeof(speaker)) == sizeof(speaker);
    store.end();
    speaker.name[sizeof(speaker.name) - 1] = '\0';
    return found;
}

void SavedState::save(const Speaker& speaker) {
    Speaker saved;
    if (load(saved) && !memcmp(&saved, &speaker, sizeof(saved))) return;
    Preferences store;
    if (!store.begin(SPACE)) return;
    store.putBytes("speaker", &speaker, sizeof(speaker));
    store.end();
}

void SavedState::forgetSpeaker() {
    Preferences store;
    if (!store.begin(SPACE)) return;
    store.remove("speaker");
    store.end();
}
