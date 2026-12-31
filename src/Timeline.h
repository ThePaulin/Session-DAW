#pragma once

#include "Session.h"
#include "NoteEditor.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

namespace ui {
inline const juce::Colour background{0xff131820}, panel{0xff1b222d}, raised{0xff232d3a},
    line{0xff303c4b}, ink{0xffe5edf5}, muted{0xffa0b0c2}, accent{0xff76dbc9}, amber{0xfff0c17b};
juce::Font font(float size, bool bold = false);
juce::String laneName(Lane lane);
juce::String eventLabel(const Event& event);
juce::Colour laneColour(Lane lane);
juce::String positionLabel(const TimeMap& map, Tick tick);
std::optional<Tick> parsePosition(const TimeMap& map, const juce::String& input);
}

class Timeline : public juce::Component, private juce::ScrollBar::Listener {
public:
    enum class View { arrange, edit, score, space };
    explicit Timeline(const Session& session, const TimeMap& timing);
    void refresh();
    void setPlayhead(Tick position, bool follow);
    void setView(View newView);
    void zoom(double multiplier);
    void revealTrack(Id track);
    juce::Rectangle<int> laneBounds(Lane lane) const;
    int editorLeft() const;
    int xFor(Tick tick) const { return toX(tick); }
    Tick tickFor(int x) const { return toTick(x, false); }
    void drawEditorGrid(juce::Graphics&, juce::Rectangle<int>) const;

    std::function<void(Selection)> select;
    std::function<void(Tick)> seek;
    std::function<void(Tick)> scrubPicture;
    std::function<void()> importPicture;
    std::function<void(const Event&)> seekEvent;
    std::function<void(Id, Tick)> createRegion;
    std::function<void(Region)> editRegion;
    std::function<void(Lane, Tick)> createEvent;
    std::function<void(Id)> openRegion;
    NoteEditor notes;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override;

private:
    struct Row { Id track; int top, height; std::string section; };
    enum class DragMode { move, left, right };
    struct Drag { Region original, preview; DragMode mode; int x; };

    void scrollBarMoved(juce::ScrollBar*, double) override;
    void updateScrollbars();
    const Row* rowAt(int y) const;
    const Region* regionAt(juce::Point<int> point) const;
    juce::Rectangle<int> eventBounds(const Event& event) const;
    juce::Rectangle<int> regionBounds(const Region& region, int y) const;
    juce::Rectangle<int> gridBounds() const;
    int trackTop() const;
    int toX(Tick tick) const;
    Tick toTick(int x, bool snap) const;
    void paintGrid(juce::Graphics&, juce::Rectangle<int>, bool ruler) const;
    void paintShell(juce::Graphics&) const;

    const Session& session;
    const TimeMap& timing;
    std::vector<Row> rows;
    int contentHeight{};
    Tick playhead{};
    double pixelsPerQuarter{48.0};
    View view{View::arrange};
    juce::ScrollBar horizontal{false}, vertical{true};
    std::optional<Drag> drag;
    bool scrubbing{}, pictureScrub{};
};

} // namespace daw
