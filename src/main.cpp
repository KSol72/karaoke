#include "Background.hpp"
#include "Charts.hpp"
#include "LyricHud.hpp"
#include "ScanPopup.hpp"
#include "SongScan.hpp"
#include "core/Session.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;
using namespace karaoke;

// The last session that was started, to be able to turn off the microphone from
// outside of the level. It belongs to the level, so this may be empty.
static std::weak_ptr<Session> s_lastSession;

// Closing speech recognition can take a moment, so the game does not wait for it.
static void closeSession(std::shared_ptr<Session>& session) {
    if (session) background::run([old = std::move(session)]() mutable { old.reset(); });
}

// Threads that still run while the game cleans up can crash it, so everything ends here.
$on_game(Exiting) {
    bool const scanning = scan::busy();
    scan::cancel();
    if (auto session = s_lastSession.lock()) session->stop();
    if (background::wait(5)) return;
    // Only seen when the graphics driver is still preparing for the first scan.
    log::warn("Something is still running in the background");
    if (scanning) scan::forgetCrashes();
}

$on_mod(Loaded) {
    listenForSettingChanges<bool>("use-microphone", [](bool allowed) {
        if (auto session = s_lastSession.lock(); session && !allowed) session->stop();
    });
}

// Nothing listens to the player before they allowed it here or in the settings.
static void askForMicrophone(geode::Function<void()> next) {
    if (mayListen()) return next();
    createQuickPopup("Karaoke",
        "Karaoke uses your <cy>microphone</c> to check if you sing the right words.\n\nIt is only on while you play a <cg>karaoke level</c>. What you sing stays on your computer and is never saved.",
        "Not now", "Allow", 340.f,
        [next = std::move(next)](FLAlertLayer*, bool yes) mutable {
            if (!yes) return;
            Mod::get()->setSettingValue("use-microphone", true);
            next();
        });
}

// Asked once, before the first song is looked up. The setting can change it later.
static void askAboutLookup(geode::Function<void()> next) {
    if (Mod::get()->getSavedValue<bool>("asked-online-lyrics")) return next();
    createQuickPopup("Karaoke",
        "Should songs be looked up on <cy>LRCLIB</c> (lrclib.net), a free lyrics database? The <cy>name and artist</c> of a song are sent there when you scan it.\n\nWithout this there are more mistakes in the lyrics.",
        "No", "Yes", 340.f,
        [next = std::move(next)](FLAlertLayer*, bool yes) mutable {
            Mod::get()->setSavedValue("asked-online-lyrics", true);
            Mod::get()->setSettingValue("online-lyrics", yes);
            next();
        }, true, true); // Escape is not an answer, so nothing happens then
}

class $modify(KaraokePlayLayer, PlayLayer) {
    struct Fields {
        std::shared_ptr<Session> session;
        LyricHud* hud = nullptr;    // owned by the UI layer
        int levelID = 0;
        bool neverDie = false;
        int allowed = 1;    // wrong lines until the player dies
        int strikes = 0;    // of this attempt
        int attempt = 0;

        ~Fields() { closeSession(session); }
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        scan::setPaused(true);
        if (!isEnabled(level)) return true;
        auto chart = loadChart(level);
        if (!chart) return true;

        auto mod = Mod::get();
        auto fields = m_fields.self();
        fields->levelID = chart->levelID;
        fields->neverDie = mod->getSettingValue<bool>("no-fail");
        fields->allowed = std::max(1, (int)mod->getSettingValue<int64_t>("strikes"));

        Session::Config config;
        auto difficulty = mod->getSettingValue<std::string>("difficulty");
        config.rules = difficulty == "Chill" ? Rules::chill() : difficulty == "Strict" ? Rules::strict() : Rules::normal();
        config.microphone = mod->getSettingValue<std::string>("microphone");
        config.delay = mod->getSettingValue<int64_t>("delay") / 1000.0;

        fields->hud = LyricHud::create(*chart, (float)mod->getSettingValue<double>("hud-scale"), mod->getSettingValue<bool>("show-score"));
        if (fields->hud) m_uiLayer->addChild(fields->hud, 50);
        fields->session = std::make_shared<Session>(std::move(*chart), config);
        s_lastSession = fields->session;

        if (!mod->setSavedValue("headphones-tip", true)) {
            Notification::create("Karaoke is on! Use headphones, so your microphone only hears you.", NotificationIcon::Info, NOTIFICATION_LONG_TIME)->show();
        }
        return true;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto fields = m_fields.self();
        if (!fields->session || !fields->hud) return;

