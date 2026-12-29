#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace karaoke {
    // Records from a microphone at 16 kHz, 16-bit, mono. Nothing is ever saved.
    class MicCapture {
    public:
        // samples, count, time the first sample was recorded (see now())
        using Callback = std::function<void(int16_t const*, size_t, double)>;

        MicCapture();
        ~MicCapture();

        // `device` is part of a microphone's name, or empty for the default one.
        void start(std::string device, Callback callback);
        void stop();

        // Loudness of the last moment, 0 to 1.
        float level() const;
        bool recording() const;
        std::string error() const;

        // Seconds on the same clock as the callback's time.
        static double now();
        static std::vector<std::string> deviceNames();

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
