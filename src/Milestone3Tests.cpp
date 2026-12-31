#include "Workspace.h"
#include "Sync.h"
#include "SyncEditor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace daw;
using namespace juce;
using namespace std::chrono_literals;
using Steady = std::chrono::steady_clock;

void check(bool condition, const String& message)
{
    if (!condition)
        throw std::runtime_error(message.toStdString());
}

Id marker(Session& cue, std::string name, Tick tick, std::optional<Frame> frame = {})
{
    const auto id = cue.allocateId();
    cue.events.push_back({id, Lane::marker, tick, 120, 4, 4, std::move(name), frame});
    cue.sortEvents();
    return id;
}

bool closeEnough(double a, double b, double tolerance = 1.0e-7) { return std::abs(a - b) <= tolerance; }

bool waitUntil(const std::function<bool()>& predicate, int limitMs = 3000)
{
    const auto deadline = Steady::now() + std::chrono::milliseconds(limitMs);
    while (!predicate() && Steady::now() < deadline)
        MessageManager::getInstance()->runDispatchLoopUntil(2);
    return predicate();
}

template<class Control, class Predicate>
Control* findControl(Component& parent, const Predicate& matches)
{
    if (auto* control = dynamic_cast<Control*>(&parent); control && matches(*control))
        return control;
    for (auto* child : parent.getChildren())
        if (auto* control = findControl<Control>(*child, matches))
            return control;
    return nullptr;
}

struct FitFixture {
    Session cue = factoryOrchestra();
    SyncOptions settings;
    std::array<Id, 3> hits{};
    Id beatMarker{};

    explicit FitFixture(Picture picture)
    {
        picture.offset = picture.rate.numerator == 25 ? 11 : 12;
        picture.loop.reset();
        cue.picture = std::move(picture);
        beatMarker = marker(cue, "Musical entrance", 4 * quarter);
        hits = {marker(cue, "Cut to room", 0, 24), marker(cue, "Door closes", 0, 48),
                marker(cue, "End of cue", 0, 60)};
        settings.minimum = 119;
        settings.maximum = 121;
        settings.meters = {{3, 4}};
        settings.locks = {{0, 2 * quarter, true, false}};
        settings.hits = {{hits[0], 0.08, 4, BarBeat{2, 1}}, {hits[1], 0.08, 2, BarBeat{2, 3}},
                         {hits[2], 0.08, 1, BarBeat{3, 1}}};
    }
};

