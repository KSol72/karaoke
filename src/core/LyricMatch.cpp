#include "LyricMatch.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <sstream>

namespace karaoke {
    namespace {
        using Heard = LyricScanner::Heard;

        // How much of what was heard has to be in the lyrics.
        constexpr double kOnlineShare = 0.5;

        struct Sung {
            std::string text;
            std::string sound;
            size_t line = 0;
            bool backing = false; // in brackets, usually sung by someone else
        };

        struct Lyrics {
            std::vector<Sung> words;
            std::vector<double> times; // of each line, empty without times
            size_t lines = 0;
        };

        // The fonts of the game only have simple letters.
        std::string simple(std::string const& text) {
            static constexpr std::array<std::pair<char const*, char const*>, 40> letters = { {
                { "\xE2\x80\x98", "'" }, { "\xE2\x80\x99", "'" }, { "\xE2\x80\x9C", "\"" }, { "\xE2\x80\x9D", "\"" }, { "\xE2\x80\xA6", "..." },
                { "\xE2\x80\x93", " " }, { "\xE2\x80\x94", " " }, { "\xC2\xA0", " " }, { "\xE2\x80\x85", " " }, { "\xE2\x81\x9F", " " },
                { "\xC3\xA0", "a" }, { "\xC3\xA1", "a" }, { "\xC3\xA2", "a" }, { "\xC3\xA3", "a" }, { "\xC3\xA4", "a" }, { "\xC3\xA5", "a" }, { "\xC3\xA7", "c" },
                { "\xC3\xA8", "e" }, { "\xC3\xA9", "e" }, { "\xC3\xAA", "e" }, { "\xC3\xAB", "e" }, { "\xC3\xAC", "i" }, { "\xC3\xAD", "i" }, { "\xC3\xAE", "i" }, { "\xC3\xAF", "i" },
                { "\xC3\xB1", "n" }, { "\xC3\xB2", "o" }, { "\xC3\xB3", "o" }, { "\xC3\xB4", "o" }, { "\xC3\xB5", "o" }, { "\xC3\xB6", "o" }, { "\xC3\xB8", "o" },
                { "\xC3\xB9", "u" }, { "\xC3\xBA", "u" }, { "\xC3\xBB", "u" }, { "\xC3\xBC", "u" }, { "\xC3\x89", "E" }, { "\xC3\x96", "O" }, { "\xC3\x9C", "U" }, { "\xC3\x84", "A" },
            } };
            std::string out;
            for (size_t i = 0; i < text.size();) {
                if ((unsigned char)text[i] < 128) {
                    out += text[i++];
                    continue;
                }
                bool known = false;
                for (auto& [from, to] : letters) {
                    size_t const size = strlen(from);
                    if (text.compare(i, size, from) != 0) continue;
                    out += to;
                    i += size;
                    known = true;
                    break;
                }
                if (known) continue;
                i++;
                while (i < text.size() && ((unsigned char)text[i] & 0xC0) == 0x80) i++;
            }
            return out;
        }

        // Reads "[01:23.45]" at this position, and moves behind it.
        bool readTime(std::string const& line, size_t& at, double& time) {
            size_t const end = line.find(']', at);
            if (at >= line.size() || line[at] != '[' || end == std::string::npos) return false;
            int minutes = 0;
            double seconds = 0;
            std::istringstream stream(line.substr(at + 1, end - at - 1));
            char colon = 0;
            if (!(stream >> minutes >> colon >> seconds) || colon != ':') return false;
            time = minutes * 60 + seconds;
            at = end + 1;
            return true;
        }

