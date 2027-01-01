#pragma once

#include "ScoreEngraving.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

class Timeline;

class ScorePalette final : public juce::Component {
public:
    ScorePalette();
    void paint(juce::Graphics&) override;
    void resized() override;
    std::function<void(int, juce::Component&)> action;

private:
    struct Group {
        std::unique_ptr<juce::TextButton> heading;
        std::vector<std::unique_ptr<juce::TextButton>> items;
        int columns{};
        bool open{true};
    };
    void layout();
    void section(const juce::String&, int columns, std::initializer_list<std::tuple<int, const char*, const char*>>);
    juce::Component content;
    juce::Viewport viewport;
    std::vector<Group> groups;
};

enum ScoreTool {
    scoreSelect = 1, scoreNote, scoreRest, scoreAccidental, scoreVoice, scorePart, scoreDuration,
    scoreArticulation, scoreOrnament, scoreDynamics, scoreHairpin, scoreTechnique, scoreText, scoreRehearsal,
    scoreClef, scoreKey, scoreMeter, scoreDurationBase = 100, scoreArticulationBase = 200
};

class ScoreLayout final : public juce::Component {
public:
    enum class Tool { select, note, rest };
    ScoreLayout(const Session&, const TimeMap&, Timeline&);
    void rebuild();
    void refresh(int width, int minimumHeight, int paletteWidth);
    void setCueTitle(juce::String);
    void setPart(Id);
    Id part() const { return partId; }
    int trackY(Id) const;
    void hideActions() { bubble.setVisible(false); }
    void focusItem(Id id) { focusedItem = id; repaint(); }
    juce::Range<int> measureColumns() const;
    juce::Rectangle<int> paperBounds() const;
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool reveal();
    std::optional<ScoreHit> hit(ScoreHit::Kind, Id) const;
    ScoreEngraving engraving;
    Tool tool{Tool::select};
    Tick duration{quarter};
    int voice{1}, accidental{};
    std::function<void(Id, Tick, int, Tick, int)> enter;
    std::function<void(Id, Tick, Tick, int)> enterRest;
    std::function<void(const ScoreHit&, bool)> selectItem;
    std::function<void(int, juce::Component&)> action;

private:
    void showActions(const ScoreHit&);
    juce::Rectangle<int> manuscriptBounds() const;
    std::vector<ScoreStaff> staves() const;

    const Session& session;
    const TimeMap& timing;
    Timeline& timeline;
    juce::String title;
    Id partId{};
    Id focusedItem{};
    int palette{};
    juce::Component bubble;
    juce::TextButton lengthButton{"Duration"}, articulationButton{"Articulation"};
    std::vector<ScoreHit> hits;
};

} // namespace daw
