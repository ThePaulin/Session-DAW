#pragma once

#include "Instruments.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

class SlotEditor final : public juce::DocumentWindow, private juce::ListBoxModel {
public:
    SlotEditor(const Session&, InstrumentHost&, juce::LookAndFeel&);
    ~SlotEditor() override;
    void show(Route);
    void refresh();
    Route route() const;

    std::function<void(Route, juce::Component&)> assign;
    std::function<void(Route)> activate, deactivate, openEditor, remove, linkLibrary, clearLibrary;
    std::function<void(Route, int, int, int)> routing;

private:
    int getNumRows() override;
    void paintListBoxItem(int, juce::Graphics&, int, int, bool) override;
    void selectedRowsChanged(int) override;
    void listBoxItemDoubleClicked(int, const juce::MouseEvent&) override;
    void closeButtonPressed() override;
    void resized() override;
    void updateDetails(bool controls);

    const Session& session;
    InstrumentHost& host;
    Id instrument{};
    juce::Component content;
    juce::ListBox catalog{"Articulation catalog", this};
    juce::Label details, library, routingLabel, expressionLabel, modulationLabel;
    juce::ComboBox channel;
    juce::Slider expression, modulation;
    juce::TextButton browse{"Assign VST3..."}, load{"Activate"}, disable{"Deactivate"}, patch{"Edit Patch"},
        clear{"Remove Patch"}, link{"Link Library..."}, unlink{"Clear Link"}, apply{"Apply MIDI Settings"};
};

} // namespace daw
