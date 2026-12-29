#pragma once

#include <Geode/binding/GJGameLevel.hpp>

#include <string>

// Makes lyrics for the song of a level, on the player's own computer. If there
// are lyrics online, they are used to correct what was heard.
// The speech model it needs is downloaded once, before the first scan.
// One song at a time. Everything in here is for the main thread.

namespace karaoke::scan {
    enum class Stage { Idle, Downloading, Checking, Preparing, Listening, Searching, Done, Failed };

    struct Status {
        Stage stage = Stage::Idle;
        float progress = 0;     // of this stage, 0 to 1
        int songID = 0;         // stays set after it is done
        bool paused = false;
        std::string message;    // for Done and Failed
        double secondsLeft = 0; // 0 when not known yet
    };

    bool modelReady();
    int modelMegabytes();

    Status status();
    bool busy();

    // Asks nothing. Only call this when the player agreed to the download.
    void start(GJGameLevel* level);
    void cancel();

    // Scanning takes most of the processor, so it waits during levels.
    void setPaused(bool paused);

    // Why this level can not be scanned, or empty if it can.
    std::string problemWith(GJGameLevel* level);
}
