#include "Workspace.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>

#if JUCE_MAC
 #include <sys/resource.h>
#elif JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <psapi.h>
#endif

namespace {
using namespace daw;
using namespace juce;

void check(bool passed, const char* condition)
{
    if (!passed)
        throw std::runtime_error(condition);
}

PluginDescription scanFixture(const File& fixture, const File& root)
{
    const auto xml = root.getChildFile("instrument.xml");
    const auto executable = File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
    ChildProcess scanner;
    check(scanner.start({executable, "--scan-vst3", fixture.getFullPathName(), xml.getFullPathName()}, 0),
          "start the isolated VST3 discovery worker");
    check(scanner.waitForProcessToFinish(15000) && scanner.getExitCode() == 0, "VST3 discovery worker succeeds");
    const auto report = parseXML(xml);
    PluginDescription result;
    check(report && report->getNumChildElements() == 1 && result.loadFromXml(*report->getFirstChildElement())
          && result.isInstrument && result.pluginFormatName == "VST3", "worker discovers the actual VST3 instrument");
    return result;
}

double milliseconds(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}

double peakMiB()
{
#if JUCE_MAC
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0)
        return usage.ru_maxrss / 1048576.0;
#elif JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS usage{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &usage, sizeof(usage)))
        return usage.PeakWorkingSetSize / 1048576.0;
#endif
    return 0.0;
}

void benchmarkSession(const Patch& prototype)
{
    const auto setup = AudioSetup{};
    const auto measure = [&](const char* name, int trackCount, bool expand) {
        InstrumentHost host;
        Playback playback;
        auto session = factoryOrchestra();
        if (trackCount > 0)
            session.tracks.resize(static_cast<std::size_t>(trackCount));
        for (auto& track : session.tracks) {
            if (trackCount == 0)
                break;
            Region region{session.allocateId(), track.id, "Fixture", 0, 8 * quarter};
            for (auto art : {Articulation::sustain, Articulation::staccato, Articulation::pizzicato}) {
                auto patch = prototype;
                patch.articulation = art;
                track.patches.push_back(patch);
                if (expand || art == Articulation::sustain)
                    region.notes.push_back({session.allocateId(), 0, 8 * quarter, 60, 80, art});
            }
            region.controllers.push_back({session.allocateId(), 0, 11, 64});
            session.regions.push_back(std::move(region));
        }
        const TimeMap timing(session);
        const auto setupStart = std::chrono::steady_clock::now();
        host.synchronise(session, setup);
        host.prime(session, timing, 0, true);
        const auto expected = static_cast<std::size_t>(trackCount * (expand ? 3 : 1));
        for (std::size_t i = 0; i < expected; ++i)
            host.service();
        check(host.voices().size() == expected, "benchmark loads only the intended VST3 routes");
        playback.prepare(session, timing, host.voices(), setup);
        const auto setupMs = milliseconds(setupStart);
        playback.setTransport(0.0, true);
        std::array<float, 256> left{}, right{};
        float* output[] = {left.data(), right.data()};
        std::vector<double> durations;
        durations.reserve(375);
        for (int block = 0; block < 375; ++block) {
            const auto before = std::chrono::steady_clock::now();
            playback.render(output, 2, 256, setup.rate);
            durations.push_back(milliseconds(before));
        }
        std::ranges::sort(durations);
        const auto p95 = durations[static_cast<std::size_t>(durations.size() * 0.95)];
        const auto deadline = setup.block * 1000.0 / setup.rate;
        const auto late = std::ranges::count_if(durations, [deadline](double t) { return t > deadline; });
        std::cout << "BENCH " << name << ": tracks=" << session.tracks.size() << " configured_slots=" << trackCount * 3
                  << " active=" << expected << " setup_ms=" << setupMs << " peak_mib=" << peakMiB()
                  << " block_p95_ms=" << p95 << " block_max_ms=" << durations.back() << " late=" << late << '\n';
    };
    measure("factory-blank", 0, false);
    measure("cue-with-dormant-slots", 16, false);
    measure("48-active-routes", 16, true);
}

} // namespace

