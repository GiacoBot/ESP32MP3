#include "MusicPlayer.h"

#include "AudioEngine.h"
#include "TrackLibrary.h"

// Stop after this many broken files in a row: probably the card is missing
static const int MAX_FAILURES = 5;

void MusicPlayer::update() {
    for (;;) {
        const AudioEngine::Event event = engine.poll();
        switch (event.type) {
            case AudioEngine::EventType::NONE:
                return;
            case AudioEngine::EventType::STARTED:
                failures = 0;
                if (queued_track >= 0 && event.id == queued_track) {
                    current_track = queued_track;
                    queued_track = -1;
                }
                Serial.printf("Playing %d: %s\n", event.id, library.path(event.id));
                break;
            case AudioEngine::EventType::NEED_NEXT:
                skip_direction = 1;
                if (event.measured_ms && !library.isDurationExact(event.id)) {
                    library.setDuration(event.id, event.measured_ms);
                }
                enqueue(neighbour(event.id, 1));
                break;
            case AudioEngine::EventType::FAILED:
                trackFailed(event.id);
                break;
        }
    }
}

bool MusicPlayer::executeCommand(PlayerCommand cmd, int parameter) {
    switch (cmd) {
        case PlayerCommand::PLAY:
            if (current_track < 0) return playTrack(0, 1);
            if (state == PlayerState::STOPPED) return playTrack(current_track, 1);
            if (!connected) return false;
            setState(PlayerState::PLAYING);
            return true;
        case PlayerCommand::PAUSE:
            if (state != PlayerState::PLAYING) return false;
            setState(PlayerState::PAUSED);
            return true;
        case PlayerCommand::STOP:
            engine.stop();
            queued_track = -1;
            setState(PlayerState::STOPPED);
            return true;
        case PlayerCommand::NEXT_TRACK:
            return playTrack(neighbour(current_track, 1), 1);
        case PlayerCommand::PREV_TRACK:
            return playTrack(neighbour(current_track, -1), -1);
        case PlayerCommand::PLAY_TRACK:
            return playTrack(parameter, 1);
    }
    return false;
}

void MusicPlayer::setState(PlayerState new_state) {
    state = new_state;
    engine.setPaused(state != PlayerState::PLAYING);
}

// The tracks form a ring. -1 if there are none.
int MusicPlayer::neighbour(int index, int direction) const {
    const int count = library.count();
    if (count == 0) return -1;
    if (index < 0) return direction > 0 ? 0 : count - 1;
    return (index + direction + count) % count;
}

bool MusicPlayer::playTrack(int index, int direction) {
    if (!library.isValid(index)) return false;
    skip_direction = direction;
    queued_track = -1;
    current_track = index;
    engine.play(library.path(index), index);
    setState(connected ? PlayerState::PLAYING : PlayerState::PAUSED);
    return true;
}

void MusicPlayer::enqueue(int index) {
    queued_track = index;
    if (index >= 0) engine.enqueue(library.path(index), index);
}

void MusicPlayer::trackFailed(int index) {
    if (++failures >= min(MAX_FAILURES, library.count())) {
        Serial.println("Too many tracks cannot be played, stopping");
        failures = 0;
        executeCommand(PlayerCommand::STOP);
        return;
    }
    const int next = neighbour(index, skip_direction);
    if (index == queued_track) {
        // The current track is still playing: only change what comes after
        enqueue(next);
    } else {
        playTrack(next, skip_direction);
    }
}

uint32_t MusicPlayer::getPositionMs() const {
    return state == PlayerState::STOPPED ? 0 : engine.positionMs();
}

void MusicPlayer::onConnected() {
    connected = true;
    executeCommand(PlayerCommand::PLAY);
}

void MusicPlayer::onDisconnected() {
    connected = false;
    if (state == PlayerState::PLAYING) setState(PlayerState::PAUSED);
}
