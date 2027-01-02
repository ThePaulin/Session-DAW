#pragma once

#include "ScoreEngraving.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace daw {

class ScoreDocument {
public:
    ScoreDocument(Session, juce::String title, ScoreOutput, Id);
    ScoreDocument(const ScoreDocument&) = delete;
    ScoreDocument& operator=(const ScoreDocument&) = delete;
    const juce::String title;
    const std::vector<ScorePage>& pages() const { return sheets; }
    juce::String describe(std::size_t page) const;
    juce::String pdfFilename() const;
    void draw(juce::Graphics&, std::size_t page) const;
    juce::Image render(std::size_t page, float scale) const;
    juce::Result writePDF(const juce::File&) const;
    juce::Result print(juce::Component& parent) const;
#if JUCE_MAC && SESSION_DAW_TESTS
    juce::Result verifyMacPrint(const juce::File&) const;
#endif
#if JUCE_WINDOWS && SESSION_DAW_TESTS
    juce::Result verifyWindowsPrint(const juce::File&) const;
#endif

private:
    juce::String pdfTitle() const;
    juce::String pdfSubject() const;
    Session cue;
    TimeMap timing;
    ScoreEngraving engraving;
    std::vector<ScorePage> sheets;
};

juce::String scorePdfFilename(const juce::String& name);

class ScorePreview final : public juce::DocumentWindow {
public:
    ScorePreview(std::shared_ptr<const ScoreDocument>, juce::Component& parent);
    void closeButtonPressed() override;
    void showPage(std::size_t);
    std::function<void(const ScoreDocument&)> print;
    std::function<void()> savePDF;
    std::function<void(Id, Tick)> locate;
    const std::shared_ptr<const ScoreDocument> document;
#if SESSION_DAW_TESTS
    juce::Image capturePage() const;
#endif

private:
    class Panel;
};

} // namespace daw
