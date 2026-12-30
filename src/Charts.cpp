#include "Charts.hpp"

#include <Geode/Geode.hpp>

#include <asp/fs/fs.hpp>

#include <algorithm>
#include <set>

using namespace geode::prelude;

namespace karaoke {
    namespace {
        // Copies of a level keep the ID of the original.
        std::vector<int> idsOf(GJGameLevel* level) {
            std::vector<int> out;
            if (!level) return out;
            if (int id = level->m_levelID.value()) out.push_back(id);
            if (int id = level->m_originalLevel.value()) out.push_back(id);
            return out;
        }

        std::vector<asp::fs::Path> folders() {
            auto mod = Mod::get();
            return { mod->getConfigDir().join("charts"), mod->getResourcesDir() };
        }

        // Raise this when the scanner gets much better, to scan songs again.
        constexpr int kScanVersion = 3;

        asp::fs::Path songFile(int songID) {
            return Mod::get()->getSaveDir().join("songs").join(fmt::format("{}.json", songID));
        }

        // Some mods replace songs. The lyrics are only for the file they are from.
        int64_t songSize(int songID) {
            std::string path = MusicDownloadManager::sharedState()->pathForSong(songID);
            return (int64_t)asp::fs::fileSize(path).unwrapOr(0);
        }

        std::optional<matjson::Value> readScan(int songID) {
            if (songID <= 0 || !songFile(songID).exists()) return std::nullopt;
            auto json = file::readJson(songFile(songID));
            if (!json || json.unwrap()["scan"].asInt().unwrapOr(0) != kScanVersion) return std::nullopt;
            auto size = songSize(songID);
            if (size && json.unwrap()["bytes"].asInt().unwrapOr(0) != size) return std::nullopt;
            return std::move(json).unwrap();
        }

        std::optional<asp::fs::Path> findFile(GJGameLevel* level, int* levelID = nullptr) {
            for (int id : idsOf(level)) {
                for (auto& folder : folders()) {
                    auto file = folder.join(fmt::format("{}.json", id));
                    if (file.exists()) {
                        if (levelID) *levelID = id;
                        return file;
                    }
                }
            }
            return std::nullopt;
        }
    }

    std::vector<int> chartIDs() {
        std::set<int> ids;
        for (auto& folder : folders()) {
            auto files = file::readDirectory(folder);
            if (!files) continue; // the config folder is optional
            for (auto& file : files.unwrap()) {
                if (!file.string().ends_with(".json")) continue;
                // Only names that are a number, there are other files in there.
                auto id = numFromString<int>(file.stem().value_or(""));
                if (id.isOk() && id.unwrap() > 0) ids.insert(id.unwrap());
            }
        }
        for (int id : Mod::get()->getSavedValue<std::vector<int>>("scanned-levels")) ids.insert(id);
        return { ids.begin(), ids.end() };
    }

    bool hasChart(GJGameLevel* level) { return findFile(level) || songState(level) == SongState::Lyrics; }

    std::optional<Chart> loadChart(GJGameLevel* level) {
        int id = 0;
        matjson::Value json;
        if (auto file = findFile(level, &id)) {
            auto read = file::readJson(*file);
            if (!read) {
                log::error("Could not read the lyrics for {}: {}", id, read.unwrapErr());
                return std::nullopt;
            }
            json = std::move(read).unwrap();
        }
        else {
            auto scan = readScan(level->m_songID);
            if (!scan) return std::nullopt;
            json = std::move(*scan);
            id = levelKey(level);
        }

        Chart chart;
        chart.levelID = id;
        chart.songID = json["song"].asInt().unwrapOr(0);
        chart.title = json["title"].asString().unwrapOr("");
        double offset = json["offset"].asDouble().unwrapOr(0.0);
        auto const checked = json["checked"]; // only in scanned songs
        for (auto& line : json["lines"]) {
            auto& out = chart.lines.emplace_back();
            out.checked = checked[chart.lines.size() - 1].asBool().unwrapOr(false);
            for (auto& word : line) {
                Word w;
                w.text = word[0].asString().unwrapOr("");
                // The game's fonts only have the straight one.
                utils::string::replaceIP(w.text, "\xE2\x80\x99", "'");
                w.start = word[1].asDouble().unwrapOr(0.0) + offset;
                w.end = word[2].asDouble().unwrapOr(0.0) + offset;
                if (word.size() > 4) {
                    w.early = word[3].asDouble().unwrapOr(0.0);
                    w.late = word[4].asDouble().unwrapOr(0.0);
                }
                out.words.push_back(std::move(w));
            }
        }
        chart.prepare();
        if (chart.lines.empty()) {
            log::error("The lyrics for {} are empty", id);
            return std::nullopt;
        }
        if (chart.songID && chart.songID != level->m_songID) {
            log::warn("The lyrics for {} are for song {}, but the level uses {}", id, chart.songID, level->m_songID);
            return std::nullopt;
        }
        return chart;
    }

