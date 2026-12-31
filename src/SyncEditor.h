#pragma once

#include "Sync.h"
#include <juce_gui_basics/juce_gui_basics.h>

#include <thread>

namespace daw {

class SyncEditor final : public juce::Component {
public:
    using Commit = std::function<bool(const Session&, const SyncProposal&)>;
    SyncEditor(Session, Commit);
    ~SyncEditor() override;
    void resized() override;
    void paint(juce::Graphics&) override;

private:
    struct Row;
    void calculate();
    void invalidate();
    void showResult(SyncProposal);

    const Session input;
    const Commit commit;
    juce::Viewport hitsViewport;
    juce::Component hitList;
    std::vector<std::unique_ptr<Row>> rows;
    juce::TextEditor minimum, desired, maximum, meters, locks, results;
    juce::TextButton chooseAll{"Select All"}, calculateButton{"Preview Fit"}, applyButton{"Apply Proposal"};
    juce::Label minimumLabel, desiredLabel, maximumLabel, metersLabel, locksLabel, resultLabel;
    juce::Rectangle<int> hitHeader;
    juce::StringArray formValues;
    SyncProposal proposal;
    std::thread job;
    std::atomic_bool cancelSearch{};
    unsigned revision{};
    bool busy{};
};

} // namespace daw
