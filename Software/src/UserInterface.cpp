#include "UserInterface.h"

#include "SdFileSource.h"
#include "settings.h"

static const size_t MAX_PAGES = 8;

// Items of the menu, in the order they are shown
enum { MENU_ARTISTS, MENU_ALBUMS, MENU_SONGS, MENU_PLAYLISTS, MENU_SHUFFLE, MENU_FAVORITE, MENU_BLUETOOTH, MENU_COUNT };
enum { OPTION_PLAY, OPTION_FAVORITE, OPTION_ALBUM, OPTION_ARTIST, OPTION_COUNT };

bool UserInterface::loadLibrary() {
    const bool found = mountSdCard() &&
                       lists.load([this](int done, int total) { display.drawLoading(done, total); });
    player.restore();
    return found;
}

void UserInterface::start() {
    last_button_ms = millis();
    shown_volume = bluetooth.getVolume();
    if (bluetooth.hasLastSpeaker()) return;
    open(PageType::MENU);
    open(PageType::BLUETOOTH);
}

void UserInterface::update() {
    const InputEvent event = input.read();
    const uint32_t now = millis();
    if (event.button != Button::NONE) {
        last_button_ms = now;
        handle(event);
    }
    const bool on_bluetooth_page = !isHome() && pages.back().type == PageType::BLUETOOTH;
    if (bluetooth.consumeConnectionEvent() && on_bluetooth_page) goHome();
    bluetooth.holdReconnection(on_bluetooth_page);

    // The volume can change from the headphones too
    if (bluetooth.getVolume() != shown_volume) {
        shown_volume = bluetooth.getVolume();
        volume_shown_ms = now;
    }

    // Answer to a button at once, otherwise a steady refresh is enough
    if (event.button != Button::NONE || now - last_draw_ms >= DISPLAY_REFRESH_MS) {
        last_draw_ms = now;
        display.setDimmed(now - last_button_ms >= DISPLAY_DIM_AFTER_MS);
        draw();
    }
}

// --- Buttons ---

void UserInterface::handle(const InputEvent& event) {
    if (isHome()) {
        handleHome(event);
        return;
    }
    Page& page = pages.back();
    switch (event.button) {
        case Button::UP:
        case Button::DOWN:
            moveSelection(page.state, itemCount(page), event);
            break;
        case Button::LEFT:
            if (event.held) goHome();
            else goBack();
            break;
        case Button::RIGHT:
            // Only to go forward: it does not connect or disconnect
            if (page.type != PageType::BLUETOOTH) confirm();
            break;
        case Button::ENTER:
            if (!event.held) {
                confirm();
            } else if (page.type == PageType::TRACKS && page.state.selected < itemCount(page)) {
                open(PageType::OPTIONS, page.list, lists.tracks(page.list)[page.state.selected]);
            }
            break;
        case Button::NONE:
            break;
    }
}

void UserInterface::handleHome(const InputEvent& event) {
    switch (event.button) {
        case Button::UP:
            bluetooth.volumeUp(VOLUME_STEP);
            volume_shown_ms = millis();
            break;
        case Button::DOWN:
            bluetooth.volumeDown(VOLUME_STEP);
            volume_shown_ms = millis();
            break;
        case Button::LEFT:
            // Still down after coming back from the menu: not for us
            if (!event.held) player.executeCommand(PlayerCommand::PREV_TRACK);
            break;
        case Button::RIGHT:
            player.executeCommand(PlayerCommand::NEXT_TRACK);
            break;
        case Button::ENTER:
            if (event.held) open(PageType::MENU);
            else if (player.getState() == PlayerState::PLAYING) player.executeCommand(PlayerCommand::PAUSE);
            else player.executeCommand(PlayerCommand::PLAY);
            break;
        case Button::NONE:
            break;
    }
}

// Long lists scroll faster when the button is held. They stop at the ends
// while scrolling, and wrap around with a new press.
void UserInterface::moveSelection(ListState& list, int count, const InputEvent& event) {
    if (count == 0) return;
    const int step = event.repeats > 30 ? 10 : event.repeats > 10 ? 3 : 1;
    int selected = list.selected + (event.button == Button::DOWN ? step : -step);
    if (event.repeats == 0) selected = (selected + count) % count;
    list.selected = constrain(selected, 0, count - 1);
}

