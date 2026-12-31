#pragma once

#include "Session.h"

#include <deque>
#include <map>

namespace daw {

enum class MidiEventType { noteOn, noteOff, control };

struct MidiInputEvent {
    std::string device;
    int channel{};
    MidiEventType type{};
    int key{}, value{};
    double received{};
};

struct MidiDelivery {
    Id track{}, voice{};
    Articulation articulation{};
    MidiEventType type{};
    int key{}, value{};
    double received{};
    bool monitor{}, record{};
};

struct MidiAllocation {
    struct Assignment { Id track; int played, sounding; };
    std::vector<Assignment> assignments;
    std::vector<int> unusedPitches;
    std::vector<Id> rangeConflicts;
};

class MidiRouter {
public:
    using Deliver = std::function<void(const MidiDelivery&)>;
    using Report = std::function<void(const MidiAllocation&)>;
    explicit MidiRouter(Deliver, Report);
    ~MidiRouter();
    void accept(const Session&, const MidiInputEvent&);
    void flush(double now, bool force = false);
    void disconnect(const std::string& device, double now);
    void reset(double now);
    void startTake(const Session&, double now);
    bool waiting() const { return window.has_value() || !shortReleases.empty(); }
    bool hasRoutes(const std::string& device) const;

private:
    struct Source {
        std::string device;
        int channel{};
        auto operator<=>(const Source&) const = default;
    };
    struct Target {
        Id track{};
        Articulation articulation{};
        bool monitor{}, record{};
        auto operator<=>(const Target&) const = default;
    };
    struct Candidate {
        Target target;
        TrackKind kind{};
        int low{}, high{}, percussionKey{}, percussionPitch{};
    };
    struct Voice {
        MidiInputEvent event;
        std::optional<MidiInputEvent> release;
        std::vector<std::pair<Target, int>> assigned;
        bool pending{}, disconnected{};
    };
    struct Played {
        Id voice{};
        std::vector<Candidate> candidates;
    };
    struct Window {
        AllocationMode mode;
        double deadline;
        std::vector<Played> notes;
    };
    struct NoteKey {
        Source source;
        int pitch{};
        auto operator<=>(const NoteKey&) const = default;
    };

    void allocate(Window&, double now);
    void dispatch(Id voice, const Candidate&, int pitch, double now);
    void release(Id voice, const MidiInputEvent&);
    void controller(const Session&, const MidiInputEvent&);
    void seed(const Session&, const Track&, double now, bool recordingOnly);
    bool matching(const Session&, const Track&, const MidiInputEvent&) const;
    void send(Target, Id, MidiEventType, int key, int value, double received) const;

    Deliver deliver;
    Report report;
    Id nextVoice{1};
    std::optional<Window> window;
    std::map<Id, Voice> voices;
    std::map<NoteKey, std::deque<Id>> held;
    std::map<Id, int> recentPitches;
    std::map<std::pair<Source, int>, std::map<Target, int>> pedals;
    std::map<std::pair<Source, int>, std::pair<int, double>> controls;
    std::map<std::pair<Target, int>, int> sentControls;
    struct Deferred { std::string device; Target target; Id voice; int pitch; };
    std::multimap<double, Deferred> shortReleases;
};

} // namespace daw
