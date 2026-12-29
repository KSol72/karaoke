#pragma once

#include "core/LyricMatch.hpp"

#include <functional>
#include <string>
#include <vector>

// Looks for lyrics on LRCLIB (lrclib.net), a free and open lyrics database.
// Only the name and the artist of the song are sent there.
// Compiled without optimizations, for the same reason as Download.cpp.

namespace karaoke::online {
    struct Answer {
        bool reached = false;   // false if there was no internet
        std::vector<OnlineLyrics> lyrics;
    };

    // One at a time. `done` is called on the main thread, and never after cancel().
    void search(std::string const& title, std::string const& artist, std::function<void(Answer)> done);
    void cancel();
}
