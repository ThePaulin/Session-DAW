#pragma once

#include "PictureTime.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace daw {

using Tick = std::int64_t;
using Id = std::int64_t;
inline constexpr Tick quarter = 15375360;
inline constexpr Tick endOfTimeline = 100000 * quarter;

enum class TrackKind { pitched, unpitched, staffOnly };
enum class Lane { tempo, meter, key, marker };
enum class SelectionKind { none, track, region, conductor, picture };
enum class ResourceKind { plugin, library, media };

// The values are stored in project files. Append new entries before count.
enum class Articulation {
    sustain, legato, portato, staccato, staccatissimo, tenuto, accent, marcato,
    sforzando, pizzicato, bartokPizzicato, spiccato, ricochet, tremolo, measuredTremolo,
    trillMinor, trillMajor, harmonics, sulPonticello, sulTasto, colLegno, flautando,
    conSordino, flutterTongue, doubleTongue, tripleTongue, breath, glissando,
    fall, scoop, roll, flam, rimshot, choke, count
};
inline constexpr std::array<std::string_view, static_cast<int>(Articulation::count)> articulationNames{
    "Sustain", "Legato", "Portato", "Staccato", "Staccatissimo", "Tenuto", "Accent",
    "Marcato", "Sforzando", "Pizzicato", "Bartók pizzicato", "Spiccato", "Ricochet",
    "Tremolo", "Measured tremolo", "Minor trill", "Major trill", "Harmonics",
    "Sul ponticello", "Sul tasto", "Col legno", "Flautando", "Con sordino",
    "Flutter tongue", "Double tongue", "Triple tongue", "Breath", "Glissando",
    "Fall", "Scoop", "Roll", "Flam", "Rimshot", "Choke"
};
std::string_view articulationName(Articulation articulation);

class PatchState {
public:
    PatchState() = default;
    PatchState(std::string bytes)
    {
        if (!bytes.empty())
            value = std::make_shared<const std::string>(std::move(bytes));
    }
    bool empty() const { return !value; }
    const std::string& text() const
    {
        static const std::string emptyState;
        return value ? *value : emptyState;
    }
    bool operator==(const PatchState& other) const { return value == other.value || text() == other.text(); }

private:
    // Session snapshots and undo share large, immutable plug-in states.
    std::shared_ptr<const std::string> value;
};

struct Patch {
    Articulation articulation{};
    std::string descriptor, name, path;
    PatchState state;
    std::string libraryPath;
    int channel{1}, expression{127}, modulation{};
    bool operator==(const Patch&) const = default;
};

struct StagePoint {
    double x{}, depth{};
    bool operator==(const StagePoint&) const = default;
};

struct EffectSlot {
    Id id{};
    std::string descriptor, name, path;
    PatchState state;
    bool bypass{};
    bool operator==(const EffectSlot&) const = default;
};

struct MixChannel {
    double level{}, balance{};
    bool mute{}, solo{};
    std::vector<EffectSlot> effects;
    bool operator==(const MixChannel&) const = default;
};

enum class MixKind { instrument, section, room, master };
struct MixTarget {
    MixKind kind{MixKind::master};
    Id track{};
    std::string section;
    auto operator<=>(const MixTarget&) const = default;
};

enum class RoomModel { stage, hall, studio, external };
struct RoomMix {
    RoomModel model{};
    double size{75}, decay{2.2}, reflections{0.28}, wet{};
    std::string tonePath;
    double toneLevel{-48}, airLevel{-72}, playerLevel{-72};
    bool toneMuted{}, continuous{};
    bool operator==(const RoomMix&) const = default;
};

inline constexpr std::array<std::string_view, 5> microphoneNames{
    "Decca L", "Decca C", "Decca R", "Spot", "Surround"
};

struct MixSettings {
    std::map<std::string, MixChannel> sections;
    MixChannel room, master;
    RoomMix acoustics;
    bool stageEnabled{};
    std::array<StagePoint, microphoneNames.size()> microphones{
        StagePoint{-0.15, 0.06}, StagePoint{0, 0.04}, StagePoint{0.15, 0.06},
        StagePoint{-0.58, 0.32}, StagePoint{0.67, 0.82}
    };
    bool operator==(const MixSettings&) const = default;
};

