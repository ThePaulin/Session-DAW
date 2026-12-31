#include "Workspace.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace daw;
using namespace juce;

void check(bool success, const char* problem)
{
    if (!success)
        throw std::runtime_error(problem);
}

void check(const Result& result)
{
    if (result.failed())
        throw std::runtime_error(result.getErrorMessage().toStdString());
}

void clockAndTiming()
{
    auto session = factoryOrchestra();
    session.events.push_back({session.allocateId(), Lane::tempo, 4 * quarter, 87.125, 4, 4, {}});
    session.events.push_back({session.allocateId(), Lane::meter, 4 * quarter, 120, 6, 8, {}});
    session.events.push_back({session.allocateId(), Lane::tempo, 7 * quarter, 135, 4, 4, {}});
    session.sortEvents();
    check(session.validate().empty(), "valid mixed tempo and meter map");
    const TimeMap map(session);
    check(map.secondsAt(4 * quarter) == 2.0, "first tempo boundary");
    const auto secondBoundary = 2.0 + 180.0 / 87.125;
    check(std::abs(map.secondsAt(7 * quarter) - secondBoundary) < 1e-12, "second tempo boundary");
    for (const auto tick : {quarter / 7, 4 * quarter - 1, 4 * quarter, 4 * quarter + 1,
                           7 * quarter - 1, 7 * quarter, 7 * quarter + quarter / 11, endOfTimeline}) {
        check(map.tickAt(map.secondsAt(tick)) == tick, "tempo integration round-trips musical ticks");
        for (const auto rate : {44100.0, 48000.0, 96000.0}) {
            const auto sample = map.sampleAt(tick, rate);
            const auto roundTrip = map.tickAtSample(sample, rate);
            check(std::abs(map.secondsAt(roundTrip) - static_cast<double>(sample) / rate) <= 1.0 / rate,
                  "sample conversion stays within one sample");
        }
    }
    check(map.barBeatAt(4 * quarter).bar == 2 && map.barBeatAt(4 * quarter).beat == 1, "meter boundary advances bar");
    check(map.barBeatAt(6 * quarter + quarter / 2).beat == 6, "compound meter beat division");
    check(map.barBeatAt(7 * quarter).bar == 3 && map.tickAtBarBeat(3, 1) == 7 * quarter,
          "compound bar length and inverse bar position");
    check(!map.tickAtBarBeat(2, 7), "out-of-range meter beat rejected");
    auto illegal = session;
    illegal.events.push_back({illegal.allocateId(), Lane::meter, 5 * quarter, 120, 3, 4, {}});
    illegal.sortEvents();
    check(!illegal.validate().empty(), "off-bar meter change rejected");

    Transport transport;
    transport.seek(2.0, {1.0, 10.0, true});
    transport.play({1.0, 10.0, true});
    check(transport.update({1.5, 19.0, true}) == 2.5, "audio callback clock takes precedence over wall time");
    transport.pause({1.75, 20.0, true});
    check(transport.update({2.0, 29.0, true}) == 2.75, "pause holds position");
    transport.play({2.0, 29.0, true});
    check(transport.update({2.0, 29.25, false}) == 3.0, "audio device loss switches to the continuous fallback");
    check(transport.update({2.0, 29.5, false}) == 3.25, "fallback advances with monotonic time");
    check(transport.update({4.0, 29.75, true}) == 3.5, "restarted audio device resumes without a clock jump");
    check(transport.update({4.5, 35.0, true}) == 4.0, "audio sample timing takes over again");
}

