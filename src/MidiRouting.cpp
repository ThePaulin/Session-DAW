#include "MidiRouting.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace daw {
namespace {

bool isPedal(int cc) { return cc == 64 || cc == 66 || cc == 69; }

bool matches(const MidiMember& member, const MidiInputEvent& event)
{
    return member.device.identifier == event.device
        && (member.channel == 0 || member.channel == event.channel)
        && (member.filter == MidiFilter::all
            || (member.filter == MidiFilter::controllers) == (event.type == MidiEventType::control));
}

// Rectangular minimum-cost matching. Dummy columns permit unmatched instruments.
// Their cost dominates the sum of playable edges, maximizing the real match first.
std::vector<int> match(const std::vector<std::vector<int>>& costs, int voices)
{
    const int rows = static_cast<int>(costs.size());
    const int cols = voices + rows;
    const auto unmatched = 512LL * (rows + 1);
    const auto impossible = unmatched * 2;
    std::vector<long long> u(rows + 1), v(cols + 1);
    std::vector<int> owner(cols + 1), previous(cols + 1);
    for (int row = 1; row <= rows; ++row) {
        owner[0] = row;
        int col = 0;
        std::vector<long long> best(cols + 1, std::numeric_limits<long long>::max());
        std::vector<bool> visited(cols + 1);
        do {
            visited[col] = true;
            const int active = owner[col];
            auto delta = std::numeric_limits<long long>::max();
            int next = 0;
            for (int c = 1; c <= cols; ++c) {
                if (visited[c])
                    continue;
                const auto edge = c > voices ? unmatched : costs[active - 1][c - 1];
                const auto reduced = (edge < 0 ? impossible : edge) - u[active] - v[c];
                if (reduced < best[c]) {
                    best[c] = reduced;
                    previous[c] = col;
                }
                if (best[c] < delta) {
                    delta = best[c];
                    next = c;
                }
            }
            for (int c = 0; c <= cols; ++c)
                if (visited[c]) {
                    u[owner[c]] += delta;
                    v[c] -= delta;
                } else {
                    best[c] -= delta;
                }
            col = next;
        } while (owner[col] != 0);
        do {
            const auto back = previous[col];
            owner[col] = owner[back];
            col = back;
        } while (col != 0);
    }
    std::vector<int> result(rows, -1);
    for (int c = 1; c <= voices; ++c)
        if (owner[c] != 0 && costs[owner[c] - 1][c - 1] >= 0)
            result[owner[c] - 1] = c - 1;
    return result;
}

} // namespace

MidiRouter::MidiRouter(Deliver output, Report result) : deliver(std::move(output)), report(std::move(result)) {}
MidiRouter::~MidiRouter() = default;

bool MidiRouter::matching(const Session& session, const Track& track, const MidiInputEvent& event) const
{
    if (!track.input.armed || track.kind == TrackKind::staffOnly)
        return false;
    if (track.input.group) {
        const auto group = std::ranges::find(session.midiGroups, track.input.group, &MidiGroup::id);
        return group != session.midiGroups.end()
            && std::ranges::any_of(group->members, [&](const auto& member) { return matches(member, event); });
    }
    return matches(track.input.individual, event);
}

void MidiRouter::send(Target target, Id voice, MidiEventType type, int key, int value, double received) const
{
    deliver({target.track, voice, target.articulation, type, key, value, received, target.monitor, target.record});
}

