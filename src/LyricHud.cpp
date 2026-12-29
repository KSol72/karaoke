#include "LyricHud.hpp"

using namespace geode::prelude;

namespace karaoke {
    namespace {
        constexpr float kWidth = 360;
        constexpr float kHeight = 54;
        constexpr float kLineY = 9;         // the line to sing
        constexpr float kNextY = -15;       // the one after it
        constexpr float kLineScale = 0.55f;
        constexpr float kNextScale = 0.32f;
        constexpr double kAhead = 3.0;      // seconds a line is shown early
        constexpr double kLinger = 0.35;    // seconds a line stays when it is over

        constexpr ccColor3B kWaiting = { 235, 235, 235 };
        constexpr ccColor3B kSinging = { 90, 215, 255 };
        constexpr ccColor3B kHit = { 120, 255, 120 };
        constexpr ccColor3B kMissed = { 255, 95, 95 };

        float approach(float from, float to, float dt, float speed) {
            return from + (to - from) * std::min(1.f, dt * speed);
        }
    }

    LyricHud* LyricHud::create(Chart const& chart, float scale, bool showScore) {
        auto ret = new LyricHud();
        if (ret->init(chart, scale, showScore)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool LyricHud::init(Chart const& chart, float scale, bool showScore) {
        if (!CCNode::init()) return false;
        this->setID("lyrics"_spr);
        this->setScale(scale);
        auto win = CCDirector::get()->getWinSize();
        // Below the progress bar.
        this->setPosition({ win.width / 2, win.height - 18 - kHeight / 2 * scale });

        m_panel = NineSlice::create("square02b_001.png");
        m_panel->setColor({ 0, 0, 0 });
        m_panel->setOpacity(0);
        m_panel->setContentSize({ kWidth, kHeight });
        this->addChild(m_panel);

        for (auto& line : chart.lines) {
            LineView view;
            view.node = CCNode::create();
            float x = 0;
            for (auto& word : line.words) {
                auto label = CCLabelBMFont::create(word.text.c_str(), "bigFont.fnt");
                label->setAnchorPoint({ 0, 0.5f });
                label->setPosition({ x, 0 });
                x += label->getContentSize().width + 14;
                view.node->addChild(label);
                view.words.push_back({ label, (int)word.text.size() });
            }
            float width = std::max(1.f, x - 14);
            for (auto& word : view.words) word.label->setPositionX(word.label->getPositionX() - width / 2);
            view.fit = std::min(1.f, (kWidth - 30) / (width * kLineScale));
            view.node->setVisible(false);
            this->addChild(view.node, 1);
            m_lines.push_back(std::move(view));
        }

        m_countdown = CCLabelBMFont::create("", "goldFont.fnt");
        m_countdown->setPosition({ 0, kLineY });
        m_countdown->setScale(0.7f);
        this->addChild(m_countdown, 2);

        m_warning = CCLabelBMFont::create("", "chatFont.fnt");
        m_warning->setPosition({ 0, -kHeight / 2 - 8 });
        m_warning->setScale(0.55f);
        m_warning->setColor(kMissed);
        this->addChild(m_warning, 2);

        m_score = CCLabelBMFont::create("", "goldFont.fnt");
        m_score->setAnchorPoint({ 1, 0.5f });
        m_score->setPosition({ kWidth / 2 - 6, -kHeight / 2 - 8 });
        m_score->setScale(0.35f);
        m_score->setVisible(showScore);
        this->addChild(m_score, 2);

        m_strikes = CCLabelBMFont::create("", "goldFont.fnt");
        m_strikes->setPosition({ 0, -kHeight / 2 - 8 });
        m_strikes->setScale(0.35f);
        this->addChild(m_strikes, 2);

        // Shows that the microphone hears something.
        m_meter = CCLayerColor::create({ 120, 255, 120, 200 }, 3, 1);
        m_meter->setPosition({ -kWidth / 2 + 6, -kHeight / 2 + 7 });
        this->addChild(m_meter, 2);
        return true;
    }

    void LyricHud::colorLine(Session const& session, size_t l, double time) {
        auto& judge = session.judge();
        auto& line = judge.chart().lines[l];
        for (size_t w = 0; w < m_lines[l].words.size(); w++) {
            auto& view = m_lines[l].words[w];
            auto state = judge.wordState(l, w);
            if (state == WordState::Hit || state == WordState::Missed) {
                view.label->setColor(state == WordState::Hit ? kHit : kMissed);
                continue;
            }
            auto& word = line.words[w];
            double length = std::max(0.05, word.end - word.start);
            double progress = (time - word.start) / length;
            // Letter by letter, from left to right.
            for (int i = 0; i < view.letters; i++) {
                if (auto letter = typeinfo_cast<CCSprite*>(view.label->getChildByTag(i))) {
                    letter->setColor(progress > (i + 0.5) / view.letters ? kSinging : kWaiting);
                }
            }
        }
    }

    void LyricHud::place(size_t l, float y, float scale, float opacity, float dt) {
        auto& view = m_lines[l];
        scale *= view.fit;
        if (!view.node->isVisible()) {
            view.node->setVisible(true);
            view.node->setPositionY(y - 10);
            view.node->setScale(scale);
        }
        view.node->setPositionY(approach(view.node->getPositionY(), y, dt, 12));
        view.node->setScale(approach(view.node->getScale(), scale, dt, 12));
        for (auto& word : view.words) word.label->setOpacity((GLubyte)opacity);
    }

    void LyricHud::tick(Session const& session, bool playing, float dt) {
        auto& lines = session.judge().chart().lines;
        double time = session.songTime();

        size_t current = 0;
        while (current < lines.size() && time > lines[current].end() + kLinger) current++;
        bool active = playing && current < lines.size() && time > lines[current].start() - kAhead;

        for (size_t l = 0; l < m_lines.size(); l++) {
            if (active && l == current) {
                place(l, kLineY, kLineScale, 255, dt);
                colorLine(session, l, time);
            }
            else if (active && l == current + 1) {
                place(l, kNextY, kNextScale, 150, dt);
                colorLine(session, l, time);
            }
            else m_lines[l].node->setVisible(false);
        }

        // "3, 2, 1" before the first line, and after longer breaks.
        double wait = active ? lines[current].start() - time : 0;
        double gap = active ? lines[current].start() - (current ? lines[current - 1].end() : 0.0) : 0;
        bool counting = active && wait > 0 && gap > 4;
        m_countdown->setVisible(counting);
        if (counting) {
            m_countdown->setString(fmt::format("{}", (int)std::ceil(wait)).c_str());
            m_countdown->setPosition({ -kWidth / 2 + 24, kLineY });
        }

        m_panelOpacity = approach(m_panelOpacity, active ? 130.f : 0.f, dt, 10);
        m_panel->setOpacity((GLubyte)m_panelOpacity);

        m_meter->setVisible(active);
        float level = std::clamp(std::sqrt(session.micLevel()) * 1.8f, 0.05f, 1.f);
        m_meter->setContentSize({ 3, (kHeight - 14) * level });

        bool working = session.working();
        m_warning->setVisible(playing && !working);
        m_strikes->setVisible(working); // they are in the same place
        if (!working) {
            auto problem = session.problem();
            m_warning->setString(fmt::format("{}. You can't fail until this is fixed.", problem.empty() ? "The microphone is starting" : problem).c_str());
        }

        auto& score = session.judge().score();
        bool any = score.passed + score.failed > 0;
        m_score->setString(any ? fmt::format("{:.0f}%  x{}", score.accuracy, score.streak).c_str() : "");
    }

    void LyricHud::rate(LineResult const& result) {
        if (!m_score->isVisible()) return;
        char const* text = "Missed!";
        ccColor3B color = kMissed;
        switch (result.grade) {
            case Grade::Failed: break;
            case Grade::Okay: text = "Okay"; color = { 255, 230, 120 }; break;
            case Grade::Great: text = "Great!"; color = kSinging; break;
            case Grade::Perfect: text = "Perfect!"; color = kHit; break;
        }
        auto label = CCLabelBMFont::create(text, "bigFont.fnt");
        label->setColor(color);
        label->setScale(0.2f);
        label->setPosition({ -kWidth / 2 + 40, -kHeight / 2 - 9 });
        this->addChild(label, 3);
        label->runAction(CCSequence::create(
            CCEaseBackOut::create(CCScaleTo::create(0.2f, 0.4f)),
            CCDelayTime::create(0.5f),
            CCSpawn::create(CCFadeOut::create(0.3f), CCMoveBy::create(0.3f, { 0, -8 }), nullptr),
            CCRemoveSelf::create(),
            nullptr
        ));
    }

    void LyricHud::setStrikes(int used, int allowed) {
        m_strikes->setString(allowed > 1 ? fmt::format("Strikes: {}/{}", used, allowed).c_str() : "");
        m_strikes->stopAllActions();
        m_strikes->setScale(0.35f);
        m_strikes->setColor(used > 0 && used + 1 >= allowed ? kMissed : ccWHITE);
        if (used > 0) m_strikes->runAction(CCSequence::create(CCScaleTo::create(0.08f, 0.5f), CCScaleTo::create(0.25f, 0.35f), nullptr));
    }

    void LyricHud::showResults(Score const& score, bool newBest) {
        for (auto& line : m_lines) line.node->setVisible(false);
        m_countdown->setVisible(false);
        m_warning->setVisible(false);
        m_strikes->setVisible(false);
        m_score->setVisible(false);
        m_meter->setVisible(false);
        m_panel->setOpacity(150);

        auto title = CCLabelBMFont::create(
            fmt::format("Singing: {:.1f}%{}", score.accuracy, newBest ? "  New best!" : "").c_str(), "bigFont.fnt");
        title->setScale(0.45f);
        title->setPosition({ 0, 14 });
        this->addChild(title, 3);

        for (int i = 0; i < 5; i++) {
            if (auto star = CCSprite::createWithSpriteFrameName("GJ_starsIcon_001.png")) {
                star->setPosition({ (i - 2) * 20.f, -3 });
                star->setScale(0.65f);
                if (i >= score.stars()) star->setColor({ 70, 70, 70 });
                this->addChild(star, 3);
            }
        }

        int ms = (int)std::round(score.averageError * 1000);
        auto timing = std::abs(ms) < 40 ? std::string("on time") : fmt::format("{} ms {}", std::abs(ms), ms > 0 ? "late" : "early");
        auto details = CCLabelBMFont::create(
            fmt::format("Best streak: {}   Missed lines: {}   Timing: {}", score.bestStreak, score.failed, timing).c_str(), "chatFont.fnt");
        details->setScale(0.55f);
        details->setPosition({ 0, -19 });
        this->addChild(details, 3);
    }
}