        // Practice mode has its own music, unless music sync is turned on.
        bool otherMusic = m_isPracticeMode && !m_practiceMusicSync;
        auto audio = FMODAudioEngine::get();
        bool playing = m_started && !otherMusic && !m_hasCompletedLevel && !m_levelEndAnimationStarted &&
            m_player1 && !m_player1->m_isDead && audio->isMusicPlaying(0);
        if (playing) {
            auto results = fields->session->frame(audio->getMusicTimeMS(0) / 1000.0);
            int const allowed = fields->neverDie ? 1 : fields->allowed; // 1 hides them
            if (fields->attempt != fields->session->attempt()) {
                fields->attempt = fields->session->attempt();
                fields->strikes = 0;
                fields->hud->setStrikes(0, allowed);
            }
            for (auto& result : results) {
                fields->hud->rate(result);
                if (!result.strike || fields->neverDie || !fields->session->working() || m_player1->m_isDead) continue;
                fields->hud->setStrikes(++fields->strikes, allowed);
                log::debug("Line {} failed with {:.0f}%, strike {} of {}", result.line + 1, result.ratio * 100, fields->strikes, allowed);
                if (fields->strikes >= allowed) this->destroyPlayer(m_player1, nullptr);
            }
        }
        fields->hud->tick(*fields->session, playing, dt);
    }

    void levelComplete() {
        PlayLayer::levelComplete();
        auto fields = m_fields.self();
        if (!fields->session) return;
        auto score = fields->session->judge().score();
        if (fields->hud && score.passed + score.failed > 0) {
            bool counts = !m_isPracticeMode && !m_isTestMode;
            fields->hud->showResults(score, counts && saveAccuracy(fields->levelID, (float)score.accuracy));
        }
        closeSession(fields->session);
    }

    void onQuit() {
        scan::setPaused(false);
        closeSession(m_fields->session);
        PlayLayer::onQuit();
    }
};

class $modify(KaraokeLevelInfoLayer, LevelInfoLayer) {
    struct Fields {
        CCMenuItemSpriteExtra* button = nullptr;    // owned by its menu
        CircleBaseColor shown = CircleBaseColor::Gray;
        bool wasBusy = false;
        bool known = false;     // whether the song has lyrics
        SongState state = SongState::Unknown;
    };

    static CCSprite* icon(CircleBaseColor color) {
        auto sprite = CircleButtonSprite::createWithSprite("microphone.png"_spr, 0.9f, color, CircleBaseSize::Medium);
        sprite->setScale(0.8f);
        return sprite;
    }

    void refreshKaraoke(float dt) {
        auto fields = m_fields.self();
        // Only read the files again when a scan may have changed them.
        bool busy = scan::busy();
        if (dt == 0 || fields->wasBusy != busy) {
            fields->known = hasChart(m_level);
            fields->state = songState(m_level);
        }
        fields->wasBusy = busy;
        auto color = CircleBaseColor::Gray;
        if (fields->known) color = isEnabled(m_level) ? CircleBaseColor::Green : CircleBaseColor::Gray;
        else if (fields->state == SongState::Unknown) color = CircleBaseColor::Blue;
        if (busy && scan::status().songID == m_level->m_songID) color = CircleBaseColor::Pink;
        if (dt != 0 && color == fields->shown) return;
        fields->shown = color;
        fields->button->setSprite(icon(color));
    }

    void openScan() {
        auto info = MusicDownloadManager::sharedState()->getSongInfoObject(m_level->m_songID);
        if (auto popup = ScanPopup::create(info ? std::string(info->m_songName) : std::string(m_level->m_levelName))) popup->show();
    }

    void startScan() {
        scan::start(m_level);
        if (scan::busy()) this->openScan();
        this->refreshKaraoke(0);
    }

    // Asks before using the microphone, sending anything and downloading anything.
    void askForScan() {
        askForMicrophone([self = Ref(this)] {
            askAboutLookup([self] { self->askForModel(); });
        });
    }

    void askForModel() {
        if (scan::modelReady()) return this->startScan();
        createQuickPopup("Karaoke",
            fmt::format("Scanning a song for lyrics needs a <cy>speech model</c> (OpenAI's Whisper). It is downloaded once from Hugging Face and takes <cy>{} MB</c>.\n\nSongs are then scanned <cg>on your computer</c>.", scan::modelMegabytes()),
            "Not now", "Download", 340.f,
            [self = Ref(this)](FLAlertLayer*, bool yes) { if (yes) self->startScan(); });
    }