namespace daw {

void Workspace::verifyMilestone2(const File& fixture, const File& artifacts, bool benchmark)
{
    const TemporaryFile scratch(".milestone-2");
    const auto root = scratch.getFile();
    check(root.createDirectory().wasOk(), "create acceptance workspace");
    const auto description = scanFixture(fixture, root);
    const auto violin = std::ranges::find(session().tracks, std::string{"Violin I"}, &Track::name);
    check(violin != session().tracks.end(), "factory orchestra includes Violin I");
    const auto track = violin->id;
    const Route sustain{track, Articulation::sustain}, staccato{track, Articulation::staccato},
                pizzicato{track, Articulation::pizzicato}, missing{track, Articulation::tremolo};
    auto drain = [&] {
        for (int slot = 0; slot < 4; ++slot)
            if (instruments.service())
                playback.prepare(session(), timing, instruments.voices(), audioSetup);
    };
    for (auto route : {sustain, staccato, pizzicato}) {
        applyInstrument(route, description);
        if (route != sustain)
            check(instruments.info(route).status == SlotStatus::disabled, "assigned non-Sustain slot starts disabled");
        instruments.request(route, true);
        check(instruments.info(route).status == SlotStatus::loading, "requested patch reports loading before recall");
        drain();
        check(instruments.info(route).status == SlotStatus::ready, "VST3 patch is ready");
        openPatchEditor(route);
        check(patchEditor != nullptr, "open the native instrument editor");
        const auto& plugin = *instruments.voices().at(route)->plugin;
        const auto level = route == sustain ? 0.20f : route == staccato ? 0.37f : 0.69f;
        check(!plugin.getParameters().isEmpty(), "fixture exposes an editable patch level");
        plugin.getParameters()[0]->setValueNotifyingHost(level);
        closePatchEditor(true);
        check(!patchFor(*session().track(track), route.articulation)->state.empty(), "capture independent VST3 state");
        if (route != sustain)
            instruments.deactivate(route);
    }
    const auto patches = session().track(track)->patches;
    check(patches.size() == 3 && patches[0].state != patches[1].state && patches[1].state != patches[2].state,
          "the three articulation patches carry different opaque state");

    auto unavailable = patches[0];
    unavailable.articulation = missing.articulation;
    unavailable.libraryPath = root.getChildFile("Uninstalled Sample Library").getFullPathName().toStdString();
    setPatch(missing, unavailable, "Set missing sample dependency");

    addRegion(track, 0);
    const auto regionId = session().selection.id;
    changeView(Timeline::View::edit);
    auto& editor = timeline.notes;
    check(editor.track() && editor.region()->id == regionId && editor.grid.isVisible(), "Edit opens the chosen MIDI region");
    editor.highestPitch = 91;
    auto mouse = [&](Point<int> point, Point<int> start, int count, ModifierKeys mods = ModifierKeys::leftButtonModifier) {
        const auto now = Time::getCurrentTime();
        return MouseEvent(Desktop::getInstance().getMainMouseSource(), point.toFloat(), mods,
            0, 0, 0, 0, 0, &editor, &editor, now, start.toFloat(), now, count, point != start);
    };
    const auto staff = Point<int>{timeline.xFor(0) + 1, editor.staffY(35)};
    editor.mouseDown(mouse(staff, staff, 2));
    editor.mouseUp(mouse(staff, staff, 2));
    check(editor.region()->notes.size() == 1 && editor.region()->notes.front().pitch == 60,
          "enter concert C4 through the staff");
    const auto first = editor.region()->notes.front().id;
    auto lead = editor.region()->notes.front();
    lead.length = 2 * quarter;
    editor.changeNotes("Extend Sustain note", {lead});
    editor.highestPitch = 88;
    auto roll = Point<int>{timeline.xFor(quarter),
        editor.bounds(NoteEditor::Pane::roll).getY() + 9 * editor.keyHeight + editor.keyHeight / 2};
    editor.mouseDown(mouse(roll, roll, 2));
    editor.mouseUp(mouse(roll, roll, 2));
    check(editor.region()->notes.size() == 2 && editor.region()->notes.back().pitch == 79,
          "enter a sounding note through the piano roll");
    const auto shortNote = editor.region()->notes.back().id;
    auto shortEdited = editor.region()->notes.back();
    shortEdited.length = quarter / 2;
    shortEdited.start += quarter / 17;
    editor.changeNotes("Set note timing", {shortEdited});
    editor.quantize();
    check(editor.region()->notes.back().start == quarter, "quantization operates on the current selection");
    assignArticulation(Articulation::staccato);
    drain();
    check(editor.region()->notes.back().articulation == Articulation::staccato
          && instruments.info(staccato).status == SlotStatus::ready,
          "a one-note assignment recalls the disabled patch");

    editor.enter(3 * quarter / 2, 88);
    const auto longPizz = editor.region()->notes.back().id;
    editor.enter(9 * quarter / 4, 91);
    const auto secondPizz = editor.region()->notes.back().id;
    chooseNotes({longPizz, secondPizz});
    auto chord = editor.selected();
    chord[0].length = quarter;
    chord[1].length = quarter / 2;
    editor.changeNotes("Edit overlapping note lengths", chord);
    assignArticulation(Articulation::pizzicato);
    drain();
    check(editor.selected().size() == 2 && std::ranges::all_of(editor.selected(),
          [](const Note& n) { return n.articulation == Articulation::pizzicato; }), "group articulation assignment");
    undo(false);
    check(std::ranges::all_of(editor.selected(), [](const Note& n) { return n.articulation == Articulation::sustain; }),
          "undo restores articulation assignments in both panes");
    undo(true);
    check(std::ranges::all_of(editor.selected(), [](const Note& n) { return n.articulation == Articulation::pizzicato; }),
          "redo reinstates the multi-note articulation");
    editor.enter(3 * quarter, 72);
    assignArticulation(Articulation::tremolo);
    check(instruments.info(missing).status == SlotStatus::unavailable && instruments.info(missing).detail.contains("library"),
          "the selected note retains its unavailable patch and identifies the missing library");

    editor.lane.setSelectedId(1, dontSendNotification);
    const auto velocity = editor.noteBounds(lead, NoteEditor::Pane::lane).getTopLeft() + Point<int>{3, 2};
    const auto raise = velocity.withY(editor.valueY(110));
    editor.mouseDown(mouse(velocity, velocity, 1));
    editor.mouseDrag(mouse(raise, velocity, 1));
    editor.mouseUp(mouse(raise, velocity, 1));
    check(editor.region()->notes.front().velocity >= 105 && editor.region()->notes.front().velocity <= 115,
          "velocity lane changes the same note painted by staff and roll");
    const auto addCC = [&](int number, Tick at, int value) {
        editor.lane.setSelectedId(number + 2, dontSendNotification);
        const auto point = Point<int>{timeline.xFor(at), editor.valueY(value)};
        editor.mouseDown(mouse(point, point, 1));
        editor.mouseUp(mouse(point, point, 1));
    };
    addCC(11, 0, 64);
    addCC(11, 11 * quarter / 4, 127);
    addCC(64, 5 * quarter / 4, 127);
    addCC(64, 9 * quarter / 4, 0);
    addCC(1, quarter / 2, 35);
    const auto oldCC = Point<int>{timeline.xFor(quarter / 2), editor.valueY(35)};
    const auto movedCC = Point<int>{timeline.xFor(quarter), editor.valueY(77)};
    editor.mouseDown(mouse(oldCC, oldCC, 1));
    editor.mouseDrag(mouse(movedCC, oldCC, 1));
    editor.mouseUp(mouse(movedCC, oldCC, 1));
    const auto cc = std::ranges::find(editor.region()->controllers, 1, &Controller::number);
    check(cc != editor.region()->controllers.end() && cc->tick == quarter && cc->value >= 74 && cc->value <= 80,
          "draw and move a controller point");
    const auto ccPoint = Point<int>{timeline.xFor(cc->tick), editor.valueY(cc->value)};
    editor.mouseDown(mouse(ccPoint, ccPoint, 1, ModifierKeys::rightButtonModifier));
    check(editor.region()->controllers.size() == 4, "delete the chosen CC point");
    editor.lane.setSelectedId(11 + 2, dontSendNotification);

    // A note selected in one pane is immediately selected in the other pane and in the inspector.
    const auto notesBefore = editor.region()->notes;
    const auto controllersBefore = editor.region()->controllers;
    const auto copyLead = *std::ranges::find(notesBefore, first, &Note::id);
    const auto head = editor.noteBounds(copyLead, NoteEditor::Pane::staff).getCentre();
    editor.mouseDown(mouse(head, head, 1));
    editor.mouseUp(mouse(head, head, 1));
    check(session().noteSelection == std::vector<Id>{first}, "staff selection resolves to the same stable piano-roll note");
    chooseNotes({shortNote, longPizz, secondPizz});
    seek(quarter, true);
    edit("Change tempo in the cue", [](Session& cue) {
        cue.events.push_back({cue.allocateId(), Lane::tempo, 2 * quarter, 108});
    });

    const auto project = root.getChildFile("Articulations.sessiondaw");
    check(saveProject(project), "save the cue through the workspace");
    const auto orchestra = templates.folder().getChildFile("Articulations.orchestra");
    check(templates.save(orchestra, session()).wasOk(), "save the configured orchestra");
    const auto configured = session().track(track)->patches;

    startFrom({"Articulations", orchestra});
    drain();
    check(session().regions.empty() && session().track(track)->patches == configured
          && instruments.voices().size() == 1 && instruments.voices().contains(sustain),
          "a recalled template restores independent patch states and activates only Sustain");
    check(openProject(project), "reopen the persisted cue");
    drain();
    check(session().playhead == quarter && session().region(regionId)->notes == notesBefore
          && session().region(regionId)->controllers == controllersBefore
          && session().noteSelection == std::vector<Id>{shortNote, longPizz, secondPizz}
          && session().track(track)->patches == configured
          && instruments.voices().size() == 1 && instruments.voices().contains(sustain),
          "project reopens with the original timing, notes, CC lanes, selection and dormant slots");

    const auto* level = instruments.voices().at(sustain)->plugin->getParameters()[0];
    check(std::abs(level->getValue() - 0.20f) < 0.001f, "recalled Sustain instance restores its patch level");
    primePlayback(quarter, true);
    drain();
    check(instruments.voices().size() == 3 && instruments.info(missing).status == SlotStatus::unavailable,
          "lookahead recalls both articulations and keeps the unavailable patch isolated");
    check(std::abs(instruments.voices().at(staccato)->plugin->getParameters()[0]->getValue() - 0.37f) < 0.001f
          && std::abs(instruments.voices().at(pizzicato)->plugin->getParameters()[0]->getValue() - 0.69f) < 0.001f,
          "lookahead restores the distinct dormant patch states");

    constexpr int frames = 2048;
    std::array<float, frames> samples{}, right{};
    float* channels[]{samples.data(), right.data()};
    auto run = [&](Tick position) {
        playback.setTransport(timing.secondsAt(position), true);
        playback.render(channels, 2, frames, audioSetup.rate);
    };
    auto tone = [&](int pitch) {
        const auto phase = MathConstants<double>::twoPi * MidiMessage::getMidiNoteInHertz(pitch) / audioSetup.rate;
        double real = 0, imag = 0;
        for (int index = 0; index < frames; ++index) {
            real += samples[index] * std::cos(index * phase);
            imag += samples[index] * std::sin(index * phase);
        }
        return 2.0 * std::hypot(real, imag) / frames;
    };
    run(quarter / 2);
    check(tone(60) > 0.044 && tone(60) < 0.060 && tone(79) < 0.01, "Sustain receives the track expression value");
    run(9 * quarter / 8);
    check(tone(60) > 0.044 && tone(79) > 0.081 && tone(79) < 0.11,
          "Sustain and Staccato sound together with chased expression on both slots");
    run(17 * quarter / 8);
    check(tone(60) > 0.038 && tone(79) > 0.070 && tone(88) > 0.15,
          "seeking into pedal-held notes rebuilds earlier routes alongside Pizzicato");
    run(19 * quarter / 8);
    check(tone(60) < 0.014 && tone(79) < 0.015 && tone(88) > 0.15,
          "pedal release stops the original notes and keeps the other articulation ringing");
    run(13 * quarter / 4);
    check(std::ranges::all_of(samples, [](float value) { return value == 0.0f; }),
          "the unavailable patch is silent without borrowing a neighboring instrument");

    // Play forward through all the articulations as well as locating directly inside them.
    run(0);
    int forwardFrame = frames;
    auto forwardAt = [&](Tick tick) {
        const auto target = timing.sampleAt(tick, audioSetup.rate);
        while (forwardFrame + frames < target) {
            playback.render(channels, 2, frames, audioSetup.rate);
            forwardFrame += frames;
        }
        if (forwardFrame < target) {
            playback.render(channels, 2, static_cast<int>(target) - forwardFrame, audioSetup.rate);
            forwardFrame = static_cast<int>(target);
        }
        playback.render(channels, 2, frames, audioSetup.rate);
        forwardFrame += frames;
    };
    forwardAt(13 * quarter / 8);
    check(tone(60) > 0.040 && tone(79) > 0.073 && tone(88) > 0.15,
          "forward playback retains prior note and pedal routes as a third patch enters");
    forwardAt(19 * quarter / 8);
    check(tone(60) < 0.014 && tone(79) < 0.015 && tone(88) > 0.15,
          "forward CC release reaches each slot while another pitch remains active");
    playback.setTransport(1.35, false);
    playback.render(channels, 2, frames, audioSetup.rate);
    check(std::ranges::all_of(samples, [](float value) { return value == 0.0f; }),
          "pausing flushes all sounding routes");

    if (artifacts != File{} || benchmark) {
        const auto before = std::chrono::steady_clock::now();
        const auto view = createComponentSnapshot(getLocalBounds());
        if (benchmark)
            std::cout << "BENCH Edit: snapshot_ms=" << milliseconds(before) << '\n';
        if (artifacts != File{}) {
            check(artifacts.createDirectory().wasOk(), "create acceptance artifact folder");
            auto snapshot = [&](const String& name, const Image& image) {
                MemoryOutputStream png;
                check(PNGImageFormat{}.writeImageToStream(image, png)
                      && artifacts.getChildFile(name + ".png").replaceWithData(png.getData(), png.getDataSize()),
                      "write acceptance snapshot");
            };
            snapshot("Edit", view);
            showSlots(track);
            snapshot("Articulation Slots", slots->createComponentSnapshot(slots->getLocalBounds()));
            slots->setVisible(false);
        }
    }
    if (benchmark)
        benchmarkSession(configured.front());
    std::cout << "PASS linked staff and MIDI editing, independent VST3 recall, overlap, expression, pedal and seek\n";
}

} // namespace daw

int runMilestone2Tests(const juce::File& fixture, const juce::File& artifacts, bool benchmark)
{
    try {
        const juce::TemporaryFile scratch(".milestone-2-app");
        check(scratch.getFile().createDirectory().wasOk(), "create isolated templates folder");
        daw::Workspace workspace(scratch.getFile(), false);
        workspace.verifyMilestone2(fixture, artifacts, benchmark);
        return 0;
    } catch (const std::exception& problem) {
        std::cerr << "Milestone 2 verification failed: " << problem.what() << '\n';
        return 1;
    }
}
