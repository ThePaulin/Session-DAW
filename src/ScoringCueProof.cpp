#include "Workspace.h"
#include "ScoreProofTests.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <ranges>
#include <numeric>
#include <tuple>
#include <stdexcept>

namespace daw {
using namespace juce;
namespace {
constexpr auto title = "Lockwater";
constexpr auto pictureName = "Lockwater picture.mov";
constexpr auto sourceStart = "01:38:12:00";
constexpr int barCount = 32;
constexpr auto eighth = quarter / 2;

enum Instrument {
    flute, oboe, clarinet, bassoon, horn, trumpet, timpani, cymbal, harp,
    violin1, violin2, viola, cello, bass, instrumentCount
};

struct Harmony { int root, third, fifth, colour; };
constexpr std::array<Harmony, barCount> harmonies{{
    {50, 53, 57, 64}, {46, 50, 53, 60}, {43, 46, 50, 57}, {45, 48, 52, 55},
    {50, 53, 57, 64}, {46, 50, 53, 57}, {43, 46, 50, 53}, {45, 49, 52, 55},
    {41, 45, 48, 55}, {48, 52, 55, 57}, {50, 53, 57, 60}, {46, 50, 53, 55},
    {43, 46, 50, 57}, {48, 52, 55, 58}, {41, 45, 48, 55}, {48, 52, 55, 58},
    {43, 46, 50, 57}, {51, 55, 58, 65}, {46, 50, 53, 60}, {48, 51, 55, 62},
    {43, 46, 50, 53}, {51, 55, 58, 62}, {50, 54, 57, 60}, {50, 54, 57, 60},
    {50, 53, 57, 64}, {46, 50, 53, 57}, {43, 46, 50, 55}, {45, 49, 52, 55},
    {46, 50, 53, 57}, {45, 49, 52, 55}, {50, 53, 57, 64}, {50, 53, 57, 64}
}};

constexpr int beats(int bar) { return bar < 9 || bar >= 25 ? 4 : bar < 17 ? 3 : 5; }

constexpr auto barStarts()
{
    std::array<Tick, barCount + 1> result{};
    for (int bar = 1; bar <= barCount; ++bar)
        result[bar] = result[bar - 1] + beats(bar) * quarter;
    return result;
}

constexpr auto starts = barStarts();
constexpr Tick at(int bar) { return starts[bar - 1]; }

struct PictureHit { const char* name; int bar, beat; Frame frame; };
constexpr std::array hits{
    PictureHit{"Cue in", 1, 1, 0}, PictureHit{"Gate opens", 9, 1, 384},
    PictureHit{"Lift clears", 17, 1, 768}, PictureHit{"Beacon on", 25, 1, 1152},
    PictureHit{"Lock seats (beat 3)", 29, 3, 1368}
};
constexpr Frame outFrame = 1536;
constexpr Frame clipFrames = 1584;

void check(bool valid, const char* error)
{
    if (!valid)
        throw std::runtime_error(error);
}

void check(Result result)
{
    if (result.failed())
        throw std::runtime_error(result.getErrorMessage().toStdString());
}

Session makeCue(const File& picture)
{
    auto cue = factoryOrchestra();
    const auto factory = std::move(cue.tracks);
    constexpr std::array indices{1, 2, 4, 6, 8, 9, 13, 14, 15, 17, 18, 19, 20, 21};
    static_assert(indices.size() == instrumentCount);
    for (const auto index : indices)
        cue.tracks.push_back(factory[static_cast<std::size_t>(index)]);
    cue.tracks[flute].name = "Flute";
    cue.tracks[oboe].name = "Oboe";
    cue.tracks[clarinet].name = "Clarinet in B♭";
    cue.tracks[bassoon].name = "Bassoon";
    cue.tracks[horn].name = "Horn in F";
    cue.tracks[trumpet].name = "Trumpet in B♭";
    cue.tracks[cymbal].name = "Suspended Cymbal";
    cue.tracks[cymbal].shortName = "Sus. Cym.";
    cue.tracks[cymbal].input.percussionKey = 49;
    cue.tracks[cymbal].input.percussionPitch = 49;
    cue.selection = {SelectionKind::track, cue.tracks[clarinet].id};

    cue.score.cueId = "7M04";
    cue.score.credit = "Session DAW / Quarter-note click";
    cue.score.edition = "Proof 4 / 02 Jan 2027";
    cue.score.conductor.staffSpacing = 43;
    cue.score.conductor.barsPerSystem = 4;
    cue.score.conductor.systemBreaks = {at(5), at(9), at(13), at(17), at(21), at(25), at(29)};
    cue.events[2].text = "D minor";
    for (const auto& [bar, tempo, key] : std::array{
             std::tuple{9, 90, "F major"}, std::tuple{17, 150, "G minor"}, std::tuple{25, 120, "D minor"}}) {
        cue.events.push_back({cue.allocateId(), Lane::tempo, at(bar), static_cast<double>(tempo)});
        cue.events.push_back({cue.allocateId(), Lane::meter, at(bar), 120, beats(bar), 4});
        cue.events.push_back({cue.allocateId(), Lane::key, at(bar), 120, 4, 4, key});
    }

    cue.picture = Picture{picture.getFullPathName().toStdString(), {24, 1}, clipFrames, sourceStart, 0, {}};
    for (const auto& hit : hits)
        cue.events.push_back({cue.allocateId(), Lane::marker, at(hit.bar) + (hit.beat - 1) * quarter,
                              120, 4, 4, hit.name, hit.frame});
    for (const auto& [bar, letter] : std::array{
             std::pair{9, "A"}, std::pair{17, "B"}, std::pair{25, "C"}, std::pair{29, "D"}})
        cue.score.text.push_back({cue.allocateId(), 0, at(bar), 0, ScoreTextKind::rehearsal, letter});
    cue.score.text.push_back({cue.allocateId(), 0, at(17), 0, ScoreTextKind::text, "5/4 in 3 + 2"});
    cue.score.text.push_back({cue.allocateId(), 0, at(31), 0, ScoreTextKind::text, "Strings release on bar 32 downbeat"});
    cue.sortEvents();

    for (const auto& track : cue.tracks) {
        auto& layout = cue.score.editFormat(track.id);
        layout.paper = ScorePaper::orchestraPart;
        layout.barsPerSystem = 5;
        layout.systemBreaks = {at(9), at(17), at(25), at(29)};
        // Bars 15 and 16 are fully silent for all players before the flip at B.
        layout.pageTurns = {at(17)};
        cue.regions.push_back({cue.allocateId(), track.id, title, 0, at(33)});
    }
    cue.score.editFormat(cue.tracks[harp].id).pageTurns = {at(9), at(17), at(25)};

    const auto play = [&](Instrument instrument, int bar, Tick offset, Tick length, int pitch,
                          Articulation articulation = Articulation::sustain, int voice = 1) {
        const auto& track = cue.tracks[instrument];
        if (pitch < track.low || pitch > track.high)
            throw std::runtime_error(track.name + " pitch " + std::to_string(pitch)
                                     + " is outside its range in bar " + std::to_string(bar) + ".");
        cue.regions[instrument].notes.push_back({cue.allocateId(), at(bar) + offset, length, pitch,
                                                 74, articulation, voice});
    };
    const auto mark = [&](Instrument instrument, int bar, Tick offset, ScoreTextKind kind,
                          const char* words, Tick length = 0) {
        cue.score.text.push_back({cue.allocateId(), cue.tracks[instrument].id,
                                  at(bar) + offset, length, kind, words});
    };
    const auto dynamic = [&](Instrument instrument, int bar, Tick offset, const char* words) {
        mark(instrument, bar, offset, ScoreTextKind::dynamic, words);
    };
    const auto technique = [&](Instrument instrument, int bar, Tick offset, const char* words) {
        mark(instrument, bar, offset, ScoreTextKind::technique, words);
    };
    const auto rightHand = [&](int bar, Tick offset, Tick length, int pitch) {
        play(harp, bar, offset, length, pitch < 60 ? pitch + 12 : pitch);
    };
    const auto motif = [&](Instrument instrument, int bar, int first, int second, int third, int fourth) {
        play(instrument, bar, 0, quarter, first, Articulation::tenuto);
        play(instrument, bar, quarter, eighth, second);
        play(instrument, bar, quarter + eighth, eighth, third);
        play(instrument, bar, 2 * quarter, quarter, fourth);
    };

    // The opening motor passes from clarinet to oboe and flute before A.
    motif(clarinet, 1, 65, 64, 67, 62);
    motif(clarinet, 2, 65, 69, 67, 60);
    motif(clarinet, 3, 62, 65, 63, 57);
    play(clarinet, 4, 2 * quarter, 3 * quarter, 64);
    cue.score.rests.push_back({cue.allocateId(), cue.tracks[clarinet].id, at(1) + 3 * quarter, quarter, 1});
    motif(oboe, 4, 72, 73, 76, 67);
    motif(oboe, 5, 74, 76, 72, 69);
    motif(oboe, 6, 70, 69, 65, 62);
    motif(flute, 6, 77, 76, 81, 79);
    motif(flute, 7, 74, 77, 82, 81);
    for (int i = 0; i < 3; ++i)
        play(flute, 8, i * quarter / 3, quarter / 3, std::array{79, 76, 73}[i]);
    play(flute, 8, quarter, 2 * quarter, 69);
    dynamic(clarinet, 1, 0, "mp");
    dynamic(oboe, 4, 0, "mp");
    dynamic(flute, 6, 0, "mp");
    dynamic(bassoon, 3, quarter, "p");
    dynamic(harp, 2, 0, "p");
    technique(harp, 1, 0, "Pedals: B♭, others natural");
    dynamic(violin1, 1, 0, "p");
    dynamic(violin2, 1, 0, "p");
    dynamic(viola, 1, 0, "p");
    dynamic(cello, 1, 0, "p");
    dynamic(bass, 1, 0, "p");
    technique(violin2, 1, 0, "pizz.");
    technique(viola, 1, 0, "pizz.");
    for (int bar = 1; bar <= 8; ++bar) {
        const auto [root, third, fifth, colour] = harmonies[bar - 1];
        play(violin1, bar, 0, 2 * quarter, colour + 12);
        play(violin1, bar, 2 * quarter, quarter, fifth + 12);
        play(violin2, bar, 0, eighth, third + 12, Articulation::pizzicato);
        play(violin2, bar, 2 * quarter, eighth, fifth + 12, Articulation::pizzicato);
        play(viola, bar, quarter, eighth, fifth, Articulation::pizzicato);
        play(viola, bar, 3 * quarter, eighth, third < 48 ? third + 12 : third, Articulation::pizzicato);
        play(cello, bar, 0, 2 * quarter, root);
        play(bass, bar, 0, 2 * quarter, root - 12);
        if (bar >= 3)
            play(bassoon, bar, quarter, 2 * quarter, third);
        if (bar % 2 == 0 && bar < 8) {
            play(harp, bar, 0, 2 * quarter, root);
            for (int i = 0; i < 4; ++i)
                rightHand(bar, i * eighth, eighth, std::array{third + 12, fifth + 12, colour + 12, fifth + 12}[i]);
        }
    }

    // A. Wider three-beat lines yield to two complete bars of turnover time.
    dynamic(horn, 9, 0, "mp");
    dynamic(clarinet, 9, 0, "p");
    dynamic(cello, 9, 0, "mp");
    dynamic(harp, 9, 0, "mp");
    dynamic(cymbal, 13, 0, "p");
    technique(cymbal, 13, 0, "Soft mallets");
    mark(cymbal, 13, 0, ScoreTextKind::crescendo, "", 2 * quarter);
    dynamic(cymbal, 13, 2 * quarter, "mf");
    play(cymbal, 13, 0, 4 * quarter, 49, Articulation::roll);
    technique(cymbal, 14, quarter, "damp");
    for (int bar = 9; bar <= 14; ++bar) {
        const auto [root, third, fifth, colour] = harmonies[bar - 1];
        play(horn, bar, 0, 2 * quarter, fifth);
        play(clarinet, bar, 0, quarter, colour);
        play(clarinet, bar, quarter, quarter, fifth + 12);
        play(clarinet, bar, 2 * quarter, eighth, third + 12);
        if (bar % 2 == 1)
            motif(oboe, bar, colour + 12, fifth + 12, third + (third < 48 ? 24 : 12),
                  root + (root < 48 ? 24 : 12));
        else
            motif(flute, bar, third + 24, fifth + 24, colour + 12, root + 24);
        play(cello, bar, 0, 3 * quarter, root);
        play(bass, bar, 0, 2 * quarter, root < 41 ? root : root - 12);
        play(harp, bar, 0, 2 * quarter, root);
        rightHand(bar, 0, quarter, third + 12);
        rightHand(bar, quarter, quarter, colour + 12);
        rightHand(bar, 2 * quarter, quarter, fifth + 12);
        play(violin1, bar, 0, 3 * quarter, fifth + 12);
        play(viola, bar, quarter, eighth, fifth, Articulation::pizzicato);
    }

    // B. Five quarter-note clicks, with accents on beats one and four.
    technique(timpani, 1, 0, "Tune D3, A2");
    dynamic(timpani, 17, 0, "mf");
    dynamic(trumpet, 17, 0, "mf");
    dynamic(horn, 17, 0, "f");
    dynamic(bassoon, 17, 0, "mf");
    dynamic(violin1, 17, 0, "f");
    dynamic(violin2, 17, 0, "mf");
    dynamic(viola, 17, 0, "mf");
    dynamic(cello, 17, 0, "mf");
    dynamic(bass, 17, 0, "mf");
    dynamic(harp, 17, 0, "mf");
    technique(violin2, 17, 0, "arco");
    technique(viola, 17, 0, "arco");
    technique(violin1, 19, 0, "div. a 2");
    technique(violin1, 21, 0, "unis.");
    technique(harp, 16, 0, "Set E♭ pedal");
    for (int bar = 17; bar <= 24; ++bar) {
        const auto [root, third, fifth, colour] = harmonies[bar - 1];
        const bool divided = bar == 19 || bar == 20;
        play(violin1, bar, 0, quarter, fifth + 24, Articulation::accent);
        play(violin1, bar, quarter, eighth, third + 24);
        play(violin1, bar, quarter + eighth, eighth, colour + 12);
        play(violin1, bar, 2 * quarter, quarter, root + 24);
        play(violin1, bar, 3 * quarter, 2 * quarter, fifth + 12, Articulation::accent);
        if (divided) {
            play(violin1, bar, 0, 3 * quarter, root + 12, Articulation::sustain, 2);
            play(violin1, bar, 3 * quarter, 2 * quarter, third + 12, Articulation::sustain, 2);
        }
        play(violin2, bar, 0, 3 * quarter, third + 12);
        play(violin2, bar, 3 * quarter, 2 * quarter, colour + 12);
        play(viola, bar, 0, 3 * quarter, fifth, Articulation::accent);
        play(viola, bar, 3 * quarter, 2 * quarter, third < 48 ? third + 12 : third, Articulation::accent);
        play(cello, bar, 0, quarter, root, Articulation::accent);
        play(cello, bar, quarter, eighth, fifth);
        play(cello, bar, quarter + eighth, eighth, third);
        play(cello, bar, 3 * quarter, quarter, root, Articulation::accent);
        play(bass, bar, 0, 3 * quarter, root - 12);
        play(bass, bar, 3 * quarter, quarter, root - 12);
        play(bassoon, bar, 0, quarter, root);
        play(bassoon, bar, 3 * quarter, quarter, fifth, Articulation::accent);
        play(horn, bar, 0, 3 * quarter, fifth, Articulation::accent);
        play(horn, bar, 3 * quarter, quarter, root + 12, Articulation::accent);
        if (bar <= 22) {
            play(trumpet, bar, quarter, quarter, third + 12, Articulation::staccato);
            play(trumpet, bar, 3 * quarter, quarter, fifth + 12, Articulation::accent);
            play(harp, bar, 0, 3 * quarter, root);
            play(harp, bar, 3 * quarter, 2 * quarter, fifth);
            for (int i = 0; i < 10; ++i)
                rightHand(bar, i * eighth, eighth,
                          std::array{third + 12, fifth + 12, colour + 12, fifth + 12, root + 24}[i % 5]);
        }
        if (bar % 2 == 1) {
            play(timpani, bar, 0, quarter, 50, Articulation::accent);
            play(timpani, bar, 3 * quarter, quarter, 45, Articulation::accent);
        }
    }
    dynamic(flute, 19, 0, "mf");
    motif(flute, 19, 77, 74, 70, 72);
    motif(flute, 20, 79, 75, 74, 72);
    dynamic(oboe, 21, 0, "mf");
    motif(oboe, 21, 79, 77, 74, 70);
    motif(oboe, 22, 75, 77, 79, 74);

    // C. Hold the clarinet through the system break into D, then close on picture.
    dynamic(clarinet, 25, 0, "mp");
    dynamic(harp, 25, 0, "p");
    technique(harp, 24, 0, "Set E natural and C♯ pedals");
    dynamic(violin1, 25, 0, "mp");
    dynamic(violin2, 25, 0, "mp");
    dynamic(viola, 25, 0, "mp");
    dynamic(cello, 25, 0, "mp");
    dynamic(bass, 25, 0, "mp");
    for (int bar = 25; bar <= 31; ++bar) {
        const auto [root, third, fifth, colour] = harmonies[bar - 1];
        if (bar < 29) {
            play(harp, bar, 0, 2 * quarter, root);
            rightHand(bar, 0, quarter, third + 12);
            rightHand(bar, quarter, quarter, fifth + 12);
        }
        play(violin1, bar, 0, bar == 31 ? 4 * quarter : 2 * quarter, colour + 12);
        play(violin2, bar, 0, bar == 31 ? 4 * quarter : 2 * quarter, third + 12);
        play(viola, bar, 0, bar == 31 ? 4 * quarter : 2 * quarter, fifth);
        play(cello, bar, 0, bar == 31 ? 4 * quarter : 2 * quarter, root);
        play(bass, bar, 0, bar == 31 ? 4 * quarter : 2 * quarter, root - 12);
    }
    motif(clarinet, 25, 69, 64, 65, 62);
    motif(clarinet, 26, 65, 67, 69, 70);
    motif(clarinet, 27, 69, 67, 65, 62);
    play(clarinet, 28, 3 * quarter, 3 * quarter, 64);
    mark(clarinet, 28, 3 * quarter, ScoreTextKind::crescendo, "", 3 * quarter);
    play(clarinet, 29, 2 * quarter, quarter, 65, Articulation::accent);
    dynamic(clarinet, 29, 2 * quarter, "mf");
    dynamic(timpani, 29, 2 * quarter, "mf");
    play(timpani, 29, 2 * quarter, quarter, 50, Articulation::accent);
    dynamic(trumpet, 29, 2 * quarter, "mf");
    play(trumpet, 29, 2 * quarter, quarter, 65, Articulation::accent);
    for (const auto instrument : {violin1, violin2, viola, cello, bass}) {
        const auto octave = instrument < viola ? 24 : instrument == viola ? 12 : instrument == bass ? -12 : 0;
        play(instrument, 29, 2 * quarter, quarter, harmonies[28].root + octave,
             Articulation::accent);
        mark(instrument, 31, 0, ScoreTextKind::diminuendo, "", 4 * quarter);
    }

    for (auto& line : cue.regions)
        std::ranges::stable_sort(line.notes, {}, &Note::start);
    if (const auto error = cue.validate(); !error.empty())
        throw std::runtime_error(error);
    return cue;
}

void capture(const File& folder, const String& filename, const Image& image)
{
    const auto target = folder.getChildFile(filename + ".png");
    TemporaryFile file(target);
    {
        FileOutputStream stream(file.getFile());
        check(stream.openedOk() && PNGImageFormat().writeImageToStream(image, stream), "Write score capture.");
    }
    check(file.overwriteTargetFileWithTemporary(), "Publish score capture.");
}

bool sameImage(const Image& a, const Image& b)
{
    if (a.getBounds() != b.getBounds() || a.getFormat() != b.getFormat())
        return false;
    const Image::BitmapData first(a, Image::BitmapData::readOnly), second(b, Image::BitmapData::readOnly);
    const auto bytes = static_cast<std::size_t>(first.width * first.pixelStride);
    for (int y = 0; y < first.height; ++y)
        if (std::memcmp(first.getLinePointer(y), second.getLinePointer(y), bytes) != 0)
            return false;
    return true;
}

void verifyPages(const ScoreDocument& document, std::size_t first, std::size_t count, Id track)
{
    Tick position = 0;
    const auto expectedPaper = track ? Point<int>{648, 864} : Point<int>{792, 1224};
    for (auto i = first; i < first + count; ++i) {
        const auto& page = document.pages().at(i);
        check(page.part == track && page.number == static_cast<int>(i - first + 1)
              && page.total == static_cast<int>(count) && page.paper == expectedPaper, "Unexpected page identity or stock.");
        for (const auto& system : page.systems)
            for (const auto& bar : system.bars) {
                check(bar.start == position && bar.count > 0 && bar.end == at(bar.number + bar.count),
                      "Skipped or duplicated measures in the score or part.");
                position = bar.end;
            }
    }
    check(position == at(33), "The silent tail and final bar must survive extraction.");
}

void verifyScoringPlayback(Session cue)
{
    Region click{cue.allocateId(), cue.tracks[cymbal].id, "Quarter click reference", 0, at(33)};
    for (int bar = 1; bar <= barCount; ++bar)
        for (int beat = 1; beat <= beats(bar); ++beat) {
            const bool strong = beat == 1 || (beats(bar) == 5 && beat == 4);
            click.notes.push_back({cue.allocateId(), at(bar) + (beat - 1) * quarter, quarter / 16, 60, strong ? 95 : 70});
        }
    cue.regions.push_back(std::move(click));
    const auto sampleAt = [](Tick tick) {
        // Each authored bar is two seconds. The four sections have different
        // quarter-note sample counts at 48 kHz.
        constexpr std::array samplesPerQuarter{24000, 32000, 19200, 24000};
        const auto bar = std::upper_bound(starts.begin(), starts.end(), tick) - starts.begin();
        const auto section = std::min<std::ptrdiff_t>((bar - 1) / 8, 3);
        return (bar - 1) * 96000 + (tick - at(static_cast<int>(bar))) * samplesPerQuarter[section] / quarter;
    };
    verifyScorePlayback(cue, at(33), sampleAt);
}
} // namespace

void Workspace::verifyScoringCue(const File& artifacts, [[maybe_unused]] bool nativePrint)
{
    check(artifacts != File{}, "Use --verify-scoring-cue --artifacts <folder>.");
    check(artifacts.createDirectory());
    const auto plate = artifacts.getChildFile(pictureName);
    if (plate.existsAsFile()) {
        PictureSource source;
        check(probePicture(plate, source));
        check(source.picture.frames == clipFrames && source.picture.rate == FrameRate{24, 1}
              && source.picture.startTimecode == sourceStart, "Picture does not match the proof timing grid.");
    }
    auto cue = makeCue(plate);
    const auto source = artifacts.getChildFile(String(title) + ".sessiondaw");
    replace(cue, {}, title);
    check(saveProject(source) && openProject(source) && session().sameContent(cue), "The cue did not survive a native save and reopen.");

    const TimeMap time(session());
    const ScoreEngraving engraving(session(), time);
    for (const auto& hit : hits) {
        const auto event = std::ranges::find(session().events, hit.name, &Event::text);
        const auto tick = at(hit.bar) + (hit.beat - 1) * quarter;
        check(event != session().events.end() && event->frame == hit.frame && eventTick(*event, session(), time) == tick,
              "A frame-locked hit moved off its authored bar and beat.");
    }
    check(std::abs(time.secondsAt(at(33)) - 64.0) < 1.0e-8 && engraving.filmCode(at(33)) == "01:39:16:00",
          "The cue-out does not match the 24 fps grid.");
    for (int bar = 1; bar <= barCount + 1; ++bar)
        check(time.barBeatAt(at(bar)).bar == bar && std::abs(time.secondsAt(at(bar)) - 2.0 * (bar - 1)) < 1.0e-8,
              "A bar start diverged from the independent picture grid.");

    if (plate.existsAsFile()) {
        for (const auto& hit : hits) {
            seek(at(hit.bar) + (hit.beat - 1) * quarter, true);
            for (int attempt = 0; attempt < 160 && picturePreview.shownFrame() != hit.frame
                    && picturePreview.failure().isEmpty(); ++attempt)
                MessageManager::getInstance()->runDispatchLoopUntil(25);
            check(requestedFrame == hit.frame && picturePreview.shownFrame() == hit.frame
                  && picturePreview.shownImage().isValid(), "The picture monitor missed an authored frame.");
        }
        seek(at(33), true);
        for (int attempt = 0; attempt < 160 && picturePreview.shownFrame() != outFrame; ++attempt)
            MessageManager::getInstance()->runDispatchLoopUntil(25);
        check(requestedFrame == outFrame && picturePreview.shownFrame() == outFrame, "The picture monitor missed cue-out.");
    }

    const Id clarinetId = cue.tracks[clarinet].id;
    const auto& clarinetRegion = cue.regions[clarinet];
    const auto& clarinetNote = clarinetRegion.notes.front();
    check(engraving.displayedPitch(cue.tracks[clarinet], clarinetNote, clarinetId) == clarinetNote.pitch + 2,
          "B-flat clarinet written pitch did not transpose.");
    chooseSelection({SelectionKind::region, clarinetRegion.id});
    chooseNotes({clarinetNote.id});
    seek(at(17), true);
    timeline.zoom(0.8);
    for (const auto view : {Timeline::View::arrange, Timeline::View::edit, Timeline::View::space, Timeline::View::score}) {
        changeView(view);
        check(currentTick() == at(17) && timeline.playheadX() == timeline.xFor(at(17))
              && session().noteSelection == std::vector<Id>{clarinetNote.id}, "View switch lost the shared playhead or note selection.");
    }

    for (const auto width : {1280, 960}) {
        setSize(width, width == 960 ? 650 : 800);
        seek(at(17), true);
        capture(artifacts, "score-" + String(width), createComponentSnapshot(getLocalBounds()));
        chooseScorePart(clarinetId, false);
        capture(artifacts, "clarinet-" + String(width), createComponentSnapshot(getLocalBounds()));
        chooseScorePart(0, false);
    }

    const auto conductor = scoreDocument(ScoreOutput::conductor, 0);
    const auto packet = scoreDocument(ScoreOutput::allParts, 0);
    const auto standalone = scoreDocument(ScoreOutput::part, clarinetId);
    verifyPages(*conductor, 0, conductor->pages().size(), 0);
    check(conductor->pages().size() == 8 && std::ranges::all_of(conductor->pages(), [](const ScorePage& page) {
        return page.systems.size() == 1 && page.systems.front().bars.size() == 4;
    }), "The conductor should have four measures per page throughout.");
    verifyScoreSource(session(), *conductor, *packet, 551);
    verifyScoringPlayback(session());
    const auto individual = artifacts.getChildFile("individual-parts");
    check(individual.createDirectory());
    String manifest = "# Lockwater 7M04\n\n" + asText(cue.score.edition)
        + ". The conductor uses US Tabloid. All parts use 9 × 12 inch stock.\n\n"
          "| Packet pages | Instrument | File | Page starts (bar) |\n| --- | --- | --- | --- |\n";
    std::size_t packetIndex = 0;
    for (const auto& track : cue.tracks) {
        const auto part = scoreDocument(ScoreOutput::part, track.id);
        const auto count = part->pages().size();
        verifyPages(*part, 0, count, track.id);
        verifyPages(*packet, packetIndex, count, track.id);
        const auto filename = scorePdfFilename(String(static_cast<int>(packetIndex + 1)).paddedLeft('0', 2)
                            + " - " + asText(track.name));
        StringArray pageStarts;
        for (std::size_t i = 0; i < count; ++i) {
            check(sameImage(part->render(i, 1), packet->render(packetIndex + i, 1)),
                  "An individual part differs from the corresponding packet page.");
            const int pageBar = part->pages()[i].systems.front().bars.front().number;
            if (i != 0) {
                const auto& region = *std::ranges::find(cue.regions, track.id, &Region::track);
                check(pageBar > 2 && std::ranges::none_of(region.notes, [&](const Note& note) {
                    const auto start = region.start + note.start;
                    return start < at(pageBar) && start + note.length > at(pageBar - 2);
                }), "A part page turn lost its two silent bars.");
            }
            pageStarts.add(String(pageBar));
        }
        check(part->writePDF(individual.getChildFile(filename)));
        manifest += "| " + String(static_cast<int>(packetIndex + 1)) + "–" + String(static_cast<int>(packetIndex + count))
                  + " | " + asText(track.name) + " | " + filename + " | " + pageStarts.joinIntoString(", ") + " |\n";
        packetIndex += count;
    }
    check(packetIndex == packet->pages().size(), "Unexpected part sheets at the end of the packet.");
    check(artifacts.getChildFile("part-manifest.md").replaceWithText(manifest), "Write part manifest.");
    for (const auto& [name, document] : std::array{std::pair{"conductor", conductor},
             std::pair{"clarinet-part", standalone}, std::pair{"all-parts", packet}}) {
        check(document->writePDF(artifacts.getChildFile(String(name) + ".pdf")));
       #if JUCE_MAC || JUCE_WINDOWS
        if (nativePrint) {
            const auto target = artifacts.getChildFile(String(name) + "-native-print.pdf");
            check(!target.exists() || target.deleteFile(), "Replace the previous native print job.");
           #if JUCE_MAC
            check(document->verifyMacPrint(target));
           #else
            check(document->verifyWindowsPrint(target));
           #endif
            for (int attempt = 0; !target.existsAsFile() && attempt < 60; ++attempt)
                Thread::sleep(100);
            check(target.getSize() > 1024 && target.loadFileAsString().startsWith("%PDF-"), "Native print did not produce a PDF.");
        }
       #endif
    }
    const auto noteCount = std::accumulate(cue.regions.begin(), cue.regions.end(), std::size_t{}, [](std::size_t n, const Region& region) {
        return n + region.notes.size();
    });
    std::cout << title << ": " << barCount << " bars, " << noteCount << " notes, "
              << conductor->pages().size() << " conductor pages and " << packetIndex << " player sheets.\n";
}
} // namespace daw

int runScoringCueProof(const juce::File& artifacts, bool nativePrint)
{
    try {
        const auto appData = juce::File::createTempFile("-scoring-proof");
        daw::Workspace workspace(appData, false);
        workspace.verifyScoringCue(artifacts, nativePrint);
        if (appData.exists())
            appData.deleteRecursively();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