        Lyrics read(OnlineLyrics const& source) {
            bool const synced = !source.synced.empty();
            std::vector<std::pair<double, std::string>> lines;
            std::istringstream stream(synced ? source.synced : source.plain);
            for (std::string line; std::getline(stream, line);) {
                size_t at = 0;
                double time = 0;
                std::vector<double> times;
                if (synced) {
                    // A repeated line can have all of its times in front.
                    while (readTime(line, at, time)) times.push_back(time);
                    if (times.empty()) continue;
                }
                else times.push_back(0);
                for (double t : times) lines.push_back({ t, simple(line.substr(at)) });
            }
            if (synced) std::stable_sort(lines.begin(), lines.end(), [](auto& a, auto& b) { return a.first < b.first; });

            Lyrics out;
            for (auto& [time, line] : lines) {
                size_t const before = out.words.size();
                std::string word;
                int depth = 0;      // inside (these)
                bool note = false;  // inside [these] or <these>, never sung
                bool backing = false;
                auto finish = [&] {
                    auto sound = soundKey(normalizeWord(word));
                    if (!sound.empty()) out.words.push_back({ word, sound, out.lines, backing });
                    word.clear();
                };
                for (char c : line) {
                    if (c == '[' || c == '<' || c == '{') finish(), note = true;
                    else if (c == ']' || c == '>' || c == '}') note = false;
                    else if (note) continue;
                    else if (c == '(') finish(), depth++;
                    else if (c == ')') finish(), depth = std::max(0, depth - 1);
                    else if (std::isspace((unsigned char)c) || c == '/') finish();
                    else {
                        if (word.empty()) backing = depth > 0;
                        word += c;
                    }
                }
                finish();
                if (out.words.size() == before) continue;
                if (synced) out.times.push_back(time);
                out.lines++;
            }
            return out;
        }

        // Different spelling, or almost the same sound: "gonna" and "gunna".
        bool similar(std::string const& a, std::string const& b) {
            size_t const n = a.size(), m = b.size();
            if (std::max(n, m) < 4 || std::max(n, m) - std::min(n, m) > 2) return false;
            std::vector<size_t> row(m + 1);
            for (size_t j = 0; j <= m; j++) row[j] = j;
            for (size_t i = 1; i <= n; i++) {
                size_t corner = row[0];
                row[0] = i;
                for (size_t j = 1; j <= m; j++) {
                    size_t const above = row[j];
                    row[j] = std::min({ row[j] + 1, row[j - 1] + 1, corner + (a[i - 1] != b[j - 1]) });
                    corner = above;
                }
            }
            return row[m] * 3 <= std::max(n, m);
        }

        enum class Fit : char { Same, Similar, Different, Unheard };

        struct Step {
            size_t word;        // of the lyrics
            long long heard;    // -1 if it was not heard
            Fit fit;
            bool jumped;        // does not follow the step before it
        };

        struct Path {
            std::vector<Step> steps;
            double score = 0;
            int same = 0;       // words that are the same, next to others that are too
        };

        // When a line of the lyrics is in the song, if the times online fit to it.
        struct Clock {
            bool good = false;
            double offset = 0;
        };

