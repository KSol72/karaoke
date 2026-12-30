// Compares scanned songs with lyrics from the internet, the way the mod does.
//   match_test logic
//   match_test <folder of scan_test> <folder with lyrics> <song> <lyrics of> [out file]
// Compile it with /std:c++latest /EHs /utf-8 /I<src\core> /I<whisper.cpp include> /I<ggml include>
// together with LyricMatch, LyricScanner, SpeechEngine, Judge and SoundKey.cpp from src\core. Link it
// with the whisper and ggml libraries, ole32, sapi, advapi32 and normaliz.
//
// The lyrics are text files named <song>.lyr. Every result of a search on LRCLIB starts with a line
// "##N <seconds>	<title>	<artist>" with tabs, then come its lines, each after "##S " (with times)
// or "##P " (without).
#define NOMINMAX
#include "LyricMatch.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

using namespace karaoke;

static ScanResult readScan(std::string const& base, double& length) {
    ScanResult scan;
    std::ifstream heard(base + ".heard");
    heard >> length;
    LyricScanner::Heard w;
    while (heard >> w.text >> w.start >> w.end >> w.certainty >> w.early >> w.late >> w.opens) {
        w.sound = soundKey(normalizeWord(w.text));
        scan.heard.push_back(w);
    }
    std::ifstream lines(base + ".txt");
    size_t line = 0;
    Word word;
    while (lines >> line >> word.text >> word.start >> word.end >> word.early >> word.late) {
        if (scan.lines.size() <= line) scan.lines.resize(line + 1);
        scan.lines[line].words.push_back(word);
    }
    std::erase_if(scan.lines, [](Line const& l) { return l.words.empty(); });
    return scan;
}

static std::vector<OnlineLyrics> readLyrics(std::string const& path) {
    std::vector<OnlineLyrics> out;
    std::ifstream file(path, std::ios::binary);
    std::string line;
    while (std::getline(file, line)) {
        if (line.starts_with("##S ")) out.back().synced += line.substr(4) + "\n";
        else if (line.starts_with("##P ")) out.back().plain += line.substr(4) + "\n";
        else if (line.starts_with("##N ")) {
            auto& lyrics = out.emplace_back();
            size_t a = line.find('\t'), b = line.find('\t', a + 1);
            lyrics.duration = atof(line.c_str() + 4);
            lyrics.title = line.substr(a + 1, b - a - 1);
            lyrics.artist = line.substr(b + 1);
        }
    }
    return out;
}

static int failures = 0;
#define CHECK(what) do { bool ok_ = (what); printf("%s  %s\n", ok_ ? "ok  " : "FAIL", #what); if (!ok_) failures++; } while (0)

// "word@time word@time", with a line for every phrase.
static ScanResult pretend(std::vector<char const*> phrases) {
    ScanResult scan;
    for (auto phrase : phrases) {
        std::istringstream stream(phrase);
        bool opens = true;
        std::vector<HeardLyric> words;
        for (std::string word; stream >> word; opens = false) {
            size_t at = word.find('@');
            double start = atof(word.c_str() + at + 1);
            if (!words.empty()) words.back().end = std::min(words.back().end, start);
            words.push_back({ word.substr(0, at), soundKey(normalizeWord(word.substr(0, at))), start, start + 0.4, 0.9f, 0, 0, opens });
        }
        scan.heard.insert(scan.heard.end(), words.begin(), words.end());
        scan.lines.push_back(toLine(words));
    }
    return scan;
}

static std::string textOf(Line const& line) {
    std::string out;
    for (auto& word : line.words) out += (out.empty() ? "" : " ") + word.text;
    return out;
}