void documentsAndResources(const File& root)
{
    auto session = factoryOrchestra();
    const auto file = root.getChildFile("Opaque state.sessiondaw");
    const auto media = root.getChildFile("Missing picture.mov");
    const auto replacement = root.getChildFile("Replacement.mov");
    check(replacement.replaceWithText("Synthetic file for relink"), "create synthetic reference target");
    const auto id = session.allocateId();
    session.resources.push_back({id, 0, ResourceKind::media, "Picture", "picture-v1",
                                 media.getFullPathName().toStdString(), "AAB/Ym9keQ=="});
    session.resources.push_back({session.allocateId(), session.tracks.front().id, ResourceKind::plugin,
                                 "Sustain", "test-fixture", {}, "AAECA/8="});
#if JUCE_WINDOWS
    const std::string foreign = "/Volumes/Orchestra/Samples";
#else
    const std::string foreign = "Z:\\Orchestra\\Samples";
#endif
    session.resources.push_back({session.allocateId(), 0, ResourceKind::library, "Remote library", {}, foreign, {}});
    check(writeDocument(file, session, DocumentKind::project));
    Session opened;
    check(readDocument(file, opened, DocumentKind::project));
    check(opened == session, "versioned document round-trips all data");
    check(opened.resources.back().path == foreign && localResourceFile(opened.resources.back()) == File{}
          && resourceStatus(opened.resources.back()) == ResourceStatus::missing,
          "foreign absolute resource paths remain intact and are reported missing");
    check(resourceStatus(opened.resources[0]) == ResourceStatus::missing, "missing external resource persists as placeholder");
    check(resourceStatus(opened.resources[1]) == ResourceStatus::unassigned, "unassigned resource persists");
    History history(opened);
    check(history.edit("Relink", [&](Session& cue) {
        cue.resources.front().path = replacement.getFullPathName().toStdString();
    }).empty(), "resource relink succeeds");
    auto expected = history.session();
    check(resourceStatus(expected.resources.front()) == ResourceStatus::located, "relink recovers a located resource");
    check(expected.resources.front().identity == "picture-v1" && expected.resources.front().opaqueState == "AAB/Ym9keQ==",
          "relink preserves the identity and opaque state");
    check(history.undo() && resourceStatus(history.session().resources.front()) == ResourceStatus::missing,
          "relink undo restores the missing placeholder");
    check(history.redo(), "relink redo succeeds");
    check(writeDocument(file, expected, DocumentKind::project));
    check(readDocument(file, opened, DocumentKind::project));
    check(opened == expected, "atomic replacement updates existing files");
    const auto invalid = root.getChildFile("Future version.sessiondaw");
    auto json = JSON::parse(file);
    auto legacy = JSON::parse(file);
    auto* legacyDocument = legacy.getDynamicObject();
    legacyDocument->setProperty("version", 1);
    legacyDocument->getProperty("selection").getDynamicObject()->removeProperty("notes");
    for (const auto& track : *legacyDocument->getProperty("tracks").getArray())
        track.getDynamicObject()->removeProperty("patches");
    const auto legacyFile = root.getChildFile("Version 1.sessiondaw");
    check(legacyFile.replaceWithText(JSON::toString(legacy)), "create legacy document");
    check(readDocument(legacyFile, opened, DocumentKind::project));
    check(opened == expected, "version 1 projects migrate to empty notes, controllers and articulation slots");
    json.getDynamicObject()->setProperty("version", 999);
    check(invalid.replaceWithText(JSON::toString(json)), "create future-version fixture");
    check(readDocument(invalid, opened, DocumentKind::project).failed() && opened == expected,
          "unsupported file version leaves the current session unchanged");
    check(readDocument(file, opened, DocumentKind::orchestra).failed() && opened == expected,
          "project and template file kinds are distinct");
    auto broken = expected;
    broken.resources.clear();
    broken.playhead = -1;
    check(writeDocument(file, broken, DocumentKind::project).failed(), "invalid data is rejected before writing");
    check(readDocument(file, opened, DocumentKind::project));
    check(opened == expected, "rejected save leaves prior file intact");
}

void verifyLiveAudio()
{
    DeviceClock clock;
    AudioDeviceManager manager;
    check(manager.initialiseWithDefaultDevices(0, 2).isEmpty(), "open the default audio output device");
    manager.addAudioCallback(&clock);
    const auto start = clock.read();
    for (int attempt = 0; attempt < 40 && clock.read().audioSeconds - start.audioSeconds < 0.02; ++attempt)
        Thread::sleep(25);
    const auto after = clock.read();
    manager.removeAudioCallback(&clock);
    check(after.audioActive && after.audioSeconds - start.audioSeconds >= 0.02,
          "default audio output delivers real sample-clock callbacks");
    std::cout << "PASS live " << manager.getCurrentAudioDeviceType().toStdString() << " output sample clock\n";
}

} // namespace

namespace daw {
void verifyDeviceClock()
{
    DeviceClock device;
    device.reset(48000);
    std::array<float, 511> samples;
    samples.fill(1.0f);
    auto* channel = samples.data();
    device.audioDeviceIOCallbackWithContext(nullptr, 0, &channel, 1, 256, {});
    device.audioDeviceIOCallbackWithContext(nullptr, 0, &channel, 1, 511, {});
    const auto before = device.read();
    check(before.audioActive && std::abs(before.audioSeconds - 767.0 / 48000) < 1e-9,
          "sample clock accumulates variable callback lengths");
    check(std::ranges::all_of(samples, [](float sample) { return sample == 0; }), "empty cue outputs silence");
    device.audioDeviceStopped();
    check(!device.read().audioActive, "stopped audio device releases the sample clock");
    device.reset(44100);
    device.audioDeviceIOCallbackWithContext(nullptr, 0, &channel, 1, 441, {});
    check(std::abs(device.read().audioSeconds - before.audioSeconds - 0.01) < 1e-9,
          "sample counter remains continuous across device rate changes");
}
} // namespace daw

int runMilestoneTests(const juce::File& artifacts, bool liveAudio)
{
    try {
        juce::TemporaryFile scratch(".milestone-1");
        const auto root = scratch.getFile();
        check(root.createDirectory());
        clockAndTiming();
        daw::verifyDeviceClock();
        if (liveAudio)
            verifyLiveAudio();
        std::cout << "PASS tempo, meter, sample conversion and transport\n";
        documentsAndResources(root);
        std::cout << "PASS versioned files, atomic replacement and external resources\n";
        daw::Workspace workspace(root.getChildFile("AppData"), false);
        workspace.verifyInterface(artifacts);
        std::cout << "PASS Arrange, all four conductor views, reopen, undo/redo and templates\n";
        return 0;
    } catch (const std::exception& problem) {
        std::cerr << "Milestone 1 verification failed: " << problem.what() << '\n';
        return 1;
    }
}
