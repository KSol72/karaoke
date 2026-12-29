#include "ScanPopup.hpp"

#include "SongScan.hpp"

#include <Geode/Geode.hpp>

using namespace geode::prelude;

namespace karaoke {
    ScanPopup* ScanPopup::create(std::string const& song) {
        auto popup = new ScanPopup();
        if (popup->init(song)) {
            popup->autorelease();
            return popup;
        }
        delete popup;
        return nullptr;
    }

    bool ScanPopup::init(std::string const& song) {
        if (!Popup::init(300, 170)) return false;
        this->setID("scan-popup"_spr);
        this->setTitle("Karaoke Scan");

        auto label = [this](char const* text, char const* font, float width, float scale, float y) {
            auto out = CCLabelBMFont::create(text, font);
            out->limitLabelWidth(width, scale, 0.1f);
            m_mainLayer->addChildAtPosition(out, Anchor::Center, { 0, y });
            return out;
        };
        label(song.c_str(), "bigFont.fnt", 260, 0.45f, 38);
        m_stage = label("", "goldFont.fnt", 260, 0.55f, 14);
        m_note = label("", "chatFont.fnt", 270, 0.6f, -26);
        m_note->setAlignment(kCCTextAlignmentCenter);

        m_bar = ProgressBar::create();
        m_bar->setFillColor({ 90, 220, 110 });
        m_bar->showProgressLabel(true);
        m_mainLayer->addChildAtPosition(m_bar, Anchor::Center, { 0, -6 });

        auto button = [this](char const* text, char const* background, SEL_MenuHandler callback, float x) {
            auto out = CCMenuItemSpriteExtra::create(ButtonSprite::create(text, "goldFont.fnt", background, 0.8f), this, callback);
            m_buttonMenu->addChildAtPosition(out, Anchor::Bottom, { x, 26 });
            return out;
        };
        m_stop = button("Stop", "GJ_button_06.png", menu_selector(ScanPopup::onStop), -60);
        m_hide = button("Hide", "GJ_button_01.png", menu_selector(ScanPopup::onHide), 50);
        m_okay = button("OK", "GJ_button_01.png", menu_selector(ScanPopup::onHide), 0);

        this->refresh(0);
        this->schedule(schedule_selector(ScanPopup::refresh), 0.1f);
        return true;
    }

    void ScanPopup::refresh(float) {
        using scan::Stage;
        auto status = scan::status();
        bool const over = status.stage == Stage::Idle || status.stage == Stage::Done || status.stage == Stage::Failed;
        m_stop->setVisible(!over);
        m_hide->setVisible(!over);
        m_okay->setVisible(over);
        m_bar->setVisible(!over);
        m_bar->updateProgress(status.progress * 100);

        std::string stage, note = "You can hide this and do something else.\nThe scan waits while you play a level.";
        switch (status.stage) {
            case Stage::Idle: stage = "Stopped"; note = ""; break;
            case Stage::Downloading:
                stage = "Downloading the speech model";
                note = fmt::format("{} of {} MB. This is only needed once,\nand continues where it was if you stop it.", (int)(status.progress * (float)scan::modelMegabytes()), scan::modelMegabytes());
                break;
            case Stage::Checking: stage = "Checking the download"; break;
            case Stage::Preparing: stage = "Opening the song"; break;
            case Stage::Listening:
                stage = status.paused ? "Waiting until you are done playing" : "Listening for lyrics";
                if (status.secondsLeft > 50) stage += fmt::format(" (about {} min left)", (int)(status.secondsLeft / 60 + 0.99));
                else if (status.secondsLeft > 0) stage += " (less than a minute)";
                break;
            case Stage::Searching: stage = "Checking the lyrics online"; break;
            case Stage::Done: stage = "Done"; note = status.message; break;
            case Stage::Failed: stage = "That did not work"; note = status.message; break;
        }
        m_stage->setString(stage.c_str());
        m_stage->limitLabelWidth(260, 0.55f, 0.1f);
        m_note->setString(note.c_str());
        m_note->limitLabelWidth(270, 0.6f, 0.1f);
    }

    void ScanPopup::onStop(CCObject*) {
        scan::cancel();
        this->onClose(nullptr);
    }

    void ScanPopup::onHide(CCObject*) { this->onClose(nullptr); }
}
