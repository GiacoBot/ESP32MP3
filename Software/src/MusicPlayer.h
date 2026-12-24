#ifndef MUSICPLAYER_H
#define MUSICPLAYER_H

#include <Arduino.h>

class AudioEngine;
class TrackLibrary;

enum class PlayerState { STOPPED, PLAYING, PAUSED };

enum class PlayerCommand { PLAY, PAUSE, STOP, NEXT_TRACK, PREV_TRACK, PLAY_TRACK };

// Decides what to play: the current track, the next one, pause and resume.
// All the methods are for loop().
class MusicPlayer {
public:
    MusicPlayer(AudioEngine& audio_engine, TrackLibrary& track_library)
        : engine(audio_engine), library(track_library) {}

    // Call from loop()
    void update();

    // parameter: track index, only for PLAY_TRACK
    bool executeCommand(PlayerCommand cmd, int parameter = -1);

    PlayerState getState() const { return state; }
    int getCurrentTrackIndex() const { return current_track; }
    uint32_t getPositionMs() const;

    // From BluetoothManager. The music waits for a speaker, and continues
    // from the same point when it comes back.
    void onConnected();
    void onDisconnected();

private:
    void setState(PlayerState new_state);
    bool playTrack(int index, int direction);
    void trackFailed(int index);
    void enqueue(int index);
    int neighbour(int index, int direction) const;

    AudioEngine& engine;
    TrackLibrary& library;
    PlayerState state = PlayerState::STOPPED;
    bool connected = false;
    int current_track = -1;
    int queued_track = -1;    // plays after the current one, -1 = none yet
    int skip_direction = 1;   // where to go if the track does not play
    int failures = 0;         // tracks not playable in a row
};

#endif  // MUSICPLAYER_H
