#pragma once

#include <array>
#include <cstdint>
#include <functional>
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
enum class SelectionKind { none, track, region, conductor };
enum class ResourceKind { plugin, library, media };

struct Track {
    Id id{};
    std::string name, shortName, section;
    TrackKind kind{TrackKind::pitched};
    std::string clef{"Treble"};
    int transposition{}, low{0}, high{127};
    bool operator==(const Track&) const = default;
};

struct Region {
    Id id{}, track{};
    std::string name;
    Tick start{}, length{quarter * 4};
    bool operator==(const Region&) const = default;
};

struct Event {
    Id id{};
    Lane lane{};
    Tick tick{};
    double bpm{120};
    int numerator{4}, denominator{4};
    std::string text;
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
    Tick playhead{};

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

private:
    ClockReading previous;
    double position{};
    bool playing{};
};

} // namespace daw
