#pragma once

#include "MidiRouting.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <mutex>

namespace daw {

double midiNow();

class MidiPorts final : private juce::MidiInputCallback, private juce::AsyncUpdater,
                        private juce::HighResolutionTimer {
public:
    ~MidiPorts() override;
    void scan(const Session&);
    void watchChord(bool pending);
    void drain();
    bool online(const std::string& identifier) const;
    const std::vector<MidiDevice>& available() const { return devices; }
    std::function<void(MidiInputEvent)> event;
    std::function<void(std::string, double, bool)> disconnected;
    std::function<bool(const std::string&)> hasRoutes;
    std::function<void()> service, overflow;

private:
#if SESSION_DAW_TESTS
    friend class Workspace;
#endif
    void enqueue(MidiInputEvent);
    void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage&) override;
    void handleAsyncUpdate() override;
    void hiResTimerCallback() override { triggerAsyncUpdate(); }
    std::map<std::string, std::unique_ptr<juce::MidiInput>> opened;
    std::vector<MidiDevice> devices;
    std::mutex inboxMutex;
    std::vector<MidiInputEvent> inbox;
    bool dropped{};
};

class MidiTake {
public:
    MidiTake(const TimeMap&, double position, TimeLoop, double wall);
    void add(const MidiDelivery&, double position, double wall);
    std::size_t size() const { return messages.size(); }
    bool finish(Session&, double position, double wall, Id preferredTrack) const;
private:
    double elapsed(double position, double wall) const;
    struct Message { MidiDelivery event; double at; };

    TimeMap timing;
    double start, wallStart;
    TimeLoop loop;
    std::vector<Message> messages;
};

} // namespace daw
