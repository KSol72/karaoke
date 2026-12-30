// Tests for everything that does not need Geometry Dash.
//   karaoke_test logic
//   karaoke_test mic                      opens the microphone for one second
//   karaoke_test sing <timings> <wav|-> [late=0] [rules=normal] [music wav] [music volume] [restart at] [from=0] [to=end]
// "sing" plays a wav file into a session in real time, like a player would.
//
// Compile it with /std:c++latest /EHs /utf-8 together with MicCapture, Session, SpeechEngine, Judge and
// SoundKey.cpp from src\core. Link it with ole32, sapi and advapi32.
#define NOMINMAX
#include <Windows.h>

#include "../src/core/Session.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <thread>

using namespace karaoke;

static int failures = 0;
#define CHECK(what) do { bool ok_ = (what); printf("%s  %s\n", ok_ ? "ok  " : "FAIL", #what); if (!ok_) failures++; } while (0)

static std::vector<int16_t> readWav(char const* path) {
    if (!strcmp(path, "-")) return {};
    std::ifstream file(path, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), {});
    for (size_t i = 12; i + 8 < bytes.size();) {
        uint32_t size;
        memcpy(&size, &bytes[i + 4], 4);
        if (!memcmp(&bytes[i], "data", 4)) {
            std::vector<int16_t> out(std::min<size_t>(size, bytes.size() - i - 8) / 2);
            memcpy(out.data(), &bytes[i + 8], out.size() * 2);
            return out;
        }
        i += 8 + size + (size & 1);
    }
    return {};
}

static Chart readTimings(char const* path) {
    Chart chart;
    std::ifstream file(path);
    int line;
    for (std::string row; std::getline(file, row);) {
        Word word;
        std::istringstream columns(row);
        if (!(columns >> line >> word.text >> word.start >> word.end)) continue;
        int checked = 0;
        columns >> word.early >> word.late >> checked; // only from scans
        if ((size_t)line >= chart.lines.size()) chart.lines.resize(line + 1);
        chart.lines[line].words.push_back(word);
        chart.lines[line].checked = checked != 0;
    }
    chart.prepare();
    return chart;
}

// A word that may start up to 0.8 s later than the scan says.
static Chart unsureChart() {
    Chart chart;
    chart.lines = { { { { "Hello", "", 3.0, 4.2, 0.2, 0.8 }, { "there", "", 4.2, 4.6 } } } };
    chart.lines[0].checked = true;
    chart.prepare();
    return chart;
}

static Chart smallChart(bool checked = true) {
    Chart chart;
    chart.lines = {
        { { { "Hello", "", 1.0, 1.4 }, { "there,", "", 1.5, 1.8 }, { "world!", "", 2.0, 2.5 } } },
        { { { "Hello", "", 4.0, 4.4 }, { "again", "", 4.5, 5.0 } } },
    };
    for (auto& line : chart.lines) line.checked = checked;
    chart.prepare();
    return chart;
}

static HeardWord heard(char const* text, double start, bool final = true, float confidence = 0.9f) {
    return { text, start, start + 0.3, confidence, final };
}