        // The most likely way through the lyrics for what was heard. Songs in the
        // game are often cut or repeat something, so it may jump, but only for
        // several right words in a row.
        // With a clock it also knows when each line is sung. Without that it can't
        // tell which one of many repeated lines it heard.
        Path follow(std::vector<Heard> const& heard, Lyrics const& lyrics, Clock const& clock = {}) {
            auto const& words = lyrics.words;
            constexpr float kExtra = 0.5f, kSimilar = 0.4f, kJump = 4;
            float const kUnheard = clock.good ? 0.1f : 0.35f, kDifferent = clock.good ? -0.35f : -0.6f;
            enum Move : char { Extra, Next, Unsung, Jump, Start };
            size_t const n = heard.size(), m = words.size();
            Path path;
            if (n == 0 || m == 0) return path;
            size_t const width = m + 1;
            std::vector<char> moves((n + 1) * width, Start);
            std::vector<size_t> bestAt(n + 1);
            std::vector<float> before(width, 0.f), now(width);
            auto wrongTime = [&](size_t i, size_t p) {
                if (!clock.good) return 0.f;
                size_t const line = words[p].line;
                double const at = heard[i].start - clock.offset;
                double off = lyrics.times[line] - at;
                if (p == 0 || words[p - 1].line != line) off = std::abs(off);
                else if (line + 1 < lyrics.lines) off = std::max(off, at - lyrics.times[line + 1]);
                return (float)std::clamp(off - 0.7, 0.0, 3.0);
            };
            auto fitOf = [&](size_t i, size_t p) {
                return heard[i].sound == words[p].sound ? Fit::Same : similar(heard[i].sound, words[p].sound) ? Fit::Similar : Fit::Different;
            };
            for (size_t i = 1; i <= n; i++) {
                bestAt[i - 1] = (size_t)(std::max_element(before.begin(), before.end()) - before.begin());
                float const jump = before[bestAt[i - 1]] - kJump;
                float const extra = kExtra * std::max(0.3f, heard[i - 1].certainty);
                now[0] = before[0] - extra;
                moves[i * width] = Extra;
                for (size_t p = 1; p <= m; p++) {
                    auto const fit = fitOf(i - 1, p - 1);
                    float const points = (fit == Fit::Same ? 0.4f + 0.6f * heard[i - 1].certainty : fit == Fit::Similar ? kSimilar : kDifferent) - wrongTime(i - 1, p - 1);
                    float best = before[p] - extra;
                    char move = Extra;
                    if (before[p - 1] + points > best) best = before[p - 1] + points, move = Next;
                    if (now[p - 1] - kUnheard > best) best = now[p - 1] - kUnheard, move = Unsung;
                    if (fit == Fit::Same && jump + points > best) best = jump + points, move = Jump;
                    now[p] = best;
                    moves[i * width + p] = move;
                }
                std::swap(before, now);
            }
            size_t p = (size_t)(std::max_element(before.begin(), before.end()) - before.begin()), i = n;
            path.score = before[p];
            while (i > 0) {
                switch (moves[i * width + p]) {
                    case Extra: i--; break;
                    case Next: i--, p--; path.steps.push_back({ p, (long long)i, fitOf(i, p), false }); break;
                    case Unsung: p--; path.steps.push_back({ p, -1, Fit::Unheard, false }); break;
                    default: i--; path.steps.push_back({ p - 1, (long long)i, fitOf(i, p - 1), true }); p = bestAt[i]; break;
                }
            }
            std::reverse(path.steps.begin(), path.steps.end());
            if (!path.steps.empty()) path.steps.front().jumped = true;
            auto& s = path.steps;
            for (size_t k = 0; k < s.size(); k++) {
                bool const left = k > 0 && !s[k].jumped && s[k - 1].fit == Fit::Same;
                bool const right = k + 1 < s.size() && !s[k + 1].jumped && s[k + 1].fit == Fit::Same;
                if (s[k].fit == Fit::Same && (left || right)) path.same++;
            }
            return path;
        }

        Clock compareTimes(Path const& path, std::vector<Heard> const& heard, Lyrics const& lyrics) {
            Clock clock;
            if (lyrics.times.empty()) return clock;
            std::vector<double> offsets;
            for (auto& step : path.steps) {
                bool const first = step.word == 0 || lyrics.words[step.word - 1].line != lyrics.words[step.word].line;
                if (first && step.fit == Fit::Same) offsets.push_back(heard[(size_t)step.heard].start - lyrics.times[lyrics.words[step.word].line]);
            }
            if (offsets.size() < 5) return clock;
            auto sorted = offsets;
            std::sort(sorted.begin(), sorted.end());
            clock.offset = sorted[sorted.size() / 2];
            auto close = std::count_if(offsets.begin(), offsets.end(), [&](double o) { return std::abs(o - clock.offset) < 0.6; });
            clock.good = (size_t)close * 10 >= offsets.size() * 7;
            return clock;
        }

        struct Built {
            std::vector<Heard> words;
            bool checked = true;
        };

        // How a line is sung: when each word starts after the first one.
        struct Rhythm {
            std::vector<double> starts;
            double length = 0;
            double certainty = 0;
        };

        // What the lyrics say about one line.
        struct Plan {
            std::string sound;          // the same for lines with the same words
            Rhythm const* rhythm = nullptr;
            bool timed = false;         // whether start and next are known
            double start = 0;
            double next = 0;            // when the line after it starts
        };

