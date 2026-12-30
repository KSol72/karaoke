#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <process.h>

#include <memory>

namespace karaoke {
    // Like std::thread, but start() returns false when Windows can't start another thread.
    // std::thread throws an exception then, and nothing around this code could handle that.
    class Thread {
    public:
        Thread() = default;
        ~Thread() { join(); }
        Thread(Thread const&) = delete;
        Thread& operator=(Thread const&) = delete;

        template <class Work>
        bool start(Work work) {
            join();
            auto owned = std::make_unique<Work>(std::move(work));
            m_handle = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, [](void* data) -> unsigned {
                std::unique_ptr<Work> mine(static_cast<Work*>(data));
                (*mine)();
                return 0;
            }, owned.get(), 0, nullptr));
            if (!m_handle) return false;
            (void)owned.release(); // belongs to the thread now
            return true;
        }

        // Waits until the work is over.
        void join() {
            if (!m_handle) return;
            WaitForSingleObject(m_handle, INFINITE);
            CloseHandle(m_handle);
            m_handle = nullptr;
        }

    private:
        HANDLE m_handle = nullptr;
    };
}