void MidiRouter::accept(const Session& session, const MidiInputEvent& event)
{
    flush(event.received);
    const Source source{event.device, event.channel};
    if (event.type == MidiEventType::control) {
        controller(session, event);
        return;
    }
    const NoteKey key{source, event.key};
    if (event.type == MidiEventType::noteOff) {
        const auto entry = held.find(key);
        if (entry == held.end())
            return;
        const auto id = entry->second.front();
        entry->second.pop_front();
        if (entry->second.empty())
            held.erase(entry);
        release(id, event);
        return;
    }
    std::vector<Candidate> targets;
    for (const auto& track : session.tracks)
        if (matching(session, track, event)) {
            seed(session, track, event.received, false);
            targets.push_back({{track.id, track.input.articulation, track.input.monitor, true},
                track.kind, track.low, track.high, track.input.percussionKey, track.input.percussionPitch});
        }
    if (targets.empty())
        return;
    const auto id = nextVoice++;
    held[key].push_back(id);
    voices.emplace(id, Voice{event, {}, {}, true});
    if (session.allocation == AllocationMode::direct) {
        Window immediate{session.allocation, event.received, {{id, std::move(targets)}}};
        allocate(immediate, event.received);
    } else {
        if (!window)
            window = Window{session.allocation, event.received + session.chordWindowMs * 0.001, {}};
        window->notes.push_back({id, std::move(targets)});
        if (window->notes.size() == 128)
            flush(event.received, true);
    }
}

void MidiRouter::allocate(Window& window, double now)
{
    std::vector<Id> tracks;
    for (const auto& played : window.notes)
        for (const auto& item : played.candidates)
            if (std::ranges::find(tracks, item.target.track) == tracks.end())
                tracks.push_back(item.target.track);
    struct Edge { const Candidate* candidate{}; int pitch{}, cost{-1}; };
    std::vector<std::vector<Edge>> edges(tracks.size(), std::vector<Edge>(window.notes.size()));
    std::vector<std::vector<int>> costs(tracks.size(), std::vector<int>(window.notes.size(), -1));
    for (std::size_t col = 0; col < window.notes.size(); ++col) {
        const auto& played = window.notes[col];
        const int pitch = voices.at(played.voice).event.key;
        for (const auto& candidate : played.candidates) {
            const auto row = std::ranges::find(tracks, candidate.target.track) - tracks.begin();
            const auto recent = recentPitches.find(candidate.target.track);
            const int preferred = recent == recentPitches.end() ? (candidate.low + candidate.high) / 2 : recent->second;
            auto offer = [&](int sounding) {
                const int distance = std::abs(sounding - pitch);
                const int continuity = std::abs(sounding - preferred);
                const int cost = distance * 2 + continuity;
                auto& edge = edges[row][col];
                if (edge.cost < 0 || cost < edge.cost) {
                    edge = {&candidate, sounding, cost};
                    costs[row][col] = cost;
                }
            };
            if (candidate.kind == TrackKind::unpitched) {
                if (candidate.percussionKey == pitch)
                    offer(candidate.percussionPitch);
            } else if (window.mode == AllocationMode::full) {
                for (int sounding = pitch % 12; sounding <= candidate.high; sounding += 12)
                    if (sounding >= candidate.low)
                        offer(sounding);
            } else if (window.mode == AllocationMode::direct || (pitch >= candidate.low && pitch <= candidate.high)) {
                offer(pitch);
            }
        }
    }

    MidiAllocation result;
    std::vector<int> uses(window.notes.size());
    auto assign = [&](std::size_t row, std::size_t col) {
        const auto& edge = edges[row][col];
        const auto id = window.notes[col].voice;
        result.assignments.push_back({tracks[row], voices.at(id).event.key, edge.pitch});
        recentPitches[tracks[row]] = edge.pitch;
        ++uses[col];
        dispatch(id, *edge.candidate, edge.pitch, now);
    };
    if (window.mode == AllocationMode::direct) {
        for (std::size_t row = 0; row < tracks.size(); ++row)
            if (edges[row][0].candidate)
                assign(row, 0);
    } else {
        const auto matching = match(costs, static_cast<int>(window.notes.size()));
        for (std::size_t row = 0; row < tracks.size(); ++row)
            if (matching[row] >= 0)
                assign(row, matching[row]);
        if (window.mode == AllocationMode::full)
            for (std::size_t row = 0; row < tracks.size(); ++row) {
                if (matching[row] >= 0)
                    continue;
                int best = -1;
                for (int col = 0; col < static_cast<int>(window.notes.size()); ++col)
                    if (edges[row][col].candidate && (best < 0
                        || std::pair(uses[col], costs[row][col]) < std::pair(uses[best], costs[row][best])))
                        best = col;
                if (best >= 0)
                    assign(row, best);
            }
    }
    for (std::size_t row = 0; row < tracks.size(); ++row)
        if (std::ranges::none_of(edges[row], [](const auto& edge) { return edge.candidate != nullptr; }))
            result.rangeConflicts.push_back(tracks[row]);
    for (std::size_t col = 0; col < window.notes.size(); ++col) {
        const auto id = window.notes[col].voice;
        auto& voice = voices.at(id);
        if (uses[col] == 0)
            result.unusedPitches.push_back(voice.event.key);
        voice.pending = false;
        if (voice.release)
            voices.erase(id);
    }
    report(result);
}

