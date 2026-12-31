#include "Workspace.h"

#include <algorithm>
#include <set>

namespace daw {
using namespace juce;

namespace {
const StringArray modes{"Direct", "Per voice", "Full"};
const StringArray filters{"Notes and CC", "Notes only", "CC only"};
const auto separator = String::fromUTF8("  ·  ");

String channelLabel(int channel)
{
    return channel == 0 ? "All channels" : "Channel " + String(channel);
}

std::optional<int> wholeNumber(const String& value, int minimum, int maximum)
{
    const auto text = value.trim();
    if (text.isEmpty() || text.length() > 3 || !text.containsOnly("0123456789"))
        return {};
    const int number = text.getIntValue();
    return number >= minimum && number <= maximum ? std::optional(number) : std::nullopt;
}

class GroupDevices final : public Component {
    struct Row {
        MidiDevice device;
        ToggleButton include;
        ComboBox channel, filter;
    };
    Component content;
    Viewport viewport;
    std::vector<std::unique_ptr<Row>> rows;

public:
    GroupDevices(std::vector<MidiDevice> connected, const MidiGroup& group)
    {
        const auto online = connected;
        for (const auto& member : group.members)
            if (std::ranges::find(connected, member.device.identifier, &MidiDevice::identifier) == connected.end())
                connected.push_back(member.device);
        addAndMakeVisible(viewport);
        viewport.setViewedComponent(&content, false);
        viewport.setScrollBarsShown(true, false);
        int y = 0;
        for (const auto& device : connected) {
            auto row = std::make_unique<Row>();
            row->device = device;
            const auto saved = std::ranges::find_if(group.members, [&](const auto& member) {
                return member.device.identifier == device.identifier;
            });
            const auto label = asText(device.name);
            const bool missing = std::ranges::find(online, device.identifier, &MidiDevice::identifier) == online.end();
            row->include.setButtonText(label + (missing ? " (offline)" : ""));
            row->include.setTooltip(label);
            row->include.setToggleState(saved != group.members.end(), dontSendNotification);
            for (int ch = 0; ch <= 16; ++ch)
                row->channel.addItem(channelLabel(ch), ch + 1);
            row->channel.setSelectedId(saved == group.members.end() ? 1 : saved->channel + 1, dontSendNotification);
            row->channel.setTitle(label + " MIDI channel filter");
            row->filter.addItemList(filters, 1);
            row->filter.setSelectedId(saved == group.members.end() ? 1 : static_cast<int>(saved->filter) + 1,
                                      dontSendNotification);
            row->filter.setTitle(label + " MIDI message filter");
            for (auto* child : std::array<Component*, 3>{&row->include, &row->channel, &row->filter})
                content.addAndMakeVisible(*child);
            row->include.setBounds(0, y, 218, 28);
            row->channel.setBounds(224, y + 2, 104, 24);
            row->filter.setBounds(334, y + 2, 122, 24);
            rows.push_back(std::move(row));
            y += 32;
        }
        content.setSize(460, y);
        setSize(480, std::clamp(y, 48, 236));
    }

    void resized() override { viewport.setBounds(getLocalBounds()); }

    void paint(Graphics& g) override
    {
        if (!rows.empty())
            return;
        g.setColour(ui::muted);
        g.setFont(ui::font(12));
        g.drawText("Connect a MIDI device to add it to this group.", getLocalBounds(), Justification::centredLeft);
    }

