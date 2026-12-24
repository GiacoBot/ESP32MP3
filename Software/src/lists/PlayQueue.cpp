#include "PlayQueue.h"

#include <algorithm>

void PlayQueue::set(const TrackSpan& tracks) {
    tracks_.assign(tracks.data, tracks.data + tracks.count);
    order_.resize(tracks.count);
    for (int i = 0; i < tracks.count; i++) order_[i] = i;
}

int PlayQueue::track(int position) const {
    return position >= 0 && position < count() ? tracks_[order_[position]] : -1;
}

int PlayQueue::step(int position, int direction) const {
    if (count() == 0) return -1;
    return (position + direction + count()) % count();
}

void PlayQueue::shuffle(bool on, int& current, int& next, uint32_t (*random)()) {
    if (current < 0 || current >= count()) return;
    const int current_item = order_[current];
    const int next_item = next >= 0 ? order_[next] : -1;
    for (int i = 0; i < count(); i++) order_[i] = i;
    if (!on) {
        current = current_item;
        next = next_item;
        return;
    }
    for (int i = count() - 1; i > 0; i--) std::swap(order_[i], order_[random() % (i + 1)]);
    // The current track opens the new order, and what follows it is not changed
    std::iter_swap(order_.begin(), std::find(order_.begin(), order_.end(), current_item));
    current = 0;
    if (next_item == current_item) {
        next = 0;
    } else if (next_item >= 0) {
        std::iter_swap(order_.begin() + 1, std::find(order_.begin(), order_.end(), next_item));
        next = 1;
    }
}