static int logic() {
    CHECK(normalizeWord("\"Don't!\"") == "don't");
    CHECK(normalizeWord("Don\xE2\x80\x99t") == "don't");
    CHECK(soundKey("too") == soundKey("two"));
    CHECK(soundKey(normalizeWord("singin'")) == soundKey("singing"));
    CHECK(soundKey("begin") != soundKey("being"));
    // Spelled differently, but sound the same.
    for (auto [a, b] : { std::pair{ "know", "no" }, { "whole", "hole" }, { "night", "knight" }, { "here", "hear" }, { "their", "they're" },
        { "your", "you're" }, { "passed", "past" }, { "weak", "week" }, { "made", "maid" }, { "road", "rode" }, { "write", "right" }, { "won", "1" }, { "who's", "whose" } }) {
        if (soundKey(a) != soundKey(b)) printf("FAIL  %s and %s: %s, %s\n", a, b, soundKey(a).c_str(), soundKey(b).c_str()), failures++;
    }
    // Not the same, so singing the wrong one has to be noticed.
    for (auto [a, b] : { std::pair{ "me", "my" }, { "we", "way" }, { "love", "live" }, { "love", "leave" }, { "life", "live" }, { "to", "day" }, { "do", "to" },
        { "now", "no" }, { "the", "they" }, { "night", "not" }, { "her", "here" }, { "well", "we'll" }, { "world", "word" }, { "hot", "hat" }, { "bad", "bed" } }) {
        if (soundKey(a) == soundKey(b)) printf("FAIL  %s and %s are both %s\n", a, b, soundKey(a).c_str()), failures++;
    }
    for (char c = 'a'; c <= 'z'; c++) CHECK(!soundKey(std::string(1, c)).empty());
    CHECK(soundKey("").empty() && soundKey("2026") == "2026" && soundKey("gh") == "gh");
    CHECK(soundsSimilar(soundKey("gonna"), soundKey("gunna")) && !soundsSimilar(soundKey("lantern"), soundKey("laughter")));
    {
        Judge judge(smallChart(), Rules::normal());
        judge.hear({ heard("hello", 1.05), heard("their", 1.5), heard("world", 2.1) });
        CHECK(judge.update(2.4).empty());
        auto results = judge.update(2.5);
        CHECK(results.size() == 1 && results[0].grade == Grade::Perfect);
        CHECK(judge.wordState(1, 0) == WordState::Waiting); // the second "hello" is not taken
        judge.hear({ heard("hello", 4.1), heard("again", 4.6) });
        judge.update(5.0);
        CHECK(judge.score().bestStreak == 2 && judge.score().accuracy > 99 && judge.score().stars() == 5);
    }
    {
        Judge judge(smallChart(), Rules::normal());
        CHECK(judge.update(2.5 + 0.6 + 0.7).empty()); // still waiting for the recognizer
        auto results = judge.update(2.5 + 0.6 + 0.8);
        CHECK(results.size() == 1 && results[0].grade == Grade::Failed);
        CHECK(judge.wordState(0, 0) == WordState::Missed && judge.score().streak == 0);
    }
    {
        Judge judge(smallChart(), Rules::normal());
        judge.hear({ heard("hello", 1.8), heard("there", 2.4), heard("world", 2.9) }); // too late
        auto results = judge.update(4.0);
        CHECK(results.size() == 1 && results[0].grade == Grade::Failed);
    }
    {
        Judge judge(smallChart(), Rules::normal());
        judge.hear({ heard("hello", 1.0, false), heard("there", 1.5, false), heard("world", 2.0, false) });
        judge.hear({ heard("yellow", 1.0), heard("bear", 1.5), heard("word", 2.0) }); // changed its mind
        CHECK(judge.wordState(0, 0) == WordState::Waiting && judge.wordState(0, 2) == WordState::Waiting);
    }
    {
        Judge judge(smallChart(), Rules::normal());
        judge.reset(1.7); // checkpoint in the middle of the first line
        CHECK(judge.lineDecided(0) && judge.wordState(0, 0) == WordState::Skipped);
        CHECK(judge.update(3.95).empty() && judge.score().failed == 0);
        CHECK(!judge.lineDecided(1));
    }
    {
        Chart empty;
        empty.lines = { {}, { { { "?!", "", 1, 2 } } } };
        empty.prepare();
        CHECK(empty.lines.empty());
        Judge judge(empty, Rules::strict());
        CHECK(judge.update(100).empty());
    }
    for (auto [at, right] : { std::pair{ 3.0, true }, { 4.3, true }, { 4.5, false }, { 2.3, true }, { 2.1, false } }) {
        Judge judge(unsureChart(), Rules::normal());
        judge.hear({ heard("hello", at) });
        CHECK((judge.wordState(0, 0) == WordState::Hit) == right);
        CHECK(judge.wordState(0, 1) == WordState::Waiting);
    }
    // Lyrics that nobody checked: missing a couple of words is fine.
    for (bool checked : { true, false }) {
        Judge judge(smallChart(checked), Rules::normal());
        judge.hear({ heard("hello", 1.05) }); // one of three words
        auto results = judge.update(4.3);
        CHECK(results.size() == 1 && (results[0].grade == Grade::Failed) == checked && results[0].strike == checked);
    }
    {
        // Singing along, but missing a short line completely.
        Judge judge(smallChart(false), Rules::normal());
        judge.hear({ heard("hello", 1.05), heard("there", 1.5), heard("world", 2.1) });
        judge.update(2.6);
        auto results = judge.update(8);
        CHECK(results.size() == 1 && results[0].grade == Grade::Failed && !results[0].strike);
    }
    {
        // Not singing at all still counts, also when the lyrics are not checked.
        Judge judge(smallChart(false), Rules::normal());
        auto results = judge.update(8);
        CHECK(results.size() == 2 && results[0].strike && results[1].strike);
    }
    {
        // Later than normally allowed.
        for (bool checked : { true, false }) {
            Judge judge(smallChart(checked), Rules::normal());
            judge.hear({ heard("hello", 1.8), heard("there", 2.3), heard("world", 2.8) });
            CHECK((judge.wordState(0, 0) == WordState::Hit) == !checked);
        }
    }
    printf("%d failed\n", failures);
    return failures ? 1 : 0;
}

