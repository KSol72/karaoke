#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <Audioclient.h>
#include <functiondiscoverykeys_devpkey.h>

#include "MicCapture.hpp"
#include "SpeechEngine.hpp"
#include "Thread.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace karaoke {
    namespace {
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

        std::string utf8(wchar_t const* s) {
            int size = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
            std::string out(size > 0 ? size - 1 : 0, '\0');
            if (size > 1) WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), size, nullptr, nullptr);
            return out;
        }
        std::string lower(std::string s) {
            for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 32;
            return s;
        }
        std::string nameOf(IMMDevice* device) {
            Com<IPropertyStore> props;
            std::string name;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props))) {
                PROPVARIANT value;
                PropVariantInit(&value);
                if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) name = utf8(value.pwszVal);
                PropVariantClear(&value);
            }
            return name;
        }
    }

    struct MicCapture::Impl {
        std::string wanted;
        Callback callback;
        HANDLE quit = nullptr;
        Thread thread;
        std::atomic<float> level = 0;
        std::atomic<bool> recording = false;
        mutable std::mutex mutex;
        std::string error;

        void setError(std::string text) {
            std::lock_guard lock(mutex);
            error = std::move(text);
        }

        HRESULT findDevice(IMMDeviceEnumerator* devices, IMMDevice** out) {
            if (!wanted.empty()) {
                Com<IMMDeviceCollection> list;
                UINT count = 0;
                if (SUCCEEDED(devices->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &list))) list->GetCount(&count);
                for (UINT i = 0; i < count; i++) {
                    IMMDevice* device = nullptr;
                    if (FAILED(list->Item(i, &device))) continue;
                    if (lower(nameOf(device)).find(lower(wanted)) != std::string::npos) {
                        *out = device;
                        return S_OK;
                    }
                    device->Release();
                }
            }
            return devices->GetDefaultAudioEndpoint(eCapture, eConsole, out);
        }

        // Returns when stopped, or when the microphone goes away.
        void record() {
            Com<IMMDeviceEnumerator> devices;
            HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&devices);
            if (FAILED(hr)) return setError("Windows audio is not available");
            Com<IMMDevice> device;
            if (FAILED(findDevice(devices, &device))) return setError("No microphone found");
            Com<IAudioClient> client;
            hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&client);
            if (hr == E_ACCESSDENIED) return setError("Windows is blocking microphone access");
            if (FAILED(hr)) return setError("The microphone could not be opened");

            WAVEFORMATEX format{};
            format.wFormatTag = WAVE_FORMAT_PCM;
            format.nChannels = 1;
            format.nSamplesPerSec = kSampleRate;
            format.wBitsPerSample = 16;
            format.nBlockAlign = 2;
            format.nAvgBytesPerSec = kSampleRate * 2;
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                1000000 /* 100 ms */, 0, &format, nullptr);
            if (hr == E_ACCESSDENIED) return setError("Windows is blocking microphone access");
            if (FAILED(hr)) return setError("The microphone could not be started");

            Com<IAudioCaptureClient> capture;
            HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (SUCCEEDED(client->SetEventHandle(event)) &&
                SUCCEEDED(client->GetService(__uuidof(IAudioCaptureClient), (void**)&capture)) &&
                SUCCEEDED(client->Start())) {
                setError("");
                recording = true;
                std::vector<int16_t> silence;
                HANDLE handles[] = { quit, event };
                bool alive = true;
                while (alive) {
                    DWORD wait = WaitForMultipleObjects(2, handles, FALSE, 2000);
                    if (wait == WAIT_OBJECT_0) break;
                    UINT32 packet = 0;
                    while (true) {
                        if (FAILED(capture->GetNextPacketSize(&packet))) { alive = false; break; }
                        if (packet == 0) break;
                        BYTE* data = nullptr;
                        UINT32 frames = 0;
                        DWORD flags = 0;
                        UINT64 when = 0;
                        if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, &when))) { alive = false; break; }
                        auto samples = reinterpret_cast<int16_t const*>(data);
                        if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                            silence.assign(frames, 0);
                            samples = silence.data();
                        }
                        double time = (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) ? now() - (double)frames / kSampleRate : (double)when / 1e7;
                        double sum = 0;
                        for (UINT32 i = 0; i < frames; i++) sum += (double)samples[i] * samples[i];
                        float loud = frames ? (float)(std::sqrt(sum / frames) / 32768.0) : 0.f;
                        level = std::max(loud, level * 0.85f);
                        callback(samples, frames, time);
                        capture->ReleaseBuffer(frames);
                    }
                }
                client->Stop();
                recording = false;
                level = 0;
                if (!alive) setError("The microphone was disconnected");
            }
            else setError("The microphone could not be started");
            CloseHandle(event);
        }

        void run() {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            do {
                record();
                // Try again in case it gets plugged in.
            } while (WaitForSingleObject(quit, 1000) == WAIT_TIMEOUT);
            if (SUCCEEDED(hr)) CoUninitialize();
        }
    };

    MicCapture::MicCapture() = default;
    MicCapture::~MicCapture() { stop(); }

    void MicCapture::start(std::string device, Callback callback) {
        stop();
        m_impl = std::make_unique<Impl>();
        m_impl->wanted = std::move(device);
        m_impl->callback = std::move(callback);
        m_impl->quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!m_impl->thread.start([impl = m_impl.get()] { impl->run(); })) m_impl->setError("The microphone could not be started");
    }

    void MicCapture::stop() {
        if (!m_impl) return;
        SetEvent(m_impl->quit);
        m_impl->thread.join();
        CloseHandle(m_impl->quit);
        m_impl.reset();
    }

    float MicCapture::level() const { return m_impl ? m_impl->level.load() : 0.f; }
    bool MicCapture::recording() const { return m_impl && m_impl->recording; }

    std::string MicCapture::error() const {
        if (!m_impl) return {};
        std::lock_guard lock(m_impl->mutex);
        return m_impl->error;
    }

    double MicCapture::now() {
        static double const period = [] {
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            return 1.0 / (double)f.QuadPart;
        }();
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        return (double)c.QuadPart * period;
    }

    std::vector<std::string> MicCapture::deviceNames() {
        std::vector<std::string> out;
        HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            Com<IMMDeviceEnumerator> devices;
            Com<IMMDeviceCollection> list;
            UINT count = 0;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&devices)) &&
                SUCCEEDED(devices->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &list))) {
                list->GetCount(&count);
            }
            for (UINT i = 0; i < count; i++) {
                Com<IMMDevice> device;
                if (SUCCEEDED(list->Item(i, &device))) out.push_back(nameOf(device));
            }
        }
        if (SUCCEEDED(init)) CoUninitialize();
        return out;
    }
}
