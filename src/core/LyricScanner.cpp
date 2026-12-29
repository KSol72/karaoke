#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "LyricScanner.hpp"

#include <ggml-backend.h>
#include <whisper.h>

#include <Windows.h>
#include <intrin.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <thread>

namespace karaoke {
    namespace {
        using Heard = LyricScanner::Heard;
        constexpr double kRate = 16000;
        constexpr double kPi = 3.14159265358979323846;

        constexpr size_t kLongLine = 9;     // words, more do not fit on the screen
        constexpr double kLinePause = 1.6;  // from the start of a word to the next
        // The song is heard in separate windows. Letting the engine walk through
        // the song by itself makes it lose whole verses after a quiet part.
        constexpr double kWindow = 28;
        constexpr double kStep = 24;

        // Where the first strong sound is in a part of the song. The engine only
        // knows where a word ends, and after a pause the start can be anywhere
        // since the previous one. High voices and consonants are in 1.5-7 kHz.
        double findOnset(std::vector<float> const& audio, double from, double to) {
            constexpr size_t N = 1024, hop = 160;
            constexpr size_t low = 1500 * N / 16000, high = 7000 * N / 16000;
            double const middle = N / 2 / kRate;
            auto first = (long long)((from - middle) * kRate / hop) - 3, last = (long long)((to - middle) * kRate / hop);
            if (last - first < 8) return from;
            std::vector<std::vector<float>> frames;
            std::vector<std::complex<float>> x(N);
            for (long long f = first; f < last; f++) {
                for (size_t i = 0; i < N; i++) {
                    long long at = f * (long long)hop + (long long)i;
                    float value = at >= 0 && at < (long long)audio.size() ? audio[(size_t)at] : 0;
                    x[i] = value * (0.5f - 0.5f * (float)std::cos(2 * kPi * (double)i / (N - 1)));
                }
                for (size_t i = 1, j = 0; i < N; i++) {
                    size_t bit = N >> 1;
                    for (; j & bit; bit >>= 1) j ^= bit;
                    j ^= bit;
                    if (i < j) std::swap(x[i], x[j]);
                }
                for (size_t size = 2; size <= N; size <<= 1) {
                    auto step = std::polar(1.f, -2 * (float)kPi / (float)size);
                    for (size_t i = 0; i < N; i += size) {
                        std::complex<float> turn = 1;
                        for (size_t k = 0; k < size / 2; k++, turn *= step) {
                            auto a = x[i + k], b = x[i + k + size / 2] * turn;
                            x[i + k] = a + b;
                            x[i + k + size / 2] = a - b;
                        }
                    }
                }
                auto& row = frames.emplace_back(high - low);
                for (size_t k = low; k < high; k++) row[k - low] = std::log1p(20 * std::abs(x[k]));
            }
            std::vector<float> rise(frames.size());
            for (size_t f = 3; f < frames.size(); f++) {
                for (size_t k = 0; k < high - low; k++) rise[f] += std::max(0.f, frames[f][k] - frames[f - 3][k]);
            }
            float const most = *std::max_element(rise.begin(), rise.end());
            for (size_t f = 3; f < rise.size(); f++) {
                if (rise[f] >= 0.6f * most) return std::max(from, (double)((first + (long long)f) * (long long)hop) / kRate + middle);
            }
            return from;
        }

        // The number whisper knows a graphics card by, or -1 if there is no good
        // one. Laptops often have two, and the first is usually the slow one.
        int findCard(std::string& name) {
            // Vulkan comes with the graphics driver. Without this check the engine
            // would crash on computers that do not have it.
            static bool const vulkan = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) != nullptr;
            if (!vulkan) {
                _putenv_s("GGML_DISABLE_VULKAN", "1");
                return -1;
            }
            int best = -1, number = 0;
            size_t bestMemory = 0;
            for (size_t i = 0; i < ggml_backend_dev_count(); i++) {
                ggml_backend_dev_props props{};
                ggml_backend_dev_get_props(ggml_backend_dev_get(i), &props);
                bool const real = props.type == GGML_BACKEND_DEVICE_TYPE_GPU;
                if (!real && props.type != GGML_BACKEND_DEVICE_TYPE_IGPU) continue;
                int const current = number++;
                // The ones inside processors are skipped. On a UHD 770 this took as
                // long as on the processor itself.
                if (!real || props.memory_free < 1500ull * 1024 * 1024 || props.memory_total <= bestMemory) continue;
                best = current;
                bestMemory = props.memory_total;
                name = props.description ? props.description : "graphics card";
            }
            return best;
        }

