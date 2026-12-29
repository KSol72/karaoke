#pragma once

#include "LyricScanner.hpp"

#include <string>
#include <utility>
#include <vector>

// Compares lyrics from the internet with what was heard in the song. Many songs
// have the same name, so the name alone is never enough to use them.
// No Geometry Dash or Geode code in here.

namespace karaoke {
    struct OnlineLyrics {
        std::string title;
        std::string artist;
        double duration = 0;    // seconds
        std::string plain;      // one line per line
        std::string synced;     // the same with a time in front: [01:23.45]
    };

    struct OnlineMatch {
        bool found = false;
        size_t which = 0;       // of the candidates
        double share = 0;       // how much of what was heard is in the lyrics, 0 to 1
        int corrected = 0;      // words that were heard wrong
        int added = 0;          // lines that were not heard, but have a time online
        std::vector<Line> lines;
    };

    // The lines have the text from the internet with the times from the song.
    // `length` is how long the song is, in seconds.
    OnlineMatch matchOnline(ScanResult const& scan, double length, std::vector<OnlineLyrics> const& candidates);

    // What to search for, best first. The first of a pair is the title, the second
    // the artist. The artist is empty when the title should be searched everywhere.
    std::vector<std::pair<std::string, std::string>> searchesFor(std::string const& title, std::string const& artist);
}
