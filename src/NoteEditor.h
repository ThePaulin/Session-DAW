#pragma once

#include "Playback.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

class Timeline;

class NoteEditor final : public juce::Component, public juce::SettableTooltipClient {
public:
    NoteEditor(Timeline&, const Session&, const TimeMap&);
    void refresh();
    bool command(const juce::KeyPress&);
    void showActions(juce::Component&);
    void setPlayhead(Tick tick);
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    std::function<bool(const std::string&, const std::function<void(Session&)>&)> edit;
    std::function<void(std::vector<Id>)> select;
    std::function<bool(Route)> unavailable;
    std::function<juce::String(const Track&)> inputLabel;
    bool recording{};

private:
#if SESSION_DAW_TESTS
    friend class Workspace;
#endif
    enum class Pane { staff, roll, lane };
    enum class DragMode { move, resize, velocity, controller, select };
    struct Drag {
        DragMode mode{};
        Pane pane{};
        juce::Point<int> start, end;
        std::vector<Note> original, preview;
        Note anchor;
        Controller controller;
        bool additive{};
        std::vector<Controller> curve;
    };

    const Region* region() const;
    const Track* track() const;
    juce::Rectangle<int> bounds(Pane) const;
    juce::Rectangle<int> noteBounds(const Note&, Pane) const;
    const Note* hit(juce::Point<int>, Pane) const;
    const Controller* controllerHit(juce::Point<int>) const;
    std::vector<Note> selected() const;
    int pitchAt(int y, Pane) const;
    int staffStep(const Note&) const;
    int staffY(int step) const;
    int staffCentre(int step) const;
    std::pair<int, int> displayedStep(const Note&) const;
    int valueY(int value, int maximum = 127) const;
    int valueAt(int y, int minimum = 0) const;
    int visiblePitches() const;
    void fitPitches();
    Tick step() const;
    Tick tickAt(int x, bool raw) const;
    void enter(Tick offset, int pitch);
    void eraseSelection();
    void quantize();
    void split();
    void join();
    void copy();
    void paste(bool duplicate);
    void changeNotes(const std::string& label, const std::vector<Note>& notes);
    void drawStaffNote(juce::Graphics&, const Note&, bool selected) const;
    void finishController(const Drag&);
    void extendCurve(Drag&, int x, int y, bool raw);

    Timeline& timeline;
    const Session& session;
    const TimeMap& timing;
    juce::ComboBox grid, lane;
    Tick playhead{};
    Id regionShown{}, focusedController{};
    int highestPitch{84}, lastPitch{60}, keyHeight{8};
    std::optional<Drag> drag;
    std::vector<Note> clipboard;
};

} // namespace daw
