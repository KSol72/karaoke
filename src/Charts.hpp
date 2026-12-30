#pragma once

#include "core/Judge.hpp"
#include "core/LyricScanner.hpp"

#include <Geode/binding/GJGameLevel.hpp>

#include <optional>
#include <vector>

// Lyric files, one per level: <level ID>.json
// They come with the mod, or from the "charts" folder in the mod's config
// folder. The config folder wins, so lyrics can be fixed without a new version.
// Songs that were scanned are in the "songs" folder in the mod's save folder,
// one per song: <song ID>.json. They work for every level with that song.

namespace karaoke {
    // IDs of all levels that have lyrics.
    std::vector<int> chartIDs();

    // Quick check, used for the button on the level page.
    bool hasChart(GJGameLevel* level);

    // Empty if there are no lyrics, or if they are for a different song.
    std::optional<Chart> loadChart(GJGameLevel* level);

    // Whether the player allowed the mod to use the microphone.
    bool mayListen();

    // Turned on for every level with its own lyrics, until the player turns it
    // off. Scanned songs are only on for levels where the player turned it on.
    bool isTurnedOn(GJGameLevel* level);
    // Turned on, and allowed to use the microphone.
    bool isEnabled(GJGameLevel* level);
    void setEnabled(GJGameLevel* level, bool enabled);

    // What a scan found out about the song of this level.
    enum class SongState { Unknown, Lyrics, NoLyrics, NotEnglish };
    SongState songState(GJGameLevel* level);
    // `online` is whether the lyrics are from the internet.
    bool saveScan(int songID, std::string const& title, ScanResult const& result, bool online);

    // What settings and scores of a level are saved under. This is the ID, or
    // minus the song ID for levels that do not have one.
    int levelKey(GJGameLevel* level);
    void setEnabledFor(int levelKey, bool enabled);
    // Puts a scanned level in the list of karaoke levels.
    void rememberLevel(int levelKey);

    float bestAccuracy(int levelID);
    // Returns true if this is a new best.
    bool saveAccuracy(int levelID, float accuracy);
}