        // The usual time from one word to the next in this song.
        double paceOf(std::vector<Heard> const& heard) {
            std::vector<double> steps;
            for (size_t i = 1; i < heard.size(); i++) {
                if (heard[i].opens || heard[i].early + heard[i].late + heard[i - 1].early + heard[i - 1].late > 0) continue;
                steps.push_back(heard[i].start - heard[i - 1].start);
            }
            if (steps.size() < 8) return 0.3;
            std::nth_element(steps.begin(), steps.begin() + (long long)steps.size() / 2, steps.end());
            return std::clamp(steps[steps.size() / 2], 0.2, 0.5);
        }

        // One line of the lyrics as it was sung, or nothing if too little of it was.
        std::vector<Heard> buildLine(std::vector<Step> const& steps, std::vector<Heard> const& heard, Lyrics const& lyrics, Plan const& plan, double from, double to, double pace, bool& sure, int& corrected) {
            size_t known = 0;
            std::vector<Step> used;
            bool backing = false;
            for (auto& step : steps) {
                if (step.fit == Fit::Unheard && lyrics.words[step.word].backing) continue;
                used.push_back(step);
                backing = backing || lyrics.words[step.word].backing;
                if (step.fit == Fit::Same || step.fit == Fit::Similar) known++;
            }
            sure = known * 2 >= used.size();
            if (known == 0) return {};
            if (!sure) {
                // Only the times can tell that it is this line and not another one.
                if (!plan.timed || known < 2 || known * 4 < used.size()) return {};
                for (auto& step : used) {
                    if (step.fit == Fit::Different) step.heard = -1, step.fit = Fit::Unheard;
                }
            }
            auto const* rhythm = plan.rhythm && !backing && plan.rhythm->starts.size() == used.size() ? plan.rhythm : nullptr;
            auto at = [&](size_t i) { return i >= used.size() ? (rhythm ? rhythm->length : pace * (double)i) : rhythm ? rhythm->starts[i] : pace * (double)i; };

            std::vector<Heard> out;
            int wrong = 0;
            for (size_t i = 0; i < used.size();) {
                auto const& sung = lyrics.words[used[i].word];
                if (used[i].heard >= 0) {
                    auto word = heard[(size_t)used[i].heard];
                    if (used[i].fit != Fit::Same) wrong++;
                    // Some sites hide letters of swear words.
                    if (sung.text.find('*') == std::string::npos) word.text = sung.text, word.sound = sung.sound;
                    word.opens = false;
                    if (i == 0 && plan.timed) {
                        // The start of a line is hard to hear, so both times are fine.
                        double const off = plan.start - word.start;
                        if (off > 0.2 && off < 1.2) word.late = std::max(word.late, off);
                        if (off < -0.2 && off > -1.2) word.early = std::max(word.early, -off);
                    }
                    out.push_back(std::move(word));
                    i++;
                    continue;
                }
                // Words that were not heard are put between the ones around them.
                size_t end = i;
                while (end < used.size() && used[end].heard < 0) end++;
                double left = 0, right = 0;
                if (end < used.size()) {
                    right = heard[(size_t)used[end].heard].start;
                    if (i > 0) left = out.empty() ? from : out.back().start;
                    else if (rhythm) left = right - (at(end) - at(0));
                    else if (plan.timed && plan.start < right - 0.1 * (double)end && plan.start > right - 1.2 * (double)end) left = plan.start;
                    else left = right - at(end);
                    if (i == 0) left = std::max(left, from);
                }
                else {
                    left = out.empty() ? from : out.back().start;
                    right = std::min(to, left + at(end) - at(i - 1));
                }
                double const begin = at(i > 0 ? i - 1 : 0), scale = (right - left) / std::max(0.01, at(end) - begin);
                for (; i < end; i++) {
                    double const length = (at(i + 1) - at(i)) * scale;
                    if (length < 0.09) continue; // no room, so it was not sung
                    auto const& missing = lyrics.words[used[i].word];
                    Heard word;
                    word.text = missing.text;
                    word.sound = missing.sound;
                    word.start = left + (at(i) - begin) * scale;
                    word.end = word.start + length;
                    word.certainty = 0.5f;
                    word.early = word.late = std::min(0.5, length);
                    out.push_back(std::move(word));
                }
            }
            corrected += wrong;
            return out;
        }