enum class MidiFilter { all, notes, controllers };
enum class AllocationMode { direct, perVoice, full };

struct MidiDevice {
    std::string identifier, name;
    bool operator==(const MidiDevice&) const = default;
};

struct MidiMember {
    MidiDevice device;
    int channel{}; // Zero accepts all channels.
    MidiFilter filter{};
    bool operator==(const MidiMember&) const = default;
};

struct MidiGroup {
    Id id{};
    std::string name;
    std::vector<MidiMember> members;
    bool operator==(const MidiGroup&) const = default;
};

struct TrackInput {
    MidiMember individual;
    Id group{};
    bool armed{}, monitor{true};
    Articulation articulation{};
    int percussionKey{-1}, percussionPitch{-1};
    bool operator==(const TrackInput&) const = default;
};

struct Track {
    Id id{};
    std::string name, shortName, section;
    TrackKind kind{TrackKind::pitched};
    std::string clef{"Treble"};
    int transposition{}, low{0}, high{127};
    std::vector<Patch> patches;
    TrackInput input;
    std::optional<StagePoint> stage;
    double roomSend{1.0};
    MixChannel mix;
    bool operator==(const Track&) const = default;
};

bool articulationApplies(const Track&, Articulation);
const Patch* patchFor(const Track&, Articulation);

struct Note {
    Id id{};
    Tick start{}, length{quarter};
    int pitch{60}, velocity{90};
    Articulation articulation{};
    int voice{1};
    enum class Ornament { none, fermata, trill, turn } ornament{};
    bool operator==(const Note&) const = default;
};

enum class ScoreTextKind { text, rehearsal, dynamic, technique, crescendo, diminuendo };
enum class ScorePaper { letter, a4, tabloid, a3, orchestraPart };

struct WrittenRest {
    Id id{}, track{};
    Tick tick{}, length{quarter};
    int voice{1};
    bool operator==(const WrittenRest&) const = default;
};

struct ScoreText {
    Id id{}, track{}; // Zero is a cue-wide marking.
    Tick tick{}, length{};
    ScoreTextKind kind{};
    std::string text;
    bool operator==(const ScoreText&) const = default;
};

struct ScoreFormat {
    ScorePaper paper{ScorePaper::letter};
    int staffSpacing{42}, barsPerSystem{4}, measureNumbers{1};
    bool landscape{}, groupRests{true}, showFilm{true}, concertPitch{true};
    std::vector<Tick> pageTurns;
    std::vector<Tick> systemBreaks;
    bool operator==(const ScoreFormat&) const = default;
};

struct PartFormat {
    Id track{};
    ScoreFormat format;
    bool operator==(const PartFormat&) const = default;
};

struct ScoreSettings {
    std::string cueId, credit, edition;
    bool finalBarline{true};
    ScoreFormat conductor{ScorePaper::tabloid, 42, 4, 1, false, false, true, true};
    std::vector<PartFormat> parts;
    std::vector<WrittenRest> rests;
    std::vector<ScoreText> text;
    const ScoreFormat& format(Id part) const;
    ScoreFormat& editFormat(Id part);
    void removeTrack(Id track);
    bool operator==(const ScoreSettings&) const = default;
};

struct Controller {
    Id id{};
    Tick tick{};
    int number{11}, value{127};
    bool operator==(const Controller&) const = default;
};

struct Region {
    Id id{}, track{};
    std::string name;
    Tick start{}, length{quarter * 4};
    std::vector<Note> notes;
    std::vector<Controller> controllers;
    bool operator==(const Region&) const = default;
};

struct Event {
    Id id{};
    Lane lane{};
    Tick tick{};
    double bpm{120};
    int numerator{4}, denominator{4};
    std::string text;
    std::optional<Frame> frame;
    bool operator==(const Event&) const = default;
};

struct Resource {
    Id id{}, track{}; // Zero belongs to the session rather than an instrument.
    ResourceKind kind{};
    std::string name, identity, path, opaqueState;
    bool operator==(const Resource&) const = default;
};

