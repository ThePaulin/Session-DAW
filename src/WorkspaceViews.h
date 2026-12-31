#pragma once

#include "Session.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

class Timeline;

class ScoreLayout final : public juce::Component {
public:
    ScoreLayout(const Session&, const Timeline&);
    void refresh(int width, int minimumHeight);
    void setCueTitle(juce::String);
    juce::Range<int> measureColumns() const;
    void paint(juce::Graphics&) override;

private:
    int rosterWidth() const;
    juce::Rectangle<int> paperBounds() const;

    const Session& session;
    const Timeline& timeline;
    juce::String title;
};

class StageLayout final : public juce::Component {
public:
    explicit StageLayout(const Session&);
    void paint(juce::Graphics&) override;

private:
    const Session& session;
};

} // namespace daw
