#include "Session.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>

namespace daw {
namespace {

template<class Item>
const Item* findId(const std::vector<Item>& items, Id id)
{
    auto found = std::ranges::find(items, id, &Item::id);
    return found == items.end() ? nullptr : &*found;
}

bool eventOrder(const Event& a, const Event& b)
{
    return std::tie(a.tick, a.lane, a.id) < std::tie(b.tick, b.lane, b.id);
}

bool hasText(const std::string& value)
{
    return value.find_first_not_of(" \t\r\n") != std::string::npos;
}

void addInitialConductor(Session& session)
{
    session.events = {{session.allocateId(), Lane::tempo, 0, 120, 4, 4, {}},
                      {session.allocateId(), Lane::meter, 0, 120, 4, 4, {}},
                      {session.allocateId(), Lane::key, 0, 120, 4, 4, "C major"}};
}

} // namespace

const Track* Session::track(Id id) const { return findId(tracks, id); }
const Region* Session::region(Id id) const { return findId(regions, id); }
const Event* Session::event(Id id) const { return findId(events, id); }
const Resource* Session::resource(Id id) const { return findId(resources, id); }

std::string_view articulationName(Articulation articulation)
{
    return articulationNames[static_cast<std::size_t>(articulation)];
}

const Patch* patchFor(const Track& track, Articulation articulation)
{
    const auto found = std::ranges::find(track.patches, articulation, &Patch::articulation);
    return found == track.patches.end() ? nullptr : &*found;
}

bool articulationApplies(const Track& track, Articulation articulation)
{
    if (track.kind == TrackKind::staffOnly)
        return false;
    if (articulation >= Articulation::pizzicato && articulation <= Articulation::ricochet)
        return track.section == "Strings";
    if (articulation >= Articulation::sulPonticello && articulation <= Articulation::flautando)
        return track.section == "Strings";
    if (articulation >= Articulation::flutterTongue && articulation <= Articulation::breath)
        return track.section == "Woodwinds" || track.section == "Brass";
    if (articulation >= Articulation::roll)
        return track.section == "Percussion" || track.kind == TrackKind::unpitched;
    return true;
}

Id Session::selectedTrack() const
{
    if (selection.kind == SelectionKind::track)
        return selection.id;
    if (selection.kind == SelectionKind::region)
        if (const auto* item = region(selection.id))
            return item->track;
    return 0;
}

bool Session::contains(Selection item) const
{
    switch (item.kind) {
        case SelectionKind::none: return item.id == 0;
        case SelectionKind::track: return track(item.id) != nullptr;
        case SelectionKind::region: return region(item.id) != nullptr;
        case SelectionKind::conductor: return event(item.id) != nullptr;
        case SelectionKind::picture: return item.id == 0;
    }
    return false;
}

bool isInitial(const Event& event) { return event.tick == 0 && event.lane != Lane::marker; }
Tick beatLength(int denominator) { return quarter * 4 / denominator; }

void Session::sortEvents() { std::ranges::sort(events, eventOrder); }

const MixChannel* Session::channel(const MixTarget& target) const
{
    if (target.kind == MixKind::room)
        return &mix.room;
    if (target.kind == MixKind::master)
        return &mix.master;
    if (target.kind == MixKind::instrument) {
        const auto* instrument = track(target.track);
        return instrument ? &instrument->mix : nullptr;
    }
    const auto section = mix.sections.find(target.section);
    static const MixChannel defaultChannel;
    return section != mix.sections.end() ? &section->second : &defaultChannel;
}

MixChannel* Session::editChannel(const MixTarget& target)
{
    if (target.kind == MixKind::room)
        return &mix.room;
    if (target.kind == MixKind::master)
        return &mix.master;
    if (target.kind == MixKind::instrument) {
        const auto instrument = std::ranges::find(tracks, target.track, &Track::id);
        return instrument == tracks.end() ? nullptr : &instrument->mix;
    }
    if (target.kind == MixKind::section) {
        if (!std::ranges::any_of(tracks, [&](const Track& item) { return item.section == target.section; }))
            return nullptr;
        return &mix.sections[target.section];
    }
    return nullptr;
}

StagePoint Session::stagePosition(Id id) const
{
    const auto* instrument = track(id);
    if (!instrument)
        return {};
    if (instrument->stage)
        return *instrument->stage;
    StagePoint anchor{0.68, 0.55};
    if (instrument->section == "Strings") anchor = {0, 0.27};
    if (instrument->section == "Woodwinds") anchor = {0, 0.54};
    if (instrument->section == "Brass") anchor = {0.20, 0.73};
    if (instrument->section == "Percussion") anchor = {-0.18, 0.91};
    if (instrument->section == "Keyboards / Harp") anchor = {-0.78, 0.64};
    int index = 0, count = 0;
    for (const auto& item : tracks)
        if (item.section == instrument->section) {
            if (item.id == id)
                index = count;
            ++count;
        }
    const auto span = instrument->section == "Strings" ? 1.26
        : instrument->section == "Keyboards / Harp" ? 0.22 : 0.76;
    const auto fraction = count > 1 ? double(index) / (count - 1) - 0.5 : 0.0;
    return {std::clamp(anchor.x + span * fraction, -1.0, 1.0),
            anchor.depth + std::abs(fraction) * (instrument->section == "Strings" ? 0.16 : -0.10)};
}

StagePoint Session::sectionPosition(std::string_view section) const
{
    StagePoint centre;
    int count = 0;
    for (const auto& item : tracks)
        if (item.section == section) {
            const auto position = stagePosition(item.id);
            centre.x += position.x;
            centre.depth += position.depth;
            ++count;
        }
    return count ? StagePoint{centre.x / count, centre.depth / count} : centre;
}

StagePoint Session::sectionDestination(std::string_view section, StagePoint destination) const
{
    const auto centre = sectionPosition(section);
    double minX = -1, maxX = 1, minDepth = 0, maxDepth = 1;
    for (const auto& item : tracks)
        if (item.section == section) {
            const auto point = stagePosition(item.id);
            minX = std::max(minX, centre.x - 1 - point.x);
            maxX = std::min(maxX, centre.x + 1 - point.x);
            minDepth = std::max(minDepth, centre.depth - point.depth);
            maxDepth = std::min(maxDepth, centre.depth + 1 - point.depth);
        }
    return {std::clamp(destination.x, minX, maxX), std::clamp(destination.depth, minDepth, maxDepth)};
}

void Session::moveSection(std::string_view section, StagePoint destination)
{
    const auto centre = sectionPosition(section);
    destination = sectionDestination(section, destination);
    const StagePoint delta{destination.x - centre.x, destination.depth - centre.depth};
    for (auto& item : tracks)
        if (item.section == section) {
            const auto point = stagePosition(item.id);
            item.stage = StagePoint{std::clamp(point.x + delta.x, -1.0, 1.0),
                                    std::clamp(point.depth + delta.depth, 0.0, 1.0)};
        }
}

std::string Session::validate() const
{
    if (picture)
        if (const auto error = picture->validate(); !error.empty())
            return error;
    if (nextId < 1 || nextId >= std::numeric_limits<Id>::max() / 2)
        return "The session ID counter is out of range.";
    std::set<Id> ids;
    auto unique = [&](Id id) { return id > 0 && id < nextId && ids.insert(id).second; };
    auto between = [](double value, double low, double high) { return value >= low && value <= high; };
    auto validPoint = [&](StagePoint point) {
        return between(point.x, -1, 1) && between(point.depth, 0, 1);
    };
    auto validChannel = [&](const MixChannel& channel) {
        return between(channel.level, -72, 12) && between(channel.balance, -1, 1)
            && channel.effects.size() <= 16 && std::ranges::all_of(channel.effects, [&](const EffectSlot& effect) {
                return unique(effect.id) && hasText(effect.name) && hasText(effect.descriptor) && hasText(effect.path);
            });
    };
    const auto& room = mix.acoustics;
    if (room.model < RoomModel::stage || room.model > RoomModel::external || !between(room.size, 5, 150)
        || !between(room.decay, 0.1, 12) || !between(room.reflections, 0, 1) || !between(room.wet, 0, 1)
        || !between(room.toneLevel, -72, 0) || !between(room.airLevel, -72, 0)
        || !between(room.playerLevel, -72, 0) || !std::ranges::all_of(mix.microphones, validPoint)
        || !validChannel(mix.room) || !validChannel(mix.master) || mix.room.solo || mix.master.solo)
        return "The room or main mixer settings are out of range.";
    for (const auto& [name, channel] : mix.sections)
        if (!hasText(name) || !validChannel(channel))
            return "A section mixer channel is invalid.";
    if (allocation < AllocationMode::direct || allocation > AllocationMode::full
        || chordWindowMs < 1 || chordWindowMs > 150)
        return "MIDI chord capture must be between 1 and 150 ms.";
    auto validMember = [](const MidiMember& member) {
        return hasText(member.device.identifier) && hasText(member.device.name)
            && member.channel >= 0 && member.channel <= 16
            && member.filter >= MidiFilter::all && member.filter <= MidiFilter::controllers;
    };
    std::set<std::string> groupNames;
    for (const auto& group : midiGroups) {
        if (!unique(group.id) || !hasText(group.name) || !groupNames.insert(group.name).second)
            return "Each MIDI group needs a unique name and ID.";
        std::set<std::string> members;
        for (const auto& member : group.members)
            if (!validMember(member) || !members.insert(member.device.identifier).second)
                return "A MIDI input group has an invalid or duplicate device.";
    }
    for (const auto& item : tracks) {
        if ((item.stage && !validPoint(*item.stage)) || !between(item.roomSend, 0, 2) || !validChannel(item.mix))
            return "An instrument position or mixer channel is out of range.";
        if (!unique(item.id) || !hasText(item.name) || !hasText(item.section) || !hasText(item.clef)
            || item.kind < TrackKind::pitched || item.kind > TrackKind::staffOnly
            || item.transposition < -48 || item.transposition > 48
            || item.low < 0 || item.high > 127 || item.low > item.high)
            return "A roster track has invalid metadata.";
        const auto& input = item.input;
        if ((!input.individual.device.identifier.empty() && !validMember(input.individual))
            || (input.group && (!input.individual.device.identifier.empty()
                || std::ranges::find(midiGroups, input.group, &MidiGroup::id) == midiGroups.end()))
            || input.articulation < Articulation::sustain || input.articulation >= Articulation::count
            || input.percussionKey < -1 || input.percussionKey > 127
            || input.percussionPitch < -1 || input.percussionPitch > 127
            || (input.percussionKey < 0) != (input.percussionPitch < 0))
            return "A track has an invalid MIDI input assignment.";
        std::set<Articulation> slots;
        for (const auto& patch : item.patches)
            if (patch.articulation < Articulation::sustain || patch.articulation >= Articulation::count
                || !slots.insert(patch.articulation).second || !hasText(patch.name)
                || !hasText(patch.descriptor) || !hasText(patch.path) || patch.channel < 1 || patch.channel > 16
                || patch.expression < 0 || patch.expression > 127 || patch.modulation < 0 || patch.modulation > 127)
                return "An articulation patch has an invalid instrument or routing setting.";
    }
    for (const auto& item : regions) {
        if (!unique(item.id) || !track(item.track) || !hasText(item.name) || item.start < 0
            || item.start >= endOfTimeline || item.length <= 0 || item.length > endOfTimeline - item.start)
            return "A region must have a valid track, position, name and positive length.";
        for (const auto& note : item.notes)
            if (!unique(note.id) || note.start < 0 || note.start >= endOfTimeline
                || note.length <= 0 || note.length > endOfTimeline - note.start
                || note.pitch < 0 || note.pitch > 127 || note.velocity < 1 || note.velocity > 127
                || note.articulation < Articulation::sustain || note.articulation >= Articulation::count
                || note.voice < 1 || note.voice > 2
                || note.ornament < Note::Ornament::none || note.ornament > Note::Ornament::turn)
                return "A MIDI note has invalid timing, pitch, velocity or articulation.";
        std::set<std::pair<Tick, int>> controllerPositions;
        for (const auto& point : item.controllers)
            if (!unique(point.id) || point.tick < 0 || point.tick >= endOfTimeline
                || point.number < 0 || point.number > 127 || point.value < 0 || point.value > 127
                || !controllerPositions.emplace(point.tick, point.number).second)
                return "A MIDI controller point has an invalid or duplicate value or position.";
    }
    auto formatValid = [](const ScoreFormat& format) {
        const auto breaksValid = [](const std::vector<Tick>& ticks) {
            return std::ranges::is_sorted(ticks)
                && std::adjacent_find(ticks.begin(), ticks.end()) == ticks.end()
                && std::ranges::all_of(ticks, [](Tick tick) { return tick > 0 && tick < endOfTimeline; });
        };
        return format.paper >= ScorePaper::letter && format.paper <= ScorePaper::orchestraPart
            && format.staffSpacing >= 34 && format.staffSpacing <= 80
            && format.barsPerSystem >= 1 && format.barsPerSystem <= 8
            && format.measureNumbers >= 0 && format.measureNumbers <= 16
            && breaksValid(format.pageTurns) && breaksValid(format.systemBreaks);
    };
    if (!formatValid(score.conductor))
        return "The conductor score has invalid page settings.";
    std::set<Id> formattedParts;
    for (const auto& part : score.parts)
        if (!track(part.track) || !formattedParts.insert(part.track).second || !formatValid(part.format))
            return "An individual part has invalid page settings.";
    std::map<std::pair<Id, int>, std::vector<const WrittenRest*>> writtenVoices;
    for (const auto& rest : score.rests) {
        if (!unique(rest.id) || !track(rest.track) || rest.tick < 0 || rest.tick >= endOfTimeline
            || rest.length <= 0 || rest.length > endOfTimeline - rest.tick || rest.voice < 1 || rest.voice > 2)
            return "A written rest has invalid timing or staff settings.";
        writtenVoices[{rest.track, rest.voice}].push_back(&rest);
    }
    for (auto& [voice, rests] : writtenVoices) {
        std::ranges::sort(rests, {}, &WrittenRest::tick);
        for (std::size_t i = 1; i < rests.size(); ++i)
            if (rests[i - 1]->tick + rests[i - 1]->length > rests[i]->tick)
                return "Written rests in the same staff and voice must not overlap.";
    }
    for (const auto& marking : score.text) {
        const bool hairpin = marking.kind == ScoreTextKind::crescendo || marking.kind == ScoreTextKind::diminuendo;
        if (!unique(marking.id) || (marking.track != 0 && !track(marking.track)) || marking.tick < 0
            || marking.tick >= endOfTimeline || marking.length > endOfTimeline - marking.tick
            || (hairpin ? marking.length <= 0 : marking.length != 0 || !hasText(marking.text))
            || marking.kind < ScoreTextKind::text || marking.kind > ScoreTextKind::diminuendo
            || (marking.kind == ScoreTextKind::rehearsal && marking.track != 0))
            return "A score marking has an invalid position, scope or text.";
    }
    if (!std::ranges::is_sorted(events, eventOrder))
        return "Conductor events must be sorted by position.";
    bool initialTempo = false, initialMeter = false, initialKey = false;
    std::set<std::pair<Tick, Lane>> occupied;
    Tick meterStart = 0, barLength = 4 * quarter;
    for (const auto& item : events) {
        if (!unique(item.id) || item.tick < 0 || item.tick >= endOfTimeline)
            return "A conductor event has an invalid ID or position.";
        if (item.frame && (item.lane != Lane::marker || !picture || *item.frame < 0
                           || *item.frame >= picture->frames))
            return "A frame-locked marker must refer to a frame on the picture track.";
        if (item.lane != Lane::marker && !occupied.emplace(item.tick, item.lane).second)
            return "This conductor lane already has an event at that position.";
        switch (item.lane) {
            case Lane::tempo:
                if (!std::isfinite(item.bpm) || item.bpm < 10 || item.bpm > 600)
                    return "Tempo must be between 10 and 600 BPM.";
                initialTempo |= isInitial(item);
                break;
            case Lane::meter:
                if (item.numerator < 1 || item.numerator > 32 || item.denominator < 1
                    || item.denominator > 32 || (item.denominator & (item.denominator - 1)) != 0)
                    return "Use a time signature with 1–32 beats and a power-of-two denominator up to 32.";
                if ((item.tick - meterStart) % barLength != 0)
                    return "Time signature changes must start on a bar line. Check later changes too.";
                meterStart = item.tick;
                barLength = item.numerator * beatLength(item.denominator);
                initialMeter |= isInitial(item);
                break;
            case Lane::key:
                initialKey |= isInitial(item);
                if (std::ranges::find(keySignatures, item.text) == keySignatures.end())
                    return "Choose a major or minor key signature.";
                break;
            case Lane::marker:
                if (!hasText(item.text))
                    return "A marker needs a name.";
                break;
            default: return "Unknown conductor lane.";
        }
    }
    if (!initialTempo || !initialMeter || !initialKey)
        return "A session needs a tempo, time signature and key signature at its start.";
    for (const auto& item : resources) {
        if (!unique(item.id) || !hasText(item.name) || (item.track != 0 && !track(item.track))
            || item.kind < ResourceKind::plugin || item.kind > ResourceKind::media)
            return "An external resource has an invalid name, type or instrument track.";
    }
    if (!contains(selection) || playhead < 0 || playhead > endOfTimeline
        || (playheadSeconds && (!std::isfinite(*playheadSeconds) || *playheadSeconds < 0 || *playheadSeconds > 600000)))
        return "The saved selection or playhead is out of range.";
    const auto* selected = selection.kind == SelectionKind::region ? region(selection.id) : nullptr;
    std::set<Id> selectedIds;
    for (auto id : noteSelection)
        if (!selected || !findId(selected->notes, id) || !selectedIds.insert(id).second)
            return "The saved note selection is out of range.";
    return {};
}

bool Session::sameContent(const Session& other) const
{
    return tracks == other.tracks && regions == other.regions && events == other.events
        && resources == other.resources && picture == other.picture && midiGroups == other.midiGroups
        && allocation == other.allocation && chordWindowMs == other.chordWindowMs && score == other.score
        && mix == other.mix;
}

const ScoreFormat& ScoreSettings::format(Id part) const
{
    static const ScoreFormat defaults;
    if (part == 0)
        return conductor;
    const auto found = std::ranges::find(parts, part, &PartFormat::track);
    return found == parts.end() ? defaults : found->format;
}

ScoreFormat& ScoreSettings::editFormat(Id part)
{
    if (part == 0)
        return conductor;
    const auto found = std::ranges::find(parts, part, &PartFormat::track);
    return found == parts.end() ? parts.emplace_back(PartFormat{part, {}}).format : found->format;
}

void ScoreSettings::removeTrack(Id track)
{
    std::erase_if(parts, [track](const PartFormat& part) { return part.track == track; });
    std::erase_if(rests, [track](const WrittenRest& rest) { return rest.track == track; });
    std::erase_if(text, [track](const ScoreText& marking) { return marking.track == track; });
}

Session factoryOrchestra()
{
    Session session;
    auto add = [&](const char* section, const char* name, const char* abbreviation,
                   const char* clef, int transpose, int low, int high,
                   TrackKind kind = TrackKind::pitched) {
        session.tracks.push_back({session.allocateId(), name, abbreviation, section,
                                  kind, clef, transpose, low, high});
    };
    add("Woodwinds", "Piccolo", "Picc.", "Treble", 12, 74, 108);
    add("Woodwinds", "Flutes", "Fl.", "Treble", 0, 60, 96);
    add("Woodwinds", "Oboes", "Ob.", "Treble", 0, 58, 91);
    add("Woodwinds", "English Horn", "E. Hn.", "Treble", -7, 52, 81);
    add("Woodwinds", "Clarinets in B♭", "Cl.", "Treble", -2, 50, 91);
    add("Woodwinds", "Bass Clarinet", "B. Cl.", "Treble", -14, 34, 77);
    add("Woodwinds", "Bassoons", "Bsn.", "Bass", 0, 34, 75);
    add("Woodwinds", "Contrabassoon", "Cbsn.", "Bass", -12, 22, 55);
    add("Brass", "Horns in F", "Hn.", "Treble", -7, 34, 77);
    add("Brass", "Trumpets in B♭", "Tpt.", "Treble", -2, 54, 82);
    add("Brass", "Trombones", "Tbn.", "Bass", 0, 40, 72);
    add("Brass", "Bass Trombone", "B. Tbn.", "Bass", 0, 34, 65);
    add("Brass", "Tuba", "Tba.", "Bass", 0, 26, 65);
    add("Percussion", "Timpani", "Timp.", "Bass", 0, 40, 60);
    add("Percussion", "Percussion", "Perc.", "Percussion", 0, 0, 127, TrackKind::unpitched);
    add("Keyboards / Harp", "Harp", "Hp.", "Grand Staff", 0, 23, 103);
    add("Keyboards / Harp", "Celesta", "Cel.", "Grand Staff", 12, 48, 108);
    add("Strings", "Violin I", "Vln. I", "Treble", 0, 55, 103);
    add("Strings", "Violin II", "Vln. II", "Treble", 0, 55, 103);
    add("Strings", "Violas", "Vla.", "Alto", 0, 48, 91);
    add("Strings", "Cellos", "Vc.", "Bass", 0, 36, 84);
    add("Strings", "Double Basses", "Cb.", "Bass", -12, 28, 67);
    addInitialConductor(session);
    session.selection = {SelectionKind::track, session.tracks.front().id};
    return session;
}

Session orchestraTemplate(const Session& source)
{
    Session result;
    result.tracks = source.tracks;
    for (auto& track : result.tracks)
        track.input.armed = false;
    result.midiGroups = source.midiGroups;
    result.allocation = source.allocation;
    result.chordWindowMs = source.chordWindowMs;
    result.mix = source.mix;
    result.mix.acoustics.tonePath.clear();
    result.nextId = source.nextId;
    for (const auto& resource : source.resources)
        if (resource.kind != ResourceKind::media)
            result.resources.push_back(resource);
    addInitialConductor(result);
    if (!result.tracks.empty())
        result.selection = {SelectionKind::track, result.tracks.front().id};
    return result;
}

History::History(Session initial) : current(std::move(initial)) {}

std::string History::edit(const std::string& label, const std::function<void(Session&)>& change)
{
    auto proposed = current;
    change(proposed);
    proposed.sortEvents();
    if (!proposed.contains(proposed.selection))
        proposed.selection = {};
    if (proposed.selection.kind != SelectionKind::region)
        proposed.noteSelection.clear();
    else {
        const auto& notes = proposed.region(proposed.selection.id)->notes;
        std::erase_if(proposed.noteSelection, [&](Id id) { return !findId(notes, id); });
    }
    auto error = proposed.validate();
    if (!error.empty())
        return error;
    if (proposed.sameContent(current)) {
        current.selection = proposed.selection;
        current.noteSelection = std::move(proposed.noteSelection);
        return {};
    }
    if (past.size() == 128)
        past.erase(past.begin());
    past.push_back({label, current, proposed});
    current = std::move(proposed);
    future.clear();
    return {};
}

void History::select(Selection item)
{
    if (current.contains(item) && item != current.selection) {
        current.selection = item;
        current.noteSelection.clear();
    }
}

void History::selectNotes(std::vector<Id> notes)
{
    if (current.selection.kind != SelectionKind::region)
        return;
    const auto& region = *current.region(current.selection.id);
    std::ranges::sort(notes);
    notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
    std::erase_if(notes, [&](Id id) { return !findId(region.notes, id); });
    current.noteSelection = std::move(notes);
}

void History::replace(Session replacement)
{
    current = std::move(replacement);
    past.clear();
    future.clear();
}

bool History::undo()
{
    if (past.empty())
        return false;
    current = past.back().before;
    future.push_back(std::move(past.back()));
    past.pop_back();
    return true;
}

bool History::redo()
{
    if (future.empty())
        return false;
    current = future.back().after;
    past.push_back(std::move(future.back()));
    future.pop_back();
    return true;
}

std::string History::undoLabel() const { return past.empty() ? std::string{} : past.back().label; }
std::string History::redoLabel() const { return future.empty() ? std::string{} : future.back().label; }

TimeMap::TimeMap(const Session& session)
{
    for (const auto& event : session.events) {
        if (event.lane == Lane::tempo) {
            double elapsed = 0;
            if (!tempos.empty()) {
                const auto& prev = tempos.back();
                elapsed = prev.seconds + static_cast<double>(event.tick - prev.tick) / quarter * 60.0 / prev.bpm;
            }
            tempos.push_back({event.tick, elapsed, event.bpm});
        }
        if (event.lane == Lane::meter) {
            int bar = 1;
            if (!meters.empty()) {
                const auto& prev = meters.back();
                bar += prev.bar - 1 + static_cast<int>((event.tick - prev.tick) / (prev.beat * prev.numerator));
            }
            meters.push_back({event.tick, bar, event.numerator, beatLength(event.denominator)});
        }
    }
}

double TimeMap::secondsAt(Tick tick) const
{
    tick = std::clamp<Tick>(tick, 0, endOfTimeline);
    const auto& tempo = *std::prev(std::ranges::upper_bound(tempos, tick, {}, &Tempo::tick));
    return tempo.seconds + static_cast<double>(tick - tempo.tick) / quarter * 60.0 / tempo.bpm;
}

Tick TimeMap::tickAt(double seconds) const
{
    if (!std::isfinite(seconds) || seconds <= 0)
        return 0;
    if (seconds >= secondsAt(endOfTimeline))
        return endOfTimeline;
    const auto& tempo = *std::prev(std::ranges::upper_bound(tempos, seconds, {}, &Tempo::seconds));
    return tempo.tick + std::llround((seconds - tempo.seconds) * tempo.bpm / 60.0 * quarter);
}

std::int64_t TimeMap::sampleAt(Tick tick, double sampleRate) const
{
    if (!std::isfinite(sampleRate) || sampleRate <= 0)
        return 0;
    const auto samples = secondsAt(tick) * sampleRate;
    if (samples >= static_cast<double>(std::numeric_limits<std::int64_t>::max()))
        return std::numeric_limits<std::int64_t>::max();
    return std::llround(samples);
}

Tick TimeMap::tickAtSample(std::int64_t sample, double sampleRate) const
{
    return std::isfinite(sampleRate) && sampleRate > 0 ? tickAt(sample / sampleRate) : 0;
}

const TimeMap::Meter& TimeMap::meterAt(Tick tick) const
{
    return *std::prev(std::ranges::upper_bound(meters, tick, {}, &Meter::tick));
}

BarBeat TimeMap::barBeatAt(Tick tick) const
{
    tick = std::max<Tick>(tick, 0);
    const auto& meter = meterAt(tick);
    const auto beats = (tick - meter.tick) / meter.beat;
    return {meter.bar + static_cast<int>(beats / meter.numerator),
            1 + static_cast<int>(beats % meter.numerator), (tick - meter.tick) % meter.beat};
}

std::optional<Tick> TimeMap::tickAtBarBeat(int bar, int beat, Tick offset) const
{
    if (bar < 1 || beat < 1 || offset < 0)
        return std::nullopt;
    const auto& meter = *std::prev(std::ranges::upper_bound(meters, bar, {}, &Meter::bar));
    if (beat > meter.numerator || offset >= meter.beat)
        return std::nullopt;
    const auto tick = meter.tick + ((static_cast<Tick>(bar) - meter.bar) * meter.numerator + beat - 1)
        * meter.beat + offset;
    if (tick > endOfTimeline)
        return std::nullopt;
    return tick;
}

Tick TimeMap::barStart(Tick tick) const
{
    tick = std::max<Tick>(tick, 0);
    const auto& meter = meterAt(tick);
    const auto length = meter.beat * meter.numerator;
    return tick - (tick - meter.tick) % length;
}

Tick TimeMap::nextBar(Tick tick) const
{
    const auto& meter = meterAt(std::max<Tick>(tick, 0));
    return barStart(tick) + meter.beat * meter.numerator;
}

Tick TimeMap::nextBeat(Tick tick) const
{
    tick = std::max<Tick>(tick, 0);
    const auto& meter = meterAt(tick);
    return tick + meter.beat - (tick - meter.tick) % meter.beat;
}

double eventSeconds(const Event& event, const Session& session, const TimeMap& timing)
{
    return event.frame && session.picture ? session.picture->secondsAt(*event.frame) : timing.secondsAt(event.tick);
}

Tick eventTick(const Event& event, const Session& session, const TimeMap& timing)
{
    return event.frame ? timing.tickAt(eventSeconds(event, session, timing)) : event.tick;
}

double Transport::update(ClockReading now)
{
    if (playing) {
        const double elapsed = now.audioActive && previous.audioActive
            ? now.audioSeconds - previous.audioSeconds : now.wallSeconds - previous.wallSeconds;
        position = loop.wrap(position + std::max(0.0, elapsed));
    }
    previous = now;
    return position;
}

void Transport::play(ClockReading now) { update(now); playing = true; }
void Transport::pause(ClockReading now) { update(now); playing = false; }
void Transport::seek(double seconds, ClockReading now)
{
    previous = now;
    position = std::max(0.0, seconds);
}

} // namespace daw
