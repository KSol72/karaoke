#include "Online.hpp"

#include <Geode/Geode.hpp>
#include <Geode/utils/web.hpp>

#include <memory>

using namespace geode::prelude;

namespace karaoke::online {
    namespace {
        // Never destroyed, the game may close during a search.
        async::TaskHolder<web::WebResponse>& task() {
            static auto& instance = *new async::TaskHolder<web::WebResponse>();
            return instance;
        }

        struct Search {
            std::vector<std::pair<std::string, std::string>> left;
            Answer answer;
            std::function<void(Answer)> done;
        };

        // Only the newest search may go on.
        std::shared_ptr<Search>& current() {
            static auto& instance = *new std::shared_ptr<Search>();
            return instance;
        }

        void read(web::WebResponse const& response, Answer& answer) {
            if (!response.ok()) {
                log::warn("Lyrics search failed: HTTP {}, {}", response.code(), response.errorMessage());
                return;
            }
            auto json = response.json();
            if (!json || !json.unwrap().isArray()) return;
            answer.reached = true;
            for (auto& entry : json.unwrap()) {
                OnlineLyrics lyrics;
                lyrics.title = entry["trackName"].asString().unwrapOr("");
                lyrics.artist = entry["artistName"].asString().unwrapOr("");
                lyrics.duration = entry["duration"].asDouble().unwrapOr(0);
                lyrics.plain = entry["plainLyrics"].asString().unwrapOr("");
                lyrics.synced = entry["syncedLyrics"].asString().unwrapOr("");
                if (!lyrics.plain.empty() || !lyrics.synced.empty()) answer.lyrics.push_back(std::move(lyrics));
            }
        }

        void next(std::shared_ptr<Search> search) {
            if (search != current()) return;
            if (search->left.empty()) {
                current().reset();
                search->done(std::move(search->answer));
                return;
            }
            auto [title, artist] = search->left.front();
            search->left.erase(search->left.begin());
            auto request = web::WebRequest();
            request.userAgent("Karaoke mod for Geometry Dash");
            request.timeout(asp::Duration::fromSecs(12));
            if (artist.empty()) request.param("q", title);
            else {
                request.param("track_name", title);
                request.param("artist_name", artist);
            }
            task().spawn(request.get("https://lrclib.net/api/search"), [search](web::WebResponse response) {
                if (search != current()) return;
                read(response, search->answer);
                // Without internet the others would not work either.
                if (response.code() <= 0) search->left.clear();
                queueInMainThread([search] { next(search); });
            });
        }
    }

    void search(std::string const& title, std::string const& artist, std::function<void(Answer)> done) {
        cancel();
        auto search = std::make_shared<Search>();
        search->left = searchesFor(title, artist);
        search->done = std::move(done);
        current() = search;
        next(search);
    }

    void cancel() {
        current().reset();
        task().cancel();
    }
}
