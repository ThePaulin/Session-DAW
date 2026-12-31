#include "MidiInput.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>

namespace daw {

double midiNow()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

MidiPorts::~MidiPorts()
{
    stopTimer();
    opened.clear();
    cancelPendingUpdate();
}

void MidiPorts::scan(const Session& session)
{
    std::set<std::string> wanted;
    for (const auto& track : session.tracks) {
        if (!track.input.individual.device.identifier.empty())
            wanted.insert(track.input.individual.device.identifier);
        if (track.input.group)
            if (const auto group = std::ranges::find(session.midiGroups, track.input.group, &MidiGroup::id);
                group != session.midiGroups.end())
                for (const auto& member : group->members)
                    wanted.insert(member.device.identifier);
    }

    devices.clear();
    for (const auto& info : juce::MidiInput::getAvailableDevices())
        devices.push_back({info.identifier.toStdString(), info.name.toStdString()});
    for (auto it = opened.begin(); it != opened.end();) {
        const bool present = std::ranges::find(devices, it->first, &MidiDevice::identifier) != devices.end();
        if (present && (wanted.contains(it->first) || (hasRoutes && hasRoutes(it->first)))) {
            ++it;
            continue;
        }
        const auto id = it->first;
        it = opened.erase(it);
        drain();
        if (disconnected)
            disconnected(id, midiNow(), !present);
    }
    for (const auto& info : devices)
        if (wanted.contains(info.identifier) && !opened.contains(info.identifier))
            if (auto port = juce::MidiInput::openDevice(juce::String(info.identifier), this)) {
                port->start();
                opened.emplace(info.identifier, std::move(port));
            }
}

bool MidiPorts::online(const std::string& identifier) const { return opened.contains(identifier); }

void MidiPorts::watchChord(bool pending)
{
    if (pending && !isTimerRunning())
        startTimer(1);
    else if (!pending && isTimerRunning())
        stopTimer();
}

void MidiPorts::handleIncomingMidiMessage(juce::MidiInput* source, const juce::MidiMessage& message)
{
    const auto received = midiNow();
    const int channel = message.getChannel();
    MidiInputEvent entry;
    if (message.isNoteOn())
        entry = {{}, channel, MidiEventType::noteOn, message.getNoteNumber(), message.getVelocity(), received};
    else if (message.isNoteOff())
        entry = {{}, channel, MidiEventType::noteOff, message.getNoteNumber(), 0, received};
    else if (message.isController())
        entry = {{}, channel, MidiEventType::control, message.getControllerNumber(), message.getControllerValue(), received};
    else
        return;
    entry.device = source->getIdentifier().toStdString();
    enqueue(std::move(entry));
}

void MidiPorts::enqueue(MidiInputEvent entry)
{
    {
        const std::lock_guard lock(inboxMutex);
        if (inbox.size() < 4096)
            inbox.push_back(std::move(entry));
        else
            dropped = true;
    }
    triggerAsyncUpdate();
}

void MidiPorts::drain()
{
    std::vector<MidiInputEvent> batch;
    bool lost{};
    {
        const std::lock_guard lock(inboxMutex);
        inbox.swap(batch);
        std::swap(lost, dropped);
    }
    if (lost) {
        if (overflow)
            overflow();
        return;
    }
    std::ranges::stable_sort(batch, {}, &MidiInputEvent::received);
    if (event)
        for (auto& item : batch)
            event(std::move(item));
}

void MidiPorts::handleAsyncUpdate()
{
    drain();
    if (service)
        service();
}

MidiTake::MidiTake(const TimeMap& map, double position, TimeLoop bounds, double wall)
    : timing(map), start(position), wallStart(wall), loop(bounds) {}

double MidiTake::elapsed(double position, double wall) const
{
    auto offset = position - start;
    if (loop.enabled()) {
        // The audio transport gives the position within the loop. The monotonic
        // clock identifies which pass contains that position.
        const auto length = loop.out - loop.in;
        offset += std::max(0.0, std::round((wall - wallStart - offset) / length)) * length;
    }
    return std::max(0.0, offset);
}

void MidiTake::add(const MidiDelivery& delivery, double position, double wall)
{
    if (delivery.record && delivery.received >= wallStart)
        messages.push_back({delivery, std::max(0.0, elapsed(position, wall) - (wall - delivery.received))});
}

bool MidiTake::finish(Session& session, double position, double wall, Id preferredTrack) const
{
    const double duration = elapsed(position, wall);
    struct Span { double begin, end, cue; };
    std::vector<Span> spans;
    const double first = loop.enabled() ? loop.out - start : duration;
    auto addSpan = [&](double begin, double length, double cue) {
        const auto stop = std::min(duration, begin + length);
        spans.push_back({begin, std::max(begin, stop), cue});
    };
    addSpan(0, first, start);
    if (loop.enabled())
        for (auto begin = first; begin < duration; begin += loop.out - loop.in)
            addSpan(begin, loop.out - loop.in, loop.in);
    auto ordered = messages;
    std::ranges::stable_sort(ordered, {}, &Message::at);
    struct TrackTake {
        std::map<Id, Message> held;
        std::vector<std::pair<Message, double>> notes;
        std::vector<Message> controls;
    };
    std::map<Id, TrackTake> tracks;
    for (const auto& message : ordered) {
        auto& track = tracks[message.event.track];
        switch (message.event.type) {
            case MidiEventType::noteOn: track.held[message.event.voice] = message; break;
            case MidiEventType::noteOff:
                if (const auto note = track.held.find(message.event.voice); note != track.held.end()) {
                    track.notes.emplace_back(note->second, message.at);
                    track.held.erase(note);
                }
                break;
            case MidiEventType::control: track.controls.push_back(message); break;
        }
    }
    Id selected{};
    for (auto& [trackId, take] : tracks) {
        if (!session.track(trackId))
            continue;
        for (const auto& [id, note] : take.held)
            take.notes.emplace_back(note, duration);
        std::map<int, int> controllers;
        std::size_t cc = 0;
        for (std::size_t i = 0; i < spans.size(); ++i) {
            const auto [from, to, cue] = spans[i];
            const Tick startTick = timing.tickAt(cue);
            if (startTick >= endOfTimeline)
                continue;
            const Tick length = std::clamp<Tick>(timing.tickAt(cue + to - from) - startTick,
                                               1, endOfTimeline - startTick);
            auto tick = [&](double offset) {
                return std::clamp<Tick>(timing.tickAt(cue + std::clamp(offset, from, to) - from) - startTick, 0, length);
            };
            Region region{0, trackId, "MIDI Take", startTick, length};
            for (const auto& [note, end] : take.notes)
                if ((note.at < to || (i + 1 == spans.size() && note.at <= to))
                    && (end > from || (note.at >= from && end == note.at))) {
                    const auto onset = std::min(tick(note.at), length - 1);
                    const auto release = std::max(onset + 1, tick(end));
                    region.notes.push_back({0, onset, release - onset, note.event.key, note.event.value,
                                            note.event.articulation});
                }
            std::map<std::pair<Tick, int>, int> points;
            if (!region.notes.empty())
                for (const auto& [number, value] : controllers)
                    points[{0, number}] = value;
            const auto firstPoint = cc;
            while (cc < take.controls.size()
                   && (take.controls[cc].at < to || i + 1 == spans.size())) {
                const auto& control = take.controls[cc++];
                points[{std::min(tick(control.at), length - 1), control.event.key}] = control.event.value;
            }
            if (cc != firstPoint && region.notes.empty())
                for (const auto& [number, value] : controllers)
                    points.try_emplace(std::pair<Tick, int>{0, number}, value);
            for (auto j = firstPoint; j < cc; ++j)
                controllers[take.controls[j].event.key] = take.controls[j].event.value;
            if (points.empty() && region.notes.empty())
                continue;
            for (const auto number : {64, 66, 69})
                if (controllers.contains(number) && controllers[number] >= 64 && length > 1)
                    points[{length - 1, number}] = 0;
            region.id = session.allocateId();
            for (auto& note : region.notes)
                note.id = session.allocateId();
            for (const auto& [at, value] : points)
                region.controllers.push_back({session.allocateId(), at.first, at.second, value});
            if (!selected || trackId == preferredTrack)
                selected = region.id;
            session.regions.push_back(std::move(region));
        }
    }
    if (!selected)
        return false;
    session.selection = {SelectionKind::region, selected};
    return true;
}

} // namespace daw