static int mic() {
    for (auto& name : MicCapture::deviceNames()) printf("device: %s\n", name.c_str());
    std::atomic<size_t> samples = 0;
    std::atomic<int> packets = 0;
    double first = 0, last = 0;
    MicCapture capture;
    double begin = MicCapture::now();
    capture.start("", [&](int16_t const*, size_t count, double time) {
        if (!packets++) first = time;
        last = time + (double)count / kSampleRate;
        samples += count;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    bool recording = capture.recording();
    auto error = capture.error();
    double end = MicCapture::now();
    capture.stop();
    printf("recording=%d error='%s' packets=%d\n", recording, error.c_str(), packets.load());
    printf("audio %.3fs, timestamps span %.3fs, first after %.3fs, newest is %.3fs old\n",
        (double)samples / kSampleRate, last - first, first - begin, end - last);
    CHECK(recording && samples > 8000);
    CHECK(std::abs((double)samples / kSampleRate - (last - first)) < 0.05);
    CHECK(end - last > -0.05 && end - last < 0.3);
    return failures ? 1 : 0;
}

static int sing(int argc, char** argv) {
    auto chart = readTimings(argv[2]);
    auto voice = readWav(argv[3]);
    double late = argc > 4 ? atof(argv[4]) : 0;
    std::string rules = argc > 5 ? argv[5] : "normal";
    auto music = argc > 6 ? readWav(argv[6]) : std::vector<int16_t>{};
    double volume = argc > 7 ? atof(argv[7]) : 0;
    double restart = argc > 8 ? atof(argv[8]) : 0;
    double from = argc > 9 ? atof(argv[9]) : 0; // like a level with a song offset
    double to = argc > 10 ? atof(argv[10]) : 1e9;
    if (chart.lines.empty()) return 2;

    Session::Config config;
    config.openMicrophone = false;
    config.delay = 0;
    config.rules = rules == "chill" ? Rules::chill() : rules == "strict" ? Rules::strict() : Rules::normal();
    double lastEnd = chart.lines.back().end();
    Session session(chart, config);
    while (!session.working()) {
        if (!session.problem().empty()) { printf("%s\n", session.problem().c_str()); return 1; }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    using clock = std::chrono::steady_clock;
    auto begin = clock::now();
    double songStart = MicCapture::now() - from;
    size_t fed = (size_t)(from * kSampleRate); // counted from the start of this attempt
    int passed = 0, failed = 0, strikes = 0;
    std::vector<int16_t> chunk;
    bool restarted = false;
    for (int f = 0;; f++) {
        std::this_thread::sleep_until(begin + std::chrono::microseconds(16667ll * f));
        double song = MicCapture::now() - songStart;
        if (restart > 0 && !restarted && song >= restart) {
            printf("-- died at %.2f, new attempt\n", song);
            restarted = true;
            songStart = MicCapture::now() - from;
            song = from;
            fed = (size_t)(from * kSampleRate);
            passed = failed = strikes = 0;
        }
        if (song > std::min(lastEnd + 2.5, to)) break;
        size_t want = (size_t)(song * kSampleRate);
        chunk.clear();
        for (size_t i = fed; i < want; i++) {
            long long v = (long long)i - (long long)(late * kSampleRate);
            double s = v >= 0 && v < (long long)voice.size() ? voice[v] : 0;
            if (i < music.size()) s += music[i] * volume;
            chunk.push_back((int16_t)std::clamp(s, -32768.0, 32767.0));
        }
        if (!chunk.empty()) session.feed(chunk.data(), chunk.size(), songStart + (double)fed / kSampleRate);
        fed = std::max(fed, want);
        for (auto& r : session.frame(song)) {
            auto& line = session.judge().chart().lines[r.line];
            char const* names[] = { "FAILED", "okay", "great", "perfect" };
            printf("line %zu %-7s %3.0f%%  decided %.2fs after it ended ", r.line + 1, names[(int)r.grade], r.ratio * 100, song - line.end());
            for (size_t w = 0; w < line.words.size(); w++) printf("%c", session.judge().wordState(r.line, w) == WordState::Hit ? '+' : '-');
            if (r.grade == Grade::Failed && !r.strike) printf(" (no strike)");
            strikes += r.strike;
            printf("\n");
            (r.grade == Grade::Failed ? failed : passed)++;
        }
    }
    auto& score = session.judge().score();
    printf("RESULT passed=%d failed=%d strikes=%d accuracy=%.1f stars=%d average error %+.3fs\n", passed, failed, strikes, score.accuracy, score.stars(), score.averageError);
    return 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(75));
        printf("TIMED OUT\n");
        TerminateProcess(GetCurrentProcess(), 3);
    }).detach();
    int result = 2;
    if (argc > 1 && !strcmp(argv[1], "logic")) result = logic();
    if (argc > 1 && !strcmp(argv[1], "mic")) result = mic();
    if (argc > 3 && !strcmp(argv[1], "sing")) {
        result = sing(argc, argv);
        printf("closed cleanly\n");
    }
    return result;
}
