#pragma once

#include "Judge.hpp"
#include "MicCapture.hpp"
#include "SpeechEngine.hpp"

#include <deque>
#include <mutex>
#include <optional>

// Connects the microphone, the recognizer and the judge, and works out which
// point of the song every heard word belongs to.

namespace karaoke {
    class Session {
    public:
        struct Config {
            Rules rules = Rules::normal();
            std::string microphone;     // part of its name, or empty
            double delay = 0.08;        // speaker + microphone delay in seconds
            bool openMicrophone = true; // false in the tests, which use feed()
        };

        Session(Chart chart, Config config);
        ~Session();
        // Turns the microphone off and stops listening. Can take a moment.
        void stop();
        Session(Session const&) = delete;
        Session& operator=(Session const&) = delete;

        // Call every frame while the song is playing, and only then.
        // Jumps in the song (new attempt, checkpoint) are noticed by themselves.
        std::vector<LineResult> frame(double songTime);

        // False if singing cannot be heard right now. It would be unfair to
        // punish the player for that.
        bool working() const;
        // Goes up by one every time the song starts again.
        int attempt() const { return m_attempt; }
        std::string problem() const;

        Judge const& judge() const { return m_judge; }
        double songTime() const { return m_lastSong; }
        float micLevel() const { return m_mic.level(); }

        // Audio with the time its first sample was recorded.
        void feed(int16_t const* samples, size_t count, double time);

    private:
        struct AudioMark { uint64_t sample; double time; };
        struct SongMark { double time; double song; int attempt; };

        std::optional<double> realTime(double streamTime);
        std::optional<double> songTimeAt(double time) const;

        Config m_config;
        Judge m_judge;
        SpeechEngine m_engine;
        MicCapture m_mic;

        std::mutex m_audioMutex;
        std::deque<AudioMark> m_audioMarks;
        uint64_t m_samples = 0;

        std::deque<SongMark> m_songMarks;
        int m_attempt = 0;
        double m_lastSong = 0;
        double m_lastTime = 0;
    };
}
