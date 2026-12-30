#pragma once

#include "SpeechEngine.hpp"

#include <string>
#include <vector>

// Decides whether the lyrics are being sung correctly.
// All times in here are positions in the song, in seconds.

namespace karaoke {
    struct Word {
        std::string text;   // as shown on screen
        std::string sound;  // what it is compared by, see soundKey
        double start = 0;
        double end = 0;
        // How much earlier or later it may really start. Scanned songs have
        // this for words after a pause, singers should not pay for that.
        double early = 0;
        double late = 0;
        double weight = 1;  // how much it counts in its line, set by Chart::prepare
    };

    struct Line {
        std::vector<Word> words;
        // Whether the words are right for sure. Singers get more leeway otherwise.
        bool checked = false;
        double start() const { return words.front().start; }
        double end() const { return words.back().end; }
    };

    struct Chart {
        int levelID = 0;
        int songID = 0;
        std::string title;
        std::vector<Line> lines;    // never contains empty lines

        // Fills in `sound` and `weight`, sorts the lines and drops the unusable ones.
        void prepare();
        // For SpeechEngine::start
        std::vector<std::vector<std::string>> vocabulary() const;
    };

    struct Rules {
        double window;          // how early or late a word may be
        double passRatio;       // how much of a line has to be right
        float minConfidence;    // finished words below this do not count
        // This many wrong words are fine if another one in the line was right.
        // Lines this short are also fine while the rest is being sung.
        size_t freeWords = 0;

        static Rules chill()  { return { 0.9, 0.30, 0.00f }; }
        static Rules normal() { return { 0.6, 0.50, 0.02f }; }
        static Rules strict() { return { 0.4, 0.65, 0.10f }; }
        // For lyrics that may have mistakes in them.
        Rules gentler() const { return { window + 0.3, passRatio * 0.6, 0.f, 2 }; }
    };

    enum class WordState { Waiting, Hit, Missed, Skipped };
    enum class Grade { Failed, Okay, Great, Perfect };

    struct LineResult {
        size_t line;
        Grade grade;
        double ratio;   // how much of the line was right, 0 to 1
        bool strike;    // failed, and there is no excuse for it
    };

    struct Score {
        double accuracy = 0;    // 0 to 100
        int streak = 0;         // lines passed in a row
        int bestStreak = 0;
        int passed = 0;
        int failed = 0;
        double averageError = 0; // seconds, positive means late
        int stars() const;
    };

    class Judge {
    public:
        // How long after the end of a line a word can still be reported.
        static constexpr double kRecognizerDelay = 0.75;

        Judge() = default;
        Judge(Chart chart, Rules rules);

        // A new attempt, starting at this position in the song.
        void reset(double songTime);

        // One phrase as reported by the recognizer, in song time. A later
        // report about the same stretch of time replaces the earlier one.
        void hear(std::vector<HeardWord> const& phrase);

        // Call every frame. Returns the lines that were just decided.
        std::vector<LineResult> update(double songTime);

        Chart const& chart() const { return m_chart; }
        WordState wordState(size_t line, size_t word) const { return m_words[line][word].state; }
        bool lineDecided(size_t line) const { return m_decided[line]; }
        Score const& score() const { return m_score; }

    private:
        struct Tracked {
            WordState state = WordState::Waiting;
            double heardAt = 0;
            double error = 0;
            bool final = false;
        };

        Rules const& rulesFor(size_t line) const { return m_chart.lines[line].checked ? m_rules : m_gentle; }
        double hitRatio(size_t line) const;
        LineResult decide(size_t line);

        Chart m_chart;
        Rules m_rules = Rules::normal();
        Rules m_gentle = Rules::normal().gentler();
        bool m_singing = false; // got something right in the line before
        std::vector<std::vector<Tracked>> m_words;
        std::vector<char> m_decided;
        Score m_score;
        double m_pointsEarned = 0;
        double m_pointsPossible = 0;
        double m_errorSum = 0;
        int m_errorCount = 0;
    };
}
