#include "Workspace.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace daw {
using namespace juce;

namespace {
void check(bool success, const String& message)
{
    if (!success)
        throw std::runtime_error(message.toStdString());
}

PluginDescription scanBundle(const File& bundle, const File& directory, bool instrument)
{
    const TemporaryFile temporary(directory.getChildFile("vst-scan.xml"));
    ChildProcess child;
    const auto binary = File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
    check(bundle.exists() && child.start({binary, instrument ? "--scan-vst3" : "--scan-vst3-effects",
        bundle.getFullPathName(), temporary.getFile().getFullPathName()}, 0), "launch scanner for " + bundle.getFileName());
    check(child.waitForProcessToFinish(20000) && child.getExitCode() == 0, "finish VST3 scan for " + bundle.getFileName());
    const auto xml = parseXML(temporary.getFile());
    PluginDescription description;
    check(xml && xml->getFirstChildElement() && description.loadFromXml(*xml->getFirstChildElement()),
          "read VST3 description for " + bundle.getFileName());
    return description;
}

AudioProcessorParameter* parameter(EffectVoice& voice, String name)
{
    for (auto* item : voice.plugin->getParameters())
        if (item->getName(80).containsIgnoreCase(name) && !item->getName(80).containsIgnoreCase("bypass"))
            return item;
    return nullptr;
}

AudioProcessorParameter* continuousParameter(EffectVoice& voice, std::initializer_list<const char*> names)
{
    for (const auto* name : names)
        if (auto* item = parameter(voice, name); item && item->getNumSteps() > 100)
            return item;
    for (auto* item : voice.plugin->getParameters())
        if (item->isAutomatable() && item->getNumSteps() > 100)
            return item;
    return nullptr;
}

std::string saveEffectState(EffectVoice& voice)
{
    MemoryBlock blob;
    voice.plugin->getStateInformation(blob);
    check(blob.getSize() != 0, "get opaque VST3 state");
    return blob.toBase64Encoding().toStdString();
}

void writeTone(const File& path)
{
    WavAudioFormat format;
    path.deleteFile();
    std::unique_ptr<OutputStream> stream = path.createOutputStream();
    const auto settings = AudioFormatWriterOptions().withSampleRate(44100).withNumChannels(1).withBitsPerSample(24);
    auto writer = format.createWriterFor(stream, settings);
    check(writer != nullptr, "create occupied-room test WAV");
    AudioBuffer<float> tone(1, 19711);
    uint32_t random = 8214;
    float filtered = 0;
    for (int sample = 0; sample < tone.getNumSamples(); ++sample) {
        random = random * 1664525u + 1013904223u;
        const auto noise = static_cast<float>(random >> 8) / 8388608.0f - 1.0f;
        filtered = filtered * 0.95f + noise * 0.05f;
        tone.setSample(0, sample, filtered * 0.65f);
    }
    check(writer->writeFromAudioSampleBuffer(tone, 0, tone.getNumSamples()), "write occupied-room noise");
}

struct Rendered {
    std::vector<float> left, right;
    int held{};
    StereoPeak peaks(int start, int end) const
    {
        StereoPeak peaks;
        for (auto i = start; i < end; ++i) {
            peaks.left = std::max(peaks.left, std::abs(left.at(static_cast<std::size_t>(i))));
            peaks.right = std::max(peaks.right, std::abs(right.at(static_cast<std::size_t>(i))));
        }
        return peaks;
    }
    int attack(int start, int end) const
    {
        // The fixture starts each test tone at phase zero. The sharp change in
        // slope finds the new note above a decaying reverb tail.
        int index = -1;
        float strongest = 0.00008f;
        for (auto i = start; i < end; ++i) {
            const auto sample = static_cast<std::size_t>(i);
            const auto edge = [sample](const std::vector<float>& channel) {
                return std::abs(channel.at(sample) - 2 * channel.at(sample - 1) + channel.at(sample - 2));
            };
            if (const auto change = std::max(edge(left), edge(right)); change > strongest) {
                strongest = change;
                index = i;
            }
        }
        return index;
    }
};

void writeCapture(const File& folder, const String& title, Workspace& workspace)
{
    const auto file = folder.getChildFile(title + ".png");
    file.deleteFile();
    auto stream = file.createOutputStream();
    check(stream && PNGImageFormat().writeImageToStream(workspace.createComponentSnapshot(workspace.getLocalBounds()), *stream),
          "write " + title);
}
} // namespace

