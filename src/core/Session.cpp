#include "Session.hpp"

#include <algorithm>
#include <cmath>

namespace karaoke {
    namespace {
        // How far back words can still be placed in the song. A phrase sung
        // without a pause is reported from its beginning every time.
        constexpr double kHistory = 90;
    }

    Session::Session(Chart chart, Config config)
      : m_config(std::move(config)), m_judge(std::move(chart), m_config.rules) {
        m_engine.start(m_judge.chart().vocabulary());
        if (m_config.openMicrophone) {
            m_mic.start(m_config.microphone, [this](int16_t const* samples, size_t count, double time) {
                feed(samples, count, time);
            });
        }
    }

    Session::~Session() { stop(); }

    void Session::stop() {
        // The microphone thread uses the engine, so it has to go first.
        m_mic.stop();
        m_engine.stop();
    }

    void Session::feed(int16_t const* samples, size_t count, double time) {
        {
            std::lock_guard lock(m_audioMutex);
            m_audioMarks.push_back({ m_samples, time });
            m_samples += count;
            while (m_audioMarks.size() > 2 && time - m_audioMarks.front().time > kHistory) m_audioMarks.pop_front();
        }
        m_engine.push(samples, count);
    }

    std::optional<double> Session::realTime(double streamTime) {
        std::lock_guard lock(m_audioMutex);
        if (m_audioMarks.empty() || streamTime < 0) return std::nullopt;
        auto sample = (uint64_t)(streamTime * kSampleRate);
        auto it = std::upper_bound(m_audioMarks.begin(), m_audioMarks.end(), sample,
            [](uint64_t s, AudioMark const& mark) { return s < mark.sample; });
        if (it == m_audioMarks.begin()) return std::nullopt;
        --it;
        return it->time + (double)(sample - it->sample) / kSampleRate;
    }

    std::optional<double> Session::songTimeAt(double time) const {
        auto after = std::upper_bound(m_songMarks.begin(), m_songMarks.end(), time,
            [](double t, SongMark const& mark) { return t < mark.time; });
        if (after == m_songMarks.begin()) return std::nullopt;
        auto before = std::prev(after);
        if (before->attempt != m_attempt) return std::nullopt;
        double since = time - before->time;
        if (after == m_songMarks.end()) return since < 0.25 ? std::optional(before->song + since) : std::nullopt;
        // A gap means the game was paused.
        if (after->attempt != before->attempt) return std::nullopt;
        if (after->time - before->time > 0.25 && since > 0.25) return std::nullopt;
        double span = after->time - before->time;
        return span > 0 ? before->song + (after->song - before->song) * since / span : before->song;
    }

    std::vector<LineResult> Session::frame(double songTime) {
        double now = MicCapture::now();
        double songStep = songTime - m_lastSong;
        double realStep = now - m_lastTime;
        // The song never goes back while it is playing, and can only be ahead
        // of real time by a bit (speedhack), unless it was moved.
        bool jumped = m_attempt == 0 || songStep < -0.2 || songStep > realStep * 3 + 0.5;
        if (jumped) {
            m_attempt++;
            m_judge.reset(songTime);
        }
        m_lastSong = songTime;
        m_lastTime = now;
        m_songMarks.push_back({ now, songTime, m_attempt });
        while (now - m_songMarks.front().time > kHistory) m_songMarks.pop_front();

        for (auto& phrase : m_engine.poll()) {
            std::vector<HeardWord> placed;
            for (auto& word : phrase) {
                auto real = realTime(word.start);
                auto song = real ? songTimeAt(*real - m_config.delay) : std::nullopt;
                if (!song) continue;
                double length = word.end - word.start;
                word.start = *song;
                word.end = *song + length;
                placed.push_back(std::move(word));
            }
            m_judge.hear(placed);
        }
        return m_judge.update(songTime);
    }

    bool Session::working() const {
        return m_engine.ready() && (!m_config.openMicrophone || m_mic.recording());
    }

    std::string Session::problem() const {
        auto error = m_engine.error();
        if (!error.empty()) return error;
        return m_mic.error();
    }
}