        // Whether two lines are sung at the same time, and not just after each other.
        bool collide(std::vector<Heard> const& a, std::vector<Heard> const& b) {
            auto const& first = a.front().start <= b.front().start ? a : b;
            auto const& second = &first == &a ? b : a;
            return first.back().start + 0.1 > second.front().start;
        }

        std::vector<Built> build(Path const& path, std::vector<Heard> const& heard, Lyrics const& lyrics, Clock const& clock, double length, OnlineMatch& match) {
            struct Group {
                std::vector<Step> steps;
                size_t line;
                double to;  // when the next word was heard
            };
            std::vector<Group> groups;
            auto& steps = path.steps;
            for (size_t i = 0; i < steps.size();) {
                size_t const line = lyrics.words[steps[i].word].line;
                size_t end = i + 1;
                while (end < steps.size() && !steps[end].jumped && lyrics.words[steps[end].word].line == line) end++;
                std::vector<Step> all(steps.begin() + (long long)i, steps.begin() + (long long)end);
                // It may have started or stopped hearing in the middle of the line.
                for (size_t w = all.front().word; w > 0 && lyrics.words[w - 1].line == line; w--) all.insert(all.begin(), { w - 1, -1, Fit::Unheard, false });
                for (size_t w = all.back().word + 1; w < lyrics.words.size() && lyrics.words[w].line == line; w++) all.push_back({ w, -1, Fit::Unheard, false });
                double to = length;
                for (size_t k = end; k < steps.size(); k++) {
                    if (steps[k].heard < 0) continue;
                    to = heard[(size_t)steps[k].heard].start;
                    break;
                }
                groups.push_back({ std::move(all), line, to });
                i = end;
            }

            std::vector<Plan> plans(lyrics.lines);
            for (auto& word : lyrics.words) {
                if (!word.backing) plans[word.line].sound += word.sound + ' ';
            }
            for (size_t line = 0; clock.good && line < lyrics.lines; line++) {
                plans[line].timed = true;
                plans[line].start = lyrics.times[line] + clock.offset;
                plans[line].next = line + 1 < lyrics.lines ? lyrics.times[line + 1] + clock.offset : length;
            }
            // Lines are often repeated. One that was heard completely shows how the others are sung.
            std::map<std::string, Rhythm> rhythms;
            for (auto& group : groups) {
                Rhythm rhythm;
                bool complete = true;
                double last = 0;
                for (auto& step : group.steps) {
                    if (lyrics.words[step.word].backing) continue;
                    if (step.fit != Fit::Same) { complete = false; break; }
                    auto& word = heard[(size_t)step.heard];
                    rhythm.starts.push_back(word.start);
                    rhythm.certainty += word.certainty;
                    last = word.end;
                }
                for (size_t k = 1; k < rhythm.starts.size(); k++) complete = complete && rhythm.starts[k] - rhythm.starts[k - 1] < 2.5;
                if (!complete || rhythm.starts.size() < 2) continue;
                double const begin = rhythm.starts.front();
                rhythm.certainty /= (double)rhythm.starts.size();
                rhythm.length = std::max(last, rhythm.starts.back() + 0.1) - begin;
                for (auto& start : rhythm.starts) start -= begin;
                auto& best = rhythms[plans[group.line].sound];
                if (rhythm.certainty > best.certainty) best = std::move(rhythm);
            }
            for (auto& plan : plans) {
                if (auto it = rhythms.find(plan.sound); it != rhythms.end()) plan.rhythm = &it->second;
            }

            double const pace = paceOf(heard);
            std::vector<Built> out;
            std::vector<char> covered(lyrics.lines);
            double from = 0;
            for (auto& group : groups) {
                auto& plan = plans[group.line];
                double const to = plan.timed && plan.next > plan.start ? std::min(group.to, plan.next) : group.to;
                bool sure = true;
                auto words = buildLine(group.steps, heard, lyrics, plan, from, to, pace, sure, match.corrected);
                if (words.empty()) continue;
                from = words.back().end;
                covered[group.line] = true;
                out.push_back({ std::move(words), sure });
            }
            if (!clock.good) return out;

            // Lines it did not hear at all, at the time they have online.
            std::vector<Built> missing;
            for (size_t line = 0, w = 0; line < lyrics.lines; line++) {
                size_t const first = w;
                while (w < lyrics.words.size() && lyrics.words[w].line == line) w++;
                if (covered[line]) continue;
                auto& plan = plans[line];
                Built built;
                built.checked = false; // nobody knows when exactly each word is
                for (size_t k = first; k < w; k++) {
                    if (lyrics.words[k].backing) continue;
                    Heard word;
                    word.text = lyrics.words[k].text;
                    word.sound = lyrics.words[k].sound;
                    word.certainty = 0.5f;
                    built.words.push_back(std::move(word));
                }
                size_t const count = built.words.size();
                if (count < 2 || plan.start < 0) continue;
                double const full = plan.rhythm ? plan.rhythm->length : pace * (double)count;
                double const scale = std::min(1.0, (plan.next - plan.start) / full);
                if (full * scale < 0.12 * (double)count || plan.start + full * scale > length) continue;
                for (size_t k = 0; k < count; k++) {
                    auto at = [&](size_t i) { return plan.start + scale * (!plan.rhythm ? pace * (double)i : i < count ? plan.rhythm->starts[i] : full); };
                    built.words[k].start = at(k);
                    built.words[k].end = at(k + 1);
                    built.words[k].early = plan.rhythm ? 0.4 : 0.3;
                    built.words[k].late = plan.rhythm ? 0.4 : std::min(1.2, 0.3 + 0.15 * (double)k);
                }
                if (std::none_of(out.begin(), out.end(), [&](Built const& other) { return collide(other.words, built.words); })) missing.push_back(std::move(built));
            }
            // A few holes are normal. Many mean that this is another version.
            if (missing.size() * 3 <= out.size()) {
                match.added = (int)missing.size();
                for (auto& line : missing) out.push_back(std::move(line));
                std::stable_sort(out.begin(), out.end(), [](Built const& a, Built const& b) { return a.words.front().start < b.words.front().start; });
            }
            return out;
        }