void MidiRouter::dispatch(Id id, const Candidate& candidate, int pitch, double now)
{
    auto& voice = voices.at(id);
    auto target = candidate.target;
    target.monitor &= !voice.disconnected;
    send(target, id, MidiEventType::noteOn, pitch, voice.event.value, voice.event.received);
    if (voice.release) {
        auto record = candidate.target;
        record.monitor = false;
        send(record, id, MidiEventType::noteOff, pitch, 0, voice.release->received);
        if (target.monitor) {
            auto monitor = candidate.target;
            monitor.record = false;
            const auto duration = std::max(0.001, voice.release->received - voice.event.received);
            shortReleases.emplace(now + duration, Deferred{voice.event.device, monitor, id, pitch});
        }
    } else {
        // Store the sounding pitch alongside the immutable destination.
        voice.assigned.emplace_back(candidate.target, pitch);
    }
}

void MidiRouter::release(Id id, const MidiInputEvent& event)
{
    auto& voice = voices.at(id);
    for (const auto& [target, pitch] : voice.assigned)
        send(target, id, MidiEventType::noteOff, pitch, 0, event.received);
    voice.assigned.clear();
    if (voice.pending)
        voice.release = event;
    else
        voices.erase(id);
}

void MidiRouter::flush(double now, bool force)
{
    while (!shortReleases.empty() && shortReleases.begin()->first <= now) {
        const auto& item = shortReleases.begin()->second;
        send(item.target, item.voice, MidiEventType::noteOff, item.pitch, 0, now);
        shortReleases.erase(shortReleases.begin());
    }
    if (window && (force || window->deadline <= now)) {
        allocate(*window, now);
        window.reset();
    }
}

void MidiRouter::controller(const Session& session, const MidiInputEvent& event)
{
    const Source source{event.device, event.channel};
    const auto key = std::pair(source, event.key);
    if (event.key >= 120) {
        if (event.key == 120 || event.key == 123) {
            for (auto it = held.begin(); it != held.end();) {
                if (it->first.source != source) {
                    ++it;
                    continue;
                }
                for (const auto id : it->second)
                    release(id, event);
                it = held.erase(it);
            }
        }
        if (event.key == 120 || event.key == 121)
            for (const auto cc : {64, 66, 69})
                controller(session, {event.device, event.channel, MidiEventType::control, cc, 0, event.received});
        return;
    }

    controls[key] = {event.value, event.received};
    std::set<Target> targets;
    for (const auto& track : session.tracks)
        if (matching(session, track, event))
            targets.insert({track.id, track.input.articulation, track.input.monitor, true});

    if (isPedal(event.key)) {
        auto& active = pedals[key];
        for (const auto& [target, value] : active)
            targets.insert(target);
        for (const auto& target : targets)
            active[target] = event.value;
        for (const auto& target : targets) {
            int value = event.value;
            for (const auto& [other, values] : pedals)
                if (other.second == event.key)
                    for (const auto& [destination, amount] : values)
                        if (destination.track == target.track && destination.articulation == target.articulation)
                            value = std::max(value, amount);
            sentControls[{target, event.key}] = value;
            send(target, 0, MidiEventType::control, event.key, value, event.received);
        }
        if (event.value < 64)
            pedals.erase(key);
    } else {
        for (const auto& target : targets) {
            sentControls[{target, event.key}] = event.value;
            send(target, 0, MidiEventType::control, event.key, event.value, event.received);
        }
    }
}