    std::vector<MidiMember> members() const
    {
        std::vector<MidiMember> result;
        for (const auto& row : rows)
            if (row->include.getToggleState())
                result.push_back({row->device, row->channel.getSelectedId() - 1,
                                  static_cast<MidiFilter>(row->filter.getSelectedId() - 1)});
        return result;
    }
};
} // namespace

void Workspace::startMidiPorts()
{
    midiPorts = std::make_unique<MidiPorts>();
    midiPorts->event = [this](const auto& event) { midiRouter.accept(session(), event); };
    midiPorts->service = [this] { serviceMidi(); };
    midiPorts->hasRoutes = [this](const auto& id) { return midiRouter.hasRoutes(id); };
    midiPorts->disconnected = [this](const auto& id, double now, bool removed) {
        midiRouter.disconnect(id, now);
        if (removed)
            status("MIDI device disconnected. Held notes and pedals released.", true);
    };
    midiPorts->overflow = [this] {
        midiRouter.reset(midiNow());
        status("MIDI input buffer overflow. Held notes and pedals released.", true);
    };
}

void Workspace::scanMidi()
{
    nextMidiScan = midiNow() + 0.4;
    if (midiPorts)
        midiPorts->scan(session());
}

void Workspace::serviceMidi()
{
    midiRouter.flush(midiNow());
    if (midiPorts)
        midiPorts->watchChord(midiRouter.waiting());
}

void Workspace::toggleArm(Id track)
{
    if (const auto* item = session().track(track); item && item->kind != TrackKind::staffOnly)
        changeTrackInput(track, [](TrackInput& input) { input.armed = !input.armed; });
}

void Workspace::changeTrackInput(Id track, const std::function<void(TrackInput&)>& change)
{
    if (edit("Change MIDI input", [&](Session& cue) {
        const auto item = std::ranges::find(cue.tracks, track, &Track::id);
        if (item != cue.tracks.end())
            change(item->input);
    })) {
        scanMidi();
        if (const auto* item = session().track(track))
            status(asText(item->name) + separator + midiInputLabel(*item));
    }
}

void Workspace::toggleRecord()
{
    if (take) {
        finishRecord();
        return;
    }
    const auto armed = [](const Track& track) {
        return track.kind != TrackKind::staffOnly && track.input.armed
            && (track.input.group || !track.input.individual.device.identifier.empty());
    };
    if (!std::ranges::any_of(session().tracks, armed)) {
        status("Arm an instrument and choose a device or group in MIDI Inputs.", true);
        return;
    }
    if (midiPorts)
        midiPorts->drain();
    midiRouter.flush(midiNow(), true);
    const auto loop = session().picture ? session().picture->playbackLoop() : TimeLoop{};
    auto position = transport.update(clock.read());
    if ((loop.enabled() && position >= loop.out) || timing.tickAt(position) == endOfTimeline) {
        seekSeconds(loop.enabled() ? loop.in : 0.0, true);
    }
    if (!transport.isPlaying())
        startPlayback(clock.read());
    const auto now = clock.read();
    position = transport.update(now);
    take.emplace(timing, position, loop, now.wallSeconds);
    midiRouter.startTake(session(), now.wallSeconds);
    recordButton.setToggleState(true, dontSendNotification);
    recordButton.setTooltip("Finish MIDI recording (Shift+R)");
    timeline.setRecording(true);
    status("Recording MIDI");
}

void Workspace::finishRecord()
{
    if (!take)
        return;
    if (midiPorts)
        midiPorts->drain();
    midiRouter.flush(midiNow(), true);
    auto recorded = std::move(*take);
    take.reset();
    recordButton.setToggleState(false, dontSendNotification);
    recordButton.setTooltip("Start MIDI recording (Shift+R)");
    timeline.setRecording(false);
    const auto now = clock.read();
    const auto position = transport.update(now);
    bool added = false;
    if (recorded.size() != 0)
        edit("Record MIDI take", [&](Session& cue) {
            added = recorded.finish(cue, position, now.wallSeconds, cue.selectedTrack());
        });
    if (added) {
        timeline.revealTrack(session().selectedTrack());
        status("MIDI take recorded");
    } else {
        status("No MIDI was recorded");
    }
}

void Workspace::deliverMidi(const MidiDelivery& event)
{
    if (event.monitor) {
        const Route route{event.track, event.articulation};
        if (event.type == MidiEventType::noteOn) {
            liveNotes[{route, event.voice}] = event;
            instruments.request(route);
        } else if (event.type == MidiEventType::noteOff) {
            liveNotes.erase({route, event.voice});
        } else {
            liveControllers[{route, event.key}] = event;
        }
        if (instruments.voices().contains(route) && !playback.monitor(event)) {
            liveNotes.clear();
            liveControllers.clear();
            status("MIDI monitoring buffer overflow. Held notes released.", true);
        }
        if (event.type != MidiEventType::control || event.key == 64 || event.key == 66 || event.key == 69)
            updateMonitorPlan();
    }
    if (take) {
        const auto now = clock.read();
        take->add(event, transport.update(now), now.wallSeconds);
    }
}

void Workspace::updateMonitorPlan()
{
    std::set<Route> routes;
    for (const auto& track : session().tracks)
        if (track.input.armed && track.input.monitor && track.kind != TrackKind::staffOnly
            && (track.input.group || !track.input.individual.device.identifier.empty())) {
            const Route route{track.id, track.input.articulation};
            routes.insert(route);
            instruments.request(route);
        }
    for (const auto& [key, event] : liveNotes)
        if (session().track(key.first.track))
            routes.insert(key.first);
    for (const auto& [key, event] : liveControllers)
        if ((event.key == 64 || event.key == 66 || event.key == 69) && event.value >= 64
            && session().track(key.first.track))
            routes.insert(key.first);
    instruments.setMonitoring(std::move(routes));
}

void Workspace::replayMonitor()
{
    for (const auto& [route, voice] : instruments.voices()) {
        const auto last = monitoredVoices.find(route);
        if (last != monitoredVoices.end() && last->second == voice)
            continue;
        for (const auto& [key, event] : liveControllers)
            if (key.first == route)
                playback.monitor(event);
        for (const auto& [key, event] : liveNotes)
            if (key.first == route)
                playback.monitor(event);
    }
    monitoredVoices = instruments.voices();
}

void Workspace::reportAllocation(const MidiAllocation& result)
{
    allocation = result;
    StringArray summary;
    for (const auto& item : result.assignments)
        if (const auto* track = session().track(item.track))
            summary.add(asText(track->shortName.empty() ? track->name : track->shortName)
                        + " " + String(item.sounding));
    if (!result.rangeConflicts.empty())
        summary.add(String(result.rangeConflicts.size()) + " range conflict(s)");
    if (!result.unusedPitches.empty())
        summary.add(String(result.unusedPitches.size()) + " unassigned pitch(es)");
    if (!summary.isEmpty())
        status((take ? "Recording" + separator : String{}) + summary.joinIntoString(separator),
               !result.rangeConflicts.empty() || !result.unusedPitches.empty());
}

String Workspace::midiInputLabel(const Track& track) const
{
    const auto& input = track.input;
    String label = "No MIDI input";
    if (input.group) {
        const auto group = std::ranges::find(session().midiGroups, input.group, &MidiGroup::id);
        if (group != session().midiGroups.end()) {
            label = asText(group->name);
            if (group->members.empty())
                label += " (empty)";
            else if (midiPorts) {
                const auto connected = std::ranges::count_if(group->members, [this](const auto& member) {
                    return midiPorts->online(member.device.identifier);
                });
                if (connected != static_cast<std::ptrdiff_t>(group->members.size()))
                    label += " (" + String(connected) + "/" + String(group->members.size()) + " online)";
            }
        }
    } else if (!input.individual.device.identifier.empty()) {
        label = asText(input.individual.device.name);
        if (midiPorts && !midiPorts->online(input.individual.device.identifier))
            label += " (offline)";
        if (input.individual.channel != 0)
            label += String::fromUTF8(" · Ch ") + String(input.individual.channel);
    }
    if (input.armed)
        label = (take ? "Rec" : "Armed") + separator + label;
    return label;
}

void Workspace::showMidi()
{
    scanMidi();
    PopupMenu popup;
    if (const auto* track = session().track(session().selectedTrack()); track && track->kind != TrackKind::staffOnly) {
        const auto id = track->id;
        const auto input = track->input;
        popup.addSectionHeader(asText(track->name));
        popup.addItem(midiInputLabel(*track), false, false, [] {});
        popup.addItem("Record Arm", true, input.armed, [this, id] { toggleArm(id); });
        popup.addItem("Monitor While Armed", true, input.monitor, [this, id] {
            changeTrackInput(id, [](auto& item) { item.monitor = !item.monitor; });
        });
        PopupMenu sources;
        sources.addItem("No input", true, !input.group && input.individual.device.identifier.empty(), [this, id] {
            changeTrackInput(id, [](auto& item) { item.individual = {}; item.group = 0; });
        });
        if (midiPorts && !midiPorts->available().empty()) {
            sources.addSectionHeader("Devices");
            for (const auto& device : midiPorts->available())
                sources.addItem(asText(device.name), true, input.individual.device.identifier == device.identifier,
                                [this, id, device] {
                    changeTrackInput(id, [&](auto& item) {
                        if (item.individual.device.identifier != device.identifier)
                            item.individual = {device};
                        item.group = 0;
                    });
                });
        }
        if (!session().midiGroups.empty())
            sources.addSectionHeader("Groups");
        for (const auto& group : session().midiGroups)
            sources.addItem(asText(group.name), true, input.group == group.id, [this, id, groupId = group.id] {
                changeTrackInput(id, [&](auto& item) { item.individual = {}; item.group = groupId; });
            });
        popup.addSubMenu("Track Input", std::move(sources));
        if (!input.individual.device.identifier.empty()) {
            PopupMenu channel, filter;
            for (int ch = 0; ch <= 16; ++ch)
                channel.addItem(channelLabel(ch), true, input.individual.channel == ch, [this, id, ch] {
                    changeTrackInput(id, [&](auto& item) { item.individual.channel = ch; });
                });
            for (int i = 0; i < filters.size(); ++i)
                filter.addItem(filters[i], true, static_cast<int>(input.individual.filter) == i, [this, id, i] {
                    changeTrackInput(id, [&](auto& item) { item.individual.filter = static_cast<MidiFilter>(i); });
                });
            popup.addSubMenu("Input Channel", std::move(channel));
            popup.addSubMenu("Input Message Filter", std::move(filter));
        }
        PopupMenu patches;
        for (const auto& patch : track->patches)
            patches.addItem(asText(std::string(articulationName(patch.articulation))), true,
                            input.articulation == patch.articulation, [this, id, art = patch.articulation] {
                changeTrackInput(id, [&](auto& item) { item.articulation = art; });
            });
        if (!patchFor(*track, Articulation::sustain))
            patches.addItem("Sustain", true, input.articulation == Articulation::sustain, [this, id] {
                changeTrackInput(id, [](auto& item) { item.articulation = Articulation::sustain; });
            });
        popup.addSubMenu("Live Articulation", std::move(patches));
        if (track->kind == TrackKind::unpitched)
            popup.addItem(String::fromUTF8("Map Percussion Note…"), [this, id] { editPercussionMap(id); });
    }
    popup.addSectionHeader("Session MIDI");
    PopupMenu groups;
    groups.addItem(String::fromUTF8("New Device Group…"), [this] { editMidiGroup(0); });
    for (const auto& group : session().midiGroups)
        groups.addItem("Edit " + asText(group.name) + String::fromUTF8("…"), [this, id = group.id] { editMidiGroup(id); });
    popup.addSubMenu("Device Groups", std::move(groups));
    PopupMenu allocationMenu;
    for (int i = 0; i < modes.size(); ++i)
        allocationMenu.addItem(modes[i], true, static_cast<int>(session().allocation) == i, [this, i] {
            edit("Set MIDI allocation", [i](Session& cue) { cue.allocation = static_cast<AllocationMode>(i); });
        });
    popup.addSubMenu(String::fromUTF8("Allocation  ·  ") + modes[static_cast<int>(session().allocation)], std::move(allocationMenu));
    popup.addItem(String::fromUTF8("Chord Window  ·  ") + String(session().chordWindowMs) + String::fromUTF8(" ms…"), [this] { editChordWindow(); });
    PopupMenu results;
    for (const auto& item : allocation.assignments)
        if (const auto* track = session().track(item.track))
            results.addItem(asText(track->name) + "   " + String(item.played)
                            + String::fromUTF8(" → ") + String(item.sounding), false, false, [] {});
    for (const auto id : allocation.rangeConflicts)
        if (const auto* track = session().track(id))
            results.addItem(asText(track->name) + String::fromUTF8(" · range conflict"), false, false, [] {});
    for (const auto pitch : allocation.unusedPitches)
        results.addItem("Unassigned pitch " + String(pitch), false, false, [] {});
    popup.addSubMenu("Last Allocation", results, results.getNumItems() > 0);
    menu(std::move(popup), midiButton);
}

void Workspace::editMidiGroup(Id id)
{
    MidiGroup group;
    if (const auto found = std::ranges::find(session().midiGroups, id, &MidiGroup::id);
        found != session().midiGroups.end())
        group = *found;
    auto inputs = std::make_shared<GroupDevices>(midiPorts ? midiPorts->available() : std::vector<MidiDevice>{}, group);
    auto* prompt = new AlertWindow(id ? "Edit MIDI Device Group" : "New MIDI Device Group",
                                   "Choose devices and their channel and message filters.", MessageBoxIconType::NoIcon, this);
    prompt->setLookAndFeel(&getLookAndFeel());
    prompt->addTextEditor("name", asText(group.name), "Group name");
    prompt->addCustomComponent(inputs.get());
    prompt->addButton("Save Group", 1, KeyPress(KeyPress::returnKey));
    if (id)
        prompt->addButton("Remove Group", 2);
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, prompt, inputs, id](int option) {
        if (!safe || option == 0)
            return;
        if (option == 2) {
            safe->edit("Remove MIDI group", [id](Session& cue) {
                std::erase_if(cue.midiGroups, [id](const auto& item) { return item.id == id; });
                for (auto& track : cue.tracks)
                    if (track.input.group == id)
                        track.input.group = 0;
            });
            return;
        }
        const auto name = prompt->getTextEditorContents("name").trim().toStdString();
        const auto members = inputs->members();
        if (safe->edit(id ? "Edit MIDI group" : "Create MIDI group", [&](Session& cue) {
            MidiGroup updated{id ? id : cue.allocateId(), name, members};
            if (const auto found = std::ranges::find(cue.midiGroups, updated.id, &MidiGroup::id);
                found != cue.midiGroups.end())
                *found = std::move(updated);
            else
                cue.midiGroups.push_back(std::move(updated));
        }))
            safe->scanMidi();
    }), true);
}

