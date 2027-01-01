#pragma once

#include "Session.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

class StageLayout final : public juce::Component {
public:
    explicit StageLayout(const Session&);
    void paint(juce::Graphics&) override;

private:
    const Session& session;
};

} // namespace daw
