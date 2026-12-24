#ifndef MUSICPLAYER_H
#define MUSICPLAYER_H

#include <Arduino.h>

#include "lists/ListId.h"
#include "lists/PlayQueue.h"

class AudioEngine;
class MusicLists;
class TrackLibrary;

enum class PlayerState { STOPPED, PLAYING, PAUSED };

enum class PlayerCommand { PLAY, PAUSE, STOP, NEXT_TRACK, PREV_TRACK };

// Decides what to play: the list, the current track, the next one, pause and
// resume. All the methods are for loop().
class MusicPlayer {
public:
    MusicPlayer(AudioEngine& audio_engine, MusicLists& music_lists);

    // Call from loop()
    void update();

    // Call after reading the card: goes back to the last song, without playing
    void restore();

    bool executeCommand(PlayerCommand cmd);
    // The rest of the list follows. `position` is a place in the list.
    bool play(ListId list, int position);

    void setShuffle(bool on);
    bool isShuffled() const { return shuffled; }

    PlayerState getState() const { return state; }
    uint32_t getPositionMs() const;
    ListId getList() const { return list; }
    int getCurrentTrackIndex() const { return queue.track(current); }
    const PlayQueue& getQueue() const { return queue; }
    int getQueuePosition() const { return current; }

    // From BluetoothManager. The music waits for a speaker, and continues
    // from the same point when it comes back, unless it was paused before.
    void onConnected();
    void onDisconnected();

private:
    void setState(PlayerState new_state);
    void setList(ListId new_list, int position);
    bool playPosition(int position, int direction);
    void enqueue(int position);
    void trackFailed(int track);
    void changed();
    void saveChanges();

    AudioEngine& engine;
    MusicLists& lists;
    TrackLibrary& library;
    PlayerState state = PlayerState::STOPPED;
    bool connected = false;
    bool wants_music = true;  // false after a pause asked by the user

    ListId list = {ListId::SONGS, 0};
    PlayQueue queue;
    bool shuffled = false;
    int current = 0;          // position in the queue
    int queued = -1;          // position that plays after the current one, -1 = none yet
    int skip_direction = 1;   // where to go if the track does not play
    int failures = 0;         // tracks not playable in a row

    bool unsaved = false;
    uint32_t changed_ms = 0;
};

#endif  // MUSICPLAYER_H