void UserInterface::confirm() {
    // A copy: opening another page moves the others in memory
    const Page page = pages.back();
    const int selected = page.state.selected;
    if (page.type == PageType::BLUETOOTH) {
        confirmBluetooth(selected);
        return;
    }
    if (selected >= itemCount(page)) {
        // The card may have been inserted now
        if (lists.library.count() == 0) loadLibrary();
        return;
    }
    switch (page.type) {
        case PageType::MENU:
            switch (selected) {
                case MENU_ARTISTS:   open(PageType::ARTISTS); break;
                case MENU_ALBUMS:    open(PageType::ALBUMS); break;
                case MENU_SONGS:     openTracks({ListId::SONGS, 0}); break;
                case MENU_PLAYLISTS: open(PageType::PLAYLISTS); break;
                case MENU_SHUFFLE:   player.setShuffle(!player.isShuffled()); break;
                case MENU_FAVORITE:  toggleFavorite(player.getCurrentTrackIndex()); break;
                case MENU_BLUETOOTH: open(PageType::BLUETOOTH); break;
            }
            break;
        case PageType::ARTISTS:
            openArtist(selected);
            break;
        case PageType::ALBUMS:
            openTracks({ListId::ALBUM, lists.catalog.albumByName(selected)});
            break;
        case PageType::PLAYLISTS:
            openTracks({ListId::PLAYLIST, selected});
            break;
        case PageType::ARTIST:
            if (selected == 0) openTracks(page.list);
            else openTracks({ListId::ALBUM, lists.catalog.albumOf(page.list.index, selected - 1)});
            break;
        case PageType::TRACKS:
            play(page.list, selected);
            break;
        case PageType::OPTIONS:
            confirmOption(page);
            break;
        case PageType::BLUETOOTH:
            break;
    }
}

void UserInterface::confirmBluetooth(int selected) {
    if (bluetooth.isConnected() || bluetooth.isConnecting()) {
        bluetooth.disconnect();  // or cancel
    } else if (selected < (int)devices.size()) {
        bluetooth.connect(devices[selected]);
    }
}

void UserInterface::confirmOption(const Page& page) {
    switch (page.state.selected) {
        case OPTION_PLAY: {
            // It may have just been removed from the favorites
            const int position = lists.find(page.list, page.track);
            const ListId songs = {ListId::SONGS, 0};
            if (position >= 0) play(page.list, position);
            else play(songs, lists.find(songs, page.track));
            break;
        }
        case OPTION_FAVORITE:
            toggleFavorite(page.track);
            break;
        case OPTION_ALBUM:
            goBack();
            openTracks({ListId::ALBUM, lists.catalog.findAlbum(page.track)});
            break;
        case OPTION_ARTIST:
            goBack();
            openArtist(lists.catalog.findArtist(page.track));
            break;
    }
}

void UserInterface::play(ListId list, int position) {
    if (player.play(list, position)) goHome();
}

void UserInterface::toggleFavorite(int track) {
    lists.playlists.setFavorite(track, !lists.playlists.isFavorite(track));
}

// --- Pages ---

void UserInterface::open(PageType type, ListId list, int track) {
    // From the options of a song one can go on forever
    if (pages.size() >= MAX_PAGES) pages.erase(pages.begin() + 1);
    pages.push_back({type, list, track, ListState()});
}

// Starts from the song being played, if it is there
void UserInterface::openTracks(ListId list) {
    open(PageType::TRACKS, list);
    pages.back().state.selected = max(0, lists.find(list, player.getCurrentTrackIndex()));
}

void UserInterface::openArtist(int artist) {
    const ListId list = {ListId::ARTIST, artist};
    if (lists.catalog.artistAlbumCount(artist) == 1) openTracks(list);
    else open(PageType::ARTIST, list);
}

int UserInterface::itemCount(const Page& page) {
    switch (page.type) {
        case PageType::MENU:      return MENU_COUNT;
        case PageType::ARTISTS:   return lists.catalog.artistCount();
        case PageType::ALBUMS:    return lists.catalog.albumCount();
        case PageType::PLAYLISTS: return lists.playlists.count();
        case PageType::ARTIST:    return 1 + lists.catalog.artistAlbumCount(page.list.index);
        case PageType::TRACKS:    return lists.tracks(page.list).count;
        case PageType::OPTIONS:   return OPTION_COUNT;
        case PageType::BLUETOOTH: return devices.size();
    }
    return 0;
}