void verifyModels(const File& folder)
{
    for (const auto rate : {FrameRate{24, 1}, FrameRate{25, 1}, FrameRate{24000, 1001}, FrameRate{30000, 1001}}) {
        const bool drop = rate == FrameRate{30000, 1001};
        const auto start = drop ? "01:00:58;00" : "23:59:59:00";
        const Picture clip{"local.mov", rate, 120, start, -12};
        for (Frame frame = 0; frame < clip.frames; ++frame) {
            check(clip.displayedFrame(clip.secondsAt(frame)) == frame, "rational exact cue/frame boundary");
            check(clip.sourceFrame(clip.timecodeAt(frame)) == frame, "SMPTE lookup round-trips across midnight or drop minute");
        }
        check(!clip.displayedFrame(clip.secondsAt(120)), "exclusive picture end");
    }
    check(!parseTimecode({30000, 1001}, "01:01:00;00") && !parseTimecode({25, 1}, "01:01:00;02"),
          "reject illegal drop-frame labels");
    const Picture drop{"local.mov", {30000, 1001}, 120, "01:00:58;00"};
    check(drop.sourceFrame("01:01:00;02") == 60 && drop.timecodeAt(59) == "01:00:59;29",
          "29.97 drop frame skips the two minute-boundary labels");

    const auto path = folder.getChildFile("Offline Picture.mov").getFullPathName().toStdString();
    FitFixture fixture(Picture{path, {24, 1}, 120, "01:00:00:00"});
    const auto& base = fixture.cue;
    const auto& options = fixture.settings;
    check(base.validate().empty(), "base cue validation");
    const auto proposal = calculateSync(base, options);
    check(proposal.feasible && proposal.hits.size() == 3, asText(proposal.message));
    check(std::ranges::any_of(proposal.conductor, [](const auto& e) { return e.lane == Lane::meter && e.numerator == 3; }),
          "three-hit solution includes a meter edit");
    auto noMeter = options;
    noMeter.meters.clear();
    const auto impossible = calculateSync(base, noMeter);
    check(!impossible.feasible && impossible.hits.size() == 3
          && std::ranges::any_of(impossible.hits, [](const auto& hit) { return !hit.within; }),
          "meter restriction reports nearest candidate with the conflicting hit");
    noMeter = options;
    noMeter.locks.push_back({0, 12 * quarter, false, true});
    check(!calculateSync(base, noMeter).feasible, "meter lock prevents the required opening meter edit");

    auto lockedCue = base;
    lockedCue.events.push_back({lockedCue.allocateId(), Lane::tempo, quarter, 90, 4, 4, {}});
    lockedCue.events.push_back({lockedCue.allocateId(), Lane::tempo, 2 * quarter, 120, 4, 4, {}});
    lockedCue.sortEvents();
    auto tempoLock = options;
    tempoLock.minimum = 80;
    tempoLock.maximum = 150;
    tempoLock.locks = {{quarter, 2 * quarter, true, false}};
    tempoLock.hits = {{fixture.hits[0], 0.01, 2, BarBeat{1, 4}}};
    tempoLock.meters.clear();
    const auto tempoFit = calculateSync(lockedCue, tempoLock);
    check(tempoFit.feasible, asText(tempoFit.message));
    auto withLock = lockedCue;
    applySync(withLock, tempoFit);
    const TimeMap lockedBefore(lockedCue), lockedAfter(withLock);
    check(closeEnough(lockedBefore.secondsAt(2 * quarter) - lockedBefore.secondsAt(quarter),
               lockedAfter.secondsAt(2 * quarter) - lockedAfter.secondsAt(quarter))
          && std::abs(lockedAfter.secondsAt(quarter) - lockedBefore.secondsAt(quarter)) > 0.05,
          "solver modifies the unlocked tempo and preserves elapsed time inside the lock");

    History history(base);
    check(history.edit("Apply sync-point proposal", [&](Session& cue) { applySync(cue, proposal); }).empty(),
          "apply complete proposal as one valid history command");
    const auto fitted = history.session();
    const TimeMap fitMap(fitted);
    check(fitMap.barBeatAt(3 * quarter).bar == 2 && fitMap.barBeatAt(6 * quarter).bar == 3, "meter fit changes bar boundaries");
    for (const auto& hit : proposal.hits)
        check(closeEnough(fitted.picture->frameAt(fitMap.secondsAt(hit.tick)), hit.predictedFrame),
              "calculator results match the playback time map");
    check(history.undo() && history.session() == base && history.redo() && history.session() == fitted,
          "single undo and redo restore tempo and meter together");
    check(history.edit("Change opening tempo", [](Session& cue) { cue.events.front().bpm = 90; }).empty(),
          "edit the opening tempo");
    const auto& edited = history.session();
    const TimeMap editedMap(edited);
    check(!closeEnough(eventSeconds(*fitted.event(fixture.beatMarker), fitted, fitMap),
                eventSeconds(*edited.event(fixture.beatMarker), edited, editedMap)), "beat marker moves against picture");
    check(closeEnough(eventSeconds(*fitted.event(fixture.hits[0]), fitted, fitMap),
               eventSeconds(*edited.event(fixture.hits[0]), edited, editedMap))
          && eventTick(*edited.event(fixture.hits[0]), edited, editedMap)
              != eventTick(*fitted.event(fixture.hits[0]), fitted, fitMap), "frame marker retains picture while score position moves");

    auto saved = fitted;
    saved.selection = {SelectionKind::picture, 0};
    saved.picture->loop = FrameLoop{12, 72, true};
    saved.playhead = fitMap.tickAt(saved.picture->secondsAt(31));
    saved.playheadSeconds = saved.picture->secondsAt(31);
    const auto file = folder.getChildFile("Frame placement.sessiondaw");
    auto status = writeDocument(file, saved, DocumentKind::project);
    check(status.wasOk(), status.getErrorMessage());
    Session reopened;
    status = readDocument(file, reopened, DocumentKind::project);
    check(status.wasOk() && reopened == saved, "v3 picture, event anchors, precise playhead and loop round-trip");
    check(!orchestraTemplate(saved).picture && orchestraTemplate(saved).events.size() == 3,
          "orchestra templates start with a clean cue");

    auto v2 = JSON::parse(file.loadFileAsString());
    v2.getDynamicObject()->setProperty("version", 2);
    const auto old = folder.getChildFile("Legacy v2.sessiondaw");
    v2.getDynamicObject()->getProperty("selection").getDynamicObject()->setProperty("kind", 0);
    check(old.replaceWithText(JSON::toString(v2)), "write v2 fixture");
    status = readDocument(old, reopened, DocumentKind::project);
    check(status.wasOk() && !reopened.picture && !reopened.playheadSeconds
          && !reopened.event(fixture.hits[0])->frame, "v2 reads existing markers without frame anchors");
    std::cout << "PASS rational rates, timecode, picture documents, marker anchors, locks, per-hit results and atomic sync undo\n";
}

