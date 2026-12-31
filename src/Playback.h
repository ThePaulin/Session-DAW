#pragma once

#include "Session.h"
#include "MidiRouting.h"
#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <map>

namespace daw {

struct Route {
    Id track{};
    Articulation articulation{};
    auto operator<=>(const Route&) const = default;
};

struct AudioSetup {
    double rate{48000};
    int block{256};
    bool operator==(const AudioSetup&) const = default;
};

struct PluginVoice {
    PluginVoice(std::unique_ptr<juce::AudioPluginInstance>, AudioSetup);
    ~PluginVoice();
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::AudioBuffer<float> audio;
    int outputs{};
};

using Voices = std::map<Route, std::shared_ptr<PluginVoice>>;

class Playback {
public:
    Playback();
    ~Playback();
    void prepare(const Session&, const TimeMap&, const Voices&, AudioSetup);
    void setTransport(double seconds, bool playing, TimeLoop loop = {});
    void render(float* const* output, int channels, int frames, double rate) noexcept;
    void collect();
    bool monitor(const MidiDelivery&);
    void resetMonitor();

private:
    struct Plan;
    std::atomic<Plan*> pending{}, retired{};
    Plan* active{};
    std::unique_ptr<Plan> reference;
    std::atomic<std::uint64_t> change{};
    std::atomic<double> requestedSeconds{};
    std::atomic<double> requestedLoopIn{}, requestedLoopOut{};
    std::atomic<bool> requestedPlaying{};
    std::uint64_t appliedChange{};
    double seconds{}, renderRate{};
    TimeLoop loop;
    std::int64_t cursor{};
    bool playing{};
    static constexpr int liveCapacity = 2048;
    struct LiveMessage { Route route; MidiEventType type; int key, value; std::uint64_t serial; };
    std::array<LiveMessage, liveCapacity> liveMessages{};
    juce::AbstractFifo liveQueue{liveCapacity};
    std::atomic<std::uint64_t> flushThrough{};
    std::uint64_t liveSerial{1}, flushedThrough{};
};

} // namespace daw
