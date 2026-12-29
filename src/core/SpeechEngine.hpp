#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Offline speech recognition, using the recognizer that comes with Windows.
// No Geometry Dash or Geode code in here, so it can be tested on its own.

namespace karaoke {
    // Everything in the mod uses this format: 16 kHz, 16-bit, mono.
    inline constexpr int kSampleRate = 16000;

    struct HeardWord {
        std::string text;       // same spelling as in the lyrics, lower case
        double start = 0;       // seconds since the microphone was started
        double end = 0;
        float confidence = 0;   // 0 to 1, only meaningful when final
        bool final = false;     // false: a guess made while still singing
    };

    class SpeechEngine {
    public:
        SpeechEngine();
        ~SpeechEngine();
        SpeechEngine(SpeechEngine const&) = delete;
        SpeechEngine& operator=(SpeechEngine const&) = delete;

        // `lines` are the lyrics, already split into normalized words.
        // Starts a thread and returns immediately.
        void start(std::vector<std::vector<std::string>> lines);
        void stop();

        // Called from the microphone thread.
        void push(int16_t const* samples, size_t count);

        // The phrases heard since the last call. The same phrase is reported
        // again and again, with changes, until its words are final.
        std::vector<std::vector<HeardWord>> poll();

        bool ready() const;
        // Empty unless something went wrong.
        std::string error() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    // "Don't!" -> "don't"
    std::string normalizeWord(std::string_view word);
    // The same for words that sound alike: "too" and "two" -> "to"
    std::string soundKey(std::string const& normalized);
}