        std::string trimmed(std::string text) {
            auto const junk = [](char c) { return !std::isalnum((unsigned char)c) && (unsigned char)c < 128 && c != '!' && c != '?' && c != '.'; };
            while (!text.empty() && junk(text.back())) text.pop_back();
            while (!text.empty() && junk(text.front())) text.erase(text.begin());
            return text;
        }
    }

    OnlineMatch matchOnline(ScanResult const& scan, double length, std::vector<OnlineLyrics> const& candidates) {
        OnlineMatch best;
        std::vector<Heard> const& heard = scan.heard;
        auto const sure = std::count_if(heard.begin(), heard.end(), [](Heard const& w) { return w.certainty >= 0.5f; });
        if (sure < 8) return best;

        Path bestPath;
        Lyrics bestLyrics;
        Clock bestClock;
        double bestWorth = 0;
        for (size_t c = 0; c < candidates.size(); c++) {
            auto lyrics = read(candidates[c]);
            auto path = follow(heard, lyrics);
            double const share = std::min(1.0, (double)path.same / (double)sure);
            best.share = best.found ? best.share : std::max(best.share, share);
            if (path.same < 8 || share < kOnlineShare) continue;
            auto clock = compareTimes(path, heard, lyrics);
            // The same lyrics are often there many times. Prefer good times.
            double const worth = path.score + (clock.good ? 3 : 0);
            if (best.found && worth <= bestWorth) continue;
            best.found = true;
            best.which = c;
            best.share = share;
            bestWorth = worth;
            bestPath = std::move(path);
            bestLyrics = std::move(lyrics);
            bestClock = clock;
        }
        if (!best.found) return best;

        if (bestClock.good) {
            // Now that it is clear when every line is sung, look again.
            auto path = follow(heard, bestLyrics, bestClock);
            auto clock = compareTimes(path, heard, bestLyrics);
            if (clock.good && path.same * 10 >= bestPath.same * 9) bestPath = std::move(path), bestClock = clock;
        }

        auto built = build(bestPath, heard, bestLyrics, bestClock, length, best);
        // Split what is too long for the screen, the same way as after a scan.
        std::vector<Heard> words;
        for (size_t l = 0; l < built.size(); l++) {
            built[l].words.front().opens = true;
            for (auto& word : built[l].words) {
                words.push_back(std::move(word));
                words.back().index = l;
            }
        }
        for (auto& part : splitLines(words)) {
            best.lines.push_back(toLine(part));
            best.lines.back().checked = std::all_of(part.begin(), part.end(), [&](Heard const& w) { return built[w.index].checked; });
        }
        // Things that are not online, but that were heard clearly, like shouts.
        for (auto& line : scan.lines) {
            if (std::any_of(best.lines.begin(), best.lines.end(), [&](Line const& other) {
                return line.start() < other.end() && line.end() > other.start();
            })) continue;
            best.lines.push_back(line);
            best.lines.back().checked = false;
        }
        std::stable_sort(best.lines.begin(), best.lines.end(), [](Line const& a, Line const& b) { return a.start() < b.start(); });
        // The next line can only be shown when the one before it is over.
        for (size_t l = 0; l + 1 < best.lines.size(); l++) {
            auto& word = best.lines[l].words.back();
            word.end = std::max(word.start + 0.05, std::min(word.end, best.lines[l + 1].start()));
        }
        return best;
    }

