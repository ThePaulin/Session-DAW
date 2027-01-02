#pragma once

#include "Session.h"
#include <juce_graphics/juce_graphics.h>
#include <map>
#include <span>

namespace daw {

enum class ScoreOutput { conductor, part, allParts };

struct ScoreBar {
    Tick start{}, end{};
    int number{}, count{1};
};

struct ScoreStaff {
    Id track{};
    float y{};
    bool lower{};
};

// Interactive notation and paginated output share these musical objects. Only
// the placement of the bars and staves differs between the two surfaces.
struct ScoreHit {
    enum class Kind { note, rest, text };
    Kind kind{};
    Id id{}, region{}, track{};
    Tick tick{};
    juce::Rectangle<float> bounds;
};

struct ScoreSystem {
    std::vector<ScoreBar> bars;
    std::vector<ScoreStaff> staves;
    float x{}, right{}, top{}, bottom{};
    std::function<float(Tick)> position;
    bool live{}, fullNames{true};
    std::function<float(Tick)> notePosition;
    bool finalSystem{};
    float endingTop{};
    bool firstOnPage{};
};

struct ScorePage {
    Id part{};
    juce::Point<int> paper;
    std::vector<ScoreSystem> systems;
    float scale{1};
    int number{}, total{};
};

class ScoreEngraving {
public:
    ScoreEngraving(const Session&, const TimeMap&);
    void rebuild();
    std::vector<ScoreBar> barsBetween(Tick from, Tick to) const;
    std::vector<ScoreStaff> stavesFor(Id part, float top) const;
    std::vector<ScorePage> paginate(ScoreOutput, Id part) const;
    void drawSystem(juce::Graphics&, const ScoreSystem&, Id part, std::vector<ScoreHit>* = nullptr) const;
    void drawPage(juce::Graphics&, const ScorePage&, const juce::String& title) const;
    juce::String heading(Id part) const;
    juce::String filmCode(Tick tick) const;
    int displayedPitch(const Track&, const Note&, Id part) const;
    int pitchAt(const ScoreStaff&, float y, Tick, Id part, int chromaticOffset) const;
    float noteY(const ScoreStaff&, int soundingPitch, Tick, Id part) const;
    bool belongsOnStaff(const ScoreStaff&, int soundingPitch, Id part) const;

private:
    using Ink = std::vector<juce::Rectangle<float>>;
    struct PlacedNote {
        const Note* note{};
        Id region{};
        Tick start{}, end{};
    };
    struct TrackNotes {
        std::vector<PlacedNote> notes;
        std::vector<Tick> ends;
        std::vector<const WrittenRest*> rests;
    };
    std::span<const PlacedNote> notesBetween(Id, Tick, Tick) const;
    bool canGroup(const ScoreBar&, Id part, bool first) const;
    std::vector<ScoreBar> printBars(Id part) const;
    float keyChangeWidth(Tick, Id part) const;
    float inlineSignatureWidth(Tick, Tick systemStart, Id part) const;
    float barWeight(const ScoreBar&, Id part) const;
    std::map<Tick, float> notationGaps(const ScoreBar&, Id part) const;
    float spacePrintStaves(ScoreSystem&, Id, float) const;
    void drawMarks(juce::Graphics&, const ScoreSystem&, Id, std::vector<Ink>&, std::vector<ScoreHit>*) const;
    void drawStaff(juce::Graphics&, const ScoreSystem&, const ScoreStaff&, Id, std::vector<ScoreHit>*, Ink&) const;
    void drawStaffBar(juce::Graphics&, const ScoreSystem&, const ScoreStaff&, const ScoreBar&,
                      Id, std::vector<ScoreHit>*, Ink&) const;

    const Session& cue;
    const TimeMap& timing;
    std::map<Id, TrackNotes> music;
    Tick cueEnd{};
};

juce::Font scoreFont(float height, bool bold = false);
juce::String scoreGlyph(juce::juce_wchar);
bool isHairpin(ScoreTextKind);
inline constexpr int scoreLineSpace = 4;
inline constexpr std::array<Tick, 7> scoreDurations{
    4 * quarter, 2 * quarter, quarter, quarter / 2, quarter / 4, quarter / 3, quarter / 8};
inline constexpr std::array<std::string_view, 7> scoreDurationNames{
    "Whole", "Half", "Quarter", "Eighth", "Sixteenth", "Eighth triplet", "Thirty-second"};

} // namespace daw
