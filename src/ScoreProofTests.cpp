#include "Playback.h"
#include "Project.h"
#include "ScoreProofTests.h"
#include "Timeline.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <stdexcept>
#include <tuple>

namespace daw {
using namespace juce;

namespace {
void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

using NoteMessage = std::tuple<int64, int, int>;

class MidiProbe final : public AudioPluginInstance {
public:
    MidiProbe() : AudioPluginInstance(BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true))
    {
        messages.reserve(64);
    }

    const String getName() const override { return "Score timing probe"; }
    void fillInPluginDescription(PluginDescription&) const override {}
    void prepareToPlay(double, int) override { cursor = 0; }
    void releaseResources() override {}
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    bool hasEditor() const override { return false; }
    AudioProcessorEditor* createEditor() override { return nullptr; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    void getStateInformation(MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

    void processBlock(AudioBuffer<float>& audio, MidiBuffer& midi) override
    {
        for (const auto event : midi) {
            const auto message = event.getMessage();
            if (message.isNoteOnOrOff())
                messages.emplace_back(cursor + event.samplePosition, message.getNoteNumber(),
                                      message.isNoteOn() ? message.getVelocity() : 0);
        }
        cursor += audio.getNumSamples();
    }

    std::vector<NoteMessage> messages;
private:
    int64 cursor{};
};

std::vector<ScoreHit> scoreHits(const ScoreEngraving& engraving, const ScorePage& page)
{
    Image image(Image::RGB, page.paper.x, page.paper.y, true);
    Graphics graphics(image);
    graphics.addTransform(AffineTransform::scale(page.scale));
    std::vector<ScoreHit> hits;
    for (const auto& system : page.systems)
        engraving.drawSystem(graphics, system, page.part, &hits);
    return hits;
}

void verifyRestCaps(const ScoreEngraving& engraving, const ScorePage& page)
{
    constexpr int zoom = 4;
    const auto scale = zoom * page.scale;
    Image image(Image::RGB, zoom * page.paper.x, zoom * page.paper.y, true);
    {
        Graphics graphics(image);
        graphics.fillAll(Colours::white);
        graphics.addTransform(AffineTransform::scale(scale));
        for (const auto& system : page.systems)
            engraving.drawSystem(graphics, system, page.part);
    }
    // Direct2D must finish drawing before BitmapData reads the rendered image.
    const Image::BitmapData pixels(image, Image::BitmapData::readOnly);
    for (const auto& system : page.systems) {
        for (const auto& bar : system.bars) {
            if (bar.count < 2 || bar.end != system.bars.back().end || !system.finalSystem)
                continue;
            const auto left = system.notePosition(bar.start) - 11;
            const auto right = system.position(bar.end) - 4;
            const int y = roundToInt((system.staves.front().y - 3) * scale);
            const auto dark = [&](int x) { return pixels.getPixelColour(x, y).getRed() < 150; };
            const int end = roundToInt(right * scale) - 2;
            int cap = end;
            while (cap > roundToInt(left * scale) && !dark(cap))
                --cap;
            check(cap > roundToInt(left * scale) && end - cap >= roundToInt(1.5f * scoreLineSpace * scale),
                  "rendered multirest cap clears the thin final bar by at least 1.5 staff spaces");
            return;
        }
    }
    throw std::runtime_error("fixture is missing its final multirest");
}
} // namespace

void verifyScorePlayback(const Session& cue, Tick cueEnd, const std::function<std::int64_t(Tick)>& toSample)
{
    constexpr AudioSetup setup{};
    const TimeMap map(cue);
    Voices voices;
    auto routable = cue;
    std::map<Route, MidiProbe*> probes;
    std::map<Route, std::vector<NoteMessage>> expected;
    for (const auto& clip : cue.regions) {
        for (const auto& note : clip.notes) {
            const auto start = clip.start + note.start;
            auto& messages = expected[{clip.track, note.articulation}];
            messages.emplace_back(toSample(start), note.pitch, note.velocity);
            messages.emplace_back(toSample(start + note.length), note.pitch, 0);
        }
    }
    for (auto& [route, messages] : expected) {
        std::ranges::sort(messages);
        auto& track = *std::ranges::find(routable.tracks, route.track, &Track::id);
        if (!patchFor(track, route.articulation))
            track.patches.push_back({route.articulation});
        auto probe = std::make_unique<MidiProbe>();
        probes.emplace(route, probe.get());
        voices.emplace(route, std::make_shared<PluginVoice>(std::move(probe), setup));
    }
    Playback playback;
    playback.prepare(routable, map, voices, setup);
    playback.setTransport(0, true);
    std::array<float, setup.block> left{}, right{};
    float* const outputs[]{left.data(), right.data()};
    const auto endSample = toSample(cueEnd);
    for (std::int64_t frame = 0; frame <= endSample; frame += setup.block)
        playback.render(outputs, 2, setup.block, setup.rate);
    for (const auto& [route, probe] : probes) {
        auto messages = probe->messages;
        std::ranges::sort(messages);
        check(messages == expected.at(route),
              "playback agrees with source attacks, velocities and releases by track and articulation");
    }
}

void verifyProofPlayback(const Session& source)
{
    auto cue = source;
    constexpr AudioSetup setup{};
    constexpr auto samplesPerBeat = 24000;
    constexpr auto cueOut = 960000;
    const auto toSample = [](Tick tick) { return tick * samplesPerBeat / quarter; };

    // The collector sees the same MIDI callback as a loaded instrument.
    const auto clickTrack = std::ranges::find(cue.tracks, TrackKind::unpitched, &Track::kind)->id;
    Region click{cue.allocateId(), clickTrack, "Beat reference", 0, 40 * quarter};
    for (Tick at = 0; at < click.length; at += quarter)
        click.notes.push_back({cue.allocateId(), at, quarter / 16, 60, 95});
    cue.regions.push_back(std::move(click));
    verifyScorePlayback(cue, 40 * quarter, toSample);

    const TimeMap map(cue);
    check(cue.picture.has_value(), "timing fixture has picture");
    const auto& picture = *cue.picture;
    const auto bridge = std::ranges::find(cue.events, std::optional<Frame>{288}, &Event::frame);
    check(bridge != cue.events.end() && eventTick(*bridge, cue, map) == 24 * quarter
          && map.sampleAt(24 * quarter, setup.rate) == 576000
          && map.sampleAt(28 * quarter, setup.rate) == 672000
          && map.sampleAt(40 * quarter, setup.rate) == cueOut
          && picture.displayedFrame(map.secondsAt(24 * quarter)) == 288
          && picture.displayedFrame(map.secondsAt(40 * quarter)) == 480,
          "bridge, meter change and twenty-second cue-out agree with the source sample and frame positions");
}

void verifyScoreSource(const Session& cue, const ScoreDocument& score, const ScoreDocument& parts, std::size_t eventCount)
{
    const TimeMap time(cue);
    const ScoreEngraving engraving(cue, time);
    std::map<Id, std::tuple<Id, Id, Tick>> noteAnchors;
    std::map<Id, int> expectedHeads;
    for (const auto& clip : cue.regions)
        for (const auto& note : clip.notes) {
            const auto start = clip.start + note.start;
            noteAnchors.emplace(note.id, std::tuple{clip.track, clip.id, start});
            expectedHeads[note.id] = static_cast<int>(engraving.barsBetween(start, start + note.length).size());
        }
    check(noteAnchors.size() == eventCount, "the score source has the authored event count");
    for (const auto* doc : {&score, &parts}) {
        std::map<Id, int> engravedHeads;
        for (const auto& page : doc->pages()) {
            for (const auto& hit : scoreHits(engraving, page)) {
                if (hit.kind == ScoreHit::Kind::note) {
                    check(noteAnchors.at(hit.id) == std::tuple{hit.track, hit.region, hit.tick},
                          "printed head retains the stable source event, track and onset");
                    ++engravedHeads[hit.id];
                } else if (hit.kind == ScoreHit::Kind::text) {
                    const auto mark = std::ranges::find(cue.score.text, hit.id, &ScoreText::id);
                    check(mark != cue.score.text.end() && mark->track == hit.track && mark->tick == hit.tick,
                          "engraved mark retains its source anchor");
                }
            }
        }
        check(engravedHeads == expectedHeads, "all sounding events and both tied continuations appear in print");
    }
}

void verifyDenseProof(const File& artifacts)
{
    auto cue = factoryOrchestra();
    cue.score.cueId = "QA-05";
    cue.score.credit = "Session DAW / Engraving regression";
    cue.score.edition = "Proof v4 / 01 Jan 2027";
    std::ranges::find(cue.events, Lane::key, &Event::lane)->text = "D major";
    cue.events.push_back({cue.allocateId(), Lane::key, 36 * quarter, 120, 4, 4, "B♭ major"});
    cue.events.push_back({cue.allocateId(), Lane::meter, 48 * quarter, 120, 3, 4});
    cue.events.push_back({cue.allocateId(), Lane::key, 84 * quarter, 120, 3, 4, "C major"});
    cue.events.push_back({cue.allocateId(), Lane::meter, 84 * quarter, 120, 4, 4});
    cue.sortEvents();

    const TimeMap time(cue);
    std::vector<Tick> bars{0};
    for (int i = 0; i < 34; ++i)
        bars.push_back(time.nextBar(bars.back()));

    const auto piccolo = cue.tracks[0].id, flute1 = cue.tracks[1].id, bassClarinet = cue.tracks[5].id,
        contra = cue.tracks[7].id, timpani = cue.tracks[13].id, harp = cue.tracks[15].id, celesta = cue.tracks[16].id,
        violin = cue.tracks[17].id, basses = cue.tracks[21].id;
    cue.tracks[1].name = "Flute 1";
    cue.tracks[1].shortName = "Fl. 1";
    auto second = cue.tracks[1];
    second.id = cue.allocateId();
    second.name = "Flute 2";
    second.shortName = "Fl. 2";
    cue.tracks.insert(cue.tracks.begin() + 2, second);
    for (const auto& track : cue.tracks)
        cue.score.editFormat(track.id).paper = ScorePaper::orchestraPart;

    const auto addLine = [&](Id track) -> Region& {
        return cue.regions.emplace_back(Region{cue.allocateId(), track, "Engraving regression", 0, bars.back()});
    };
    const auto addNote = [&](Region& clip, Tick tick, Tick length, int pitch, int voice = 1,
                             Note::Ornament mark = Note::Ornament::none) {
        auto& note = clip.notes.emplace_back(Note{cue.allocateId(), tick, length, pitch, 80, Articulation::sustain, voice, mark});
        return note.id;
    };
    struct OctaveCase { Id part; int sounding, written; };
    const std::array octaveCases{OctaveCase{piccolo, 88, 76}, OctaveCase{bassClarinet, 48, 62},
        OctaveCase{contra, 43, 55}, OctaveCase{celesta, 67, 55}, OctaveCase{basses, 45, 57}};
    for (const auto& test : octaveCases) {
        auto& line = addLine(test.part);
        addNote(line, bars[0], quarter, test.sounding);
        addNote(line, bars[9], 2 * quarter, test.sounding);
    }
    auto& one = addLine(flute1);
    addNote(one, 0, quarter, 79);
    const auto tied = addNote(one, bars[9] - quarter, 2 * quarter, 80);
    addNote(one, bars[9] + quarter, quarter, 80);
    addNote(one, bars[12], quarter, 91, 1, Note::Ornament::fermata);
    const auto solo = addNote(one, bars[31], quarter, 77);
    auto& two = addLine(second.id);
    const auto reply = addNote(two, bars[29], quarter, 74);
    addNote(two, bars[31], quarter, 77);

    auto& drums = addLine(timpani);
    addNote(drums, 3 * quarter, quarter / 2, 50);
    addNote(drums, 7 * quarter / 2, quarter / 2, 46);
    cue.score.text.push_back({cue.allocateId(), timpani, 0, 0, ScoreTextKind::text, "Tuning: A2, B♭2, D3"});
    auto& hands = addLine(harp);
    for (int bar = 0; bar < 31; ++bar) {
        if ((bar >= 7 && bar < 9) || (bar >= 17 && bar < 24))
            continue;
        const auto tick = bars[bar];
        addNote(hands, tick, quarter, 60);
        addNote(hands, tick, 2 * quarter, 58);
        addNote(hands, tick, 2 * quarter, 45, 2);
        for (int i = 1; i < 6; ++i)
            addNote(hands, tick + i * quarter / 2, quarter / 2, 68 + i % 3);
    }
    cue.score.text.push_back({cue.allocateId(), harp, 0, 0, ScoreTextKind::dynamic, "mp"});
    cue.score.text.push_back({cue.allocateId(), harp, bars[12], 0, ScoreTextKind::technique,
                              "Let ring through the change of meter"});
    cue.score.editFormat(harp).pageTurns = {bars[9], bars[24]};
    auto& strings = addLine(violin);
    addNote(strings, bars[12], quarter, 79);
    addNote(strings, bars[12], quarter, 67, 2);
    addNote(strings, bars[14], quarter, 74);
    cue.score.text.push_back({cue.allocateId(), violin, bars[12], 0, ScoreTextKind::technique, "div."});
    cue.score.text.push_back({cue.allocateId(), violin, bars[14], 0, ScoreTextKind::technique, "unis."});
    cue.score.text.push_back({cue.allocateId(), 0, bars[12], 0, ScoreTextKind::rehearsal, "B"});
    cue.score.text.push_back({cue.allocateId(), 0, bars[24], 0, ScoreTextKind::rehearsal, "C"});
    check(cue.validate().empty(), "valid multi-page engraving regression fixture");

    const ScoreEngraving engraving(cue, time);
    for (const auto& test : octaveCases) {
        const auto& line = *std::ranges::find(cue.regions, test.part, &Region::track);
        const auto& note = line.notes.front();
        const auto& track = *cue.track(test.part);
        check(engraving.displayedPitch(track, note, 0) == test.sounding
              && engraving.displayedPitch(track, note, track.id) == test.written,
              "active octave instruments follow concert and written transposition conventions");
        if (test.part == celesta) {
            const auto rows = engraving.stavesFor(celesta, 0);
            check(engraving.belongsOnStaff(rows.back(), note.pitch, 0)
                  && engraving.belongsOnStaff(rows.back(), note.pitch, celesta),
                  "celesta keeps its written hand in either view");
        }
    }
    const ScoreDocument conductor(cue, "Engraving regression", ScoreOutput::conductor, 0);
    const ScoreDocument harpPart(cue, "Engraving regression", ScoreOutput::part, harp);
    const ScoreDocument f1(cue, "Engraving regression", ScoreOutput::part, flute1);
    const ScoreDocument f2(cue, "Engraving regression", ScoreOutput::part, second.id);
    check(harpPart.pages().size() >= 3, "dense grand-staff part exports at least three sheets");
    std::vector<Tick> pageStarts;
    Tick past = 0;
    for (const auto& page : harpPart.pages()) {
        check(page.paper == Point<int>(648, 864) && page.scale == 1.33f,
              "system and page turns preserve grand-staff paper and staff scale");
        pageStarts.push_back(page.systems.front().bars.front().start);
        for (const auto& system : page.systems)
            for (const auto& bar : system.bars) {
                check(bar.start == past, "pagination covers every bar, including grouped rests");
                past = bar.end;
            }
    }
    check(past == bars.back() && std::ranges::binary_search(pageStarts, bars[9])
          && std::ranges::binary_search(pageStarts, bars[24]), "both authored turns land at the specified boundaries");
    const auto verifyPlayer = [&](const ScoreDocument& part, Id player, Id expectedNote) {
        bool found = false;
        for (const auto& page : part.pages())
            for (const auto& hit : scoreHits(engraving, page))
                if (hit.kind == ScoreHit::Kind::note) {
                    check(hit.track == player, "a player part contains only that track's notes");
                    found |= hit.id == expectedNote;
                }
        check(found, "player's own entrance survives pagination");
    };
    verifyPlayer(f1, flute1, solo);
    verifyPlayer(f2, second.id, reply);
    std::vector<float> tieHeights;
    for (const auto& page : f1.pages())
        for (const auto& hit : scoreHits(engraving, page))
            if (hit.kind == ScoreHit::Kind::note && hit.id == tied)
                tieHeights.push_back(hit.bounds.getY());
    check(tieHeights.size() == 2 && std::abs(tieHeights[0] - tieHeights[1]) < 0.01f,
          "a tie crossing the key change keeps the source note's diatonic staff position");
    verifyRestCaps(engraving, f1.pages().back());
    verifyRestCaps(engraving, harpPart.pages().back());

    if (artifacts != File{}) {
        const auto folder = artifacts.getChildFile("dense-regression");
        check(folder.createDirectory().wasOk(), "create dense regression proof folder");
        check(writeDocument(folder.getChildFile("Engraving regression.sessiondaw"), cue, DocumentKind::project).wasOk(),
              "save the dense regression source");
        for (const auto* document : {&conductor, &harpPart, &f1, &f2})
            check(document->writePDF(folder.getChildFile(document->pdfFilename())).wasOk(), "write dense regression PDF");
    }
}

} // namespace daw
