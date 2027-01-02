#pragma once

#include "MixAudio.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

class StageLayout final : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit StageLayout(const Session&);
    ~StageLayout() override;
    void reset();
    void refresh();
    void updateAudioReadouts();
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
#if SESSION_DAW_TESTS
    juce::Point<float> placementPoint(StagePoint) const;
    void placementMode(int);
    void reviewAcoustics();
    void reviewRoom();
#endif

    std::function<bool(const std::string&, const std::function<void(Session&)>&)> edit;
    std::function<void(Id)> selectTrack;
    std::function<void()> loadTone;
    std::function<juce::String()> toneStatus;
    std::function<void(const MixTarget&, juce::Component&)> addEffect;
    std::function<void(const MixTarget&, Id, juce::Component&)> effectMenu;
    std::function<void(const MixTarget&, Id)> effectEditor;
    std::function<juce::String(Id)> effectStatus;
    std::function<StereoPeak(const MixTarget&)> meter;
    std::function<double()> latencyMs;

private:
    struct Controls;
    std::unique_ptr<Controls> controls;
    const Session& session;
};

} // namespace daw