int framePixels(const Image& image)
{
    int value = 0;
    for (int bit = 0; bit < 8; ++bit)
        if (image.getPixelAt((2 * bit + 1) * image.getWidth() / 16, image.getHeight() / 2).getRed() > 127)
            value |= 1 << bit;
    return value;
}

PluginDescription scan(const File& instrument, const File& folder)
{
    const auto report = folder.getChildFile("instrument.xml");
    ChildProcess worker;
    check(worker.start({File::getSpecialLocation(File::currentExecutableFile).getFullPathName(), "--scan-vst3",
        instrument.getFullPathName(), report.getFullPathName()}, 0), "start fixture instrument scanner");
    check(worker.waitForProcessToFinish(15000) && worker.getExitCode() == 0, "scan fixture instrument");
    const auto xml = parseXML(report);
    PluginDescription result;
    check(xml && xml->getFirstChildElement() && result.loadFromXml(*xml->getFirstChildElement()),
          "read fixture instrument description");
    return result;
}

void verifyAudioFit(const File& instrument, const File& folder, Picture picture)
{
    FitFixture fixture(std::move(picture));
    const auto proposal = calculateSync(fixture.cue, fixture.settings);
    check(proposal.feasible, asText(proposal.message));
    auto& cue = fixture.cue;
    applySync(cue, proposal);
    const auto plugin = scan(instrument, folder);
    auto& track = cue.tracks.front();
    track.patches.push_back({Articulation::sustain, plugin.createXml()->toString().toStdString(),
        plugin.name.toStdString(), plugin.fileOrIdentifier.toStdString()});
    Region clip{cue.allocateId(), track.id, "Sync test tone", 0, 8 * quarter};
    for (const auto& hit : proposal.hits)
        clip.notes.push_back({cue.allocateId(), hit.tick, quarter / 16, 60, 90});
    cue.regions.push_back(clip);
    check(cue.validate().empty(), "valid metered cue with test notes on the computed hits");
    const TimeMap map(cue);
    const AudioSetup setup;
    InstrumentHost host;
    host.synchronise(cue, setup);
    host.request({track.id, Articulation::sustain}, true);
    host.service();
    check(host.voices().size() == 1, "fixture instrument ready");
    Playback render;
    render.prepare(cue, map, host.voices(), setup);
    render.setTransport(0, true);
    std::array<float, 256> left{}, right{};
    float* const output[]{left.data(), right.data()};
    std::vector<std::int64_t> onsets;
    std::int64_t silent = 10000, cursor = 0;
    const auto length = 4 * static_cast<int>(setup.rate);
    while (cursor < length) {
        render.render(output, 2, setup.block, setup.rate);
        for (int sample = 0; sample < setup.block; ++sample) {
            if (std::abs(left[static_cast<std::size_t>(sample)]) > 1.0e-4f) {
                if (silent > 500)
                    onsets.push_back(cursor + sample);
                silent = 0;
            } else {
                ++silent;
            }
        }
        cursor += setup.block;
    }

    check(onsets.size() == proposal.hits.size(), "one measured instrument onset per proposed hit");
    for (std::size_t i = 0; i < onsets.size(); ++i) {
        const auto& hit = proposal.hits[i];
        const auto measured = cue.picture->frameAt(static_cast<double>(onsets[i]) / setup.rate);
        check(closeEnough(measured, hit.predictedFrame, 0.003)
              && closeEnough(measured, static_cast<double>(hit.targetFrame), 0.08),
              "measured playback onset agrees with preview and frame tolerance");
    }

    // Wrap mid-callback and chase the hit exactly at loop in, even when the old
    // playback position was silent.
    const auto first = map.sampleAt(proposal.hits[0].tick, setup.rate);
    const auto second = map.sampleAt(proposal.hits[1].tick, setup.rate);
    render.setTransport((second - 117) / setup.rate, true, {first / setup.rate, second / setup.rate});
    render.render(output, 2, setup.block, setup.rate);
    const auto firstSignal = std::find_if(left.begin(), left.end(), [](auto value) { return std::abs(value) > 1.0e-4f; });
    check(std::distance(left.begin(), firstSignal) >= 117 && std::distance(left.begin(), firstSignal) <= 121,
          "audio loop wraps inside the callback and restarts the note at loop in");
    std::cout << "PASS measured VST3 onsets match all proposal hits and the in-block audio loop\n";
}
} // namespace