    std::vector<std::pair<std::string, std::string>> searchesFor(std::string const& name, std::string const& by) {
        auto title = simple(name), artist = trimmed(simple(by));
        // What is in brackets can be important: "Song (Someone Remix)".
        std::string plain, extra;
        int depth = 0;
        for (char c : title) {
            if (strchr("([{", c)) depth++, extra += ' ';
            else if (strchr(")]}", c)) depth = std::max(0, depth - 1), extra += ' ';
            else (depth ? extra : plain) += c;
        }
        auto withoutNoise = [](std::string const& text) {
            static constexpr char const* noise[] = {
                "cover", "remake", "remix", "mix", "edit", "vip", "official", "audio", "video", "music", "lyric", "lyrics", "original", "extended",
                "full", "version", "feat", "ft", "featuring", "prod", "free", "download", "dl", "hd", "hq", "ng", "nightcore", "instrumental", "bootleg", "flip", "by",
            };
            std::istringstream stream(text);
            std::string out;
            for (std::string word; stream >> word;) {
                std::string low;
                for (char c : word) if (std::isalnum((unsigned char)c)) low += (char)std::tolower((unsigned char)c);
                if (low.empty() || std::any_of(std::begin(noise), std::end(noise), [&](char const* n) { return low == n; })) continue;
                out += (out.empty() ? "" : " ") + word;
            }
            return out;
        };
        // "Song feat. Someone"
        auto cut = plain;
        for (char const* mark : { " feat", " ft.", " ft ", " Feat", " Ft.", " Ft ", " FEAT", " FT." }) {
            if (size_t at = cut.find(mark); at != std::string::npos && at > 0) cut.resize(at);
        }
        cut = trimmed(cut);
        std::vector<std::pair<std::string, std::string>> out;
        auto add = [&](std::string const& what, std::string const& who) {
            if (what.size() < 2 || std::find(out.begin(), out.end(), std::pair(what, who)) != out.end()) return;
            out.push_back({ what, who });
        };
        if (cut.empty()) cut = trimmed(title);
        if (!artist.empty()) add(cut, artist);
        auto inside = trimmed(withoutNoise(extra));
        if (!inside.empty()) add(cut + " " + inside, "");
        add(cut, "");
        return out;
    }
}
