#pragma once

#include "core/Session.hpp"

#include <Geode/Geode.hpp>

namespace karaoke {
    // The lyrics at the top of the screen. The line to sing is big and fills up
    // as the song goes on, with the next line below it.
    class LyricHud : public cocos2d::CCNode {
    public:
        static LyricHud* create(Chart const& chart, float scale, bool showScore);

        // Every frame. `playing` is false while the song is not running.
        void tick(Session const& session, bool playing, float dt);
        // Shown for each line that was just decided.
        void rate(LineResult const& result);
        // Only shown when more than one is allowed.
        void setStrikes(int used, int allowed);
        void showResults(Score const& score, bool newBest);

    protected:
        struct WordView {
            cocos2d::CCLabelBMFont* label;
            int letters;
        };
        struct LineView {
            cocos2d::CCNode* node;
            std::vector<WordView> words;
            float fit;  // scale at which the line fits into the panel
        };

        bool init(Chart const& chart, float scale, bool showScore);
        void colorLine(Session const& session, size_t line, double time);
        void place(size_t line, float y, float scale, float opacity, float dt);

        std::vector<LineView> m_lines;
        geode::NineSlice* m_panel = nullptr;
        cocos2d::CCLabelBMFont* m_score = nullptr;
        cocos2d::CCLabelBMFont* m_countdown = nullptr;
        cocos2d::CCLabelBMFont* m_warning = nullptr;
        cocos2d::CCLabelBMFont* m_strikes = nullptr;
        cocos2d::CCLayerColor* m_meter = nullptr;
        float m_panelOpacity = 0;
    };
}