namespace daw {
void Workspace::verifyMilestone3(const File& clips, const File& instrument, const File& artifacts,
                                 bool requireSeekBudget)
{
    auto waitFrame = [&](Frame frame) {
        check(waitUntil([&] { return picturePreview.shownFrame() == frame || picturePreview.failure().isNotEmpty(); }),
              "timed out displaying frame " + String(frame));
        check(picturePreview.failure().isEmpty(), picturePreview.failure());
        check(picturePreview.shownImage().isValid() && framePixels(picturePreview.shownImage()) == frame,
              "decoded pixels match requested source frame " + String(frame));
    };
    const auto fixtureName = [](FrameRate rate) {
        return "frames-" + String(rate.numerator) + "-" + String(rate.denominator)
            + (rate == FrameRate{25, 1} ? ".mp4" : ".mov");
    };

    double slowestSeekP95 = 0;
    for (const auto rate : {FrameRate{24, 1}, FrameRate{25, 1}, FrameRate{24000, 1001}, FrameRate{30000, 1001}}) {
        replace(factoryOrchestra());
        inspectPicture(clips.getChildFile(fixtureName(rate)), false);
        check(waitUntil([&] { return session().picture.has_value() || statusLabel.getText().contains("FFmpeg"); }),
              "import through the desktop picture command");
        check(session().picture && session().picture->rate == rate && session().picture->frames == 120,
              "accept exact frame rate and length: " + statusLabel.getText());
        const auto originalCode = rate == FrameRate{30000, 1001} ? String("01:00:58;00") : String("01:00:00:00");
        check(asText(session().picture->startTimecode) == originalCode, "import embedded nonzero timecode");
        waitFrame(0);
        std::vector<double> timings;
        int nativeSeeks = 0;
        // Reload the decoder between measured seeks to measure random access
        // without frame-cache hits. The live UI loop services the notification.
        for (const Frame frame : {0, 58, 12, 119, 11, 60, 1, 118, 13, 57, 0, 119, 96, 49, 108, 25, 56, 82, 3, 67}) {
            picturePreview.setSource({});
            picturePreview.setSource(pictureSource);
            const auto start = Steady::now();
            seekFrame(frame);
            waitFrame(frame);
            timings.push_back(std::chrono::duration<double, std::milli>(picturePreview.shownAt() - start).count());
            if (picturePreview.shownUsingNativeDecoder())
                ++nativeSeeks;
        }
        std::ranges::sort(timings);
        const auto p95 = timings[18];
        std::cout << "PICTURE " << rate.numerator << "/" << rate.denominator
                  << " seeks=20 worst_frame_error=0 p95_ms=" << p95 << " native_seeks=" << nativeSeeks << std::endl;
        slowestSeekP95 = std::max(slowestSeekP95, p95);

        seekFrame(58);
        waitFrame(58);
        frameForward.onClick();
        waitFrame(59);
        frameForward.onClick();
        waitFrame(60);
        if (rate == FrameRate{30000, 1001})
            check(sourceCode.getButtonText() == "01:01:00;02", "preview shows the drop-frame boundary label");
        frameBack.onClick();
        waitFrame(59);
        pictureScrubber.setValue(92, sendNotificationSync);
        waitFrame(92);
        seekFrame(44);
        seekFrame(0);
        seekFrame(104);
        waitFrame(104);
        // Exercise ruler scrubbing and its transport-linked selection.
        const auto x = timeline.xFor(timing.tickAt(session().picture->secondsAt(27)));
        const auto y = 10;
        const auto now = Time::getCurrentTime();
        MouseEvent gesture(Desktop::getInstance().getMainMouseSource(), Point<float>(x, y),
                           ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, &timeline, &timeline,
                           now, Point<float>(x, y), now, 1, false);
        timeline.mouseDown(gesture);
        timeline.mouseUp(gesture);
        check(requestedFrame && std::abs(*requestedFrame - 27) <= 1, "ruler drag uses unsnapped picture time");
        waitFrame(*requestedFrame);

        edit("Set test loop", [](Session& cue) { cue.picture->loop = FrameLoop{20, 29, true}; });
        check(loopButton.isEnabled() && loopButton.getToggleState(), "transport shows the active picture loop");
        loopButton.onClick();
        check(!session().picture->loop->enabled && !loopButton.getToggleState(), "transport can disable the picture loop");
        loopButton.onClick();
        check(session().picture->loop->enabled && loopButton.getToggleState(), "transport can restore the picture loop");
        const auto loop = session().picture->playbackLoop();
        seekFrame(26);
        waitFrame(26);
        const auto initial = clock.read();
        transport.play(initial);
        std::set<Frame> traversed;
        for (int n = 1; n <= 16; ++n) {
            const auto elapsed = (n + 0.25) * rate.seconds(1);
            const auto now = ClockReading{initial.audioSeconds + elapsed, initial.wallSeconds + elapsed, initial.audioActive};
            const auto seconds = transport.update(now);
            const auto expected = static_cast<Frame>(20 + (6 + n) % 9);
            check(loop.enabled() && session().picture->displayedFrame(seconds) == expected, "shared transport loops using the rational rate");
            displayPosition(seconds, true, requestedFrame && expected < *requestedFrame);
            waitFrame(expected);
            traversed.insert(expected);
        }
        check(traversed.size() == 9, "all frames in the loop display correctly");
        transport.pause({initial.audioSeconds + 17 * rate.seconds(1), initial.wallSeconds + 17 * rate.seconds(1), initial.audioActive});
        seekFrame(27);
        playButton.onClick();
        check(waitUntil([&] {
            timerCallback();
            return requestedFrame && *requestedFrame >= 20 && *requestedFrame < 27
                && picturePreview.shownFrame() == requestedFrame;
        }), "playing the desktop transport updates decoded picture through the loop");
        playButton.onClick();
    }

    replace(factoryOrchestra());
    inspectPicture(clips.getChildFile("long-gop.mov"), false);
    check(waitUntil([&] { return session().picture.has_value(); }), "import long-GOP clip");
    seekFrame(108);
    waitFrame(108);
    check(session().picture->timecodeAt(48) == "00:00:00:00", "long-GOP source timecode wraps at midnight");
    replace(factoryOrchestra());
    inspectPicture(clips.getChildFile("shifted.mp4"), false);
    check(waitUntil([&] { return session().picture.has_value(); }), "import nonzero packet PTS with a rounded timebase");
    check(session().picture->rate == FrameRate{24000, 1001} && pictureSource->timestamps.front() > 0,
          "recover the rational cadence from rounded timestamps");
    seekFrame(108);
    waitFrame(108);
    PictureSource unsupported;
    const auto vfr = probePicture(clips.getChildFile("variable.mov"), unsupported);
    check(vfr.failed() && vfr.getErrorMessage().contains("constant"), "VFR is detected and rejected with conform guidance");

    replace(factoryOrchestra());
    const auto original = clips.getChildFile(fixtureName({24, 1}));
    inspectPicture(original, false);
    check(waitUntil([&] { return session().picture.has_value(); }), "import picture for multi-hit test");
    auto fixture = FitFixture(*session().picture);
    replace(fixture.cue);
    seekFrame(24);
    waitFrame(24);
    const auto before = session();
    const auto proposal = calculateSync(session(), fixture.settings);
    check(proposal.feasible, asText(proposal.message));
    syncButton.onClick();
    check(syncWindow && syncWindow->getContentComponent(), "open the desktop sync calculator");
    auto& calculator = *syncWindow->getContentComponent();
    auto set = [&](const String& title, const String& value) {
        auto* field = findControl<TextEditor>(calculator, [&](const auto& item) { return item.getTitle() == title; });
        check(field != nullptr, "find calculator field " + title);
        field->setText(value, true);
    };
    set("Minimum BPM", "119");
    set("Desired BPM", "120");
    set("Maximum BPM", "121");
    set("Allowed meter edits", "3/4");
    set("Locked regions (end exclusive)", "tempo 1.1 1.3");
    for (std::size_t i = 0; i < fixture.settings.hits.size(); ++i) {
        const auto& hit = fixture.settings.hits[i];
        const auto name = asText(session().event(hit.marker)->text);
        set("Tolerance in frames for " + name, "0.08");
        set("Optional target bar and beat for " + name, String(hit.target->bar) + "." + String(hit.target->beat));
        auto* priority = findControl<ComboBox>(calculator, [&](const auto& item) { return item.getTitle() == "Priority for " + name; });
        check(priority != nullptr, "find hit priority control");
        priority->setSelectedId(hit.priority, sendNotificationSync);
    }
    auto* preview = findControl<TextButton>(calculator, [](const auto& button) { return button.getButtonText() == "Preview Fit"; });
    auto* apply = findControl<TextButton>(calculator, [](const auto& button) { return button.getButtonText() == "Apply Proposal"; });
    check(preview && apply && !apply->isEnabled(), "applying requires a feasible preview");
    set("Allowed meter edits", "");
    MessageManager::getInstance()->runDispatchLoopUntil(15);
    preview->onClick();
    check(waitUntil([&] { return preview->isEnabled(); }) && !apply->isEnabled(),
          "infeasible desktop preview prevents application");
    const auto* report = findControl<TextEditor>(calculator, [](const auto& item) { return item.isReadOnly(); });
    check(report && (report->getText().contains("Outside tolerance") || report->getText().contains("Target beat unavailable")),
          "calculator identifies the missed hit in its preview: " + (report ? report->getText() : String{}));
    set("Allowed meter edits", "3/4");
    MessageManager::getInstance()->runDispatchLoopUntil(15);
    preview->onClick();
    check(waitUntil([&] { return apply->isEnabled(); }), "feasible desktop preview enables application");
    check(session().sameContent(before), "preview leaves the session conductor untouched");
    if (artifacts != File{}) {
        check(artifacts.createDirectory().wasOk(), "create picture acceptance artifact folder");
        const auto target = artifacts.getChildFile("sync-points.png");
        target.deleteFile();
        FileOutputStream stream(target);
        check(stream.openedOk() && PNGImageFormat().writeImageToStream(
            calculator.createComponentSnapshot(calculator.getLocalBounds()), stream), "capture the proposed tempo and meter");
    }
    apply->onClick();
    check(session().events != before.events, "apply fit through the desktop calculator");
    syncWindow->exitModalState(0);
    const auto fitted = session();
    for (const auto& hit : proposal.hits) {
        seek(hit.tick, true);
        check(closeEnough(session().picture->frameAt(timing.secondsAt(hit.tick)), hit.predictedFrame),
              "workspace playback map matches calculator");
        seekEvent(*session().event(hit.marker));
        waitFrame(hit.targetFrame);
    }
    undo(false);
    check(session().sameContent(before), "workspace undo restores conductor state");
    undo(true);
    check(session().sameContent(fitted), "workspace redo restores proposal");
    seekFrame(53);
    waitFrame(53);
    addPictureMarker();
    check(session().event(session().selection.id)->frame == 53, "desktop command pins a marker at shown frame");
    chooseSelection({SelectionKind::picture, 0});
    const auto project = clips.getChildFile("Sync Cue.sessiondaw");
    check(saveProject(project), "save picture project");
    const auto snapshotBefore = snapshot();
    replace(factoryOrchestra());
    check(openProject(project) && snapshot() == snapshotBefore, "reopen picture, frame-locked selection data and playhead");
    waitFrame(53);
    const auto renamed = clips.getChildFile("Relinked Picture.mov");
    check(original.moveFileTo(renamed), "simulate missing external picture");
    replace(factoryOrchestra());
    check(openProject(project) && !pictureSource && session().picture && session().picture->offset == 12,
          "missing picture keeps timing and anchors available");
    inspectPicture(renamed, true);
    check(waitUntil([&] { return pictureSource != nullptr; }), "relink moved picture");
    waitFrame(53);
    check(waitUntil([&] { return picturePreview.publishedThumbnails >= 2; }), "decode source-frame thumbnails after relink");
    check(session().picture->offset == 12 && session().picture->startTimecode == "01:00:00:00", "relink preserves placement and source labels");
    verifyAudioFit(instrument, clips, *session().picture);

    if (artifacts != File{}) {
        check(waitUntil([&] { return picturePreview.publishedThumbnails == 8; }), "capture the complete filmstrip");
        check(artifacts.createDirectory().wasOk(), "create picture acceptance artifact folder");
        auto capture = [&](Component& component, String name) {
            const auto png = artifacts.getChildFile(name);
            png.deleteFile();
            FileOutputStream stream(png);
            check(stream.openedOk() && PNGImageFormat().writeImageToStream(component.createComponentSnapshot(
                component.getLocalBounds()), stream), "write picture acceptance screenshot");
        };
        capture(*this, "arrange-picture.png");
    }
    std::cout << "PASS desktop import, seek, scrub, stepping, loops, anchors, reopen, relink and sync application\n";
    check(!requireSeekBudget || slowestSeekP95 <= 100,
          "100 ms p95 picture seek budget, measured " + String(slowestSeekP95, 2) + " ms");
}
} // namespace daw

int runMilestone3Tests(const juce::File& clips, const juce::File& instrument, const juce::File& artifacts,
                       bool requireSeekBudget)
{
    try {
        const juce::TemporaryFile scratch(".milestone-3");
        const auto folder = scratch.getFile();
        check(folder.createDirectory().wasOk(), "create model test directory");
        verifyModels(folder);
        if (clips != juce::File{}) {
            daw::Workspace workspace(folder, false);
            workspace.verifyMilestone3(clips, instrument, artifacts, requireSeekBudget);
        }
        folder.deleteRecursively();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Milestone 3 failure: " << error.what() << '\n';
        return 1;
    }
}