const char* UserInterface::itemText(const Page& page, int item) {
    switch (page.type) {
        case PageType::MENU:
            switch (item) {
                case MENU_ARTISTS:   return "Artists";
                case MENU_ALBUMS:    return "Albums";
                case MENU_SONGS:     return "Songs";
                case MENU_PLAYLISTS: return "Playlists";
                case MENU_SHUFFLE:   return player.isShuffled() ? "Shuffle: on" : "Shuffle: off";
                case MENU_FAVORITE:  return lists.playlists.isFavorite(player.getCurrentTrackIndex())
                                                ? "Remove from Favorites" : "Add to Favorites";
                case MENU_BLUETOOTH: return "Bluetooth";
            }
            break;
        case PageType::ARTISTS:   return lists.catalog.artistName(item);
        case PageType::ALBUMS:    return lists.catalog.albumName(lists.catalog.albumByName(item));
        case PageType::PLAYLISTS: return lists.playlists.name(item);
        case PageType::ARTIST:
            return item == 0 ? "All the songs" : lists.catalog.albumName(lists.catalog.albumOf(page.list.index, item - 1));
        case PageType::TRACKS:    return lists.library.title(lists.tracks(page.list)[item]);
        case PageType::OPTIONS:
            switch (item) {
                case OPTION_PLAY:     return "Play";
                case OPTION_FAVORITE: return lists.playlists.isFavorite(page.track) ? "Remove from Favorites"
                                                                                    : "Add to Favorites";
                case OPTION_ALBUM:    return "Go to the album";
                case OPTION_ARTIST:   return "Go to the artist";
            }
            break;
        case PageType::BLUETOOTH: return devices[item].name;
    }
    return "";
}

// --- Drawing ---

void UserInterface::draw() {
    if (isHome()) drawHome();
    else drawPage(pages.back());
}

void UserInterface::drawPage(Page& page) {
    const char* header = "";
    const char* empty = "No music found.\nENTER: read SD again";
    int playing = -1;
    switch (page.type) {
        case PageType::MENU:      header = "Menu"; break;
        case PageType::ARTISTS:   header = "Artists"; break;
        case PageType::ALBUMS:    header = "Albums"; break;
        case PageType::PLAYLISTS: header = "Playlists"; break;
        case PageType::ARTIST:    header = lists.name(page.list); break;
        case PageType::TRACKS:
            header = lists.name(page.list);
            playing = lists.find(page.list, player.getCurrentTrackIndex());
            if (page.list.type == ListId::PLAYLIST) {
                empty = page.list.index == 0 ? "Hold ENTER on a song\nto add it here" : "No song of this list\nis on the card";
            }
            break;
        case PageType::OPTIONS:   header = lists.library.title(page.track); break;
        case PageType::BLUETOOTH:
            if (bluetooth.isConnecting()) {
                display.drawPrompt("Bluetooth", "Connecting to:", bluetooth.getPeerName(), "Cancel");
                return;
            }
            if (bluetooth.isConnected()) {
                display.drawPrompt("Bluetooth", "Connected to:", bluetooth.getPeerName(), "Disconnect");
                return;
            }
            devices = bluetooth.getDevices();
            header = "Bluetooth";
            empty = "Looking for speakers...";
            break;
    }
    display.drawList(header, page.state, itemCount(page), [&](int i) { return itemText(page, i); }, empty, playing);
}

void UserInterface::drawHome() {
    const int track = player.getCurrentTrackIndex();
    const uint32_t now = millis();
    NowPlaying view;
    view.state = player.getState();
    // While the music plays, where it comes from. Otherwise why it does not
    // play, and how to reach the menu.
    view.only_header = view.state != PlayerState::PLAYING && now / HINT_INTERVAL_MS % 2;
    if (view.only_header) view.header = "Hold ENTER: menu";
    else if (view.state == PlayerState::PLAYING) view.header = lists.name(player.getList());
    else if (bluetooth.isConnecting()) view.header = "Connecting...";
    else if (!bluetooth.isConnected()) view.header = "No speaker";
    else view.header = "Paused";
    view.position = player.getQueuePosition();
    view.count = player.getQueue().count();
    view.track = track;
    view.title = lists.library.title(track);
    view.artist = lists.library.artist(track);
    view.album = lists.library.album(track);
    view.position_s = player.getPositionMs() / 1000;
    view.duration_s = lists.library.durationMs(track) / 1000;
    view.shuffled = player.isShuffled();
    view.favorite = lists.playlists.isFavorite(track);
    view.volume = volume_shown_ms && now - volume_shown_ms < VOLUME_BAR_MS ? shown_volume * 100 / 127 : -1;
    display.drawNowPlaying(view);
}
