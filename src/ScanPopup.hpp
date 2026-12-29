#pragma once

#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ProgressBar.hpp>

// Shows how far the scan is. Closing it does not stop the scan.

namespace karaoke {
    class ScanPopup : public geode::Popup {
    public:
        static ScanPopup* create(std::string const& song);

    private:
        bool init(std::string const& song);
        void refresh(float);
        void onStop(cocos2d::CCObject*);
        void onHide(cocos2d::CCObject*);

        geode::ProgressBar* m_bar = nullptr;
        cocos2d::CCLabelBMFont* m_stage = nullptr;
        cocos2d::CCLabelBMFont* m_note = nullptr;
        CCMenuItemSpriteExtra* m_stop = nullptr;
        CCMenuItemSpriteExtra* m_hide = nullptr;
        CCMenuItemSpriteExtra* m_okay = nullptr;
    };
}
