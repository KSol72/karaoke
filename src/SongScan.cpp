#include "SongScan.hpp"

#include "Charts.hpp"
#include "Download.hpp"
#include "Online.hpp"
#include "core/LyricMatch.hpp"
#include "core/LyricScanner.hpp"

#include <Geode/Geode.hpp>
#include <Geode/utils/crypto.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <thread>

using namespace geode::prelude;

namespace karaoke::scan {
    namespace {
        // Pinned to one exact file, so an update over there can not change it.
        constexpr char const* kModelName = "ggml-large-v3-turbo-q5_0.bin";
        constexpr char const* kModelURL = "https://huggingface.co/ggerganov/whisper.cpp/resolve/5359861c739e955e79d9a303bcbc70fb988958b1/ggml-large-v3-turbo-q5_0.bin";
        constexpr char const* kModelHash = "394221709cd5ad1f40c46e6031ca61bce88931e6e088c188294c6d5a55ffa7e2";
        constexpr uint64_t kModelSize = 574041195;
        // In parts, so it can continue where it stopped and never needs the
        // whole file in memory.
        constexpr uint64_t kPart = 32ull * 1024 * 1024;

        double now() {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        std::filesystem::path toStd(std::string const& utf8) {
            return std::filesystem::path(reinterpret_cast<char8_t const*>(utf8.c_str()));
        }

        // Shared with the scanning thread, which may outlive a cancelled job.
        struct Shared {
            std::atomic<bool> cancel = false;
            std::atomic<float> progress = 0;
            std::atomic<Stage> stage = Stage::Idle;
            // The thread may still set a stage right after it was cancelled.
            Stage now() const { return cancel ? Stage::Idle : stage.load(); }
        };

        struct Job {
            std::shared_ptr<Shared> shared = std::make_shared<Shared>();
            int songID = 0;
            int levelKey = 0;
            std::string title;
            std::string artist;
            std::string songPath;
            std::string message;
            double listeningSince = 0;
            int failures = 0;
            // The search and the scan run at the same time. Whichever is done
            // first waits in here for the other one.
            bool searching = false;
            online::Answer answer;
            std::optional<ScanResult> heard;
            double length = 0;  // of the song, in seconds
        };

        // Never destroyed, because the thread can still run when the game closes.
        Job& job() {
            static auto& instance = *new Job();
            return instance;
        }

        std::atomic<bool>& paused() {
            static auto& instance = *new std::atomic<bool>(false);
            return instance;
        }

        std::string modelPath() {
            return Mod::get()->getSaveDir().join("model").join(kModelName).string();
        }

        std::string partPath() { return modelPath() + ".part"; }

        // A broken graphics driver can take the whole game down, which nothing in
        // here can stop. So this file says that a scan is using the card, with how
        // many before it never finished. After two the card is left alone.
        std::string guardPath() {
            return Mod::get()->getSaveDir().join("card-crashes.txt").string();
        }

        int cardCrashes() {
            int count = 0;
            std::ifstream(toStd(guardPath())) >> count;
            return count;
        }

        void setCardCrashes(int count) {
            std::error_code error;
            if (count > 0) std::ofstream(toStd(guardPath())) << count;
            else std::filesystem::remove(toStd(guardPath()), error);
        }

        bool mayUseCard() {
            return Mod::get()->getSettingValue<bool>("graphics-card") && cardCrashes() < 2;
        }

        void end(Stage stage, std::string message) {
            auto& j = job();
            j.message = std::move(message);
            j.shared->stage = stage;
        }

        void fail(std::string message) {
            log::warn("Scan of song {} stopped: {}", job().songID, message);
            Notification::create(message, NotificationIcon::Error)->show();
            end(Stage::Failed, std::move(message));
        }

        // The whole song as 16 kHz mono. Uses the game's own decoder, so the
        // times are the same as the ones the game counts in.
        std::vector<float> decode(FMOD::System* system, std::string const& path, std::atomic<bool> const& cancel) {
            FMOD::Sound* sound = nullptr;
            // Reading the file in bigger pieces makes this over ten times faster.
            FMOD_CREATESOUNDEXINFO info{};
            info.cbsize = sizeof(info);
            info.filebuffersize = 1 << 20;
            if (!system || system->createSound(path.c_str(), FMOD_CREATESTREAM | FMOD_OPENONLY | FMOD_ACCURATETIME, &info, &sound) != FMOD_OK) return {};
            FMOD_SOUND_FORMAT format = FMOD_SOUND_FORMAT_NONE;
            int channels = 0;
            float rate = 0;
            sound->getFormat(nullptr, &format, &channels, nullptr);
            sound->getDefaults(&rate, nullptr);
            sound->seekData(0); // opening it already moved it a bit
            std::vector<float> mono;
            size_t const size = format == FMOD_SOUND_FORMAT_PCM16 ? 2 : format == FMOD_SOUND_FORMAT_PCMFLOAT ? 4 : 0;
            if (size && channels > 0 && rate > 0) {
                std::vector<char> chunk(size * (size_t)channels * 16384);
                while (!cancel) {
                    unsigned int read = 0;
                    auto result = sound->readData(chunk.data(), (unsigned int)chunk.size(), &read);
                    size_t frames = read / (size * (size_t)channels);
                    for (size_t f = 0; f < frames; f++) {
                        float sum = 0;
                        for (int c = 0; c < channels; c++) {
                            size_t at = f * (size_t)channels + (size_t)c;
                            sum += size == 2 ? reinterpret_cast<int16_t const*>(chunk.data())[at] / 32768.f : reinterpret_cast<float const*>(chunk.data())[at];
                        }
                        mono.push_back(sum / (float)channels);
                    }
                    if (result != FMOD_OK || read == 0) break;
                }
            }
            sound->release();
            if (mono.empty()) return {};
            return toScanFormat(mono.data(), mono.size(), 1, rate);
        }

        void finish(ScanResult result, bool online) {
            auto& j = job();
            using Verdict = ScanResult::Verdict;
            log::info("Scanned song {}: {} lines, {:.0f}% certain, {} words dropped", j.songID, result.lines.size(), result.confidence * 100, result.dropped);
            if (!saveScan(j.songID, j.title, result, online)) return fail("The lyrics could not be saved");
            switch (result.verdict) {
                case Verdict::Lyrics: {
                    size_t words = 0;
                    for (auto& line : result.lines) words += line.words.size();
                    setEnabledFor(j.levelKey, true);
                    rememberLevel(j.levelKey);
                    end(Stage::Done, fmt::format("Karaoke is on! Found {} lines with {} words.\n{}", result.lines.size(), words,
                        online ? "The lyrics were checked with LRCLIB." : "They could not be checked online, so there may be\nmistakes, and you get more leeway when singing."));
                    Notification::create(fmt::format("Lyrics ready for {}", j.title), NotificationIcon::Success)->show();
                    break;
                }
                case Verdict::NotEnglish:
                    end(Stage::Done, "This song is not in English.\nOnly English songs work for now.");
                    Notification::create(fmt::format("{} is not in English", j.title), NotificationIcon::Info)->show();
                    break;
                default:
                    end(Stage::Done, "No English lyrics were found in this song.");
                    Notification::create(fmt::format("No lyrics in {}", j.title), NotificationIcon::Info)->show();
                    break;
            }
        }

        // Once both the scan and the search are done.
        void combine() {
            auto& j = job();
            if (!j.heard || j.searching) return;
            auto result = std::move(*j.heard);
            j.heard.reset();
            using Verdict = ScanResult::Verdict;
            if (j.answer.lyrics.empty() || result.verdict == Verdict::NotEnglish) return finish(std::move(result), false);
            std::thread([shared = j.shared, result = std::move(result), lyrics = std::move(j.answer.lyrics), length = j.length]() mutable {
                auto match = matchOnline(result, length, lyrics);
                auto by = match.found ? fmt::format("{} - {}", lyrics[match.which].artist, lyrics[match.which].title) : std::string("none");
                log::info("Lyrics online: {} candidates, best has {:.0f}% of the words, using {}, {} words corrected, {} lines added", lyrics.size(), match.share * 100, by, match.corrected, match.added);
                // Real lyrics can also save a scan that was not sure enough.
                bool const use = match.found && match.lines.size() >= 3;
                if (use) {
                    result.lines = std::move(match.lines);
                    result.verdict = Verdict::Lyrics;
                }
                queueInMainThread([shared, result = std::move(result), use]() mutable {
                    if (shared == job().shared && !shared->cancel) finish(std::move(result), use);
                });
            }).detach();
        }

        void scanned(std::shared_ptr<Shared> const& shared, ScanResult result, double length) {
            auto& j = job();
            // Cancelled, or cancelled and already doing the next one.
            if (shared != j.shared || shared->cancel) return;
            using Verdict = ScanResult::Verdict;
            if (result.verdict == Verdict::Failed || result.verdict == Verdict::Cancelled) return fail(result.error.empty() ? "The song could not be scanned" : result.error);
            j.heard = std::move(result);
            j.length = length;
            shared->progress = 1;
            shared->stage = Stage::Searching;
            combine();
        }

        void search() {
            auto& j = job();
            j.answer = {};
            j.heard.reset();
            j.searching = Mod::get()->getSettingValue<bool>("online-lyrics");
            if (!j.searching) return;
            online::search(j.title, j.artist, [shared = j.shared](online::Answer answer) {
                auto& j = job();
                if (shared != j.shared || shared->cancel) return;
                if (!answer.reached) log::warn("The lyrics database could not be reached");
                j.answer = std::move(answer);
                j.searching = false;
                combine();
            });
        }

        void listen() {
            search();
            auto& j = job();
            j.shared->progress = 0;
            j.shared->stage = Stage::Preparing;
            bool card = mayUseCard();
            std::thread([shared = j.shared, song = j.songPath, model = modelPath(), system = FMODAudioEngine::get()->m_system, card] {
                double since = now();
                ScanResult result;
                LyricScanner scanner;
                auto audio = decode(system, song, shared->cancel);
                if (audio.empty()) result.error = "The song file could not be read";
                else if (!shared->cancel) {
                    int crashes = card ? cardCrashes() : 0;
                    if (card) setCardCrashes(crashes + 1);
                    if (scanner.load(model, result.error, card)) {
                        shared->stage = Stage::Listening;
                        LyricScanner::Options options;
                        // Leaves the other half for the game.
                        options.threads = std::clamp((int)std::thread::hardware_concurrency() / 2, 2, 12);
                        options.progress = [&](float value) { shared->progress = value; };
                        options.cancel = &shared->cancel;
                        options.pause = &paused();
                        result = scanner.scan(audio, options);
                    }
                    if (card) setCardCrashes(0);
                    log::info("Scan took {:.1f}s on {}", now() - since, scanner.card().empty() ? "the processor" : scanner.card());
                }
                queueInMainThread([shared, result = std::move(result), length = (double)audio.size() / 16000]() mutable { scanned(shared, std::move(result), length); });
            }).detach();
        }

        void check() {
            auto& j = job();
            j.shared->progress = 0;
            j.shared->stage = Stage::Checking;
            std::thread([shared = j.shared, part = partPath(), model = modelPath()] {
                auto hash = geode::sha256File(part);
                bool good = hash.isOk() && hash.unwrap().toString() == kModelHash;
                std::error_code error;
                if (good) std::filesystem::rename(toStd(part), toStd(model), error);
                else std::filesystem::remove(toStd(part), error);
                queueInMainThread([shared, good, error] {
                    if (shared != job().shared || shared->cancel) return;
                    if (!good) return fail("The download was damaged. Please try again.");
                    if (error) return fail("The speech model could not be saved");
                    listen();
                });
            }).detach();
        }

        void fetch();

        void received(download::Piece piece) {
            auto& j = job();
            if (!piece.ok) {
                log::warn("Model download failed: {}", piece.problem);
                // What is already there is kept, so trying again continues.
                if (++j.failures < 4) return fetch();
                return fail("The download failed. Check your internet and try again.");
            }
            j.failures = 0;
            std::thread([shared = j.shared, data = std::move(piece.data), part = partPath()] {
                std::ofstream file(toStd(part), std::ios::binary | std::ios::app);
                file.write(reinterpret_cast<char const*>(data.data()), (std::streamsize)data.size());
                file.close();
                bool good = file.good();
                queueInMainThread([shared, good] {
                    if (shared != job().shared || shared->cancel) return;
                    if (!good) return fail("The speech model could not be saved. Is your disk full?");
                    fetch();
                });
            }).detach();
        }

        void fetch() {
            auto& j = job();
            std::error_code error;
            uint64_t have = std::filesystem::file_size(toStd(partPath()), error);
            if (error) have = 0;
            if (have > kModelSize) {
                std::filesystem::remove(toStd(partPath()), error);
                have = 0;
            }
            if (have == kModelSize) return check();

            j.shared->stage = Stage::Downloading;
            j.shared->progress = (float)((double)have / kModelSize);
            uint64_t count = std::min(kPart, kModelSize - have);
            download::start(kModelURL, have, count, [shared = j.shared, have](uint64_t got) {
                shared->progress = (float)((double)(have + got) / kModelSize);
            }, received);
        }
    }

