#include "Background.hpp"

#include <Geode/utils/async.hpp>

#include <atomic>
#include <chrono>
#include <thread>

namespace karaoke::background {
    static std::atomic<int> s_running = 0;

    void run(geode::Function<void()> work) {
        s_running++;
        geode::async::runtime().spawnBlocking<void>([work = std::move(work)]() mutable {
            work();
            work = nullptr; // what it holds has to be gone too before it counts as over
            s_running--;
        });
    }

    bool wait(double seconds) {
        auto const end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        while (s_running > 0 && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return s_running == 0;
    }
}
