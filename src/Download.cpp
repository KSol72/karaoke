#include "Download.hpp"

#include <Geode/Geode.hpp>
#include <Geode/utils/web.hpp>

using namespace geode::prelude;

namespace karaoke::download {
    namespace {
        // Never destroyed, the game may close during a download.
        async::TaskHolder<web::WebResponse>& task() {
            static auto& instance = *new async::TaskHolder<web::WebResponse>();
            return instance;
        }
    }

    void start(std::string const& url, uint64_t from, uint64_t count,
        std::function<void(uint64_t)> progress, std::function<void(Piece)> done) {
        auto request = web::WebRequest();
        request.downloadRange({ from, from + count - 1 });
        request.onProgress([progress = std::move(progress)](web::WebProgress const& now) { progress(now.downloaded()); });
        task().spawn(request.get(url), [count, done = std::move(done)](web::WebResponse response) {
            Piece piece;
            // 206 is "partial content". Anything else is the whole file or an error page.
            piece.ok = response.code() == 206 && response.data().size() == count;
            if (!piece.ok) piece.problem = fmt::format("HTTP {}, {} of {} bytes, {}", response.code(), response.data().size(), count, response.errorMessage());
            else piece.data = std::move(response).data();
            done(std::move(piece));
        });
    }

    void cancel() { task().cancel(); }
}
