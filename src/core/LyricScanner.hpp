#pragma once

#include "Judge.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct whisper_context;

// Finds out whether a song has lyrics, and when each word is sung.
// Runs completely on this computer. No Geometry Dash or Geode code in here.

namespace karaoke {
    // Any sample rate and channel count to the 16 kHz mono the scanner needs.
    // `frames` is the number of samples per channel, values are -1 to 1.
    std::vector<float> toScanFormat(float const* interleaved, size_t frames, int channels, double rate);

    // A word or part of one, as the engine heard it.
    struct HeardLyric {
        std::string text;   // with punctuation
        std::string sound;
        double start = 0;
        double end = 0;
        float certainty = 0;
        double early = 0;   // same as in Word
        double late = 0;
        bool opens = false; // the first word of a phrase
        size_t index = 0;   // set by agreeing()
    };

    struct ScanResult {
        enum class Verdict {
            Lyrics,
            NoLyrics,       // instrumental, or too little to sing
            NotEnglish,     // Windows can only check English singing
            Cancelled,
            Failed,         // see error
        };
        Verdict verdict = Verdict::Failed;
        std::string error;
        std::vector<Line> lines;
        std::vector<HeardLyric> heard; // everything, also what is not in the lines
        double confidence = 0;  // average certainty of the words, 0 to 1
        int dropped = 0;        // words that were thrown away, for the log
    };

    class LyricScanner {
    public:
        struct Options {
            int threads = 4;
            // 0 to 1. Called from the scanning thread.
            std::function<void(float)> progress;
            std::atomic<bool> const* cancel = nullptr;
            // Waits between two parts of the song while this is set.
            std::atomic<bool> const* pause = nullptr;
        };

        LyricScanner() = default;
        ~LyricScanner();
        LyricScanner(LyricScanner const&) = delete;
        LyricScanner& operator=(LyricScanner const&) = delete;

        // Whether the processor is new enough (AVX2, about 2013 and later).
        static bool supported();

        // The path is UTF-8. Takes a second or two and about 900 MB of memory.
        // Uses the graphics card if it is allowed and there is a good one. When
        // that goes wrong, now or during a scan, it goes on without it.
        bool load(std::string const& modelPath, std::string& error, bool allowCard = true);

        // Name of the graphics card, empty when only the processor is used.
        std::string const& card() const { return m_card; }

        ScanResult scan(std::vector<float> const& audio, Options const& options);

        using Heard = HeardLyric;
        // One window of the song. Public for the tests.
        std::vector<Heard> listen(std::vector<float> const& audio, double from, Options const& options, bool& ok);

    private:
        ScanResult scanOnce(std::vector<float> const& audio, Options const& options);
        std::vector<Heard> pass(std::vector<float> const& audio, double offset, std::vector<Heard> const* only,
            Options const& options, float progressFrom, float progressTo, bool& ok);
        float englishness(std::vector<float> const& audio, double from, int threads);

        whisper_context* m_context = nullptr;
        std::string m_path;
        std::string m_card;
    };

    // The parts of the scan that do not need the model, separate for the tests.
    // agreeing() gives the words of a that are also in b at about the same time.
    std::vector<LyricScanner::Heard> agreeing(std::vector<LyricScanner::Heard> const& a, std::vector<LyricScanner::Heard> const& b);
    std::vector<std::vector<LyricScanner::Heard>> splitLines(std::vector<LyricScanner::Heard> const& words);
    Line toLine(std::vector<LyricScanner::Heard> const& words);
}