void MidiRouter::seed(const Session& session, const Track& track, double now, bool recordingOnly)
{
    Target target{track.id, track.input.articulation, track.input.monitor, true};
    std::map<int, std::pair<int, double>> initial;
    for (const auto& [key, entry] : controls) {
        const auto& [source, number] = key;
        const auto [value, received] = entry;
        if (!matching(session, track, {source.device, source.channel, MidiEventType::control,
                                       number, value, received}))
            continue;
        auto [it, inserted] = initial.try_emplace(number, entry);
        if (isPedal(number)) {
            it->second.first = std::max(it->second.first, value);
            if (value >= 64 && !recordingOnly)
                pedals[key][target] = value;
        } else if (received > it->second.second) {
            it->second = entry;
        }
    }
    for (const auto& [number, entry] : initial) {
        const auto key = std::pair(target, number);
        const auto previous = sentControls.find(key);
        if (!recordingOnly && previous != sentControls.end() && previous->second == entry.first)
            continue;
        auto output = target;
        if (recordingOnly)
            output.monitor = false;
        else
            sentControls[key] = entry.first;
        send(output, 0, MidiEventType::control, number, entry.first, now);
    }
}

void MidiRouter::startTake(const Session& session, double now)
{
    for (const auto& track : session.tracks)
        seed(session, track, now, true);
}

bool MidiRouter::hasRoutes(const std::string& device) const
{
    return std::ranges::any_of(held, [&](const auto& item) { return item.first.source.device == device; })
        || std::ranges::any_of(pedals, [&](const auto& item) { return item.first.first.device == device; })
        || std::ranges::any_of(shortReleases, [&](const auto& item) { return item.second.device == device; });
}

void MidiRouter::disconnect(const std::string& device, double now)
{
    for (auto it = shortReleases.begin(); it != shortReleases.end();) {
        const auto& item = it->second;
        if (item.device == device) {
            send(item.target, item.voice, MidiEventType::noteOff, item.pitch, 0, now);
            it = shortReleases.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = held.begin(); it != held.end();) {
        if (it->first.source.device != device) {
            ++it;
            continue;
        }
        for (const auto id : it->second) {
            voices.at(id).disconnected = true;
            release(id, {device, it->first.source.channel, MidiEventType::noteOff, it->first.pitch, 0, now});
        }
        it = held.erase(it);
    }
    for (auto it = pedals.begin(); it != pedals.end();) {
        if (it->first.first.device != device) {
            ++it;
            continue;
        }
        const auto cc = it->first.second;
        auto targets = std::move(it->second);
        it = pedals.erase(it);
        for (const auto& [target, old] : targets) {
            int value = 0;
            for (const auto& [other, values] : pedals)
                if (other.second == cc)
                    for (const auto& [destination, amount] : values)
                        if (destination.track == target.track && destination.articulation == target.articulation)
                            value = std::max(value, amount);
            sentControls[{target, cc}] = value;
            send(target, 0, MidiEventType::control, cc, value, now);
        }
    }
    std::erase_if(controls, [&](const auto& entry) { return entry.first.first.device == device; });
}

void MidiRouter::reset(double now)
{
    flush(now, true);
    std::set<std::string> devices;
    for (const auto& [key, ids] : held)
        devices.insert(key.source.device);
    for (const auto& [key, values] : pedals)
        devices.insert(key.first.device);
    for (const auto& [when, item] : shortReleases)
        devices.insert(item.device);
    for (const auto& device : devices)
        disconnect(device, now);
    controls.clear();
    sentControls.clear();
    recentPitches.clear();
}

} // namespace daw