    // Karaoke is on for this level, but it was never allowed to use the microphone.
    void askFirstTime(float) {
        Mod::get()->setSavedValue("asked-microphone", true);
        askForMicrophone([self = Ref(this)] { self->refreshKaraoke(0); });
    }

    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;

        // This menu comes from Node IDs. It is shared by all mods and makes room for every button.
        auto menu = this->getChildByID("left-side-menu");
        if (!menu) {
            log::error("The menu for the karaoke button is missing");
            return true;
        }

        // Green is on, gray is off, blue means the song was not scanned yet.
        auto button = CCMenuItemSpriteExtra::create(icon(CircleBaseColor::Gray), this, menu_selector(KaraokeLevelInfoLayer::onKaraoke));
        button->setID("karaoke-toggle"_spr);
        m_fields->button = button;
        menu->addChild(button);
        menu->updateLayout();
        this->refreshKaraoke(0);
        this->schedule(schedule_selector(KaraokeLevelInfoLayer::refreshKaraoke), 0.5f);
        // After the transition to this page, which takes half a second.
        if (m_fields->known && isTurnedOn(level) && !mayListen() && !Mod::get()->getSavedValue<bool>("asked-microphone")) {
            this->scheduleOnce(schedule_selector(KaraokeLevelInfoLayer::askFirstTime), 0.6f);
        }
        return true;
    }

    void onKaraoke(CCObject*) {
        if (scan::busy() && scan::status().songID == m_level->m_songID) return this->openScan();
        if (!hasChart(m_level)) {
            if (scan::busy()) {
                Notification::create("Another song is being scanned. Wait until it is done.", NotificationIcon::Info)->show();
                return;
            }
            if (auto problem = scan::problemWith(m_level); !problem.empty()) {
                FLAlertLayer::create("Karaoke", problem, "OK")->show();
                return;
            }
            auto state = songState(m_level);
            if (state == SongState::Unknown) return this->askForScan();
            createQuickPopup("Karaoke",
                state == SongState::NotEnglish ? "This song is <cy>not in English</c>, and only English singing can be checked for now." : "No <cy>English lyrics</c> were found in this song.",
                "OK", "Scan again",
                [self = Ref(this)](FLAlertLayer*, bool again) { if (again) self->askForScan(); });
            return;
        }
        if (isEnabled(m_level)) return this->turnKaraoke(false);
        askForMicrophone([self = Ref(this)] { self->turnKaraoke(true); });
    }

    void turnKaraoke(bool on) {
        setEnabled(m_level, on);
        this->refreshKaraoke(0);
        auto text = on ? std::string("Karaoke on") : std::string("Karaoke off");
        if (float best = bestAccuracy(m_level->m_levelID.value()); on && best > 0) text += fmt::format(" (best: {:.1f}%)", best);
        Notification::create(text, on ? NotificationIcon::Success : NotificationIcon::None)->show();
    }
};

class $modify(KaraokeCreatorLayer, CreatorLayer) {
    bool init() {
        if (!CreatorLayer::init()) return false;
        // From Node IDs as well: an empty menu that is meant for mods.
        auto menu = this->getChildByID("bottom-left-menu");
        if (!menu) {
            log::error("The menu for the karaoke levels button is missing");
            return true;
        }
        auto sprite = CircleButtonSprite::createWithSprite("microphone.png"_spr, 0.9f, CircleBaseColor::Green, CircleBaseSize::Medium);
        sprite->setScale(0.8f);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(KaraokeCreatorLayer::onKaraokeLevels));
        button->setID("karaoke-levels"_spr);
        menu->addChild(button);
        menu->updateLayout();
        return true;
    }

    void onKaraokeLevels(CCObject*) {
        std::string ids;
        for (int id : chartIDs()) ids += (ids.empty() ? "" : ",") + std::to_string(id);
        if (ids.empty()) {
            FLAlertLayer::create("Karaoke", "There are no karaoke levels yet. Press the <cg>microphone</c> on the page of a level to scan its song.", "OK")->show();
            return;
        }
        auto scene = LevelBrowserLayer::scene(GJSearchObject::create(SearchType::MapPackOnClick, ids));
        CCDirector::get()->pushScene(CCTransitionFade::create(0.5f, scene));
    }
};
