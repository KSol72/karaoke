// Scans songs the way the mod does and writes the words to the out folder.
//   scan_test <fmod.dll> <model> <threads> <out folder> <song file>...
// Compile with /EHs /I<src\core> /I<whisper.cpp include> /I<ggml include>, and
// LyricScanner.cpp also with /Dwhisper_full=whisper_full_or_fail
#define NOMINMAX
#include <Windows.h>

#include "LyricScanner.hpp"

#include <fmod_common.h>
#include <whisper.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace karaoke;

// SCAN_BREAK pretends that the graphics driver fails in the middle of a song, once.
// The real engine throws out of the same C function when that happens.
extern "C" int whisper_full_or_fail(whisper_context* context, whisper_full_params params, float const* samples, int count) {
    static int calls = 0;
    if (getenv("SCAN_BREAK") && ++calls == 3) {
        fprintf(stderr, "pretending that the driver failed\n");
        throw std::runtime_error("device lost");
    }
    return whisper_full(context, params, samples, count);
}
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// The game's own decoder, through its plain C functions.
struct Fmod {
    HMODULE dll;
    void* system = nullptr;
    template <class... A> int call(char const* name, A... args) {
        auto f = reinterpret_cast<int(__stdcall*)(A...)>(GetProcAddress(dll, name));
        return f ? f(args...) : -1;
    }
    explicit Fmod(char const* path) : dll(LoadLibraryA(path)) {
        call("FMOD_System_Create", &system, 0x00020223u);
        call("FMOD_System_SetOutput", system, 2);
        call("FMOD_System_Init", system, 32, 0u, (void*)nullptr);
    }
    std::vector<float> decode(char const* song) {
        void* sound = nullptr;
        double t0 = now();
        // Same as in the mod. SCAN_SLOW uses the default buffer, to compare.
        FMOD_CREATESOUNDEXINFO info{};
        info.cbsize = sizeof(info);
        info.filebuffersize = getenv("SCAN_SLOW") ? 0 : 1 << 20;
        if (call("FMOD_System_CreateSound", system, song, 0x80u | 0x200u | 0x4000u, &info, &sound) != 0) return {};
        int channels = 0, bits = 0;
        float rate = 0;
        call("FMOD_Sound_GetFormat", sound, (int*)nullptr, (int*)nullptr, &channels, &bits);
        call("FMOD_Sound_GetDefaults", sound, &rate, (int*)nullptr);
        call("FMOD_Sound_SeekData", sound, 0u);
        double t1 = now();
        std::vector<float> pcm;
        std::vector<char> chunk(1 << 16);
        for (;;) {
            unsigned read = 0;
            int r = call("FMOD_Sound_ReadData", sound, (void*)chunk.data(), (unsigned)chunk.size(), &read);
            if (bits == 16) for (unsigned i = 0; i + 1 < read; i += 2) pcm.push_back(*reinterpret_cast<int16_t*>(&chunk[i]) / 32768.f);
            else for (unsigned i = 0; i + 3 < read; i += 4) pcm.push_back(*reinterpret_cast<float*>(&chunk[i]));
            if (r != 0 || read == 0) break;
        }
        call("FMOD_Sound_Release", sound);
        double t2 = now();
        uint64_t hash = 0;
        for (float value : pcm) hash = hash * 1099511628211ull + (uint64_t)(int64_t)(value * 32768);
        auto out = toScanFormat(pcm.data(), pcm.size() / (size_t)channels, channels, rate);
        fprintf(stderr, "open %.2fs, decode %.2fs, convert %.2fs (%.0f Hz, %d channels, %d bits, hash %016llx)\n", t1 - t0, t2 - t1, now() - t2, rate, channels, bits, (unsigned long long)hash);
        return out;
    }
};

int main(int argc, char** argv) {
    if (argc < 6) return 2;
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    setvbuf(stdout, nullptr, _IONBF, 0);
    Fmod fmod(argv[1]);
    LyricScanner scanner;
    std::string error;
    double t0 = now();
    // SCAN_CARD=off uses only the processor.
    auto card = getenv("SCAN_CARD");
    if (!scanner.load(argv[2], error, !card || strcmp(card, "off"))) { printf("%s\n", error.c_str()); return 1; }
    fprintf(stderr, "model loaded in %.1fs, on: %s\n", now() - t0, scanner.card().empty() ? "the processor" : scanner.card().c_str());
    LyricScanner::Options options;
    options.threads = atoi(argv[3]);
    for (int i = 5; i < argc; i++) {
        t0 = now();
        auto audio = fmod.decode(argv[i]);
        double decoded = now();
        // SCAN_FROM and SCAN_TO (seconds) scan only a part, to keep tests short.
        double from = getenv("SCAN_FROM") ? atof(getenv("SCAN_FROM")) : 0;
        double to = getenv("SCAN_TO") ? atof(getenv("SCAN_TO")) : 1e6;
        audio.resize(std::min(audio.size(), (size_t)(to * 16000)));
        audio.erase(audio.begin(), audio.begin() + (long long)std::min(audio.size(), (size_t)(from * 16000)));
        // SCAN_CANCEL (seconds) presses Stop after that time.
        std::atomic<bool> cancel = false;
        options.cancel = &cancel;
        std::thread presser;
        if (auto after = getenv("SCAN_CANCEL")) presser = std::thread([&cancel, after] {
            Sleep((DWORD)(atof(after) * 1000));
            cancel = true;
        });
        auto result = scanner.scan(audio, options);
        if (presser.joinable()) presser.join();
        char const* names[] = { "LYRICS", "no lyrics", "not English", "cancelled", "FAILED" };
        size_t words = 0;
        for (auto& line : result.lines) words += line.words.size();
        auto id = std::filesystem::path(argv[i]).stem().string();
        printf("%-9s %-11s %3zu lines %4zu words, certainty %.2f, dropped %3d | %3.0fs song, decode %.1fs, scan %.1fs %s\n", id.c_str(),
            names[(int)result.verdict], result.lines.size(), words, result.confidence, result.dropped, audio.size() / 16000.0, decoded - t0, now() - decoded, result.error.c_str());
        std::ofstream out(std::filesystem::path(argv[4]) / (id + ".txt"));
        for (size_t l = 0; l < result.lines.size(); l++)
            for (auto& w : result.lines[l].words) out << l << ' ' << w.text << ' ' << w.start + from << ' ' << w.end + from << ' ' << w.early << ' ' << w.late << '\n';
        // Everything it heard, for match_test.
        std::ofstream heard(std::filesystem::path(argv[4]) / (id + ".heard"));
        heard << audio.size() / 16000.0 << '\n';
        for (auto& w : result.heard) heard << w.text << ' ' << w.start << ' ' << w.end << ' ' << w.certainty << ' ' << w.early << ' ' << w.late << ' ' << w.opens << '\n';
    }
    return 0;
}
