#pragma once

#include "Playback.h"

namespace daw {

struct StereoPeak {
    float left{}, right{};
};

struct RoomTone {
    juce::AudioBuffer<float> samples;
    double rate{};
};

std::shared_ptr<const RoomTone> readRoomTone(const juce::File&, juce::String& error);

struct EffectVoice final : private juce::AudioProcessorListener {
    EffectVoice(std::unique_ptr<juce::AudioPluginInstance>, AudioSetup);
    ~EffectVoice() override;
    int latency() const { return latencySamples.load(std::memory_order_relaxed); }
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::AudioBuffer<float> buffer;
    int inputs{}, outputs{};
    juce::MidiBuffer midi;

private:
    void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& details) override;
    std::atomic<int> latencySamples{};
};

class EffectHost {
public:
    void reset();
    void synchronise(const Session&, AudioSetup);
    bool service();
    void retry(Id);
    void updateSavedState(Id, const std::string&);
    std::shared_ptr<EffectVoice> voice(Id) const;
    juce::String status(Id) const;

private:
    struct Entry {
        EffectSlot slot;
        std::shared_ptr<EffectVoice> voice;
        juce::String detail;
        bool pending{true};
        int latency{};
    };
    juce::VST3PluginFormat format;
    AudioSetup setup;
    std::map<Id, Entry> entries;
};

class MixRender {
public:
    MixRender(const Session&, const Voices&, const EffectHost*, std::shared_ptr<const RoomTone>, AudioSetup,
              const MixRender* previous);
    ~MixRender();
    void begin(int frames);
    void sum(std::size_t input, const juce::AudioBuffer<float>&, int outputs, int frames);
    void silence(std::size_t input, int frames);
    void finish(float* const*, int channels, int frames, bool playing);
    void locate();
    std::size_t input(Route) const;
    int latency() const;
    StereoPeak peak(const MixTarget&) const;

private:
    struct Graph;
    std::unique_ptr<Graph> graph;
};

} // namespace daw