    bool modelReady() {
        std::error_code error;
        return std::filesystem::file_size(toStd(modelPath()), error) == kModelSize && !error;
    }

    int modelMegabytes() { return (int)(kModelSize / 1024 / 1024); }

    Status status() {
        auto& j = job();
        Status out;
        out.stage = j.shared->now();
        out.progress = std::clamp(j.shared->progress.load(), 0.f, 1.f);
        out.songID = j.songID;
        out.paused = paused();
        out.message = j.message;
        if (out.stage != Stage::Listening) j.listeningSince = 0;
        else if (j.listeningSince == 0) j.listeningSince = now();
        else if (out.progress > 0.08f && !out.paused) out.secondsLeft = (now() - j.listeningSince) * (1 - out.progress) / out.progress;
        return out;
    }

    bool busy() {
        auto stage = job().shared->now();
        return stage != Stage::Idle && stage != Stage::Done && stage != Stage::Failed;
    }

    std::string problemWith(GJGameLevel* level) {
        if (!level || level->m_songID <= 0) return "This level uses one of the game's own songs. Only <cy>downloaded songs</c> can be scanned for lyrics.";
        if (!MusicDownloadManager::sharedState()->isSongDownloaded(level->m_songID)) return "Please <cy>download the song</c> of this level first.";
        if (!LyricScanner::supported()) return "Your processor is <cr>too old</c> to scan songs. It needs AVX2, which most processors since 2013 have.";
        return "";
    }