    bool mayListen() { return Mod::get()->getSettingValue<bool>("use-microphone"); }

    bool isEnabled(GJGameLevel* level) { return mayListen() && isTurnedOn(level); }

    bool isTurnedOn(GJGameLevel* level) {
        int id = 0;
        bool own = findFile(level, &id).has_value();
        if (!own) id = levelKey(level);
        return Mod::get()->getSavedValue<bool>(fmt::format("enabled-{}", id), own);
    }

    void setEnabled(GJGameLevel* level, bool enabled) {
        int id = 0;
        if (!findFile(level, &id)) id = levelKey(level);
        setEnabledFor(id, enabled);
        if (enabled) rememberLevel(id);
    }

    void setEnabledFor(int key, bool enabled) { Mod::get()->setSavedValue(fmt::format("enabled-{}", key), enabled); }

    int levelKey(GJGameLevel* level) {
        auto ids = idsOf(level);
        return ids.empty() ? -level->m_songID : ids.front();
    }

    void rememberLevel(int key) {
        if (key <= 0) return;
        auto known = Mod::get()->getSavedValue<std::vector<int>>("scanned-levels");
        if (std::find(known.begin(), known.end(), key) != known.end()) return;
        known.push_back(key);
        Mod::get()->setSavedValue("scanned-levels", known);
    }

    SongState songState(GJGameLevel* level) {
        auto scan = level ? readScan(level->m_songID) : std::nullopt;
        if (!scan) return SongState::Unknown;
        auto result = (*scan)["result"].asString().unwrapOr("");
        return result == "lyrics" ? SongState::Lyrics : result == "not-english" ? SongState::NotEnglish : SongState::NoLyrics;
    }

    bool saveScan(int songID, std::string const& title, ScanResult const& result, bool online) {
        auto lines = matjson::Value::array(), checked = matjson::Value::array();
        for (auto& line : result.lines) {
            auto words = matjson::Value::array();
            for (auto& word : line.words) {
                auto entry = matjson::Value::array();
                entry.push(word.text);
                entry.push(word.start);
                entry.push(word.end);
                if (word.early + word.late > 0) {
                    entry.push(word.early);
                    entry.push(word.late);
                }
                words.push(std::move(entry));
            }
            lines.push(std::move(words));
            checked.push(line.checked);
        }
        using Verdict = ScanResult::Verdict;
        auto json = matjson::makeObject({
            { "scan", kScanVersion },
            { "song", songID },
            { "bytes", songSize(songID) },
            { "title", title },
            { "result", result.verdict == Verdict::Lyrics ? "lyrics" : result.verdict == Verdict::NotEnglish ? "not-english" : "none" },
            { "online", online },
            { "lines", std::move(lines) },
            { "checked", std::move(checked) },
        });
        if (auto made = file::createDirectoryAll(Mod::get()->getSaveDir().join("songs")); !made) return false;
        return file::writeString(songFile(songID), json.dump(matjson::NO_INDENTATION)).isOk();
    }

    float bestAccuracy(int levelID) {
        return Mod::get()->getSavedValue<float>(fmt::format("best-{}", levelID), 0.f);
    }

    bool saveAccuracy(int levelID, float accuracy) {
        if (accuracy <= bestAccuracy(levelID)) return false;
        Mod::get()->setSavedValue(fmt::format("best-{}", levelID), accuracy);
        return true;
    }
}
