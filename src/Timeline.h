#pragma once

#include "DesignTokens.h"
#include "Session.h"
#include "NoteEditor.h"
#include "PictureMedia.h"
#include "WorkspaceViews.h"
#include "ScoreView.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

namespace ui {
juce::String laneName(Lane lane);
juce::String eventLabel(const Event& event);
juce::Colour laneColour(Lane lane);
const Event* conductorAt(const Session&, Lane, Tick);
juce::String frameRateLabel(FrameRate);
juce::String positionLabel(const TimeMap& map, Tick tick);
std::optional<Tick> parsePosition(const TimeMap& map, const juce::String& input);
}

class Timeline : public juce::Component, public juce::SettableTooltipClient, private juce::ScrollBar::Listener {
public:
    enum class View { arrange, edit, score, space };
    struct MeasureLine { int x, number; };
    explicit Timeline(const Session& session, const TimeMap& timing);
    void refresh();
    void setPlayhead(Tick position, bool follow);
    void setView(View newView);
    void setInspectorInset(int width);
    void setCueTitle(juce::String);
    void setPictureThumbnails(const std::vector<PictureThumbnail>&);
    void zoom(double multiplier);
    void revealTrack(Id track);
    void setScorePart(Id part);
    void setRecording(bool active) { recording = active; notes.recording = active; repaint(); notes.repaint(); }
    juce::Rectangle<int> laneBounds(Lane lane) const;
    juce::Rectangle<int> videoLaneBounds() const;
    int globalHeight() const;
    int editorLeft() const;
    int xFor(Tick tick) const { return toX(tick); }
    Tick tickFor(int x) const { return toTick(x, false); }
    int playheadX() const { return toX(playhead); }
    std::vector<MeasureLine> visibleMeasures(juce::Range<int> columns) const;
    void drawEditorGrid(juce::Graphics&, juce::Rectangle<int>) const;
#if SESSION_DAW_TESTS
    juce::Rectangle<int> trackMixButton(Id, bool solo) const;
#endif

    std::function<void(Selection)> select;
    std::function<void(Id)> arm;
    std::function<void(Id, bool solo)> toggleMix;
    std::function<void(Tick)> seek;
    std::function<void(Tick)> scrubPicture;
    std::function<void()> importPicture;
    std::function<void(const Event&)> seekEvent;
    std::function<void(Id, Tick)> createRegion;
    std::function<void(Region)> editRegion;
    std::function<void(Lane, Tick)> createEvent;
    std::function<void(Id)> openRegion;
    std::function<void()> globalLayoutChanged;
    NoteEditor notes;
    ScoreLayout scorePage;
    ScorePalette scorePalette;
    StageLayout stage;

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
    juce::Range<int> conductorColumns() const;
    juce::Range<int> workspaceColumns() const;
    int conductorLaneHeight() const;
    int videoLaneTop() const;
    int toX(Tick tick) const;
    Tick toTick(int x, bool snap) const;
    void paintGrid(juce::Graphics&, juce::Rectangle<int>, bool ruler) const;
    void paintArrange(juce::Graphics&) const;
    void paintVideo(juce::Graphics&) const;

    const Session& session;
    const TimeMap& timing;
    std::vector<Row> rows;
    std::vector<PictureThumbnail> thumbnails;
    int contentHeight{};
    int inspectorInset{};
    Tick playhead{};
    double pixelsPerQuarter{48.0};
    View view{View::arrange};
    juce::ScrollBar horizontal{false}, vertical{true};
    juce::TextButton globalTracks{"Global Tracks"};
    juce::Viewport scoreViewport;
    std::optional<Drag> drag;
    bool scrubbing{}, pictureScrub{}, recording{};
};

} // namespace daw
