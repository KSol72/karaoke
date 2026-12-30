#pragma once

#include <Geode/utils/function.hpp>

// Work that takes too long for the main thread. It runs on Geode's own background
// threads, and is counted, so the game never closes while some of it still runs.

namespace karaoke::background {
    // To get a result back, end the work with geode::queueInMainThread.
    void run(geode::Function<void()> work);

    // Waits until all of it is over, but not longer than this many seconds.
    // False if something is still running then.
    bool wait(double seconds);
}
