#include "MusicPlayer.h"

#include "AudioEngine.h"
#include "MusicLists.h"
#include "SavedState.h"
#include "settings.h"

// Stop after this many broken files in a row: probably the card is missing
static const int MAX_FAILURES = 5;

MusicPlayer::MusicPlayer(AudioEngine& audio_engine, MusicLists& music_lists)
    : engine(audio_engine), lists(music_lists), library(music_lists.library) {}

void MusicPlayer::update() {
    for (;;) {
        const AudioEngine::Event event = engine.poll();
        switch (event.type) {
            case AudioEngine::EventType::NONE:
                saveChanges();
                return;
            case AudioEngine::EventType::STARTED:
                failures = 0;
                if (queued >= 0 && event.id == queue.track(queued)) {
                    current = queued;
                    queued = -1;
                    changed();
                }
                Serial.printf("Playing %d: %s\n", event.id, library.path(event.id));
                break;
            case AudioEngine::EventType::NEED_NEXT:
                skip_direction = 1;
                if (event.measured_ms && !library.isDurationExact(event.id)) {
                    library.setDuration(event.id, event.measured_ms);
                }
                enqueue(queue.step(current, 1));
                break;
            case AudioEngine::EventType::FAILED:
                trackFailed(event.id);
                break;
        }
    }
}

bool MusicPlayer::executeCommand(PlayerCommand cmd) {
    switch (cmd) {
        case PlayerCommand::PLAY:
            wants_music = true;
            if (state == PlayerState::STOPPED) return playPosition(current, 1);
            if (!connected) return false;
            setState(PlayerState::PLAYING);
            return true;
        case PlayerCommand::PAUSE:
            if (state != PlayerState::PLAYING) return false;
            wants_music = false;
            setState(PlayerState::PAUSED);
            return true;
        case PlayerCommand::STOP:
            engine.stop();
            queued = -1;
            setState(PlayerState::STOPPED);
            return true;
        case PlayerCommand::NEXT_TRACK:
            return playPosition(queue.step(current, 1), 1);
        case PlayerCommand::PREV_TRACK:
            return playPosition(queue.step(current, -1), -1);
    }
    return false;
}

void MusicPlayer::setList(ListId new_list, int position) {
    list = new_list;
    queue.set(lists.tracks(list));
    current = position;
    queued = -1;
    if (shuffled) queue.shuffle(true, current, queued, esp_random);
}

bool MusicPlayer::play(ListId new_list, int position) {
    if (position < 0 || position >= lists.tracks(new_list).count) return false;
    setList(new_list, position);
    return playPosition(current, 1);
}

void MusicPlayer::setShuffle(bool on) {
    if (on == shuffled) return;
    shuffled = on;
    queue.shuffle(on, current, queued, esp_random);
    changed();
}

void MusicPlayer::setState(PlayerState new_state) {
    state = new_state;
    engine.setPaused(state != PlayerState::PLAYING);
}

bool MusicPlayer::playPosition(int position, int direction) {
    const int track = queue.track(position);
    if (!library.isValid(track)) return false;
    wants_music = true;
    skip_direction = direction;
    queued = -1;
    current = position;
    engine.play(library.path(track), track);
    setState(connected ? PlayerState::PLAYING : PlayerState::PAUSED);
    changed();
    return true;
}

void MusicPlayer::enqueue(int position) {
    queued = position;
    const int track = queue.track(position);
    if (track >= 0) engine.enqueue(library.path(track), track);
}

void MusicPlayer::trackFailed(int track) {
    if (++failures >= min(MAX_FAILURES, queue.count())) {
        Serial.println("Too many tracks cannot be played, stopping");
        failures = 0;
        executeCommand(PlayerCommand::STOP);
        return;
    }
    if (queued >= 0 && track == queue.track(queued)) {
        // The current track is still playing: only change what comes after
        enqueue(queue.step(queued, skip_direction));
    } else {
        playPosition(queue.step(current, skip_direction), skip_direction);
    }
}

uint32_t MusicPlayer::getPositionMs() const {
    return state == PlayerState::STOPPED ? 0 : engine.positionMs();
}

void MusicPlayer::onConnected() {
    connected = true;
    if (wants_music) executeCommand(PlayerCommand::PLAY);
}

void MusicPlayer::onDisconnected() {
    connected = false;
    if (state == PlayerState::PLAYING) setState(PlayerState::PAUSED);
}

// --- Last song ---

void MusicPlayer::restore() {
    SavedState::Playback saved = {};
    const bool found = SavedState::load(saved);
    shuffled = saved.shuffle;
    const int track = found ? library.indexOf(saved.track.c_str()) : -1;

    ListId last = {ListId::SONGS, 0};
    if (track >= 0) {
        // Artist and album are the ones of the track
        if (saved.list == ListId::ARTIST) last = {ListId::ARTIST, lists.catalog.findArtist(track)};
        if (saved.list == ListId::ALBUM) last = {ListId::ALBUM, lists.catalog.findAlbum(track)};
        if (saved.list == ListId::PLAYLIST) {
            const int playlist = lists.playlists.indexOf(saved.playlist.c_str());
            if (playlist >= 0 && lists.find({ListId::PLAYLIST, playlist}, track) >= 0) {
                last = {ListId::PLAYLIST, playlist};
            }
        }
    }
    setList(last, max(0, lists.find(last, track)));
    unsaved = false;
    if (track >= 0) Serial.printf("Last song: %s, from %s\n", library.path(track), lists.name(list));
}

void MusicPlayer::changed() {
    unsaved = true;
    changed_ms = millis();
}

// There is no warning before the power goes off, so save soon, but not every
// song while skipping
void MusicPlayer::saveChanges() {
    if (!unsaved || millis() - changed_ms < SAVE_DELAY_MS) return;
    unsaved = false;
    const int track = getCurrentTrackIndex();
    if (track < 0) return;
    SavedState::Playback playback;
    playback.track = library.path(track);
    playback.list = list.type;
    if (list.type == ListId::PLAYLIST) playback.playlist = lists.playlists.path(list.index);
    playback.shuffle = shuffled;
    SavedState::save(playback);
}
