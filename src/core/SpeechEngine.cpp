#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <sapi.h>

#include "SpeechEngine.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace karaoke {
    std::string normalizeWord(std::string_view word) {
        std::string out;
        for (size_t i = 0; i < word.size(); i++) {
            unsigned char c = word[i];
            // UTF-8 curly apostrophe
            if (c == 0xE2 && i + 2 < word.size() && (unsigned char)word[i + 1] == 0x80 &&
                (unsigned char)word[i + 2] == 0x99) {
                out += '\'';
                i += 2;
            }
            else if (c >= 'A' && c <= 'Z') out += (char)(c + 32);
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '\'') out += (char)c;
        }
        while (!out.empty() && out.front() == '\'') out.erase(out.begin());
        while (!out.empty() && out.back() == '\'') out.pop_back();
        return out;
    }

    std::string soundKey(std::string const& word) {
        static std::map<std::string, std::string> const same = {
            {"too", "to"}, {"two", "to"}, {"2", "to"}, {"know", "no"}, {"knows", "nose"}, {"write", "right"},
            {"buy", "by"}, {"bye", "by"}, {"you're", "your"}, {"youre", "your"}, {"they're", "their"},
            {"theyre", "their"}, {"there", "their"}, {"hear", "here"}, {"eye", "i"}, {"four", "for"},
            {"4", "for"}, {"won", "one"}, {"1", "one"}, {"eight", "ate"}, {"8", "ate"}, {"see", "sea"},
            {"c", "sea"}, {"our", "are"}, {"hour", "are"}, {"r", "are"}, {"knew", "new"}, {"bee", "be"},
            {"b", "be"}, {"inn", "in"}, {"sew", "so"}, {"weigh", "way"}, {"maid", "made"}, {"wood", "would"},
            {"wear", "where"}, {"we're", "where"}, {"read", "red"}, {"u", "you"}, {"ya", "you"}, {"yah", "yeah"},
            {"guys", "guise"}, {"it's", "its"}, {"who's", "whose"}, {"passed", "past"}, {"son", "sun"},
            {"meat", "meet"}, {"weak", "week"}, {"whole", "hole"}, {"cause", "because"}, {"cuz", "because"},
            {"an", "and"}, {"threw", "through"}, {"male", "mail"}, {"been", "bin"}, {"dont", "don't"},
            {"cant", "can't"}, {"wont", "won't"}, {"youve", "you've"}, {"ive", "i've"}, {"im", "i'm"},
        };
        auto it = same.find(word);
        if (it != same.end()) return it->second;
        // singin' -> singing. The apostrophe is already gone at this point.
        if (word.size() > 4 && word.ends_with("in") && word.find_first_of("aeiou") < word.size() - 2) return word + "g";
        return word;
    }

    namespace {
        // A stream that waits for more microphone audio instead of ending.
        class LiveStream final : public IStream {
        public:
            void push(int16_t const* samples, size_t count) {
                {
                    std::lock_guard lock(m_mutex);
                    if (m_closed) return;
                    auto bytes = reinterpret_cast<uint8_t const*>(samples);
                    m_data.insert(m_data.end(), bytes, bytes + count * 2);
                    // Never keep more than 10 seconds if the recognizer falls behind.
                    // The dropped part still counts towards the position.
                    size_t const limit = kSampleRate * 2 * 10;
                    if (m_data.size() > limit) {
                        size_t drop = m_data.size() - limit;
                        m_data.erase(m_data.begin(), m_data.begin() + drop);
                        m_dropped += drop;
                    }
                }
                m_ready.notify_all();
            }
            void close() {
                {
                    std::lock_guard lock(m_mutex);
                    m_closed = true;
                }
                m_ready.notify_all();
            }
            uint64_t dropped() {
                std::lock_guard lock(m_mutex);
                return m_dropped;
            }

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
                if (!out) return E_POINTER;
                if (iid == __uuidof(IUnknown) || iid == __uuidof(ISequentialStream) ||
                    iid == __uuidof(IStream)) {
                    *out = static_cast<IStream*>(this);
                    AddRef();
                    return S_OK;
                }
                *out = nullptr;
                return E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
            ULONG STDMETHODCALLTYPE Release() override {
                ULONG left = --m_refs;
                if (left == 0) delete this;
                return left;
            }

            HRESULT STDMETHODCALLTYPE Read(void* out, ULONG size, ULONG* read) override {
                std::unique_lock lock(m_mutex);
                auto dst = static_cast<uint8_t*>(out);
                ULONG done = 0;
                while (done < size) {
                    m_ready.wait(lock, [&] { return m_closed || !m_data.empty(); });
                    if (m_closed) break;
                    ULONG n = (ULONG)std::min<size_t>(size - done, m_data.size());
                    std::copy_n(m_data.begin(), n, dst + done);
                    m_data.erase(m_data.begin(), m_data.begin() + n);
                    done += n;
                }
                m_position += done;
                if (read) *read = done;
                return done == size ? S_OK : S_FALSE;
            }
            HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD, ULARGE_INTEGER* pos) override {
                // Only used by SAPI to ask for the current position.
                (void)move;
                std::lock_guard lock(m_mutex);
                if (pos) pos->QuadPart = m_position;
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE Stat(STATSTG* stat, DWORD) override {
                if (!stat) return E_POINTER;
                *stat = {};
                stat->type = STGTY_STREAM;
                stat->cbSize.QuadPart = ~0ull >> 1;
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE Write(void const*, ULONG, ULONG*) override { return E_NOTIMPL; }
            HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
            HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
            HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
            HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
            HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
            HRESULT STDMETHODCALLTYPE Clone(IStream**) override { return E_NOTIMPL; }

        private:
            std::atomic<ULONG> m_refs = 1;
            std::mutex m_mutex;
            std::condition_variable m_ready;
            std::deque<uint8_t> m_data;
            uint64_t m_position = 0;
            uint64_t m_dropped = 0;
            bool m_closed = false;
        };

        template <class T>
        struct Com {
            T* p = nullptr;
            Com() = default;
            Com(Com const&) = delete;
            Com& operator=(Com const&) = delete;
            ~Com() { if (p) p->Release(); }
            T* operator->() const { return p; }
            T** operator&() { return &p; }
            operator T*() const { return p; }
        };

        std::wstring widen(std::string const& s) {
            return std::wstring(s.begin(), s.end()); // normalized words are ASCII
        }
        std::string narrow(wchar_t const* s) {
            std::string out;
            for (; s && *s; s++) out += *s < 128 ? (char)*s : '?';
            return normalizeWord(out);
        }
    }

    struct SpeechEngine::Impl {
        std::vector<std::vector<std::string>> lines;
        LiveStream* stream = nullptr;
        HANDLE quit = nullptr;
        std::thread thread;
        std::atomic<bool> ready = false;
        mutable std::mutex mutex;
        std::vector<std::vector<HeardWord>> heard;
        std::string error;

        void fail(char const* what, HRESULT hr) {
            char buf[128];
            snprintf(buf, sizeof buf, "%s (0x%08lX)", what, (unsigned long)hr);
            std::lock_guard lock(mutex);
            if (error.empty()) error = buf;
        }

        // Lyrics in order, but allowed to start, stop, skip and jump anywhere.
        // It only knows the lyrics, so it hears them in anything. The judge makes
        // up for that by only accepting words at the right moment.
        HRESULT buildGrammar(ISpRecoGrammar* grammar) {
            HRESULT hr = grammar->ResetGrammar(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US));
            if (FAILED(hr)) return hr;
            SPSTATEHANDLE first, hub;
            hr = grammar->GetRule(L"song", 1, SPRAF_TopLevel | SPRAF_Active, TRUE, &first);
            if (FAILED(hr)) return hr;
            if (FAILED(hr = grammar->CreateNewState(first, &hub))) return hr;
            if (FAILED(hr = grammar->AddWordTransition(first, hub, nullptr, nullptr, SPWT_LEXICAL, 1.f, nullptr))) return hr;

            std::vector<std::string> words;
            std::vector<bool> startsLine;
            for (auto& line : lines) {
                bool start = true;
                for (auto& word : line) {
                    if (word.empty()) continue;
                    words.push_back(word);
                    startsLine.push_back(start);
                    start = false;
                }
            }
            auto add = [&](SPSTATEHANDLE from, SPSTATEHANDLE to, std::string const& word, float weight) {
                return grammar->AddWordTransition(from, to, widen(word).c_str(), L" ", SPWT_LEXICAL, weight, nullptr);
            };
            auto finish = [&](SPSTATEHANDLE state) {
                HRESULT r = grammar->AddWordTransition(state, hub, nullptr, nullptr, SPWT_LEXICAL, 0.3f, nullptr);
                if (FAILED(r)) return r;
                return grammar->AddWordTransition(state, nullptr, nullptr, nullptr, SPWT_LEXICAL, 1.f, nullptr);
            };

            std::vector<SPSTATEHANDLE> after(words.size());
            for (auto& state : after) {
                if (FAILED(hr = grammar->CreateNewState(first, &state))) return hr;
            }
            // Windows allows 127 ways out of one state, and longer songs have more
            // words than that. Those go through one more state for every 100 words.
            constexpr size_t kGroup = 100;
            auto chance = [&](size_t word) { return startsLine[word] ? 1.f : 0.4f; };
            SPSTATEHANDLE from = hub;
            for (size_t i = 0; i < words.size(); i++) {
                if (words.size() > kGroup && i % kGroup == 0) {
                    float all = 0; // so every word stays as likely as before
                    for (size_t k = i; k < std::min(words.size(), i + kGroup); k++) all += chance(k);
                    if (FAILED(hr = grammar->CreateNewState(first, &from))) return hr;
                    if (FAILED(hr = grammar->AddWordTransition(hub, from, nullptr, nullptr, SPWT_LEXICAL, all, nullptr))) return hr;
                }
                if (FAILED(hr = add(from, after[i], words[i], chance(i)))) return hr;
                if (i + 1 < words.size() && FAILED(hr = add(after[i], after[i + 1], words[i + 1], 1.f))) return hr;
                if (i + 2 < words.size() && FAILED(hr = add(after[i], after[i + 2], words[i + 2], 0.2f))) return hr;
                if (FAILED(hr = finish(after[i]))) return hr;
            }
            return grammar->Commit(0);
        }

        void readResult(ISpRecoResult* result, bool final) {
            SPPHRASE* phrase = nullptr;
            if (FAILED(result->GetPhrase(&phrase)) || !phrase) return;
            double const bytesPerSecond = kSampleRate * 2.0;
            double base = (double)(phrase->ullAudioStreamPosition + stream->dropped()) / bytesPerSecond;
            std::vector<HeardWord> words;
            for (ULONG i = 0; i < phrase->Rule.ulCountOfElements; i++) {
                auto& e = phrase->pElements[i];
                HeardWord w;
                w.text = narrow(e.pszLexicalForm ? e.pszLexicalForm : e.pszDisplayText);
                w.start = base + e.ulAudioTimeOffset / 1e7;
                w.end = w.start + e.ulAudioSizeTime / 1e7;
                w.confidence = e.SREngineConfidence;
                w.final = final;
                if (!w.text.empty()) words.push_back(std::move(w));
            }
            CoTaskMemFree(phrase);
            if (words.empty()) return;
            std::lock_guard lock(mutex);
            heard.push_back(std::move(words));
        }

        void run() {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (FAILED(hr)) return fail("COM could not start", hr);
            recognize();
            CoUninitialize();
        }

        void recognize() {
            HRESULT hr;
            Com<ISpRecognizer> recognizer;
            hr = CoCreateInstance(CLSID_SpInprocRecognizer, nullptr, CLSCTX_INPROC_SERVER, __uuidof(ISpRecognizer), (void**)&recognizer);
            if (FAILED(hr)) return fail("Windows speech recognition is not available", hr);

            // An English recognizer, even if Windows is set to another language.
            {
                Com<ISpObjectTokenCategory> category;
                Com<IEnumSpObjectTokens> tokens;
                Com<ISpObjectToken> token;
                if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(ISpObjectTokenCategory), (void**)&category)) &&
                    SUCCEEDED(category->SetId(SPCAT_RECOGNIZERS, FALSE)) &&
                    SUCCEEDED(category->EnumTokens(L"Language=409", nullptr, &tokens)) &&
                    tokens->Next(1, &token, nullptr) == S_OK) {
                    recognizer->SetRecognizer(token);
                }
                else {
                    return fail("The English speech recognition pack is not installed", E_FAIL);
                }
            }

            // Off until the lyrics are loaded. While it is listening, SAPI only
            // accepts changes between reads, so it would wait for audio (up to
            // 3 minutes) if the microphone is not sending anything yet.
            recognizer->SetRecoState(SPRST_INACTIVE);

            WAVEFORMATEX format{};
            format.wFormatTag = WAVE_FORMAT_PCM;
            format.nChannels = 1;
            format.nSamplesPerSec = kSampleRate;
            format.wBitsPerSample = 16;
            format.nBlockAlign = 2;
            format.nAvgBytesPerSec = kSampleRate * 2;
            Com<ISpStream> input;
            hr = CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_INPROC_SERVER, __uuidof(ISpStream), (void**)&input);
            if (SUCCEEDED(hr)) hr = input->SetBaseStream(stream, SPDFID_WaveFormatEx, &format);
            if (SUCCEEDED(hr)) hr = recognizer->SetInput(input, TRUE);
            if (FAILED(hr)) return fail("The microphone could not be connected to speech recognition", hr);

            // Singing should not retrain the user's own Windows speech profile.
            recognizer->SetPropertyNum(L"AdaptationOn", 0);
            recognizer->SetPropertyNum(L"PersistedBackgroundAdaptation", 0);
            // Answer quickly. The confidence is judged by the game code instead.
            recognizer->SetPropertyNum(L"ResponseSpeed", 150);
            recognizer->SetPropertyNum(L"ComplexResponseSpeed", 200);
            recognizer->SetPropertyNum(L"CFGConfidenceRejectionThreshold", 0);

            Com<ISpRecoContext> context;
            if (FAILED(hr = recognizer->CreateRecoContext(&context))) return fail("Speech recognition could not start", hr);
            context->SetNotifyWin32Event();
            HANDLE event = context->GetNotifyEventHandle();
            ULONGLONG interest = SPFEI(SPEI_RECOGNITION) | SPFEI(SPEI_HYPOTHESIS) | SPFEI(SPEI_FALSE_RECOGNITION);
            context->SetInterest(interest, interest);

            Com<ISpRecoGrammar> grammar;
            hr = context->CreateGrammar(1, &grammar);
            if (SUCCEEDED(hr)) hr = buildGrammar(grammar);
            if (SUCCEEDED(hr)) hr = grammar->SetRuleState(nullptr, nullptr, SPRS_ACTIVE);
            if (SUCCEEDED(hr)) hr = recognizer->SetRecoState(SPRST_ACTIVE);
            if (FAILED(hr)) return fail("The lyrics could not be loaded into speech recognition", hr);
            ready = true;

            HANDLE handles[] = { quit, event };
            while (WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
                SPEVENT e{};
                ULONG got = 0;
                while (context->GetEvents(1, &e, &got) == S_OK && got == 1) {
                    if (e.elParamType == SPET_LPARAM_IS_OBJECT && e.lParam) {
                        auto object = reinterpret_cast<IUnknown*>(e.lParam);
                        if (e.eEventId == SPEI_RECOGNITION || e.eEventId == SPEI_HYPOTHESIS || e.eEventId == SPEI_FALSE_RECOGNITION) {
                            readResult(reinterpret_cast<ISpRecoResult*>(e.lParam), e.eEventId != SPEI_HYPOTHESIS);
                        }
                        object->Release();
                    }
                    else if ((e.elParamType == SPET_LPARAM_IS_POINTER || e.elParamType == SPET_LPARAM_IS_STRING) && e.lParam) {
                        CoTaskMemFree(reinterpret_cast<void*>(e.lParam));
                    }
                    e = {};
                }
            }
            ready = false;
            recognizer->SetRecoState(SPRST_INACTIVE_WITH_PURGE);
        }
    };

    SpeechEngine::SpeechEngine() = default;
    SpeechEngine::~SpeechEngine() { stop(); }

    void SpeechEngine::start(std::vector<std::vector<std::string>> lines) {
        stop();
        m_impl = std::make_unique<Impl>();
        m_impl->lines = std::move(lines);
        m_impl->stream = new LiveStream();
        m_impl->quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_impl->thread = std::thread([impl = m_impl.get()] { impl->run(); });
    }

    void SpeechEngine::stop() {
        if (!m_impl) return;
        // Closing first, because the recognizer may be waiting for audio.
        m_impl->stream->close();
        SetEvent(m_impl->quit);
        if (m_impl->thread.joinable()) m_impl->thread.join();
        CloseHandle(m_impl->quit);
        m_impl->stream->Release();
        m_impl.reset();
    }

    void SpeechEngine::push(int16_t const* samples, size_t count) {
        if (m_impl) m_impl->stream->push(samples, count);
    }

    std::vector<std::vector<HeardWord>> SpeechEngine::poll() {
        std::vector<std::vector<HeardWord>> out;
        if (m_impl) {
            std::lock_guard lock(m_impl->mutex);
            out.swap(m_impl->heard);
        }
        return out;
    }

    bool SpeechEngine::ready() const { return m_impl && m_impl->ready; }

    std::string SpeechEngine::error() const {
        if (!m_impl) return {};
        std::lock_guard lock(m_impl->mutex);
        return m_impl->error;
    }
}