    void start(GJGameLevel* level) {
        if (busy() || !problemWith(level).empty()) return;
        auto& j = job();
        auto manager = MusicDownloadManager::sharedState();
        j.shared = std::make_shared<Shared>();
        j.songID = level->m_songID;
        j.levelKey = levelKey(level);
        j.songPath = manager->pathForSong(j.songID);
        j.message.clear();
        j.listeningSince = 0;
        j.failures = 0;
        auto info = manager->getSongInfoObject(j.songID);
        j.title = info ? std::string(info->m_songName) : fmt::format("song {}", j.songID);
        j.artist = info ? std::string(info->m_artistName) : "";

        if (modelReady()) return listen();
        if (auto made = file::createDirectoryAll(Mod::get()->getSaveDir().join("model")); !made) return fail("The speech model could not be saved");
        fetch();
    }

    void cancel() {
        auto& j = job();
        download::cancel();
        online::cancel();
        j.shared->cancel = true;
    }

    void setPaused(bool value) { paused() = value; }
}

// Closing the game during a scan is not a crash.
$on_game(Exiting) {
    if (karaoke::scan::busy()) karaoke::scan::setCardCrashes(0);
}

// Turning it off and on again gives the graphics card another chance.
$on_mod(Loaded) {
    listenForSettingChanges<bool>("graphics-card", [](bool) { karaoke::scan::setCardCrashes(0); });
}
