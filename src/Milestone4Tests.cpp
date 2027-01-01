#include "Workspace.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <ranges>
#include <stdexcept>
#include <thread>

namespace {
using namespace daw;
using namespace juce;

void check(bool condition, const char* description)
{
    if (!condition)
        throw std::runtime_error(description);
}

const MidiDevice keys{"keys", "Stage Keyboard"}, pedal{"pedal", "Expression Pedal"};
Session inputCue(MidiDevice keyboard = keys, MidiDevice expression = pedal)
{
    auto cue = factoryOrchestra();
    const auto tuba = cue.tracks[12];
    const auto violin = cue.tracks[17];
    cue.tracks = {cue.tracks[1], tuba, violin};
    const auto group = cue.allocateId();
    cue.midiGroups.push_back({group, "Keyboard + Expression",
        {{keyboard, 1, MidiFilter::notes}, {expression, 2, MidiFilter::controllers}}});
    for (auto& track : cue.tracks) {
        track.input.group = group;
        track.input.armed = true;
    }
    cue.selection = {SelectionKind::track, cue.tracks[0].id};
    cue.events.push_back({cue.allocateId(), Lane::marker, 0, 120, 4, 4, "First entrance"});
    cue.sortEvents();
    return cue;
}

void verifyAllocation()
{
    auto cue = inputCue();
    cue.allocation = AllocationMode::perVoice;
    std::vector<MidiDelivery> sent;
    MidiAllocation last;
    MidiRouter router([&](const auto& message) { sent.push_back(message); },
                      [&](const auto& result) { last = result; });
    double now = 0;
    auto chord = [&](std::initializer_list<int> pitches, std::size_t count) {
        sent.clear();
        last = {};
        const auto start = now += 1;
        for (const auto pitch : pitches)
            router.accept(cue, {keys.identifier, 1, MidiEventType::noteOn, pitch, 93, now += 0.001});
        router.flush(start + 0.019);
        check(last.assignments.empty(), "allocation waits for the configured capture window");
        router.flush(now += 0.025);
        check(last.assignments.size() == count, "voice allocator delivered the expected number of playable assignments");
        for (const auto pitch : pitches)
            router.accept(cue, {keys.identifier, 1, MidiEventType::noteOff, pitch, 0, now += 0.001});
        check(std::ranges::count_if(sent, [](auto event) { return event.type == MidiEventType::noteOff; })
              == static_cast<std::ptrdiff_t>(count), "each allocated note has exactly one routed release");
    };
    chord({62}, 1);
    cue.tracks[2].input.group = 0;
    cue.tracks[2].input.individual = {keys, 1};
    chord({62}, 1);
    chord({48, 84}, 2);
    chord({48, 62, 72, 84}, 3);
    check(last.unusedPitches.size() == 1, "extra played pitches are identified");
    chord({0, 2}, 0);
    check(last.unusedPitches.size() == 2 && last.rangeConflicts.size() == 3, "range conflicts identify pitches and instruments");
    cue.tracks[2].input.armed = false;
    cue.tracks[1].high = 60;
    cue.tracks[1].low = 60;
    chord({60, 73}, 2);
    check(std::ranges::any_of(last.assignments, [&](const auto& item) {
        return item.track == cue.tracks[1].id && item.sounding == 60;
    }), "Per voice finds the maximum match when the lower instrument has only one possible voice");
    cue.tracks[1].low = 26;
    cue.tracks[1].high = 65;
    cue.tracks[2].input.armed = true;
    cue.allocation = AllocationMode::full;
    chord({54}, 3);
    for (const auto& assignment : last.assignments) {
        const auto* track = cue.track(assignment.track);
        check(assignment.sounding >= track->low && assignment.sounding <= track->high
              && assignment.sounding % 12 == 54 % 12, "Full uses playable octave doublings for a single pitch");
    }
    chord({47, 83}, 3);
    chord({47, 60, 76, 88}, 3);
    cue.tracks[1].low = cue.tracks[1].high = 48;
    chord({61}, 2);
    check(last.rangeConflicts == std::vector<Id>{cue.tracks[1].id}, "Full reports an instrument with no playable pitch class");

    cue.tracks[1].kind = TrackKind::unpitched;
    cue.tracks[1].input.percussionKey = 61;
    cue.tracks[1].input.percussionPitch = 38;
    chord({61}, 3);
    check(std::ranges::any_of(last.assignments, [&](const auto& item) {
        return item.track == cue.tracks[1].id && item.sounding == 38;
    }), "an explicit percussion map bypasses chromatic octave matching");

    sent.clear();
    const auto start = now += 1;
    router.accept(cue, {keys.identifier, 1, MidiEventType::noteOn, 61, 77, start});
    router.accept(cue, {keys.identifier, 1, MidiEventType::noteOff, 61, 0, start + 0.008});
    router.flush(start + 0.021);
    check(std::ranges::count_if(sent, [](auto event) {
        return event.type == MidiEventType::noteOff && event.record && !event.monitor;
    }) == 3, "a short tap keeps the original key release time in the take");
    check(router.waiting(), "a short tap stays audible for its held duration after capture");
    router.flush(start + 0.031);
    check(!router.waiting() && std::ranges::count_if(sent, [](auto event) {
        return event.type == MidiEventType::noteOff && event.monitor && !event.record;
    }) == 3, "captured short taps release their monitoring voices");

    auto merged = inputCue();
    merged.tracks.resize(1);
    merged.midiGroups[0].members[1].filter = MidiFilter::all;
    const auto time = start + 1;
    sent.clear();
    router.accept(merged, {keys.identifier, 1, MidiEventType::noteOn, 72, 80, time});
    router.accept(merged, {pedal.identifier, 2, MidiEventType::noteOn, 72, 90, time + 0.001});
    check(sent.size() == 2 && sent[0].voice != sent[1].voice, "same pitch from different ports owns two independent voices");
    router.disconnect(keys.identifier, time + 0.002);
    check(sent.size() == 3 && sent.back().type == MidiEventType::noteOff && sent.back().voice == sent[0].voice,
          "disconnect releases only the matching port and channel");
    router.accept(merged, {pedal.identifier, 2, MidiEventType::noteOff, 72, 0, time + 0.003});
    check(sent.size() == 4 && sent.back().type == MidiEventType::noteOff && sent.back().voice == sent[1].voice,
          "the other source releases its own matching voice");
}

void verifyLoopTake()
{
    auto cue = inputCue();
    const auto track = cue.tracks.front().id;
    const TimeMap map(cue);
    MidiTake take(map, 0.75, {0.5, 1.0}, 8.0);
    take.add({track, 0, Articulation::sustain, MidiEventType::control, 64, 127, 8.06, true, true}, 0.81, 8.06);
    take.add({track, 1, Articulation::sustain, MidiEventType::noteOn, 60, 91, 8.125, true, true}, 0.875, 8.125);
    take.add({track, 1, Articulation::sustain, MidiEventType::noteOff, 60, 0, 8.375, true, true}, 0.625, 8.375);
    check(take.finish(cue, 0.75, 8.5, track) && cue.regions.size() == 2 && cue.validate().empty(),
          "recording across a picture loop gives each pass a valid region");
    const auto& first = cue.regions[0];
    const auto& second = cue.regions[1];
    check(first.notes[0].start + first.notes[0].length == first.length
          && second.start == map.tickAt(0.5) && second.notes[0].start == 0
          && second.notes[0].length == map.tickAt(0.625) - map.tickAt(0.5),
          "a note that crosses loop-out resumes at loop-in with its remaining duration");
    check(first.controllers.back().value == 0 && second.controllers.front().value == 127
          && second.controllers.back().value == 0, "loop recording carries and terminates sustain in both regions");
}

Patch fixturePatch(const File& fixture)
{
    const TemporaryFile result(".xml");
    const auto executable = File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
    ChildProcess scanner;
    check(scanner.start({executable, "--scan-vst3", fixture.getFullPathName(), result.getFile().getFullPathName()}, 0)
          && scanner.waitForProcessToFinish(15000) && scanner.getExitCode() == 0, "scan the instrument in the host worker");
    const auto report = parseXML(result.getFile());
    PluginDescription patch;
    check(report && report->getNumChildElements() == 1 && patch.loadFromXml(*report->getFirstChildElement())
          && patch.isInstrument, "discover the generated VST3 test instrument");
    return {Articulation::sustain, patch.createXml()->toString().toStdString(),
            patch.name.toStdString(), fixture.getFullPathName().toStdString()};
}

void pump(int ms)
{
    MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

void waitUntil(const std::function<bool()>& condition, const char* description, double timeout = 2.0)
{
    const auto deadline = midiNow() + timeout;
    while (!condition() && midiNow() < deadline)
        pump(2);
    check(condition(), description);
}

struct NativeMidiSource {
    MidiDevice input;
    std::unique_ptr<MidiOutput> output;
    bool external{};
};

MidiDeviceInfo findPort(const Array<MidiDeviceInfo>& available, const String& selector)
{
    MidiDeviceInfo found;
    int matches = 0;
    for (const auto& port : available)
        if (port.name == selector || port.identifier == selector) {
            found = port;
            ++matches;
        }
    check(matches == 1, "each configured MIDI input or output must identify one available port");
    return found;
}

NativeMidiSource openNativeSource(const String& role, const String& virtualName)
{
    const auto prefix = "SESSION_DAW_TEST_" + role;
    const auto inputSelector = SystemStats::getEnvironmentVariable(prefix + "_INPUT", {});
    const auto outputSelector = SystemStats::getEnvironmentVariable(prefix + "_OUTPUT", {});
    if (inputSelector.isNotEmpty() || outputSelector.isNotEmpty()) {
        check(inputSelector.isNotEmpty() && outputSelector.isNotEmpty(), "set both input and output for each external MIDI loopback");
        const auto input = findPort(MidiInput::getAvailableDevices(), inputSelector);
        const auto output = findPort(MidiOutput::getAvailableDevices(), outputSelector);
        auto sender = MidiOutput::openDevice(output.identifier);
        check(sender != nullptr, "open the configured native MIDI output");
        return {{input.identifier.toStdString(), input.name.toStdString()}, std::move(sender), true};
    }

    auto sender = MidiOutput::createNewDevice(virtualName);
    check(sender != nullptr, "create a virtual MIDI source or configure an external MIDI loopback");
    MidiDevice input;
    waitUntil([&] {
        for (const auto& port : MidiInput::getAvailableDevices())
            if (port.name.contains(virtualName)) {
                input = {port.identifier.toStdString(), port.name.toStdString()};
                return true;
            }
        return false;
    }, "the native MIDI backend publishes the virtual endpoint as a discoverable source");
    return {std::move(input), std::move(sender)};
}

} // namespace

namespace daw {

void Workspace::verifyMilestone4(const File& fixture, const File& artifacts, bool nativeMidi)
{
    const auto patch = fixturePatch(fixture);
    auto cue = inputCue();
    for (auto& track : cue.tracks)
        track.patches.push_back(patch);
    auto alternate = patch;
    alternate.articulation = Articulation::staccato;
    cue.tracks[0].patches.push_back(alternate);
    const auto flute = cue.tracks[0].id, tuba = cue.tracks[1].id, violin = cue.tracks[2].id;
    for (auto& track : cue.tracks)
        track.input.group = 0;
    cue.tracks[0].input.individual = {keys, 1, MidiFilter::notes};
    cue.tracks[1].input.individual = {pedal, 2, MidiFilter::all};
    cue.tracks[2].input.armed = false;
    replace(cue, {}, "Orchestral Input Cue");
    const auto armPoint = Point<int>{timeline.editorLeft() - 83, timeline.globalHeight() + 34};
    const auto clickTime = Time::getCurrentTime();
    const MouseEvent armClick(Desktop::getInstance().getMainMouseSource(), armPoint.toFloat(),
        ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, &timeline, &timeline, clickTime, armPoint.toFloat(),
        clickTime, 1, false);
    timeline.mouseDown(armClick);
    check(!session().track(flute)->input.armed && session().track(tuba)->input.armed,
          "the Arrange record-arm control toggles only its track");
    timeline.mouseDown(armClick);
    check(session().track(flute)->input.armed, "the same record-arm control rearms the track");
    auto warm = [&] {
        for (int i = 0; i < 8; ++i)
            timerCallback();
    };
    warm();
    check(instruments.voices().size() == 3, "ready the three instrument patches");
    const auto send = [&](const MidiDevice& device, int channel, MidiEventType type, int key, int value) {
        midiRouter.accept(session(), {device.identifier, channel, type, key, value, midiNow()});
    };
    std::array<float, 256> left{}, right{};
    float* output[] = {left.data(), right.data()};
    auto render = [&] {
        playback.render(output, 2, static_cast<int>(left.size()), audioSetup.rate);
        double peak = 0;
        for (const auto sample : left)
            peak = std::max(peak, static_cast<double>(std::abs(sample)));
        return peak;
    };

    recordButton.onClick();
    send(keys, 2, MidiEventType::noteOn, 85, 100); // filtered channel
    send(keys, 1, MidiEventType::noteOn, 72, 101);
    send(pedal, 2, MidiEventType::control, 11, 63);
    send(pedal, 2, MidiEventType::noteOn, 48, 70);
    check(render() > 0.1, "independent MIDI devices are audible during recording");
    pump(450);
    send(keys, 1, MidiEventType::noteOff, 72, 0);
    send(pedal, 2, MidiEventType::noteOff, 48, 0);
    recordButton.onClick();
    playPause();
    check(session().regions.size() == 2, "separate devices record to separate destination tracks");
    check(session().regions[0].track == flute && session().regions[0].notes.size() == 1
          && session().regions[0].notes[0].pitch == 72 && session().regions[0].notes[0].velocity == 101
          && session().regions[0].notes[0].length > timing.tickAt(0.04),
          "pitch, velocity, channel filtering and release duration survive a take");
    check(session().regions[1].track == tuba && session().regions[1].notes[0].pitch == 48
          && session().regions[1].controllers.size() == 1 && session().regions[1].controllers[0].value == 63,
          "independent controller and note data follow the second device");
    check(render() == 0.0, "releasing both sources stops their original notes");

    const auto group = session().midiGroups.front().id;
    for (const Id id : {flute, tuba, violin})
        changeTrackInput(id, [&](TrackInput& input) { input.individual = {}; input.group = group; input.armed = true; });
    edit("Select Full allocation", [](Session& state) { state.allocation = AllocationMode::full; });
    seek(quarter);
    recordButton.onClick();
    send(keys, 1, MidiEventType::noteOn, 66, 98);
    send(keys, 1, MidiEventType::noteOn, 73, 90);
    send(pedal, 2, MidiEventType::noteOn, 52, 93); // expression-only source
    send(keys, 1, MidiEventType::control, 11, 5); // notes-only source
    send(pedal, 2, MidiEventType::control, 11, 81);
    send(pedal, 2, MidiEventType::control, 64, 127);
    pump(50);
    serviceMidi();
    check(allocation.assignments.size() == 3 && render() > 0.1, "two pitches supply the three grouped instruments");
    pump(130);
    send(pedal, 2, MidiEventType::control, 11, 38);
    pump(350);
    send(pedal, 2, MidiEventType::control, 11, 112);
    send(keys, 1, MidiEventType::noteOff, 66, 0);
    send(keys, 1, MidiEventType::noteOff, 73, 0);
    check(render() > 0.1, "expression source holds the released notes with sustain");
    send(pedal, 2, MidiEventType::control, 64, 0);
    recordButton.onClick();
    playPause();
    check(render() == 0.0 && session().regions.size() == 5,
          "the grouped take records three destinations and releases sustain");
    for (const auto& region : session().regions | std::views::drop(2))
        check(region.notes.size() == 1 && std::ranges::any_of(region.controllers, [](const auto& cc) {
            return cc.number == 11 && cc.value == 38;
        }) && std::ranges::none_of(region.controllers, [](const auto& cc) { return cc.value == 5; }),
              "expression lands in every assigned region and the device filter excludes keyboard CCs");
    const auto grouped = session();
    undo(false);
    check(session().regions.size() == 2, "one undo removes the entire multi-track take");
    undo(true);
    check(session().regions == grouped.regions, "redo restores all note lengths and controller points");

    const auto file = templates.folder().getParentDirectory().getChildFile("Orchestral Input Cue.sessiondaw");
    check(saveProject(file) && openProject(file), "save and reopen the cue with recorded takes and routing");
    check(session().sameContent(grouped), "recording, allocation and group filters round-trip");
    const auto templateCue = orchestraTemplate(session());
    check(templateCue.midiGroups == session().midiGroups && templateCue.regions.empty()
          && !templateCue.tracks.front().input.armed && templateCue.tracks.front().input.group == group,
          "templates retain input setup without arming the new cue");

    warm();
    seek(2 * quarter);
    send(keys, 1, MidiEventType::noteOn, 72, 100);
    pump(28);
    serviceMidi();
    check(allocation.assignments.size() == 3 && render() > 0.1, "live Full monitoring works while stopped");
    send(pedal, 2, MidiEventType::control, 64, 127);
    render();
    changeTrackInput(flute, [](auto& input) { input.articulation = Articulation::staccato; });
    changeTrackInput(tuba, [](auto& input) { input.armed = false; });
    warm();
    send(keys, 1, MidiEventType::noteOff, 72, 0);
    check(render() > 0.05, "sustain remains held on the original tracks and slot");
    midiRouter.disconnect(pedal.identifier, midiNow());
    check(render() == 0.0, "disconnect releases pedal on the original tracks after route changes");
    send(keys, 1, MidiEventType::noteOn, 76, 102);
    pump(28);
    serviceMidi();
    check(render() > 0.05, "the remaining device stays active after the pedal disconnects");
    midiRouter.disconnect(keys.identifier, midiNow());
    check(render() == 0.0, "disconnect releases outstanding note destinations without an input note-off");

    replace(grouped, {}, "Orchestral Input Cue");
    const auto fluteRegion = std::ranges::find_if(session().regions, [flute](const Region& region) {
        return region.track == flute && region.start >= quarter && region.start < quarter + quarter / 8;
    });
    check(fluteRegion != session().regions.end(), "find the grouped flute take for Edit");
    const auto selectedRegion = fluteRegion->id;
    chooseSelection({SelectionKind::region, selectedRegion});
    const auto selectedNote = fluteRegion->notes[0].id;
    chooseNotes({selectedNote});
    seek(quarter);
    const auto selected = session().selection;
    const auto position = displayedTick;
    const auto playhead = timeline.playheadX();
    for (const auto workspace : {Timeline::View::edit, Timeline::View::score, Timeline::View::space, Timeline::View::arrange}) {
        changeView(workspace);
        check(session().selection == selected && session().noteSelection == std::vector<Id>{selectedNote}
              && displayedTick == position, "selection and transport position survive every view change");
        check(timeline.laneBounds(Lane::marker).getHeight() > 0 && timeline.laneBounds(Lane::tempo).getHeight() > 0
              && timeline.laneBounds(Lane::key).getHeight() > 0 && timeline.laneBounds(Lane::meter).getHeight() > 0
              && timeline.videoLaneBounds().getHeight() > 0, "all five global lanes stay pinned");
        if (workspace != Timeline::View::score)
            check(timeline.playheadX() == playhead, "Arrange, Edit and Space use the same playhead column");
    }

    if (artifacts != File{}) {
        check(artifacts.createDirectory().wasOk(), "create the Milestone 4 capture directory");
        auto capture = [&](const String& title, Component& target) {
            MemoryOutputStream png;
            const auto bitmap = target.createComponentSnapshot(target.getLocalBounds());
            check(PNGImageFormat{}.writeImageToStream(bitmap, png)
                  && artifacts.getChildFile(title + ".png").replaceWithData(png.getData(), png.getDataSize()),
                  "write Milestone 4 screenshot");
        };
        seek(0, true);
        timeline.zoom(1.9);
        for (const auto width : {960, 1280}) {
            seek(quarter);
            setSize(width, width == 960 ? 650 : 800);
            const auto size = String(width);
            changeView(Timeline::View::arrange);
            timeline.revealTrack(flute);
            capture("arrange-armed-" + size, *this);
            changeView(Timeline::View::edit);
            capture("edit-take-" + size, *this);
            changeView(Timeline::View::arrange);
            recordButton.onClick();
            check(recordButton.getToggleState() && take.has_value() && transport.isPlaying(),
                  "record starts the shared transport");
            capture("arrange-recording-" + size, *this);
            changeView(Timeline::View::edit);
            check(recordButton.getToggleState() && session().selection.id == selectedRegion,
                  "changing view during recording preserves the take and region selection");
            capture("edit-recording-" + size, *this);
            recordButton.onClick();
            playPause();
        }
        editMidiGroup(group);
        if (auto* dialog = Component::getCurrentlyModalComponent()) {
            capture("device-group", *dialog);
            dialog->exitModalState(0);
            pump(5);
        } else {
            check(false, "open the MIDI group editor");
        }
    }

    const auto measure = [&](const std::function<void(bool)>& key, const char* profile) {
        for (auto mode : {AllocationMode::direct, AllocationMode::perVoice, AllocationMode::full}) {
            edit("Set latency profile", [mode](Session& state) { state.allocation = mode; });
            std::vector<double> latency;
            for (int sample = 0; sample < 24; ++sample) {
                clock.testOnset.store(0);
                const auto sent = midiNow();
                key(true);
                waitUntil([&] { return clock.testOnset.load() > 0; }, "a MIDI note reaches the audio callback");
                latency.push_back((clock.testOnset.load() - sent) * 1000);
                key(false);
                waitUntil([&] { return liveNotes.empty(); }, "processed note-off releases the monitored route");
                pump(31);
            }
            std::ranges::sort(latency);
            std::cout << profile << ", mode " << static_cast<int>(mode) << ": median "
                      << latency[latency.size() / 2] << " ms, p95 "
                      << latency[static_cast<std::size_t>(std::ceil(latency.size() * 0.95)) - 1]
                      << " ms, max " << latency.back() << " ms\n";
        }
    };
    if (!nativeMidi) {
        auto timed = inputCue();
        timed.tracks.resize(1);
        timed.tracks.front().patches.push_back(patch);
        startMidiPorts();
        replace(timed, {}, "MIDI Callback Benchmark");
        warm();
        clock.engine = &playback;
        clock.captureTestOnset = true;
        clock.reset(48000.0);
        std::atomic<bool> stop{};
        std::thread audio([&] {
            auto deadline = std::chrono::steady_clock::now();
            const auto period = std::chrono::duration_cast<decltype(deadline)::duration>(
                std::chrono::duration<double>(256.0 / 48000.0));
            while (!stop.load()) {
                clock.audioDeviceIOCallbackWithContext(nullptr, 0, output, 2, 256, {});
                deadline += period;
                std::this_thread::sleep_until(deadline);
            }
        });
        const ScopeGuard stopAudio{[&] {
            stop.store(true);
            audio.join();
            clock.audioDeviceStopped();
            clock.engine = nullptr;
        }};
        measure([&](bool pressed) {
            midiPorts->enqueue({keys.identifier, 1, pressed ? MidiEventType::noteOn : MidiEventType::noteOff,
                                72, pressed ? 100 : 0, midiNow()});
        }, "MIDI inbox to scheduled audio callback (48 kHz, 256 samples)");
    } else {
        const auto suffix = Uuid{}.toString().substring(0, 8);
        auto keyboard = openNativeSource("KEYBOARD", "Session DAW keys " + suffix);
        auto expression = openNativeSource("EXPRESSION", "Session DAW pedal " + suffix);
        const auto& physicalKeys = keyboard.input;
        const auto& physicalPedal = expression.input;
        check(physicalKeys.identifier != physicalPedal.identifier, "choose two independent native MIDI sources");
        auto native = inputCue(physicalKeys, physicalPedal);
        native.tracks.resize(2);
        native.tracks[1].input.armed = false;
        native.tracks.front().patches.push_back(patch);
        clock.engine = &playback;
        clock.captureTestOnset = true;
        check(devices.initialiseWithDefaultDevices(0, 2).isEmpty(), "open the native audio output for latency measurement");
        devices.addAudioCallback(&clock);
        startMidiPorts();
        replace(native, {}, "Native MIDI Acceptance Cue");
        warm();
        waitUntil([&] { scanMidi(); return midiPorts->online(physicalKeys.identifier)
                                      && midiPorts->online(physicalPedal.identifier); },
                  "discover and open both native MIDI input sources");
        check(clock.read().audioActive, "the native audio callback is active during the monitoring benchmark");
        auto* audio = devices.getCurrentAudioDevice();
        const auto audioBackend = devices.getCurrentAudioDeviceType();
        std::cout << "Native MIDI to " << audioBackend << ", " << audio->getName() << ", "
                  << audioSetup.rate << " Hz, " << audioSetup.block << " samples, "
                  << audio->getOutputLatencyInSamples() << " device output latency samples\n";
        measure([&](bool pressed) {
            keyboard.output->sendMessageNow(pressed ? MidiMessage::noteOn(1, 72, static_cast<uint8>(100))
                                                    : MidiMessage::noteOff(1, 72));
        }, ("Native MIDI to " + audioBackend + " callback").toRawUTF8());
        changeTrackInput(flute, [&](auto& input) {
            input.group = 0;
            input.individual = {physicalKeys, 1, MidiFilter::notes};
        });
        changeTrackInput(tuba, [&](auto& input) {
            input.group = 0;
            input.individual = {physicalPedal, 2, MidiFilter::controllers};
            input.armed = true;
        });
        recordButton.onClick();
        expression.output->sendMessageNow(MidiMessage::controllerEvent(2, 11, 53));
        keyboard.output->sendMessageNow(MidiMessage::noteOn(1, 72, static_cast<uint8>(96)));
        waitUntil([&] {
            return !liveNotes.empty() && liveControllers.contains({{tuba, Articulation::sustain}, 11});
        }, "independent native MIDI sources reach their separate inputs");
        keyboard.output->sendMessageNow(MidiMessage::noteOff(1, 72));
        waitUntil([&] { return liveNotes.empty(); }, "separate native keyboard input releases");
        playPause();
        check(session().regions.size() == 2 && session().regions[0].track == flute
              && session().regions[0].notes.size() == 1 && session().regions[0].notes.front().velocity == 96
              && session().regions[1].track == tuba && session().regions[1].controllers.size() == 1
              && session().regions[1].controllers.front().value == 53,
              "separate native inputs record to separate tracks");
        const auto nativeGroup = session().midiGroups.front().id;
        changeTrackInput(flute, [&](auto& input) { input.group = nativeGroup; input.individual = {}; });
        changeTrackInput(tuba, [](auto& input) { input.armed = false; });
        seek(quarter);
        recordButton.onClick();
        expression.output->sendMessageNow(MidiMessage::controllerEvent(2, 11, 80));
        expression.output->sendMessageNow(MidiMessage::controllerEvent(2, 64, 127));
        keyboard.output->sendMessageNow(MidiMessage::noteOn(1, 72, static_cast<uint8>(97)));
        waitUntil([&] { return !liveNotes.empty(); }, "native MIDI note reaches the grouped instrument");
        const auto disconnect = [&](NativeMidiSource& source) {
            const auto& input = source.input;
            source.output.reset();
            if (source.external)
                std::cout << "Disconnect MIDI input " << input.name << " now." << std::endl;
            waitUntil([&] {
                scanMidi();
                return !midiPorts->online(input.identifier);
            }, "removing a native MIDI endpoint triggers disconnect handling", source.external ? 30.0 : 2.0);
        };
        disconnect(expression);
        check(std::ranges::any_of(liveNotes, [&](const auto& note) {
            return note.second.track == flute;
        }), "disconnecting expression leaves the keyboard note held");
        disconnect(keyboard);
        check(liveNotes.empty(), "disconnecting the keyboard clears its held routes");
        finishRecord();
        check(session().regions.size() == 3, "native group recording adds a take on the armed instrument");
        const auto& region = session().regions.back();
        check(region.notes.size() == 1 && region.notes.front().velocity == 97
              && std::ranges::any_of(region.controllers, [](const auto& cc) { return cc.number == 11 && cc.value == 80; })
              && std::ranges::any_of(region.controllers, [](const auto& cc) { return cc.number == 64 && cc.value == 0; }),
              "native input note, expression and disconnect releases are recorded");
        devices.removeAudioCallback(&clock);
        clock.engine = nullptr;
    }
    std::cout << "PASS routed recording, VST3 monitoring and release, shared view state, project and template recall\n";
}

} // namespace daw

int runMilestone4Tests(const juce::File& fixture, const juce::File& artifacts, bool nativeMidi)
{
    try {
        verifyAllocation();
        verifyLoopTake();
        std::cout << "PASS chord allocation, source identity, percussion ranges, short notes and loop recording\n";
        const juce::TemporaryFile temporary(".milestone-4");
        check(temporary.getFile().createDirectory().wasOk(), "create isolated test folder");
        daw::Workspace app(temporary.getFile(), false);
        app.verifyMilestone4(fixture, artifacts, nativeMidi);
        temporary.getFile().deleteRecursively();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Milestone 4 verification failed: " << error.what() << '\n';
        return 1;
    }
}
