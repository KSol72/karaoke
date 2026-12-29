#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Downloads a piece of a file. One at a time, starting another one cancels it.
// This is separate because Visual C++ 2022 crashes when it optimizes the code
// behind it, so this file is compiled without optimizations.

namespace karaoke::download {
    struct Piece {
        bool ok = false;        // got exactly the bytes that were asked for
        std::string problem;    // for the log
        std::vector<uint8_t> data;
    };

    // `progress` gets the number of bytes so far, on any thread. `done` is
    // called on the main thread, and never after cancel().
    void start(std::string const& url, uint64_t from, uint64_t count,
        std::function<void(uint64_t)> progress, std::function<void(Piece)> done);
    void cancel();
}
