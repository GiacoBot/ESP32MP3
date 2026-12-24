#include "MusicPlayer.h"

#include "AudioEngine.h"
#include "PlaylistManager.h"
#include "settings.h"

// Stop after this many broken files in a row: probably the card is missing
static const int MAX_FAILURES = 5;

void MusicPlayer::initialize(AudioEngine* audio_engine, PlaylistManager* playlist_manager) {
    engine = audio_engine;
    playlist = playlist_manager;
    engine->setPaused(true);
}

void MusicPlayer::update() {
    for (;;) {
        const AudioEngine::Event event = engine->poll();
        switch (event.type) {
            case AudioEngine::EventType::NONE:
                return;
            case AudioEngine::EventType::STARTED:
                failures = 0;
                if (event.id == queued_track) {
                    queued_track = -1;
                    showTrack(event.id);
                }
                Serial.printf("Playing %d: %s\n", event.id, info.title);
                break;
            case AudioEngine::EventType::NEED_NEXT:
                skip_direction = 1;
                queued_track = neighbour(event.id, 1);
                if (queued_track >= 0) engine->enqueue(playlist->getTrackPath(queued_track).c_str(), queued_track);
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
            engine->stop();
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
    engine->setPaused(state != PlayerState::PLAYING);
}

// The tracks form a ring. -1 if there are none.
int MusicPlayer::neighbour(int index, int direction) const {
    const int count = playlist->getTrackCount();
    if (count == 0) return -1;
    if (index < 0) return direction > 0 ? 0 : count - 1;
    return (index + direction + count) % count;
}

bool MusicPlayer::playTrack(int index, int direction) {
    if (!playlist->isValidIndex(index)) return false;
    skip_direction = direction;
    queued_track = -1;
    showTrack(index);
    engine->play(playlist->getTrackPath(index).c_str(), index);
    setState(connected ? PlayerState::PLAYING : PlayerState::PAUSED);
    return true;
}

void MusicPlayer::showTrack(int index) {
    current_track = index;
    const String path = playlist->getTrackPath(index);
    SdFileSource file;
    InputBuffer in;
    if (file.open(path.c_str()) && in.allocate(AUDIO_INPUT_BUFFER_SIZE)) {
        in.attach(&file);
        readTrackInfo(in, path.c_str(), info);
    } else {
        info = {};
    }
}

void MusicPlayer::trackFailed(int index) {
    if (++failures >= min(MAX_FAILURES, (int)playlist->getTrackCount())) {
        Serial.println("Too many tracks cannot be played, stopping");
        failures = 0;
        executeCommand(PlayerCommand::STOP);
        return;
    }
    const int next = neighbour(index, skip_direction);
    if (index == queued_track) {
        // The current track is still playing: only change what comes after
        queued_track = next;
        engine->enqueue(playlist->getTrackPath(next).c_str(), next);
    } else {
        playTrack(next, skip_direction);
    }
}

uint32_t MusicPlayer::getPositionMs() const {
    return state == PlayerState::STOPPED ? 0 : engine->positionMs();
}

uint32_t MusicPlayer::getDurationMs() const { return info.duration_ms; }

void MusicPlayer::onConnected() {
    connected = true;
    executeCommand(PlayerCommand::PLAY);
}

void MusicPlayer::onDisconnected() {
    connected = false;
    if (state == PlayerState::PLAYING) setState(PlayerState::PAUSED);
}