static int logic() {
    // Made up for this test.
    OnlineLyrics right{ "Paper Robot", "Nobody", 60, "",
        "[00:10.00] My paper robot learned to swim today\n[00:14.00] He folded into every shape of gray\n[00:18.00] (oh robot) Nothing in the ocean made him stay\n"
        "[00:22.00] So we build another one\n[00:26.00] Out of tape and morning sun\n[00:30.00] Tell the river we have won\n[00:34.00] [Chorus]\n[00:38.00] Caf\xC3\xA9 lanterns don\xE2\x80\x99t burn out\n" };
    OnlineLyrics wrong{ "Paper Robot", "Somebody Else", 60, "I went to the store and I bought you a car\nyou said that the car was not nearly as far\nas the one that you had when you went to the bar\nso I sold it again and I bought a guitar\n", "" };
    auto scan = pretend({
        "My@11 paper@11.4 robot@11.8 learned@12.3 to@12.6 swim@12.8 today@13.2",
        "He@15 folded@15.3 in@15.7 every@16 shape@16.4 of@16.8 grey@17",          // "into" was heard wrong
        "Nothing@19 the@19.8 ocean@20 made@20.4 him@20.7 stay@21",                // "in" is missing
        "Out@27 of@27.3 tape@27.5 and@27.9 morning@28.2 son@28.7",                // the line before it is missing
        "Tell@31 the@31.3 river@31.5 we@32 have@32.3 won@32.6",
        "Cafe@39 lanterns@39.5 don't@40 burn@40.4 out@40.8",
        "Everybody@50 jump@50.5 around@51",                                        // not online
    });
    auto match = matchOnline(scan, 60, { wrong, right });
    CHECK(match.found && match.which == 1 && match.share > 0.8);
    CHECK(!matchOnline(scan, 60, { wrong }).found);
    CHECK(!matchOnline(scan, 60, {}).found);
    CHECK(match.lines.size() == 8);
    if (match.lines.size() == 8) {
        CHECK(textOf(match.lines[1]) == "He folded into every shape of gray" && match.lines[1].checked);
        CHECK(textOf(match.lines[2]) == "Nothing in the ocean made him stay");
        CHECK(match.lines[2].words[1].start > 19 && match.lines[2].words[1].start < 19.8 && match.lines[2].words[1].early > 0);
        // Not heard, so its time comes from the internet: 22 s, and this song is 1 s later.
        CHECK(textOf(match.lines[3]) == "So we build another one" && !match.lines[3].checked && match.added == 1);
        CHECK(std::abs(match.lines[3].start() - 23) < 0.05);
        CHECK(textOf(match.lines[6]) == "Cafe lanterns don't burn out");
        CHECK(textOf(match.lines[7]) == "Everybody jump around" && !match.lines[7].checked);
    }
    else for (auto& line : match.lines) printf("      %.2f %s\n", line.start(), textOf(line).c_str());

    // Cut and repeated, like songs in levels often are.
    auto cut = pretend({ "So@1 we@1.3 build@1.6 another@2 one@2.5", "Out@3 of@3.3 tape@3.5 and@3.9 morning@4.2 sun@4.7",
        "So@6 we@6.3 build@6.6 another@7 one@7.5", "Out@8 of@8.3 tape@8.5 and@8.9 morning@9.2 sun@9.7", "My@11 paper@11.4 robot@11.8 learned@12.3 to@12.6 swim@12.8 today@13.2" });
    match = matchOnline(cut, 20, { right });
    CHECK(match.found && match.lines.size() == 5 && match.added == 0);
    CHECK(match.lines.size() == 5 && match.lines[2].start() == 6 && textOf(match.lines[4]).starts_with("My paper"));

    // A line that ends like the ones after it. Only the end of it and two of the
    // others were heard, and the times are what tells them apart.
    OnlineLyrics echo{ "Lantern Song", "Nobody", 60, "",
        "[00:02.00] Hold the lantern a little higher\n[00:06.00] Count the windows across the water\n[00:10.00] Will you carry the moon for somebody new?\n"
        "[00:15.00] Somebody new?\n[00:17.50] Somebody new?\n[00:20.00] Somebody new?\n[00:22.50] Somebody new?\n"
        "[00:28.00] Every candle remembers the winter\n[00:32.00] Every harbour is made of paper\n[00:36.00] Will you carry the moon for somebody new?\n[00:41.00] Nothing left but the sound of thunder\n[00:45.00] Morning is waiting behind the mountain\n" };
    auto heard = pretend({
        "Hold@2 the@2.4 lantern@2.8 a@3.3 little@3.5 higher@4", "Count@6 the@6.4 windows@6.8 across@7.3 the@7.8 water@8.1",
        "Oily@10.2 Dolores@11 for@12 somebody@12.5 new@13.3", "Somebody@15.1 new@15.9",
        "Every@28 candle@28.4 remembers@28.9 the@29.5 winter@29.8", "Every@32 harbour@32.4 is@32.9 made@33.2 of@33.5 paper@33.8",
        "Will@36 you@36.3 carry@36.6 the@37 moon@37.4 for@38 somebody@38.5 new@39.3", "Nothing@41 left@41.4 but@41.8 the@42 sound@42.3 of@42.7 thunder@43",
        "Morning@45 is@45.4 waiting@45.8 behind@46.3 the@46.8 mountain@47",
    });
    match = matchOnline(heard, 60, { echo });
    CHECK(match.found && match.lines.size() == 12);
    if (match.lines.size() == 12) {
        auto& line = match.lines[2];
        CHECK(textOf(line) == "Will you carry the moon for somebody new?" && !line.checked);
        CHECK(std::abs(line.start() - 10) < 0.2 && line.words[6].start == 12.5 && line.end() > 13.3 && line.end() < 14.5);
        // In between they go like the last time this line was sung.
        CHECK(std::abs(line.words[2].start - 10.6) < 0.2 && std::abs(line.words[4].start - 11.4) < 0.2);
        CHECK(match.lines[3].checked && match.lines[3].start() == 15.1);
        for (int k = 0; k < 3; k++) CHECK(textOf(match.lines[4 + k]) == "Somebody new?" && std::abs(match.lines[4 + k].start() - (17.5 + 2.5 * k)) < 0.2 && match.lines[4 + k].words[0].late > 0);
        CHECK(textOf(match.lines[7]) == "Every candle remembers the winter" && match.lines[7].start() == 28 && match.added == 3);
    }
    else for (auto& line : match.lines) printf("      %.2f %s\n", line.start(), textOf(line).c_str());

    auto first = [](char const* title, char const* artist) {
        std::string out;
        for (auto& [a, b] : searchesFor(title, artist)) out += "<" + a + "|" + b + ">";
        return out;
    };
    CHECK(first("XO (Eden Cover & Remake)", "") == "<XO Eden|><XO|>");
    CHECK(first("Any Other Way (feat. Ivy Marie)", "Boom Kitty") == "<Any Other Way|Boom Kitty><Any Other Way Ivy Marie|><Any Other Way|>");
    CHECK(first("-Time Machine-", "Waterflame") == "<Time Machine|Waterflame><Time Machine|>");
    CHECK(first("I Can't Fix You feat. Crusher-P", "The Living Tombstone") == "<I Can't Fix You|The Living Tombstone><I Can't Fix You|>");
    CHECK(first("", "").empty());
    // Letters the game has no pictures for.
    CHECK(first("D\u00E9j\u00E0 Vu \u2013 \u00C5ngstr\u00F6m", "Beyonc\u00E9") == "<Deja Vu Angstrom|Beyonce><Deja Vu Angstrom|>");
    CHECK(first("Don\u2019t Stop\u2026", "M\u00F8me") == "<Don't Stop...|Mome><Don't Stop...|>");
    CHECK(first("\uFF21\uFF22\uFF23 Stra\u00DFe", "\u0152uvre") == "<ABC Strasse|OEuvre><ABC Strasse|>");
    CHECK(first("\u30C0\u30F3\u30B9 Dance", "\xFF\xFE") == "<Dance|>");
    // Only whole words, however they are written.
    CHECK(first("Night Drive FEATURING Someone", "") == "<Night Drive|>");
    CHECK(first("Hidden Features", "") == "<Hidden Features|>");
    CHECK(first("Ft. Lauderdale", "") == "<Ft. Lauderdale|>");
    printf("%d failed\n", failures);
    return failures ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "logic")) return logic();
    if (argc < 5) return 2;
    double length = 0;
    auto scan = readScan(std::string(argv[1]) + "/" + argv[3], length);
    auto lyrics = readLyrics(std::string(argv[2]) + "/" + argv[4] + ".lyr");
    auto began = std::chrono::steady_clock::now();
    auto match = matchOnline(scan, length, lyrics);
    double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    size_t before = 0, after = 0, checked = 0;
    for (auto& l : scan.lines) before += l.words.size();
    for (auto& l : match.lines) after += l.words.size(), checked += l.checked;
    printf("%-7s with %-7s: %-5s share %.2f, %.2fs", argv[3], argv[4], match.found ? "MATCH" : "no", match.share, took);
    if (match.found) {
        auto& used = lyrics[match.which];
        printf(" | %s - %s (%.0fs, song %.0fs, %s) | %zu lines %zu words -> %zu lines %zu words, %zu checked, %d words corrected, %d lines added",
            used.artist.c_str(), used.title.c_str(), used.duration, length, used.synced.empty() ? "no times" : "times", scan.lines.size(), before, match.lines.size(), after, checked, match.corrected, match.added);
    }
    printf("\n");
    if (argc > 5) {
        std::ofstream out(argv[5]);
        for (size_t l = 0; l < match.lines.size(); l++)
            for (auto& w : match.lines[l].words) out << l << ' ' << w.text << ' ' << w.start << ' ' << w.end << ' ' << w.early << ' ' << w.late << ' ' << match.lines[l].checked << '\n';
    }
    return 0;
}