        bool isWordStart(char const* token) {
            return token[0] == ' ';
        }

        // To notice when one word is "heard" again and again in a drum loop.
        bool looksRepeated(std::vector<Heard> const& words, size_t i) {
            size_t same = 0;
            for (size_t k = i > 6 ? i - 6 : 0; k < words.size() && k <= i + 6; k++) {
                if (words[k].sound == words[i].sound) same++;
            }
            return same >= 7;
        }

        // Faster than anyone can sing. Made up words often have no length at all.
        constexpr double kFastestWord = 0.08;

        // The engine learned from videos, and says goodbye when it hears nothing.
        // Only taken out where nobody sings, because a song can have these too.
        void dropGoodbyes(std::vector<Heard>& words) {
            constexpr char const* kPhrases[] = {
                "we'll be right back", "we'll see you next time", "i'll see you next time", "see you next time",
                "see you in the next video", "thank you for watching", "thanks for watching", "please subscribe",
            };
            for (char const* text : kPhrases) {
                std::vector<std::string> phrase;
                std::istringstream stream(text);
                for (std::string word; stream >> word;) phrase.push_back(soundKey(normalizeWord(word)));
                for (size_t i = 0; i + phrase.size() <= words.size();) {
                    size_t const end = i + phrase.size();
                    bool found = true;
                    for (size_t k = 0; k < phrase.size() && found; k++) found = words[i + k].sound == phrase[k];
                    if (found) {
                        bool const tooFast = words[end - 1].end - words[i + 1].start < kFastestWord * (double)(phrase.size() - 1);
                        bool alone = true;
                        for (size_t k = 0; k < words.size() && alone; k++) {
                            if ((k >= i && k < end) || words[k].certainty < 0.4f) continue;
                            alone = words[k].start < words[i].start - 8 || words[k].start > words[end - 1].end + 8;
                        }
                        if (tooFast || alone) {
                            words.erase(words.begin() + (long long)i, words.begin() + (long long)end);
                            continue;
                        }
                    }
                    i++;
                }
            }
        }
    }

    std::vector<float> toScanFormat(float const* in, size_t frames, int channels, double rate) {
        std::vector<float> mono(frames);
        for (size_t i = 0; i < frames; i++) {
            float sum = 0;
            for (int c = 0; c < channels; c++) sum += in[i * channels + c];
            mono[i] = sum / channels;
        }
        if (rate == kRate || frames == 0) return mono;

        // Windowed sinc. The table has the filter at 256 positions between samples.
        double const cutoff = std::min(1.0, kRate / rate) * 0.95;
        int const half = (int)std::ceil(16 / cutoff);
        int const steps = 256;
        std::vector<float> table((size_t)(steps + 1) * (2 * half));
        for (int s = 0; s <= steps; s++) {
            double sum = 0;
            auto row = &table[(size_t)s * 2 * half];
            for (int k = 0; k < 2 * half; k++) {
                double x = (k - half + 1) - (double)s / steps;
                double w = std::abs(x) < half ? 0.5 + 0.5 * std::cos(kPi * x / half) : 0;
                double v = x == 0 ? cutoff : std::sin(kPi * cutoff * x) / (kPi * x);
                row[k] = (float)(v * w);
                sum += row[k];
            }
            for (int k = 0; k < 2 * half; k++) row[k] = (float)(row[k] / sum);
        }
        size_t count = (size_t)((double)frames * kRate / rate);
        std::vector<float> out(count);
        for (size_t i = 0; i < count; i++) {
            double at = (double)i * rate / kRate;
            auto base = (long long)at;
            auto row = &table[(size_t)std::lround((at - (double)base) * steps) * 2 * half];
            float sum = 0;
            for (int k = 0; k < 2 * half; k++) {
                long long j = base + k - half + 1;
                if (j >= 0 && j < (long long)frames) sum += mono[(size_t)j] * row[k];
            }
            out[i] = sum;
        }
        return out;
    }

    bool LyricScanner::supported() {
        int r[4];
        __cpuid(r, 0);
        if (r[0] < 7) return false;
        __cpuid(r, 1);
        bool const fma = r[2] & (1 << 12), f16c = r[2] & (1 << 29), osxsave = r[2] & (1 << 27);
        if (!fma || !f16c || !osxsave || (_xgetbv(0) & 6) != 6) return false;
        __cpuidex(r, 7, 0);
        return (r[1] & (1 << 5)) && (r[1] & (1 << 8)); // AVX2 and BMI2
    }

    LyricScanner::~LyricScanner() {
        if (m_context) whisper_free(m_context);
    }

    bool LyricScanner::load(std::string const& path, std::string& error, bool allowCard) {
        if (!supported()) {
            error = "Your processor is too old to scan songs";
            return false;
        }
        whisper_log_set([](ggml_log_level, char const*, void*) {}, nullptr);
        if (m_context) whisper_free(m_context);
        m_context = nullptr;
        m_path = path;
        m_card.clear();
        auto params = whisper_context_default_params();
        params.flash_attn = false; // does not work together with the word times
        params.dtw_token_timestamps = true;
        params.dtw_aheads_preset = WHISPER_AHEADS_LARGE_V3_TURBO;
        params.gpu_device = allowCard ? findCard(m_card) : -1;
        if (params.gpu_device >= 0) {
            params.use_gpu = true;
            try {
                m_context = whisper_init_from_file_with_params(path.c_str(), params);
            }
            catch (std::exception const&) {}
            if (m_context) return true;
            m_card.clear();
        }
        params.use_gpu = false;
        params.gpu_device = 0;
        m_context = whisper_init_from_file_with_params(path.c_str(), params);
        if (!m_context) error = "The speech model could not be loaded";
        return m_context != nullptr;
    }

    std::vector<Heard> LyricScanner::listen(std::vector<float> const& audio, double from, Options const& options, bool& ok) {
        std::vector<Heard> out;
        auto first = (size_t)(std::max(0.0, from) * kRate);
        auto last = std::min(audio.size(), (size_t)(std::max(0.0, from + kWindow) * kRate));
        ok = true;
        if (first + (size_t)kRate > last) return out;
        double loud = 0;
        for (size_t i = first; i < last; i++) loud += audio[i] * audio[i];
        if (std::sqrt(loud / (double)(last - first)) < 0.002) return out;
        double base = (double)first / kRate;

        auto params = whisper_full_default_params(WHISPER_SAMPLING_BEAM_SEARCH);
        params.beam_search.beam_size = 5;
        params.n_threads = options.threads;
        params.language = "en";
        params.no_context = true;       // one wrong line should not cause the next one
        params.temperature_inc = 0;     // guessing again makes it invent things
        params.suppress_nst = true;
        params.print_progress = params.print_realtime = params.print_timestamps = params.print_special = false;

        // Exactly one look at this window, not another one at what is left of it.
        int looks = 0;
        params.encoder_begin_callback_user_data = &looks;
        params.encoder_begin_callback = [](whisper_context*, whisper_state*, void* data) {
            return (*static_cast<int*>(data))++ == 0;
        };
        params.abort_callback_user_data = const_cast<std::atomic<bool>*>(options.cancel);
        params.abort_callback = [](void* data) {
            return data && static_cast<std::atomic<bool> const*>(data)->load();
        };
        if (whisper_full(m_context, params, audio.data() + first, (int)(last - first)) != 0) {
            ok = false;
            return out;
        }

        auto const special = whisper_token_eot(m_context);
        double previousEnd = base;
        struct Gap { double before, firstEnd; };
        std::vector<Gap> gaps; // one for every word
        for (int s = 0; s < whisper_full_n_segments(m_context); s++) {
            bool fresh = true;
            float sum = 0;
            int parts = 0;
            for (int t = 0; t < whisper_full_n_tokens(m_context, s); t++) {
                auto token = whisper_full_get_token_data(m_context, s, t);
                if (token.id >= special) continue;
                char const* text = whisper_full_get_token_text(m_context, s, t);
                // The engine notes when it moved on to the next token, which
                // makes this the end of the token and not the start.
                double end = token.t_dtw >= 0 ? base + token.t_dtw / 100.0 : previousEnd;
                if (fresh || isWordStart(text)) {
                    out.push_back({ .start = previousEnd, .end = end, .opens = fresh });
                    gaps.push_back({ previousEnd, end });
                    sum = 0;
                    parts = 0;
                    fresh = false;
                }
                auto& word = out.back();
                word.text += isWordStart(text) ? text + 1 : text;
                // Punctuation says nothing about how sure it is about the word.
                if (!normalizeWord(text).empty()) {
                    sum += token.p;
                    word.certainty = sum / ++parts;
                    word.end = end;
                }
                previousEnd = end;
            }
        }
        // Most words start where the previous one ended. The others had a pause
        // before them.
        std::vector<double> lengths;
        for (auto& gap : gaps) lengths.push_back(gap.firstEnd - gap.before);
        double usual = 0.4;
        if (lengths.size() >= 5) {
            std::nth_element(lengths.begin(), lengths.begin() + (long long)lengths.size() / 2, lengths.end());
            usual = lengths[lengths.size() / 2];
        }
        for (size_t i = 0; i < out.size(); i++) {
            auto [before, firstEnd] = gaps[i];
            if (firstEnd - before <= std::max(0.55, 1.6 * usual)) continue;
            double from = std::max(before - 0.05, firstEnd - 2.0), to = firstEnd - 0.18;
            out[i].start = findOnset(audio, from, to);
            out[i].early = std::max(0.0, out[i].start - from);
            out[i].late = std::max(0.0, to - out[i].start);
        }
        for (auto& word : out) word.sound = soundKey(normalizeWord(word.text));
        std::erase_if(out, [](Heard const& w) { return w.sound.empty(); });
        return out;
    }

    std::vector<Heard> LyricScanner::pass(std::vector<float> const& audio, double offset, std::vector<Heard> const* only, Options const& options, float progressFrom, float progressTo, bool& ok) {
        std::vector<Heard> out;
        double const length = (double)audio.size() / kRate;
        std::vector<double> windows;
        for (double from = offset; from < length - 1; from += kStep) {
            // The second time, only where there was something the first time.
            if (only && std::none_of(only->begin(), only->end(), [&](Heard const& w) {
                return w.certainty > 0.4f && w.start > from && w.start < from + kWindow;
            })) continue;
            windows.push_back(from);
        }
        for (size_t i = 0; i < windows.size(); i++) {
            if (options.progress) options.progress(progressFrom + (progressTo - progressFrom) * (float)i / (float)windows.size());
            while (options.pause && *options.pause && !(options.cancel && *options.cancel)) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            auto words = listen(audio, windows[i], options, ok);
            if (!ok) return out;
            // Windows overlap. Switch to the new one in the middle of the overlap.
            double cut = windows[i] + (kWindow - kStep) / 2;
            bool joined = i > 0 && windows[i] - windows[i - 1] < kWindow;
            if (joined) std::erase_if(out, [&](Heard const& w) { return w.start >= cut; });
            for (auto& word : words) {
                if (joined && word.start < cut) continue;
                if (!out.empty() && out.back().sound == word.sound && std::abs(word.start - out.back().start) < 0.15) continue;
                out.push_back(std::move(word));
            }
        }
        return out;
    }

    float LyricScanner::englishness(std::vector<float> const& audio, double from, int threads) {
        auto first = std::min(audio.size(), (size_t)(std::max(0.0, from) * kRate));
        auto count = std::min(audio.size() - first, (size_t)(30 * kRate));
        if (count < kRate || whisper_pcm_to_mel(m_context, audio.data() + first, (int)count, threads) != 0) return 1;
        std::vector<float> chances((size_t)whisper_lang_max_id() + 1);
        if (whisper_lang_auto_detect(m_context, 0, threads, chances.data()) < 0) return 1;
        return chances[(size_t)whisper_lang_id("en")];
    }

    std::vector<Heard> agreeing(std::vector<Heard> const& a, std::vector<Heard> const& b) {
        // Longest common sequence of words that are also at about the same time.
        size_t const n = a.size(), m = b.size();
        auto same = [&](size_t i, size_t j) {
            return a[i].sound == b[j].sound && std::abs(a[i].start - b[j].start) < 0.8;
        };
        std::vector<std::vector<int>> best(n + 1, std::vector<int>(m + 1));
        for (size_t i = n; i-- > 0;) {
            for (size_t j = m; j-- > 0;) {
                best[i][j] = same(i, j) ? best[i + 1][j + 1] + 1 : std::max(best[i + 1][j], best[i][j + 1]);
            }
        }
        std::vector<Heard> out;
        for (size_t i = 0, j = 0; i < n && j < m;) {
            if (same(i, j)) {
                auto word = a[i];
                word.index = i;
                out.push_back(std::move(word));
                i++, j++;
            }
            else if (best[i + 1][j] >= best[i][j + 1]) i++;
            else j++;
        }
        return out;
    }

    std::vector<std::vector<Heard>> splitLines(std::vector<Heard> const& words) {
        std::vector<std::vector<Heard>> lines;
        for (size_t i = 0; i < words.size(); i++) {
            bool fresh = lines.empty();
            if (!fresh) {
                size_t length = lines.back().size();
                char mark = words[i - 1].text.empty() ? ' ' : words[i - 1].text.back();
                bool phrase = words[i].opens || strchr(".?!", mark);
                fresh = words[i].start - words[i - 1].start > kLinePause || (phrase && length >= 2) || (strchr(",;", mark) && length >= 3);
            }
            if (fresh) lines.emplace_back();
            lines.back().push_back(words[i]);
        }
        // Too long: split at the longest pause.
        for (size_t l = 0; l < lines.size();) {
            auto& line = lines[l];
            if (line.size() <= kLongLine && (line.size() < 4 || line.back().start - line.front().start < 6)) {
                l++;
                continue;
            }
            size_t best = 2;
            for (size_t i = 2; i + 2 <= line.size(); i++) {
                if (line[i].start - line[i - 1].start > line[best].start - line[best - 1].start) best = i;
            }
            std::vector<Heard> rest(line.begin() + (long long)best, line.end());
            line.resize(best);
            lines.insert(lines.begin() + (long long)l + 1, std::move(rest));
        }
        // One word is not much of a line, and missing it would be all of it.
        for (size_t l = 0; l < lines.size();) {
            auto distance = [&](size_t a, size_t b) {
                return b < lines.size() && a < b && lines[a].size() + lines[b].size() <= kLongLine ? lines[b].front().start - lines[a].back().start : 1e9;
            };
            double before = l > 0 ? distance(l - 1, l) : 1e9, after = distance(l, l + 1);
            if (lines[l].size() > 1 || std::min(before, after) > 2.5) {
                l++;
                continue;
            }
            size_t into = before <= after ? l - 1 : l;
            lines[into].insert(lines[into].end(), lines[into + 1].begin(), lines[into + 1].end());
            lines.erase(lines.begin() + (long long)into + 1);
            l = into + 1;
        }
        return lines;
    }

    namespace {
        Line toLine(std::vector<Heard> const& words) {
            Line line;
            for (size_t i = 0; i < words.size(); i++) {
                Word word;
                word.text = words[i].text;
                while (!word.text.empty() && strchr("\"-", word.text.front())) word.text.erase(word.text.begin());
                word.start = words[i].start;
                word.end = std::clamp(words[i].end, word.start + 0.1, word.start + 2.5);
                if (i + 1 < words.size()) word.end = std::max(word.start, std::min(word.end, words[i + 1].start));
                word.start = std::round(word.start * 100) / 100;
                word.early = std::round(words[i].early * 100) / 100;
                word.late = std::round(words[i].late * 100) / 100;
                word.end = std::round(word.end * 100) / 100;
                line.words.push_back(std::move(word));
            }
            auto& last = line.words.back().text;
            while (!last.empty() && strchr(",.\"", last.back())) last.pop_back();
            return line;
        }

        struct Candidate {
            std::vector<Heard> words;
            double certainty = 0;
            bool confirmed = false; // heard in both passes
        };

        // Whole lines are kept or dropped, so no line is shown with holes in it.
        std::vector<Candidate> judgeLines(std::vector<Heard> const& words, std::vector<Heard> const& other) {
            auto both = agreeing(words, other);
            std::vector<Candidate> out;
            size_t used = 0, matched = 0;
            for (auto& line : splitLines(words)) {
                size_t agreed = 0;
                double sum = 0;
                for (size_t w = 0; w < line.size(); w++, used++) {
                    sum += line[w].certainty;
                    if (matched < both.size() && both[matched].index == used) agreed++, matched++;
                }
                Candidate candidate{ std::move(line) };
                candidate.certainty = sum / (double)candidate.words.size();
                double const length = candidate.words.back().end - candidate.words.front().start;
                if (candidate.words.size() >= 3 && length < kFastestWord * (double)candidate.words.size()) candidate.certainty = 0;
                candidate.confirmed = agreed * 5 >= candidate.words.size() * 3 && candidate.certainty >= (candidate.words.size() == 1 ? 0.8 : 0.5);
                out.push_back(std::move(candidate));
            }
            return out;
        }
    }

    ScanResult LyricScanner::scan(std::vector<float> const& audio, Options const& options) {
        ScanResult result;
        try {
            result = scanOnce(audio, options);
        }
        catch (std::exception const& e) {
            result = {};
            result.error = e.what();
        }
        // Graphics drivers can fail at any time. The processor always works.
        if (result.verdict != ScanResult::Verdict::Failed || m_card.empty()) return result;
        if (!load(std::string(m_path), result.error, false)) return result;
        return scanOnce(audio, options);
    }

    ScanResult LyricScanner::scanOnce(std::vector<float> const& audio, Options const& options) {
        ScanResult result;
        auto cancelled = [&] { return options.cancel && options.cancel->load(); };
        auto stop = [&]() -> ScanResult& {
            result.verdict = cancelled() ? ScanResult::Verdict::Cancelled : ScanResult::Verdict::Failed;
            if (!cancelled()) result.error = "The song could not be scanned";
            return result;
        };
        if (!m_context) return stop();
        bool ok = false;
        auto first = pass(audio, 0, nullptr, options, 0.f, 0.55f, ok);
        if (!ok) return stop();
        // Listen again with shifted windows. Real lyrics are heard again, made up
        // ones usually change.
        auto second = pass(audio, -kStep / 2, &first, options, 0.55f, 0.97f, ok);
        if (!ok) return stop();
        auto clean = [](std::vector<Heard> const& all) {
            std::vector<Heard> out;
            for (size_t i = 0; i < all.size(); i++) {
                if (!looksRepeated(all, i)) out.push_back(all[i]);
            }
            dropGoodbyes(out);
            return out;
        };
        auto words = clean(first), again = clean(second);
        // Where they heard different words, the more certain one is right.
        std::vector<char> same(words.size()), sameAgain(again.size());
        for (auto& word : agreeing(words, again)) same[word.index] = 1;
        for (auto& word : agreeing(again, words)) sameAgain[word.index] = 1;
        for (size_t i = 0; i < words.size(); i++) {
            for (size_t k = 0; k < again.size() && !same[i]; k++) {
                if (sameAgain[k] || std::abs(again[k].start - words[i].start) > 0.15 || again[k].certainty < words[i].certainty + 0.1f) continue;
                words[i].text = again[k].text;
                words[i].sound = again[k].sound;
                words[i].certainty = again[k].certainty;
                same[i] = sameAgain[k] = 1;
            }
        }
        auto lines = judgeLines(words, again);
        std::vector<Candidate> kept;
        int good = 0;
        for (auto& line : lines) {
            if (!line.confirmed) continue;
            good += (int)line.words.size();
            kept.push_back(line);
        }
        // Lines it is not sure about would kill people for nothing. But in a song
        // that has lyrics for sure, very clear ones only need to be heard once.
        if (good >= 8 && kept.size() >= 3) {
            auto extra = judgeLines(again, words);
            extra.insert(extra.begin(), lines.begin(), lines.end());
            for (auto& line : extra) {
                if (!line.confirmed && (line.words.size() < 3 || line.certainty < 0.85)) continue;
                double start = line.words.front().start, end = line.words.back().end;
                if (std::any_of(kept.begin(), kept.end(), [&](Candidate const& k) {
                    return start < k.words.back().end - 0.1 && end > k.words.front().start + 0.1;
                })) continue;
                good += (int)line.words.size();
                kept.push_back(line);
            }
            std::sort(kept.begin(), kept.end(), [](Candidate const& a, Candidate const& b) { return a.words.front().start < b.words.front().start; });
        }
        double sum = 0;
        for (auto& line : kept) {
            sum += line.certainty * (double)line.words.size();
            result.lines.push_back(toLine(line.words));
        }
        result.confidence = good ? sum / good : 0;
        result.dropped = std::max(0, (int)first.size() - good);
        if (good < 8 || result.lines.size() < 3) {
            result.verdict = ScanResult::Verdict::NoLyrics;
            result.lines.clear();
        }
        else {
            // The part with the most words says the most about the language.
            double busiest = 0;
            size_t most = 0;
            for (auto& word : words) {
                size_t count = 0;
                for (auto& other : words) if (other.start >= word.start && other.start < word.start + 28) count++;
                if (count > most) most = count, busiest = word.start;
            }
            result.verdict = englishness(audio, busiest - 1, options.threads) < 0.5f ? ScanResult::Verdict::NotEnglish : ScanResult::Verdict::Lyrics;
        }
        if (options.progress) options.progress(1.f);
        return result;
    }
}