struct Selection {
    SelectionKind kind{};
    Id id{};
    bool operator==(const Selection&) const = default;
};

struct Session {
    std::vector<Track> tracks;
    std::vector<Region> regions;
    std::vector<Event> events;
    std::vector<Resource> resources;
    Id nextId{1};
    Selection selection;
    std::vector<Id> noteSelection;
    Tick playhead{};
    std::optional<Picture> picture;
    std::optional<double> playheadSeconds;
    std::vector<MidiGroup> midiGroups;
    AllocationMode allocation{};
    int chordWindowMs{20};
    ScoreSettings score;
    MixSettings mix;

    Id allocateId() { return nextId++; }
    const Track* track(Id id) const;
    const Region* region(Id id) const;
    const Event* event(Id id) const;
    const Resource* resource(Id id) const;
    Id selectedTrack() const;
    bool contains(Selection item) const;
    std::string validate() const;
    void sortEvents();
    bool sameContent(const Session& other) const;
    const MixChannel* channel(const MixTarget&) const;
    MixChannel* editChannel(const MixTarget&);
    StagePoint stagePosition(Id) const;
    StagePoint sectionPosition(std::string_view) const;
    StagePoint sectionDestination(std::string_view, StagePoint) const;
    void moveSection(std::string_view, StagePoint destination);
    bool operator==(const Session&) const = default;
};

Session factoryOrchestra();
Session orchestraTemplate(const Session& source);
bool isInitial(const Event& event);
Tick beatLength(int denominator);
inline constexpr std::array<std::string_view, 30> keySignatures{
    "C♭ major", "G♭ major", "D♭ major", "A♭ major", "E♭ major", "B♭ major", "F major", "C major",
    "G major", "D major", "A major", "E major", "B major", "F♯ major", "C♯ major",
    "A♭ minor", "E♭ minor", "B♭ minor", "F minor", "C minor", "G minor", "D minor", "A minor",
    "E minor", "B minor", "F♯ minor", "C♯ minor", "G♯ minor", "D♯ minor", "A♯ minor"
};

class History {
public:
    explicit History(Session initial);
    const Session& session() const { return current; }
    std::string edit(const std::string& label, const std::function<void(Session&)>& change);
    void select(Selection item);
    void selectNotes(std::vector<Id> notes);
    void replace(Session replacement);
    bool undo();
    bool redo();
    std::string undoLabel() const;
    std::string redoLabel() const;

private:
    struct Entry { std::string label; Session before, after; };
    Session current;
    std::vector<Entry> past, future;
};

struct BarBeat {
    int bar{}, beat{};
    Tick offset{};
};

class TimeMap {
public:
    explicit TimeMap(const Session& session);
    double secondsAt(Tick tick) const;
    Tick tickAt(double seconds) const;
    std::int64_t sampleAt(Tick tick, double sampleRate) const;
    Tick tickAtSample(std::int64_t sample, double sampleRate) const;
    BarBeat barBeatAt(Tick tick) const;
    std::optional<Tick> tickAtBarBeat(int bar, int beat, Tick offset = 0) const;
    Tick barStart(Tick tick) const;
    Tick nextBar(Tick tick) const;
    Tick nextBeat(Tick tick) const;

private:
    struct Tempo { Tick tick; double seconds, bpm; };
    struct Meter { Tick tick; int bar, numerator; Tick beat; };
    const Meter& meterAt(Tick tick) const;
    std::vector<Tempo> tempos;
    std::vector<Meter> meters;
};

double eventSeconds(const Event&, const Session&, const TimeMap&);
Tick eventTick(const Event&, const Session&, const TimeMap&);

struct ClockReading {
    double audioSeconds{}, wallSeconds{};
    bool audioActive{};
};

class Transport {
public:
    double update(ClockReading now);
    void play(ClockReading now);
    void pause(ClockReading now);
    void seek(double seconds, ClockReading now);
    bool isPlaying() const { return playing; }
    void setLoop(TimeLoop value) { loop = value; }

private:
    ClockReading previous;
    double position{};
    bool playing{};
    TimeLoop loop;
};

} // namespace daw
