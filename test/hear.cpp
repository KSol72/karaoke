// Shows what the recognizer hears for every line of a lyric file.
//   hear <timings> <wav> <from> <to>
// Runs about 6 times faster than real time. Compile with /I<folder of SpeechEngine.hpp>
#include "SpeechEngine.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <thread>

using namespace karaoke;

int main(int argc, char** argv) {
    if (argc < 5) return 2;
    struct Timed { int line; std::string text; double start; };
    std::vector<Timed> words;
    std::map<int, std::vector<std::string>> byLine;
    std::ifstream timings(argv[1]);
    int line;
    std::string text;
    double start, end;
    while (timings >> line >> text >> start >> end) {
        words.push_back({ line, normalizeWord(text), start });
        byLine[line].push_back(normalizeWord(text));
    }
    std::vector<std::vector<std::string>> lines;
    for (auto& [_, l] : byLine) lines.push_back(l);

    std::ifstream file(argv[2], std::ios::binary);
    std::vector<char> data((std::istreambuf_iterator<char>(file)), {});
    auto samples = reinterpret_cast<int16_t const*>(data.data() + 44);
    size_t count = (data.size() - 44) / 2;
    double from = atof(argv[3]), to = atof(argv[4]);

    SpeechEngine engine;
    engine.start(lines);
    while (!engine.ready()) std::this_thread::sleep_for(std::chrono::milliseconds(5));

    std::vector<HeardWord> all;
    auto poll = [&] {
        for (auto& phrase : engine.poll())
            for (auto& word : phrase)
                if (word.final) all.push_back(word);
    };
    size_t const chunk = 1600;
    std::vector<int16_t> silence(chunk);
    size_t stop = (size_t)(to * kSampleRate);
    for (size_t i = (size_t)(from * kSampleRate); i < stop + 3 * kSampleRate; i += chunk) {
        engine.push(i < stop && i + chunk <= count ? samples + i : silence.data(), chunk);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        poll();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    poll();

    int hits = 0, wanted = 0;
    for (size_t i = 0; i < words.size();) {
        size_t next = i;
        while (next < words.size() && words[next].line == words[i].line) next++;
        if (words[i].start >= from && words[i].start <= to) {
            printf("%2d want:", words[i].line + 1);
            for (size_t w = i; w < next; w++) {
                printf(" %s", words[w].text.c_str());
                wanted++;
                for (auto& h : all) {
                    if (soundKey(h.text) == soundKey(words[w].text) && std::abs(h.start + from - words[w].start) < 0.6) { hits++; break; }
                }
            }
            printf("  | heard:");
            for (auto& h : all) {
                double at = h.start + from;
                if (at >= words[i].start - 0.6 && at <= words[next - 1].start + 0.6) printf(" %s(%.1f)", h.text.c_str(), h.confidence);
            }
            printf("\n");
        }
        i = next;
    }
    printf("HITS %d of %d\n", hits, wanted);
    fflush(stdout);
    std::_Exit(0);
}
