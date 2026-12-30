#include "Judge.hpp"

#include <algorithm>
#include <cmath>

namespace karaoke {
    namespace {
        // Short words like "a" are easy to swallow when singing, so they count less.
        double weightOf(std::string const& normalized) {
            return normalized.size() >= 4 ? 1.0 : normalized.size() >= 2 ? 0.6 : 0.3;
        }

        double pointsFor(double error) {
            error = std::abs(error);
            return error <= 0.15 ? 1.0 : error <= 0.30 ? 0.85 : 0.65;
        }
    }

    int Score::stars() const {
        return accuracy >= 95 ? 5 : accuracy >= 80 ? 4 : accuracy >= 60 ? 3 : accuracy >= 40 ? 2 : accuracy > 0 ? 1 : 0;
    }

    void Chart::prepare() {
        for (auto& line : lines) {
            for (auto& word : line.words) {
                auto const normalized = normalizeWord(word.text);
                word.sound = soundKey(normalized);
                word.weight = weightOf(normalized);
                word.end = std::max(word.end, word.start);
            }
            // Punctuation on its own cannot be sung.
            std::erase_if(line.words, [](Word const& w) { return w.sound.empty(); });
            std::stable_sort(line.words.begin(), line.words.end(), [](Word const& a, Word const& b) { return a.start < b.start; });
        }
        std::erase_if(lines, [](Line const& l) { return l.words.empty(); });
        std::stable_sort(lines.begin(), lines.end(), [](Line const& a, Line const& b) { return a.start() < b.start(); });
    }

    std::vector<std::vector<std::string>> Chart::vocabulary() const {
        std::vector<std::vector<std::string>> out;
        for (auto& line : lines) {
            auto& words = out.emplace_back();
            for (auto& word : line.words) words.push_back(normalizeWord(word.text));
        }
        return out;
    }

    Judge::Judge(Chart chart, Rules rules) : m_chart(std::move(chart)), m_rules(rules), m_gentle(rules.gentler()) {
        reset(0);
    }

    void Judge::reset(double songTime) {
        m_words.clear();
        m_decided.assign(m_chart.lines.size(), false);
        m_score = {};
        m_pointsEarned = m_pointsPossible = m_errorSum = 0;
        m_errorCount = 0;
        m_singing = false;
        for (size_t l = 0; l < m_chart.lines.size(); l++) {
            auto& line = m_chart.lines[l];
            m_words.emplace_back(line.words.size());
            // Starting in the middle of a line (checkpoints, start positions):
            // nobody can sing the first half, so that line is free.
            if (line.start() < songTime - 0.05) {
                m_decided[l] = true;
                for (auto& word : m_words[l]) word.state = WordState::Skipped;
            }
        }
    }

    void Judge::hear(std::vector<HeardWord> const& phrase) {
        if (phrase.empty()) return;
        double from = phrase.front().start - 0.02;
        double to = phrase.back().end + 0.02;
        // The recognizer changes its mind while it listens. Forget what it
        // said before about this part.
        for (size_t l = 0; l < m_words.size(); l++) {
            if (m_decided[l]) continue;
            for (auto& word : m_words[l]) {
                if (word.state == WordState::Hit && !word.final && word.heardAt >= from && word.heardAt <= to) word = {};
            }
        }
        for (auto& heard : phrase) {
            auto sound = soundKey(heard.text);
            Tracked* best = nullptr;
            double bestError = 1e9;
            for (size_t l = 0; l < m_words.size(); l++) {
                if (m_decided[l]) continue;
                auto& line = m_chart.lines[l];
                auto& rules = rulesFor(l);
                if (heard.final && heard.confidence < rules.minConfidence) continue;
                if (line.start() - line.words.front().early - rules.window > heard.start) continue;
                for (size_t w = 0; w < line.words.size(); w++) {
                    if (m_words[l][w].state != WordState::Waiting || line.words[w].sound != sound) continue;
                    double error = heard.start - line.words[w].start;
                    error = error < 0 ? std::min(0.0, error + line.words[w].early) : std::max(0.0, error - line.words[w].late);
                    if (std::abs(error) <= rules.window && std::abs(error) <= std::abs(bestError)) {
                        best = &m_words[l][w];
                        bestError = error;
                    }
                }
            }
            if (best) *best = { WordState::Hit, heard.start, bestError, heard.final };
        }
    }

    double Judge::hitRatio(size_t l) const {
        double hit = 0, total = 0;
        for (size_t w = 0; w < m_words[l].size(); w++) {
            double weight = m_chart.lines[l].words[w].weight;
            total += weight;
            if (m_words[l][w].state == WordState::Hit) hit += weight;
        }
        return total > 0 ? hit / total : 1.0;
    }

    LineResult Judge::decide(size_t l) {
        m_decided[l] = true;
        double ratio = hitRatio(l);
        double earned = 0, possible = 0;
        size_t right = 0;
        for (size_t w = 0; w < m_words[l].size(); w++) {
            auto& tracked = m_words[l][w];
            double weight = m_chart.lines[l].words[w].weight;
            possible += weight;
            if (tracked.state == WordState::Hit) {
                right++;
                earned += weight * pointsFor(tracked.error);
                auto& word = m_chart.lines[l].words[w];
                if (word.early + word.late == 0) {
                    m_errorSum += tracked.error;
                    m_errorCount++;
                }
            }
            else tracked.state = WordState::Missed;
        }
        m_pointsEarned += earned;
        m_pointsPossible += possible;
        m_score.accuracy = m_pointsPossible > 0 ? 100.0 * m_pointsEarned / m_pointsPossible : 0;
        m_score.averageError = m_errorCount ? m_errorSum / m_errorCount : 0;

        auto& rules = rulesFor(l);
        size_t const words = m_words[l].size();
        bool passed = ratio + 1e-9 >= rules.passRatio || (right > 0 && words - right <= rules.freeWords);
        bool strike = !passed && !(m_singing && words <= rules.freeWords);
        m_singing = right > 0;
        if (passed) {
            m_score.passed++;
            m_score.bestStreak = std::max(m_score.bestStreak, ++m_score.streak);
        }
        else {
            m_score.failed++;
            m_score.streak = 0;
        }
        double quality = possible > 0 ? earned / possible : 1.0;
        Grade grade = !passed ? Grade::Failed : quality >= 0.9 ? Grade::Perfect : quality >= 0.7 ? Grade::Great : Grade::Okay;
        return { l, grade, ratio, strike };
    }

    std::vector<LineResult> Judge::update(double songTime) {
        std::vector<LineResult> out;
        for (size_t l = 0; l < m_chart.lines.size(); l++) {
            if (m_decided[l]) continue;
            auto& line = m_chart.lines[l];
            if (line.start() > songTime) break;
            bool timeUp = songTime >= line.end() + rulesFor(l).window + kRecognizerDelay;
            // Everything was right, no need to wait.
            bool complete = songTime >= line.end() && hitRatio(l) >= 1.0 - 1e-9;
            if (timeUp || complete) out.push_back(decide(l));
        }
        return out;
    }
}
