#ifndef PLAY_QUEUE_H
#define PLAY_QUEUE_H

#include <stdint.h>

#include <vector>

#include "Catalog.h"

// The tracks being played and their order. A position is a place in this
// order: the same track can be in the queue more than once.
class PlayQueue {
public:
    void set(const TrackSpan& tracks);

    int count() const { return order_.size(); }
    // Index in the library, -1 if the position is not valid
    int track(int position) const;
    // The position before (-1) or after (1). The queue is a ring. -1 if empty.
    int step(int position, int direction) const;

    // Mixes the tracks once, so that each plays one time before starting
    // again, or puts them back in order. The current position and the one
    // already chosen to be the next (-1 = none) are updated.
    void shuffle(bool on, int& current, int& next, uint32_t (*random)());

private:
    std::vector<int> tracks_;
    std::vector<int> order_;  // positions in tracks_
};

#endif  // PLAY_QUEUE_H