void Workspace::verifyMilestone6(const File& fixture, const File& gain, const File& artifacts,
                                 const File& picture, const File& reverb, const File& additionalEffect)
{
    check(artifacts.createDirectory().wasOk(), "create mix verification folder");
    const auto instrument = scanBundle(fixture, artifacts, true);
    const auto gainPlugin = scanBundle(gain, artifacts, false);
    const auto roomWave = artifacts.getChildFile("Room presence.wav");
    writeTone(roomWave);

    auto cue = factoryOrchestra();
    const auto strings = std::ranges::find(cue.tracks, std::string("Strings"), &Track::section);
    const auto brass = std::ranges::find(cue.tracks, std::string("Brass"), &Track::section);
    const auto first = strings->id;
    const auto second = std::next(strings)->id;
    const auto horn = brass->id;
    const MixTarget violin{MixKind::instrument, first}, stringsBus{MixKind::section, 0, "Strings"};
    const MixTarget room{MixKind::room}, master{MixKind::master};
    auto putNote = [&](Track& track, Tick time, int pitch) {
        track.patches.push_back({Articulation::sustain, instrument.createXml()->toString().toStdString(),
            instrument.name.toStdString(), instrument.fileOrIdentifier.toStdString()});
        Region clip{cue.allocateId(), track.id, track.name + " hit", 0, 8 * quarter};
        clip.notes.push_back({cue.allocateId(), time, quarter / 8, pitch, 90});
        cue.regions.push_back(clip);
        return std::pair{clip.id, clip.notes.front().id};
    };
    const auto [clipId, noteId] = putNote(*strings, quarter, 72);
    putNote(*std::next(strings), 2 * quarter, 67);
    putNote(*brass, 3 * quarter, 60);
    cue.selection = {SelectionKind::region, clipId};
    cue.noteSelection = {noteId};
    cue.mix.stageEnabled = false;
    const auto tempo = std::ranges::find(cue.events, Lane::tempo, &Event::lane);
    tempo->bpm = 120;
    cue.events.push_back({cue.allocateId(), Lane::marker, quarter, 120, 4, 4, "Gate opens"});
    cue.events.push_back({cue.allocateId(), Lane::marker, 2 * quarter, 120, 4, 4, "Reverse angle"});
    cue.events.push_back({cue.allocateId(), Lane::marker, 3 * quarter, 120, 4, 4, "Beacon"});
    cue.sortEvents();
    replace(std::move(cue), {}, "Night Crossing");
    auto pump = [&] {
        for (int i = 0; i < 22; ++i)
            timerCallback();
    };
    pump();
    check(instruments.voices().size() == 3, "three instruments ready through the cue host");
    if (picture != File{}) {
        inspectPicture(picture, false);
        for (int tries = 0; tries < 120 && !session().picture; ++tries)
            MessageManager::getInstance()->runDispatchLoopUntil(25);
        check(session().picture && session().picture->rate == FrameRate{24, 1} && session().picture->frames > 40,
              "import a 24 fps test picture with nonzero source timecode");
    } else {
        check(edit("Set picture timing", [&](Session& state) {
            state.picture = Picture{artifacts.getChildFile("Night Crossing.mov").getFullPathName().toStdString(),
                                    {24, 1}, 120, "01:18:24:00", 0};
        }), "set synthetic picture timing");
    }
    check(edit("Pin frame hits", [&](Session& state) {
        for (auto& event : state.events)
            if (event.lane == Lane::marker)
                event.frame = static_cast<Frame>(event.tick / quarter) * 12;
    }), "pin the three picture markers");
    chooseSelection({SelectionKind::region, clipId});
    chooseNotes({noteId});

    const auto rate = static_cast<int>(audioSetup.rate);
    auto render = [&](double start, int frames, bool playing = true, TimeLoop loop = {}, const EffectHost* host = nullptr) {
        Playback output;
        output.prepare(session(), timing, instruments.voices(), audioSetup, host ? host : &effects, roomTone);
        output.setTransport(start, playing, loop);
        Rendered proof{std::vector<float>(static_cast<std::size_t>(frames)),
                       std::vector<float>(static_cast<std::size_t>(frames))};
        for (int offset = 0; offset < frames;) {
            float* const channels[]{proof.left.data() + offset, proof.right.data() + offset};
            const auto count = std::min(audioSetup.block, frames - offset);
            proof.held += count - output.render(channels, 2, count, rate);
            offset += count;
        }
        output.setTransport(start, false);
        std::array<float, 1> sample{};
        float* const flush[]{sample.data()};
        output.render(flush, 1, 1, rate);
        return proof;
    };

    const auto dry = render(0.5, 3200).peaks(0, 3200);
    check(dry.left > 0.1f && std::abs(dry.left - dry.right) < 0.0001f, "neutral instrument sounds in both channels");
    changeView(Timeline::View::space);
    const auto dragStage = [&](int mode, StagePoint from, StagePoint to) {
        auto& stage = timeline.stage;
        stage.placementMode(mode);
        const auto origin = stage.placementPoint(from);
        const auto target = stage.placementPoint(to);
        const auto event = [&](Point<float> position, bool dragged) {
            return MouseEvent(Desktop::getInstance().getMainMouseSource(), position, ModifierKeys::leftButtonModifier,
                              0, 0, 0, 0, 0, &stage, &stage, Time::getCurrentTime(), origin, Time::getCurrentTime(), 1, dragged);
        };
        stage.mouseDown(event(origin, false));
        stage.mouseDrag(event(target, true));
        stage.mouseUp(event(target, true));
    };
    dragStage(1, session().stagePosition(first), {0.73, 0.33});
    check(session().track(first)->stage && session().stagePosition(first).x > 0.65
        && session().selection == Selection{SelectionKind::region, clipId} && session().noteSelection == std::vector<Id>{noteId},
        "moving the selected instrument preserves the region and note selection");
    const auto moved = render(0.5, 3200).peaks(0, 3200);
    check(moved.right > moved.left * 2, "moving Violin I to stage right shifts audible stereo placement");
    const auto firstBefore = session().stagePosition(first);
    const auto secondBefore = session().stagePosition(second);
    const auto centre = session().sectionPosition("Strings");
    dragStage(2, centre, {centre.x - 0.55, centre.depth + 0.18});
    const auto firstAfter = session().stagePosition(first);
    const auto secondAfter = session().stagePosition(second);
    const auto translation = firstAfter.x - firstBefore.x;
    check(translation < -0.18 && std::abs(translation - (secondAfter.x - secondBefore.x)) < 1e-7
        && std::abs((firstAfter.depth - firstBefore.depth) - (secondAfter.depth - secondBefore.depth)) < 1e-7,
        "section drag translates member positions together");
    const auto sectionMoved = render(0.5, 3200).peaks(0, 3200);
    check(sectionMoved.left / sectionMoved.right > moved.left / moved.right * 1.3f,
          "the section change shifts the first member's audible pan");
    undo(false);
    check(session().stagePosition(first) == firstBefore, "one undo restores the section");
    undo(true);
    check(session().stagePosition(first) == firstAfter, "redo restores the section move");
    dragStage(3, session().mix.microphones[1], {0.19, 0.12});
    check(session().mix.microphones[1].x > 0.1, "Decca centre can be moved");
    const auto micMoved = render(0.5, 3200).peaks(0, 3200);
    check(micMoved.left / micMoved.right > sectionMoved.left / sectionMoved.right,
          "moving Decca centre changes the stereo perspective");

    check(edit("Set scoring stage sound", [&](Session& state) {
        state.mix.acoustics.wet = 0.65;
        state.mix.acoustics.decay = 2.7;
        state.mix.acoustics.tonePath = roomWave.getFullPathName().toStdString();
        state.mix.acoustics.toneLevel = -20;
        state.mix.acoustics.continuous = true;
        state.mix.acoustics.toneMuted = true;
    }), "set independent room tone and acoustic settings");
    check(roomTone != nullptr && roomToneError.isEmpty(), "load and resample authorized room-tone fixture");
    const auto hall = render(0.5, 15000);
    check(hall.peaks(6000, 12500).left > 0.00025f, "dry note leaves a room tail while room tone is muted");
    check(edit("Mute Violin I send", [&](Session& state) {
        std::ranges::find(state.tracks, first, &Track::id)->roomSend = 0;
    }), "edit the individual room send");
    check(render(0.5, 15000).peaks(6000, 12500).left == 0.0f, "the first track's zero send removes its room tail");
    undo(false);
    check(edit("Unmute occupied-room sound", [&](Session& state) { state.mix.acoustics.toneMuted = false; }), "unmute room tone");
    const auto idleTone = render(0, rate + 350, false);
    check(idleTone.peaks(0, rate).left > 0.0017f, "room tone loops and can sound while stopped");
    check(edit("Mute room sound", [&](Session& state) { state.mix.acoustics.toneMuted = true; }), "mute room layer");
    check(render(0, 4096, false).peaks(0, 4096).left == 0.0f, "room-tone mute silences the idle layer");
    check(render(0.5, 15000).peaks(6000, 12500).left > 0.00025f, "room tone mute leaves reverb audible");
    std::cout << "PASS instrument, section and Decca placement change stereo output; independent occupied-room loop and sends\n";

    changeView(Timeline::View::arrange);
    timeline.revealTrack(horn);
    const auto toggleWithoutPicking = [&](Id track, bool solo) {
        const auto button = timeline.trackMixButton(track, solo);
        check(button.getY() >= timeline.globalHeight() && button.getBottom() < timeline.getHeight(),
              "Arrange track mixer button is visible and below Global Tracks");
        const auto at = button.getCentre().toFloat();
        const auto now = Time::getCurrentTime();
        const auto mouse = MouseEvent(Desktop::getInstance().getMainMouseSource(), at, ModifierKeys::leftButtonModifier,
                                      0, 0, 0, 0, 0, &timeline, &timeline, now, at, now, 1, false);
        timeline.mouseDown(mouse);
        timeline.mouseUp(mouse);
    };
    toggleWithoutPicking(horn, true);
    check(session().track(horn)->mix.solo && render(0.5, 3200).peaks(0, 3200).left == 0.0f
        && render(1.5, 3200).peaks(0, 3200).right > 0.01f,
        "Arrange solo routes only the selected mix channel");
    toggleWithoutPicking(horn, true);
    toggleWithoutPicking(horn, false);
    check(session().track(horn)->mix.mute && render(1.5, 3200).peaks(0, 3200).right == 0.0f,
          "Arrange mute changes audio");
    toggleWithoutPicking(horn, false);
    changeView(Timeline::View::space);

    auto add = [&](const MixTarget& target, const PluginDescription& effect) {
        assignEffect(target, effect, 0);
        pump();
        const auto& slot = session().channel(target)->effects.back();
        check(effects.voice(slot.id) != nullptr, asText(slot.name) + " ready: " + effects.status(slot.id));
        return slot.id;
    };
    auto settings = [&](const MixTarget& path, Id id, const auto& set) {
        auto voice = effects.voice(id);
        check(voice != nullptr, "edit settings of a loaded effect");
        set(*voice);
        // The device keeps running while stopped. Process the VST3 parameter
        // changes before asking the component to serialize its state.
        render(0, audioSetup.block, false);
        const auto blob = saveEffectState(*voice);
        changeChannel(path, "Set acceptance plug-in parameters", [id, blob](MixChannel& channel) {
            const auto slot = std::ranges::find(channel.effects, id, &EffectSlot::id);
            slot->state = blob;
        });
        pump();
    };
    auto control = [&](EffectVoice& voice, const String& name, float value) {
        const auto item = parameter(voice, name);
        check(item != nullptr, "expected effect parameter " + name);
        item->setValueNotifyingHost(value);
    };
    const auto delayed = add(violin, gainPlugin);
    settings(violin, delayed, [&](EffectVoice& voice) { control(voice, "Level", 0.55f); control(voice, "Latency Test", 1); });
    const auto square = add(violin, gainPlugin);
    settings(violin, square, [&](EffectVoice& voice) { control(voice, "Level", 0.85f); control(voice, "Square Curve", 1); });
    const auto familyGain = add(stringsBus, gainPlugin);
    settings(stringsBus, familyGain, [&](EffectVoice& voice) { control(voice, "Level", 0.83f); });
    const auto masterGain = add(master, gainPlugin);
    openEffectEditor(master, masterGain);
    check(effectEditor != nullptr, "open the effect editor from the desktop host");
    control(*effects.voice(masterGain), "Level", 0.93f);
    render(0, audioSetup.block, false);
    closeEffectEditor(true);
    check(!session().channel(master)->effects.front().state.empty(), "closing the VST3 editor saves its state");
    check(edit("Set mixer levels", [&](Session& state) {
        state.editChannel(stringsBus)->level = -2.0;
        state.editChannel(master)->level = -1.5;
        state.editChannel(room)->level = -4.0;
        state.mix.acoustics.wet = 0;
    }), "set channel, section and master faders");
    check(playback.latency() == 3073, "host reads 3073 samples of VST3 latency");
    const int preroll = playback.latency();
    const auto gainThenCurve = render(0.5, preroll + 2600).peaks(preroll, preroll + 2600).right;
    changeChannel(violin, "Reorder effects", [](MixChannel& channel) { std::swap(channel.effects[0], channel.effects[1]); });
    const auto curveThenGain = render(0.5, preroll + 2600).peaks(preroll, preroll + 2600).right;
    check(curveThenGain > gainThenCurve * 1.45f, "ordered inserts produce different measured gain when moved");
    undo(false);
    check(session().channel(violin)->effects.front().id == delayed, "undo restores slot order");
    changeChannel(violin, "Bypass curve", [square](MixChannel& channel) {
        std::ranges::find(channel.effects, square, &EffectSlot::id)->bypass = true;
    });
    check(render(0.5, preroll + 2600).peaks(preroll, preroll + 2600).right > gainThenCurve * 2,
          "bypass routes the unprocessed signal without changing total latency");
    const auto engaged = render(0.5, preroll + 2600).peaks(preroll, preroll + 2600).right;
    changeChannel(violin, "Bypass the delayed insert", [delayed](MixChannel& channel) {
        std::ranges::find(channel.effects, delayed, &EffectSlot::id)->bypass = true;
    });
    const auto bypassed = render(0.5, preroll + 2600);
    check(bypassed.held == preroll && bypassed.attack(preroll, preroll + 32) >= preroll
          && bypassed.peaks(preroll, preroll + 2600).right > engaged * 1.5f,
          "delay-reporting insert bypass retains alignment and passes the original amplitude");
    undo(false);

    struct Recall { int index{-1}; String name; float value{}; };
    const auto adjust = [&](EffectVoice& voice, std::initializer_list<const char*> names, float value) {
        auto* item = continuousParameter(voice, names);
        check(item != nullptr, "find an editable continuous parameter on " + voice.plugin->getName());
        const auto previous = item->getValue();
        item->setValueNotifyingHost(std::abs(previous - value) < 0.025f ? value - 0.18f : value);
        check(std::abs(previous - item->getValue()) > 0.01f, "set a non-default plug-in parameter");
        return Recall{item->getParameterIndex(), item->getName(80), item->getValue()};
    };
    const auto verifyRecall = [&](Id id, const Recall& change) {
        const auto voice = effects.voice(id);
        const auto& parameters = voice->plugin->getParameters();
        check(change.index >= 0 && change.index < parameters.size()
              && std::abs(parameters[change.index]->getValue() - change.value) < 0.002f,
              "recall non-default " + change.name + " in " + voice->plugin->getName());
        std::cout << "Recalled " << voice->plugin->getName() << " / " << change.name << '\n';
    };
    Id reverbId = 0;
    Recall roomRecall, masterRecall;
    if (reverb != File{}) {
        reverbId = add(room, scanBundle(reverb, artifacts, false));
        settings(room, reverbId, [&](EffectVoice& voice) {
            if (const auto dryGain = parameter(voice, "dry"))
                dryGain->setValueNotifyingHost(0.0f);
            roomRecall = adjust(voice, {"wet", "mix", "decay"}, 0.86f);
        });
        check(edit("Use the external room return", [&](Session& state) {
            state.mix.acoustics.model = RoomModel::external;
            state.mix.acoustics.wet = 0.62;
        }), "send instruments to a third-party room return");
        const auto withReverb = render(0.5, preroll + 16000);
        check(withReverb.peaks(preroll + 6000, preroll + 12500).left > 0.00015f, "third-party reverb has an audible tail");
        std::cout << "PASS " << effects.voice(reverbId)->plugin->getName() << " processes the room return\n";
    }
    Id extraId = 0;
    if (additionalEffect != File{}) {
        extraId = add(master, scanBundle(additionalEffect, artifacts, false));
        settings(master, extraId, [&](EffectVoice& voice) {
            masterRecall = adjust(voice, {"output gain", "output volume", "input gain", "mix"}, 0.57f);
        });
        std::cout << "PASS " << effects.voice(extraId)->plugin->getName() << " loads on the master\n";
    }

    const auto latency = playback.latency();
    EffectHost timingEffects;
    timingEffects.synchronise(session(), audioSetup);
    for (int i = 0; i < 22; ++i)
        timingEffects.service();
    const auto played = render(0, latency + 2 * rate, true, {}, &timingEffects);
    check(played.held == latency && played.peaks(0, latency).left == 0.0f, "transport clock holds during compensation pre-roll");
    for (int beat = 1; beat <= 3; ++beat) {
        const auto expected = beat * rate / 2;
        const auto index = played.attack(latency + expected - 420, latency + expected + 421);
        const auto measured = session().picture->frameAt(double(index - latency) / rate);
        check(index >= 0 && std::abs(measured - beat * 12.0) <= 0.08,
              "compensated audio hit stays within 0.08 picture frames at hit " + String(beat)
                  + " (detected sample " + String(index) + ", expected " + String(latency + expected) + ")");
        std::cout << "Hit " << beat << " error " << std::abs(measured - beat * 12.0) << " frame\n";
    }
    const auto looped = render(1.5 - 117.0 / rate, latency + 512, true, {0.5, 1.5});
    const auto loopOnset = looped.attack(latency + 100, latency + 160);
    check(loopOnset >= latency + 117 && loopOnset < latency + 127, "latency compensation survives an in-block picture loop");

    if (reverbId && extraId) {
        const auto priorReverb = effects.voice(reverbId);
        const auto priorEffect = effects.voice(extraId);
        const auto path = artifacts.getChildFile("Night Crossing.sessiondaw");
        const auto before = snapshot();
        check(saveProject(path) && openProject(path), "save and reopen the Space cue");
        pump();
        check(session().tracks == before.tracks && session().mix == before.mix
              && session().selection == before.selection && session().noteSelection == before.noteSelection,
              "reopen positions, levels, ordered effects, bypass and opaque state");
        check(effects.voice(reverbId) && effects.voice(reverbId) != priorReverb
              && effects.voice(extraId) && effects.voice(extraId) != priorEffect,
              "reopen restores new instances of both third-party effects");
        verifyRecall(reverbId, roomRecall);
        verifyRecall(extraId, masterRecall);
    }

    const auto saveFile = artifacts.getChildFile("Night Crossing.sessiondaw");
    const auto expectedTrackMix = session().channel(violin)->effects;
    check(saveProject(saveFile) && openProject(saveFile), "save and reopen v6 cue");
    pump();
    check(session().channel(violin)->effects == expectedTrackMix && playback.latency() == latency
          && session().channel(stringsBus)->level == -2.0 && session().track(first)->stage.has_value(),
          "fixture inserts, bypass, latency, levels and placement recall");
    const auto orchestra = orchestraTemplate(session());
    check(orchestra.validate().empty() && orchestra.channel(violin)->effects == expectedTrackMix
        && orchestra.stagePosition(first) == session().stagePosition(first) && orchestra.mix.acoustics.tonePath.empty(),
        "orchestra templates keep mix settings and start with an empty cue media reference");
    const auto reopened = render(0, 2 * rate + latency);
    const auto peak = reopened.peaks(latency + rate / 2, latency + rate / 2 + 2500).right;
    check(peak > 0.005f && std::abs(peak - played.peaks(latency + rate / 2, latency + rate / 2 + 2500).right) < 0.025f,
          "the recalled processing produces the same first hit");

    // Missing inserts retain their slot and opaque state, letting the remaining chain play.
    auto absent = session();
    auto& missing = absent.editChannel(violin)->effects.front();
    missing.path = artifacts.getChildFile("missing.vst3").getFullPathName().toStdString();
    const auto missingState = missing.state;
    EffectHost offline;
    offline.synchronise(absent, audioSetup);
    for (int i = 0; i < 16; ++i)
        offline.service();
    check(!offline.voice(missing.id) && offline.status(missing.id).contains("Missing")
          && absent.channel(violin)->effects.front().state == missingState,
          "missing effect leaves recoverable state and reports how to relink");

    var versionFive;
    check(JSON::parse(saveFile.loadFileAsString(), versionFive).wasOk(), "read serialized cue for compatibility check");
    versionFive.getDynamicObject()->setProperty("version", 5);
    versionFive.getDynamicObject()->removeProperty("mix");
    const auto legacy = artifacts.getChildFile("v5-compatibility.sessiondaw");
    check(legacy.replaceWithText(JSON::toString(versionFive)), "write v5 compatibility sample");
    Session older;
    check(readDocument(legacy, older, DocumentKind::project).wasOk() && !older.mix.stageEnabled
          && older.channel(violin)->effects.empty(), "earlier cues keep a neutral mix and open with no inserts");

    chooseSelection({SelectionKind::region, clipId});
    chooseNotes({noteId});
    seek(quarter, true);
    const auto selection = session().selection;
    const auto selectedNotes = session().noteSelection;
    const auto frame = requestedFrame;
    const auto tick = displayedTick;
    for (const auto tab : {Timeline::View::arrange, Timeline::View::space, Timeline::View::edit, Timeline::View::score, Timeline::View::space}) {
        changeView(tab);
        check(timeline.laneBounds(Lane::marker).getHeight() > 0 && timeline.laneBounds(Lane::key).getHeight() > 0
              && timeline.videoLaneBounds().getHeight() > 0 && displayedTick == tick
              && session().selection == selection && session().noteSelection == selectedNotes && requestedFrame == frame,
              "global lanes, shared playhead, picture and note selection survive view switches");
    }
    if (picture != File{}) {
        for (int i = 0; i < 120 && picturePreview.shownFrame() != frame; ++i)
            MessageManager::getInstance()->runDispatchLoopUntil(25);
        check(frame && picturePreview.shownFrame() == frame && picturePreview.shownImage().isValid(),
              "verify decoded picture at the shared frame after switching views");
    }
    // Use the same device-clock callback as the desktop, with a controlled block size.
    clock.engine = &playback;
    clock.reset(rate);
    hadAudio = true;
    playPause();
    std::array<float, 256> left{}, right{};
    float* const output[]{left.data(), right.data()};
    for (int block = 0; block < 46; ++block)
        clock.audioDeviceIOCallbackWithContext(nullptr, 0, output, 2, 256, {});
    timerCallback();
    const auto audible = 0.5 + (46 * 256 - latency) / double(rate);
    check(std::abs(timing.secondsAt(displayedTick) - audible) < 0.00002
          && requestedFrame == session().picture->displayedFrame(audible),
          "workspace picture and timeline follow compensated audio-device time during playback");
    changeView(Timeline::View::arrange);
    check(playButton.getToggleState() && transport.isPlaying() && session().selection == selection,
          "playing state and selection cross from Space to Arrange");
    playPause();
    clock.audioDeviceStopped();
    clock.engine = nullptr;
    std::cout << "PASS ordered inserts, compensation at " << latency << " samples, save and reopen, and shared desktop transport\n";

    for (const int width : {1280, 960}) {
        setSize(width, width == 1280 ? 800 : 650);
        const auto size = width == 1280 ? "normal" : "minimum";
        changeView(Timeline::View::arrange);
        chooseSelection({SelectionKind::region, clipId});
        timeline.revealTrack(second);
        seek(quarter, true);
        timeline.toggleMix(first, true);
        timeline.toggleMix(second, false);
        writeCapture(artifacts, String("arrange-") + size, *this);
        timeline.toggleMix(first, true);
        timeline.toggleMix(second, false);
        changeView(Timeline::View::space);
        timeline.stage.placementMode(1);
        const auto at = timeline.stage.placementPoint(session().stagePosition(first));
        auto& stage = timeline.stage;
        stage.reviewAcoustics();
        const auto click = MouseEvent(Desktop::getInstance().getMainMouseSource(), at, ModifierKeys::leftButtonModifier,
                                      0, 0, 0, 0, 0, &stage, &stage, Time::getCurrentTime(), at, Time::getCurrentTime(), 1, false);
        stage.mouseDown(click);
        stage.mouseUp(click);
        writeCapture(artifacts, String("space-") + size, *this);
        stage.reviewRoom();
        stage.placementMode(2);
        writeCapture(artifacts, String("space-room-") + size, *this);
    }
}
} // namespace daw

int runMilestone6Tests(const juce::File& fixture, const juce::File& gain, const juce::File& artifacts,
                       const juce::File& picture, const juce::File& reverb, const juce::File& effect)
{
    const juce::TemporaryFile scratch(".milestone6");
    auto folder = artifacts;
    if (folder == juce::File{})
        folder = scratch.getFile();
    try {
        daw::Workspace workspace(folder.getChildFile("preferences"), false);
        workspace.verifyMilestone6(fixture, gain, folder, picture, reverb, effect);
        if (artifacts == juce::File{})
            folder.deleteRecursively();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL Milestone 6: " << error.what() << '\n';
        if (artifacts == juce::File{})
            folder.deleteRecursively();
        return 1;
    }
}
