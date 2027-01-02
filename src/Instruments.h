#pragma once

#include "Playback.h"
#include "Project.h"

#include <chrono>
#include <deque>
#include <set>
#include <thread>

namespace daw {

enum class SlotStatus { unassigned, disabled, loading, ready, unavailable };
struct SlotInfo {
    SlotStatus status{};
    juce::String detail;
};

class InstrumentHost {
public:
    InstrumentHost();
    ~InstrumentHost();

    void reset();
    void synchronise(const Session&, AudioSetup);
    void request(Route, bool retry = false);
    void deactivate(Route);
    bool prime(const Session&, const TimeMap&, Tick position, bool rearm = false);
    bool service();
    SlotInfo info(Route) const;
    const Voices& voices() const { return loaded; }
    void setMonitoring(std::set<Route> routes) { monitoring = std::move(routes); }
    void updateSavedState(Route, const std::string&);

    juce::FileSearchPath locations();
    juce::StringArray installedBundles();
    using ScanResult = std::function<void(std::vector<juce::PluginDescription>, juce::String error)>;
    bool scan(const juce::File& bundle, ScanResult, bool instrument = true);
    static int scanWorker(const juce::File& bundle, const juce::File& result, bool instrument = true);

private:
    struct Slot {
        Patch patch;
        SlotInfo info{SlotStatus::disabled, {}};
        std::chrono::steady_clock::time_point used{};
        bool dormant{};
        int latency{};
    };

    juce::VST3PluginFormat format;
    std::map<Route, Slot> slots;
    Voices loaded;
    std::set<Route> monitoring;
    std::deque<Route> queue;
    AudioSetup setup;
    bool changed{};
    std::atomic<bool> scanning{}, stopScanner{};
    std::thread scanner;
};

juce::String slotStatusName(SlotStatus);

} // namespace daw