void Workspace::editChordWindow()
{
    auto* prompt = new AlertWindow("Chord Capture Window", String::fromUTF8("Enter 1–150 ms."), MessageBoxIconType::NoIcon, this);
    prompt->setLookAndFeel(&getLookAndFeel());
    prompt->addTextEditor("window", String(session().chordWindowMs), "Milliseconds");
    prompt->addButton("Apply", 1, KeyPress(KeyPress::returnKey));
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, prompt](int option) {
        if (safe && option == 1) {
            if (const auto value = wholeNumber(prompt->getTextEditorContents("window"), 1, 150))
                safe->edit("Set chord capture window", [&](Session& cue) { cue.chordWindowMs = *value; });
            else
                safe->status("Enter a whole number from 1 to 150 ms.", true);
        }
    }), true);
}

void Workspace::editPercussionMap(Id id)
{
    const auto* track = session().track(id);
    if (!track)
        return;
    auto* prompt = new AlertWindow("Map Percussion Note", String::fromUTF8("Enter MIDI pitches from 0–127."), MessageBoxIconType::NoIcon, this);
    prompt->setLookAndFeel(&getLookAndFeel());
    const auto label = [](int note) { return note < 0 ? String{} : String(note); };
    prompt->addTextEditor("key", label(track->input.percussionKey), "Input note");
    prompt->addTextEditor("pitch", label(track->input.percussionPitch), "Instrument note");
    prompt->addButton("Apply", 1, KeyPress(KeyPress::returnKey));
    prompt->addButton("Clear", 2);
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, prompt, id](int option) {
        if (!safe || option == 0)
            return;
        if (option == 2) {
            safe->changeTrackInput(id, [](auto& input) { input.percussionKey = input.percussionPitch = -1; });
            return;
        }
        const auto key = wholeNumber(prompt->getTextEditorContents("key"), 0, 127);
        const auto pitch = wholeNumber(prompt->getTextEditorContents("pitch"), 0, 127);
        if (key && pitch)
            safe->changeTrackInput(id, [&](auto& input) { input.percussionKey = *key; input.percussionPitch = *pitch; });
        else
            safe->status("Enter a MIDI input and instrument note from 0 to 127.", true);
    }), true);
}

} // namespace daw
