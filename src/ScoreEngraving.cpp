#include "ScoreEngraving.h"
#include "DesignTokens.h"
#include "Project.h"
#include "Timeline.h"
#include <BinaryData.h>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace daw {
using namespace juce;

namespace {
constexpr float space = scoreLineSpace;
constexpr float staffHalf = 2 * space;
constexpr float markHeight = 65;
constexpr float signatureWidth = 66;
constexpr float paperInset = 57; // 20 mm safe area on both sides.
constexpr float pageTop = 36;
constexpr float stemWidth = space * 0.12f;
constexpr std::array<int, 7> naturals{0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> sharpOrder{3, 0, 4, 1, 5, 2, 6};
constexpr std::array<int, 7> flatOrder{6, 2, 5, 1, 4, 0, 3};

const Event* signatureChange(const Session& cue, Lane lane, Tick tick)
{
    const auto* event = ui::conductorAt(cue, lane, tick);
    return event && event->tick == tick ? event : nullptr;
}

int octaveOf(int pitch) { return (pitch < 0 ? pitch - 11 : pitch) / 12; }
int letterOf(int step) { return (step % 7 + 7) % 7; }
int naturalPitch(int step) { return 12 * ((step - letterOf(step)) / 7) + naturals[letterOf(step)]; }

int keyFifths(const Session& cue, Tick tick, int transpose)
{
    const auto* event = ui::conductorAt(cue, Lane::key, tick);
    const auto index = event ? std::ranges::find(keySignatures, event->text) - keySignatures.begin() : 7;
    const int concert = static_cast<int>(index) % 15 - 7;
    if (transpose % 12 == 0)
        return concert;
    const int tonic = ((7 * concert - transpose) % 12 + 12) % 12;
    for (int fifths = -6; fifths <= 6; ++fifths)
        if ((7 * fifths % 12 + 12) % 12 == tonic && (fifths != -6 || concert <= 0))
            return fifths;
    return 0;
}

int signatureAccidental(int fifths, int letter)
{
    const auto& order = fifths < 0 ? flatOrder : sharpOrder;
    const auto end = order.begin() + std::abs(fifths);
    return std::find(order.begin(), end, letter) == end ? 0 : fifths < 0 ? -1 : 1;
}

struct Spelling { int step{}, accidental{}; };
Spelling spell(int pitch, int fifths)
{
    Spelling best;
    int cost = 100;
    for (int step = (octaveOf(pitch) - 1) * 7; step < (octaveOf(pitch) + 2) * 7; ++step) {
        const int accidental = pitch - naturalPitch(step);
        if (std::abs(accidental) > 1)
            continue;
        const int expected = signatureAccidental(fifths, letterOf(step));
        const int penalty = (accidental != expected ? 8 : 0) + std::abs(accidental) * 2
            + (fifths < 0 ? accidental > 0 : accidental < 0);
        if (penalty < cost) {
            best = {step, accidental};
            cost = penalty;
        }
    }
    return best;
}

int staffReference(const Track& track, bool lower)
{
    if (lower || track.clef == "Bass") return 7 * 4 + 1; // D3
    if (track.clef == "Alto") return 7 * 5;              // C4
    if (track.clef == "Tenor") return 7 * 4 + 5;         // A3
    return 7 * 5 + 6;                                   // B4
}

int transposeFor(const Track& track, const ScoreFormat& format, Id part)
{
    return track.kind == TrackKind::pitched && (part != 0 || !format.concertPitch) ? track.transposition : 0;
}

void glyph(Graphics& g, juce_wchar character, float x, float y, float em = 16)
{
    static const auto face = Typeface::createSystemTypefaceFor(BinaryData::Bravura_otf, BinaryData::Bravura_otfSize);
    g.setFont(Font(FontOptions(face).withPointHeight(em)));
    GlyphArrangement letters;
    letters.addLineOfText(g.getCurrentFont(), scoreGlyph(character), x, y);
    letters.draw(g);
}

struct NoteheadGlyph {
    juce_wchar code;
    float width, upY, downY;
};

NoteheadGlyph noteheadGlyph(int power, bool cross)
{
    // Bravura 1.482 SMuFL stemUpSE and stemDownNW, converted from staff spaces.
    if (cross) return {0xe0a9, 1.16f * space, -0.444f * space, 0.44f * space};
    if (power == 0) return {0xe0a2, 1.688f * space, 0, 0};
    return {static_cast<juce_wchar>(power == 1 ? 0xe0a3 : 0xe0a4), 1.18f * space,
            -0.168f * space, 0.168f * space};
}

void hline(Graphics& g, float left, float right, float y, float weight = 0.55f)
{
    g.fillRect(left, y - weight / 2, std::max(0.0f, right - left), weight);
}

void vline(Graphics& g, float x, float top, float bottom, bool live = false)
{
    if (live)
        g.drawVerticalLine(roundToInt(x), top, bottom);
    else
        g.fillRect(x, top, 0.65f, bottom - top);
}

void endBarline(Graphics& g, float right, float top, float bottom, bool final)
{
    if (final) {
        vline(g, right - 4.0f, top, bottom);
        g.fillRect(right - 2.5f, top, 2.5f, bottom - top);
    } else {
        vline(g, right, top, bottom);
    }
}

void label(Graphics& g, const String& text, float x, float y, float width, float height,
           int alignment = Justification::centredLeft, float fontSize = 11, bool bold = false)
{
    if (width < 2)
        return;
    g.setFont(scoreFont(fontSize, bold));
    g.drawFittedText(text, Rectangle<float>(x, y, width, height).toNearestInt(), alignment, 1, 0.82f);
}

Point<int> paperSize(const ScoreFormat& format)
{
    Point<int> size{612, 792};
    switch (format.paper) {
        case ScorePaper::letter: break;
        case ScorePaper::a4: size = {595, 842}; break;
        case ScorePaper::tabloid: size = {792, 1224}; break;
        case ScorePaper::a3: size = {842, 1191}; break;
        case ScorePaper::orchestraPart: size = {648, 864}; break;
    }
    return format.landscape ? Point<int>{size.y, size.x} : size;
}

struct Rhythm {
    int power{}; // 0 is whole, 1 is half, 2 is quarter.
    bool dot{}, triplet{};
};

Rhythm rhythm(Tick duration)
{
    Rhythm result{2};
    Tick difference = endOfTimeline;
    for (int power = 0; power <= 5; ++power) {
        const Tick base = (4 * quarter) >> power;
        auto consider = [&](Tick value, Rhythm candidate) {
            if (const auto distance = std::abs(duration - value); distance < difference) {
                result = candidate;
                difference = distance;
            }
        };
        consider(base, {power});
        consider(base * 3 / 2, {power, true});
        if (power >= 2)
            consider(base * 2 / 3, {power, false, true});
    }
    return result;
}

std::vector<Tick> notatedLengths(Tick duration)
{
    constexpr auto subdivision = quarter / 8;
    if (duration % subdivision != 0 || duration <= 0)
        return {duration};
    std::vector<Tick> result;
    // Keep conventional dotted values together. Other spans are tied.
    for (Tick base = 4 * quarter; base >= subdivision; base /= 2) {
        const Tick dotted = 3 * base / 2;
        while (duration >= base) {
            const Tick value = duration == dotted && dotted % subdivision == 0 ? dotted : base;
            result.push_back(value);
            duration -= value;
        }
    }
    return result;
}

// Start each rest on a visible subdivision of the meter. In particular, an
// offbeat tail reaches the next beat before it uses a longer rest.
std::vector<Tick> restLengths(Tick start, Tick end, Tick barStart, const Event& meter)
{
    const auto unit = beatLength(meter.denominator);
    const auto pulse = meter.numerator >= 6 && meter.numerator % 3 == 0 ? unit * 3 : unit;
    std::vector<Tick> rests;
    while (start < end) {
        const auto offset = start - barStart;
        if (start == barStart && end - start == unit * meter.numerator)
            return notatedLengths(end - start);
        Tick length = std::min(end - start, pulse - offset % pulse);
        if (offset % (2 * pulse) == 0 && end - start >= 2 * pulse)
            length = 2 * pulse;
        const auto glyphLengths = notatedLengths(length);
        rests.insert(rests.end(), glyphLengths.begin(), glyphLengths.end());
        start += length;
    }
    return rests;
}

void drawRest(Graphics& g, Rhythm value, float x, float y)
{
    glyph(g, static_cast<juce_wchar>(0xe4e3 + value.power), x - 4, y + (value.power == 0 ? -space : 0));
    if (value.dot)
        g.fillEllipse(x + 4, y - 1.8f, 1.6f, 1.6f);
    if (value.triplet)
        label(g, "3", x - 4, y - 21, 8, 10, Justification::centred, 8);
}

void tie(Graphics& g, float start, float end, float y, bool up)
{
    if (end - start < 2)
        return;
    const auto depth = up ? -3.6f : 3.6f;
    Path curve;
    curve.startNewSubPath(start, y);
    curve.cubicTo(start + (end - start) * 0.23f, y + depth, start + (end - start) * 0.77f, y + depth, end, y);
    curve.cubicTo(start + (end - start) * 0.77f, y + depth * 0.54f,
                  start + (end - start) * 0.23f, y + depth * 0.54f, start, y);
    g.fillPath(curve);
}

void articulation(Graphics& g, const Note& note, float x, float y, float aboveStaff, bool above)
{
    const auto a = note.articulation;
    const auto markY = y + (above ? -4.0f : 4.0f);
    juce_wchar symbol{};
    switch (a) {
        case Articulation::accent: symbol = 0xe4a0; break;
        case Articulation::staccato: symbol = 0xe4a2; break;
        case Articulation::tenuto: symbol = 0xe4a4; break;
        case Articulation::staccatissimo: symbol = 0xe4a6; break;
        case Articulation::marcato: symbol = 0xe4ac; break;
        default: break;
    }
    if (symbol)
        glyph(g, symbol + (above ? 0 : 1), x - (a == Articulation::staccato ? 1 : 3.5f), markY);
    else if (a != Articulation::sustain) {
        auto name = asText(std::string(articulationName(a)));
        if (a == Articulation::pizzicato) name = "pizz.";
        if (a == Articulation::sforzando) name = "sfz";
        if (a == Articulation::spiccato) name = "spicc.";
        label(g, name, x - 30, markY + (above ? -9.0f : 0.0f), 60, 11, Justification::centred, 9);
    }
    if (note.ornament != Note::Ornament::none) {
        constexpr std::array<juce_wchar, 4> symbols{0, 0xe4c0, 0xe566, 0xe567};
        const bool articulationAbove = symbol && above;
        glyph(g, symbols[static_cast<int>(note.ornament)], x - 4, aboveStaff - (articulationAbove ? 13 : 6));
    }
}
}

Font scoreFont(float height, bool bold)
{
    return Font(FontOptions(Font::getDefaultSerifFontName(), height, bold ? Font::bold : Font::plain));
}

String scoreGlyph(juce_wchar code) { return String::charToString(code); }

bool isHairpin(ScoreTextKind kind) { return kind == ScoreTextKind::crescendo || kind == ScoreTextKind::diminuendo; }

ScoreEngraving::ScoreEngraving(const Session& session, const TimeMap& map) : cue(session), timing(map) { rebuild(); }

void ScoreEngraving::rebuild()
{
    music.clear();
    cueEnd = 1;
    for (const auto& track : cue.tracks)
        music.try_emplace(track.id);
    for (const auto& region : cue.regions) {
        auto& track = music.at(region.track);
        cueEnd = std::max(cueEnd, region.start + region.length);
        for (const auto& note : region.notes) {
            const auto tick = region.start + note.start;
            const auto end = std::min(tick + note.length, endOfTimeline);
            if (tick >= end)
                continue;
            track.notes.push_back({&note, region.id, tick, end});
            cueEnd = std::max(cueEnd, track.notes.back().end);
        }
    }
    for (const auto& rest : cue.score.rests) {
        music.at(rest.track).rests.push_back(&rest);
        cueEnd = std::max(cueEnd, rest.tick + rest.length);
    }
    for (auto& [id, track] : music) {
        std::ranges::sort(track.notes, {}, &PlacedNote::start);
        for (const auto& note : track.notes)
            track.ends.push_back(track.ends.empty() ? note.end : std::max(note.end, track.ends.back()));
        std::ranges::sort(track.rests, {}, &WrittenRest::tick);
    }
    for (const auto& event : cue.events)
        cueEnd = std::max(cueEnd, std::clamp<Tick>(eventTick(event, cue, timing) + 1, 0, endOfTimeline));
    for (const auto& mark : cue.score.text)
        cueEnd = std::max(cueEnd, mark.tick + std::max<Tick>(1, mark.length));
}

std::span<const ScoreEngraving::PlacedNote> ScoreEngraving::notesBetween(Id track, Tick from, Tick to) const
{
    const auto found = music.find(track);
    if (found == music.end())
        return {};
    const auto& [notes, ends, rests] = found->second;
    const auto first = std::upper_bound(ends.begin(), ends.end(), from) - ends.begin();
    const auto last = std::lower_bound(notes.begin() + first, notes.end(), to,
        [](const PlacedNote& event, Tick tick) { return event.start < tick; });
    return {notes.begin() + first, last};
}

std::vector<ScoreBar> ScoreEngraving::barsBetween(Tick from, Tick to) const
{
    std::vector<ScoreBar> bars;
    for (auto start = timing.barStart(from); start < to && start < endOfTimeline;) {
        const auto end = std::min(timing.nextBar(start), endOfTimeline);
        bars.push_back({start, end, timing.barBeatAt(start).bar});
        start = end;
    }
    return bars;
}

std::vector<ScoreStaff> ScoreEngraving::stavesFor(Id part, float top) const
{
    const auto spacing = static_cast<float>(cue.score.format(part).staffSpacing);
    std::vector<ScoreStaff> staves;
    std::string_view family;
    for (const auto& track : cue.tracks) {
        if (part != 0 && track.id != part)
            continue;
        if (!family.empty() && family != track.section)
            top += 6;
        family = track.section;
        staves.push_back({track.id, top, false});
        top += spacing;
        if (track.clef == "Grand Staff") {
            staves.push_back({track.id, top, true});
            top += spacing;
        }
    }
    return staves;
}

int ScoreEngraving::displayedPitch(const Track& track, const Note& note, Id part) const
{
    return note.pitch - transposeFor(track, cue.score.format(part), part);
}

bool ScoreEngraving::belongsOnStaff(const ScoreStaff& staff, int pitch, Id part) const
{
    const auto& track = *cue.track(staff.track);
    return track.clef != "Grand Staff"
        || (pitch - transposeFor(track, cue.score.format(part), part) < 60) == staff.lower;
}

float ScoreEngraving::noteY(const ScoreStaff& staff, int pitch, Tick tick, Id part) const
{
    const auto& track = *cue.track(staff.track);
    if (track.kind != TrackKind::pitched || track.clef == "Percussion")
        return staff.y;
    const auto transpose = transposeFor(track, cue.score.format(part), part);
    const auto written = spell(pitch - transpose, keyFifths(cue, tick, transpose));
    return staff.y - std::clamp(written.step - staffReference(track, staff.lower), -17, 17) * (space / 2);
}

int ScoreEngraving::pitchAt(const ScoreStaff& staff, float y, Tick tick, Id part, int chromaticOffset) const
{
    const auto& track = *cue.track(staff.track);
    if (track.kind == TrackKind::unpitched)
        return track.input.percussionPitch >= 0 ? track.input.percussionPitch : 60;
    const int step = staffReference(track, staff.lower) + roundToInt((staff.y - y) / (space / 2));
    const int transpose = transposeFor(track, cue.score.format(part), part);
    const auto accidental = signatureAccidental(keyFifths(cue, tick, transpose), letterOf(step));
    return std::clamp(naturalPitch(step) + accidental + chromaticOffset + transpose, 0, 127);
}

String ScoreEngraving::heading(Id part) const
{
    if (const auto* track = cue.track(part))
        return asText(track->name);
    return cue.score.conductor.concertPitch ? "Full Score / Concert pitch" : "Full Score / Written pitch";
}

String ScoreEngraving::filmCode(Tick tick) const
{
    if (cue.picture)
        if (const auto frame = cue.picture->displayedFrame(timing.secondsAt(tick) + 1.0e-8))
            return asText(cue.picture->timecodeAt(*frame));
    return {};
}

bool ScoreEngraving::canGroup(const ScoreBar& bar, Id part, bool first) const
{
    const auto& track = music.at(part);
    if (std::ranges::any_of(notesBetween(part, bar.start, bar.end),
                           [&](const PlacedNote& note) { return note.end > bar.start; }))
        return false;
    if (std::ranges::any_of(track.rests, [&](const WrittenRest* rest) {
            return rest->tick < bar.end && rest->tick + rest->length > bar.start;
        }))
        return false;
    if (std::ranges::any_of(cue.score.text, [&](const ScoreText& text) {
            return (text.track == 0 || text.track == part) && text.tick < bar.end
                && text.tick + std::max<Tick>(text.length, 1) > bar.start
                && !(first && text.kind == ScoreTextKind::rehearsal && text.tick == bar.start);
        }))
        return false;
    const auto& format = cue.score.format(part);
    return std::ranges::none_of(cue.events, [&](const Event& event) {
        const auto at = eventTick(event, cue, timing);
        if (at < bar.start || at >= bar.end)
            return false;
        if (event.lane == Lane::marker)
            return format.showFilm && (!first || at != bar.start);
        return !first || at != bar.start;
    });
}

std::vector<ScoreBar> ScoreEngraving::printBars(Id part) const
{
    auto bars = barsBetween(0, cueEnd);
    const auto& format = cue.score.format(part);
    if (!part || !format.groupRests)
        return bars;
    std::vector<ScoreBar> result;
    bool grouping = false;
    std::vector<Tick> turns;
    for (const auto tick : format.pageTurns)
        turns.push_back(timing.barStart(tick));
    for (const auto tick : format.systemBreaks)
        turns.push_back(timing.barStart(tick));
    std::ranges::sort(turns);
    for (const auto& bar : bars) {
        const bool turn = std::ranges::binary_search(turns, bar.start);
        if (grouping && !turn && canGroup(bar, part, false)) {
            result.back().end = bar.end;
            ++result.back().count;
        } else {
            result.push_back(bar);
            grouping = canGroup(bar, part, true);
        }
    }
    return result;
}

float ScoreEngraving::barWeight(const ScoreBar& bar, Id part) const
{
    if (bar.count > 1)
        return 0.9f;
    float weight = 1.0f;
    for (const auto& [track, material] : music) {
        if (part && part != track)
            continue;
        const auto notes = notesBetween(track, bar.start, bar.end);
        int onsets = 0;
        Tick last = -1;
        for (const auto& note : notes) {
            if (note.end > bar.start && note.start != last)
                ++onsets;
            last = note.start;
        }
        weight = std::max(weight, 0.8f + std::min(onsets, 24) * 0.10f);
    }
    return weight;
}

std::vector<ScorePage> ScoreEngraving::paginate(ScoreOutput output, Id selectedPart) const
{
    std::vector<Id> parts;
    if (output == ScoreOutput::conductor)
        parts.push_back(0);
    else if (output == ScoreOutput::part && cue.track(selectedPart))
        parts.push_back(selectedPart);
    else if (output == ScoreOutput::allParts)
        for (const auto& track : cue.tracks)
            parts.push_back(track.id);

    std::vector<ScorePage> pages;
    for (const auto part : parts) {
        const auto& format = cue.score.format(part);
        const auto paper = paperSize(format);
        const auto baseStaves = stavesFor(part, markHeight);
        const float height = (baseStaves.empty() ? markHeight : baseStaves.back().y) + 32;
        const float scale = std::min(part ? 1.33f : 1.0f, (paper.y - 2 * pageTop - 82) / height);
        const float width = (paper.x - 2 * paperInset) / scale;
        const auto bars = printBars(part);
        const auto firstPage = pages.size();
        std::vector<Tick> turns, breaks;
        for (const auto tick : format.pageTurns)
            turns.push_back(timing.barStart(tick));
        for (const auto tick : format.systemBreaks)
            breaks.push_back(timing.barStart(tick));
        auto newPage = [&] {
            pages.push_back({part, paper, {}, scale, static_cast<int>(pages.size() - firstPage + 1)});
        };
        newPage();
        float top = 72 / scale;
        for (std::size_t first = 0; first < bars.size();) {
            const bool turn = std::ranges::binary_search(turns, bars[first].start);
            if (!pages.back().systems.empty() && (turn || (top + height) * scale > paper.y - 2 * pageTop - 10)) {
                newPage();
                top = 72 / scale;
            }
            const bool fullNames = first == 0;
            const float x = part ? signatureWidth : (fullNames ? 98 : 64) + signatureWidth;
            const int target = std::min(format.barsPerSystem, std::max(1, static_cast<int>((width - x) / 64)));
            std::size_t last = first + 1;
            float weight = barWeight(bars[first], part);
            while (last < bars.size() && last - first < static_cast<std::size_t>(target)
                   && !std::ranges::binary_search(turns, bars[last].start)
                   && !std::ranges::binary_search(breaks, bars[last].start)) {
                const auto extra = barWeight(bars[last], part);
                if ((weight + extra) * 60 > width - x)
                    break;
                weight += extra;
                ++last;
            }
            ScoreSystem system;
            system.bars.assign(bars.begin() + first, bars.begin() + last);
            system.staves = baseStaves;
            for (auto& staff : system.staves)
                staff.y += top;
            system.x = x;
            system.right = width;
            system.top = top;
            system.bottom = top + height;
            system.fullNames = fullNames;
            system.finalSystem = last == bars.size();
            struct Column { ScoreBar bar; Range<float> span; float noteInset; };
            std::vector<Column> columns;
            const auto available = width - x;
            float left = x;
            for (const auto& bar : system.bars) {
                const float right = left + available * barWeight(bar, part) / weight;
                const bool inlineChange = bar.start != system.bars.front().start;
                const auto lead = 11 + (inlineChange && signatureChange(cue, Lane::key, bar.start) ? 36 : 0)
                    + (inlineChange && signatureChange(cue, Lane::meter, bar.start) ? 12 : 0);
                columns.push_back({bar, {left, right}, std::min(static_cast<float>(lead), (right - left) * 0.65f)});
                left = right;
            }
            system.position = [columns](Tick tick) {
                for (const auto& [bar, span, inset] : columns)
                    if (tick < bar.end)
                        return span.getStart() + span.getLength() * static_cast<float>(tick - bar.start)
                            / static_cast<float>(bar.end - bar.start);
                return columns.back().span.getEnd();
            };
            system.notePosition = [columns = std::move(columns)](Tick tick) {
                for (const auto& [bar, span, inset] : columns) {
                    if (tick >= bar.end)
                        continue;
                    const auto progress = static_cast<float>(tick - bar.start) / static_cast<float>(bar.end - bar.start);
                    return span.getStart() + inset + std::max(0.0f, span.getLength() - inset - 3) * progress;
                }
                return columns.back().span.getEnd();
            };
            pages.back().systems.push_back(std::move(system));
            top += height + 12;
            first = last;
        }
        const auto total = static_cast<int>(pages.size() - firstPage);
        for (auto i = firstPage; i < pages.size(); ++i)
            pages[i].total = total;
    }
    return pages;
}

void ScoreEngraving::drawPage(Graphics& g, const ScorePage& page, const String& title) const
{
    g.fillAll(Colours::white);
    g.setColour(ui::scoreInk);
    const auto id = asText(cue.score.cueId);
    const auto width = page.paper.x - 2 * paperInset;
    auto headingText = page.part ? title + " / Written pitch" : heading(page.part);
    if (page.part && music.at(page.part).notes.empty())
        headingText += " / Tacet";
    label(g, page.part ? heading(page.part) : title, paperInset, 29, width, 28, Justification::centred, 23, true);
    label(g, id.isNotEmpty() ? id + " / " + headingText : headingText, paperInset, 57, width, 20,
          Justification::centred, 14);
    StringArray credits;
    if (!cue.score.credit.empty()) credits.add(asText(cue.score.credit));
    if (!cue.score.edition.empty()) credits.add(asText(cue.score.edition));
    label(g, credits.joinIntoString(" / "), paperInset, 79, width, 15, Justification::centred, 11);
    if (page.total > 1)
        label(g, String(page.number) + " / " + String(page.total), paperInset, page.paper.y - 34,
              width, 14, page.number % 2 ? Justification::centredRight : Justification::centredLeft, 10);
    if (cue.score.finalBarline && !page.systems.empty() && page.systems.back().finalSystem) {
        const auto out = cue.score.format(page.part).showFilm ? filmCode(page.systems.back().bars.back().end) : String{};
        label(g, out.isEmpty() ? "End of cue" : "Cue out TC " + out, paperInset, page.paper.y - 56,
              width, 15, Justification::centredRight, 11, true);
    }
    g.addTransform(AffineTransform::scale(page.scale).translated(paperInset, pageTop));
    for (const auto& system : page.systems)
        drawSystem(g, system, page.part);
}

void ScoreEngraving::drawMarks(Graphics& g, const ScoreSystem& system, Id part, std::vector<ScoreHit>* hits) const
{
    const auto& format = cue.score.format(part);
    const auto from = system.bars.front().start;
    const auto to = system.bars.back().end;
    const auto left = system.x;
    const auto width = system.right - left;
    const auto tempoY = system.top;
    const auto markerY = system.top + 15;
    const auto rehearsalY = system.top + 29;
    const auto numberY = system.top + 44;
    const auto visible = [&](Tick tick) {
        const auto x = system.position(tick);
        return tick >= from && tick < to && x >= left - 1 && x < system.right;
    };
    if (const auto* tempo = ui::conductorAt(cue, Lane::tempo, from)) {
        glyph(g, 0xe1d5, left + 4, tempoY + 12, 12);
        label(g, "= " + String(tempo->bpm, 2).trimCharactersAtEnd("0").trimCharactersAtEnd("."),
              left + 13, tempoY, 72, 15, Justification::centredLeft, 11, true);
        if (!system.live && tempo->tick < from)
            label(g, "(tempo reminder)", left + 53, tempoY, 94, 15, Justification::centredLeft, 9);
    }
    float afterTempo = left + (system.live || signatureChange(cue, Lane::tempo, from) ? 78.0f : 136.0f);
    for (const auto& event : cue.events) {
        if (event.tick > from && event.lane == Lane::tempo && visible(event.tick)) {
            const auto x = std::max(afterTempo, system.position(event.tick) + 2);
            glyph(g, 0xe1d5, x, tempoY + 12, 12);
            label(g, "= " + String(event.bpm, 2).trimCharactersAtEnd("0").trimCharactersAtEnd("."),
                  x + 9, tempoY, std::min(68.0f, system.right - x - 9), 15, Justification::centredLeft, 10, true);
            afterTempo = x + 56;
        }
    }
    if (format.showFilm && cue.picture) {
        const auto pictureStart = std::max(from, timing.tickAt(cue.picture->secondsAt(0)));
        const auto code = filmCode(pictureStart);
        if (pictureStart < to && code.isNotEmpty())
            label(g, "System start TC " + code, left, tempoY, width - 2, 15, Justification::centredRight, 10);
    }
    if (format.showFilm) {
        std::vector<std::pair<Tick, const Event*>> markers;
        for (const auto& event : cue.events)
            if (event.lane == Lane::marker && visible(eventTick(event, cue, timing)))
                markers.emplace_back(eventTick(event, cue, timing), &event);
        std::ranges::stable_sort(markers, {}, &std::pair<Tick, const Event*>::first);
        for (std::size_t i = 0; i < markers.size(); ++i) {
            const auto [tick, marker] = markers[i];
            const auto x = std::max(left, system.position(tick)) + 3;
            const auto next = i + 1 < markers.size() ? system.position(markers[i + 1].first) : system.right;
            const auto code = marker->frame && cue.picture ? asText(cue.picture->timecodeAt(*marker->frame)) : filmCode(tick);
            const auto name = asText(marker->text);
            const auto text = code.isEmpty() ? name : name + (marker->frame && tick != 0 ? " / Hit TC " : " / TC ") + code;
            label(g, text, x, markerY, std::min(next, system.right) - x, 14, Justification::centredLeft, 10, true);
        }
    }
    float afterNumber = left;
    for (const auto& bar : system.bars) {
        if (!visible(bar.start))
            continue;
        const auto x = system.position(bar.start) + 3;
        if (x >= afterNumber && ((format.measureNumbers && (bar.number - 1) % format.measureNumbers == 0)
                                || (!system.live && bar.start == from))) {
            label(g, String(bar.number), x, numberY, std::min(32.0f, system.right - x), 12,
                  Justification::centredLeft, 9);
            afterNumber = x + 22;
        }
    }

    const auto notationX = [&](Tick tick) { return system.notePosition ? system.notePosition(tick) : system.position(tick) + 6; };
    for (const auto& mark : cue.score.text) {
        const auto staff = std::ranges::find(system.staves, mark.track, &ScoreStaff::track);
        if (mark.track && staff == system.staves.end())
            continue;
        const auto y = mark.track ? staff->y : rehearsalY;
        if (isHairpin(mark.kind)) {
            const auto start = std::max(left, notationX(std::max(mark.tick, from)));
            const auto end = std::min(system.right, notationX(std::min(mark.tick + mark.length, to)));
            if (end <= start || mark.tick >= to || mark.tick + mark.length <= from)
                continue;
            const auto shapeAt = [&](Tick tick) {
                const float p = static_cast<float>(tick - mark.tick) / mark.length;
                return 3.0f * (mark.kind == ScoreTextKind::crescendo ? p : 1.0f - p);
            };
            const auto opening = shapeAt(std::max(mark.tick, from));
            const auto closing = shapeAt(std::min(mark.tick + mark.length, to));
            const auto level = y + (mark.track ? 25.0f : 3.0f);
            g.drawLine(start, level - opening, end, level - closing, 0.75f);
            g.drawLine(start, level + opening, end, level + closing, 0.75f);
            if (hits)
                hits->push_back({ScoreHit::Kind::text, mark.id, 0, mark.track, mark.tick, {start, level - 5, end - start, 10}});
            continue;
        }
        if (!visible(mark.tick))
            continue;
        const auto text = asText(mark.text);
        const bool rehearsal = mark.kind == ScoreTextKind::rehearsal;
        const bool dynamic = mark.kind == ScoreTextKind::dynamic;
        const auto x = dynamic ? std::max(left, notationX(mark.tick) - 2) : std::max(left, system.position(mark.tick)) + 3;
        float top = mark.track ? y + (dynamic ? 20.0f : -24.0f) : y;
        if (dynamic && mark.track) {
            for (const auto& note : notesBetween(mark.track, mark.tick, mark.tick + 1))
                if (note.start == mark.tick && belongsOnStaff(*staff, note.note->pitch, part))
                    top = std::max(top, noteY(*staff, note.note->pitch, mark.tick, part) + 10);
        }
        const auto maxWidth = std::min({system.right - x, 220.0f, std::max(24.0f, text.length() * (rehearsal ? 7.6f : 6.1f) + 8)});
        if (maxWidth < 4)
            continue;
        if (rehearsal)
            g.drawRect(x, top, maxWidth, 15.0f, 0.7f);
        if (dynamic) {
            const std::map<juce_wchar, juce_wchar> symbols{{'p', 0xe520}, {'m', 0xe521}, {'f', 0xe522},
                {'r', 0xe523}, {'s', 0xe524}, {'z', 0xe525}};
            float offset = 0;
            if (text.containsOnly("pmfrsz")) {
                for (const auto character : text) {
                    glyph(g, symbols.at(character), x + offset, top + 9, 15);
                    offset += 6;
                }
            } else {
                label(g, text, x, top, maxWidth, 15, Justification::centredLeft, 11, true);
            }
        } else {
            label(g, text, x, top, maxWidth, 15, rehearsal ? Justification::centred : Justification::centredLeft, 11, rehearsal);
        }
        if (hits)
            hits->push_back({ScoreHit::Kind::text, mark.id, 0, mark.track, mark.tick, {x, top, maxWidth, 15}});
    }
}

void ScoreEngraving::drawStaffBar(Graphics& g, const ScoreSystem& system, const ScoreStaff& staff,
                                 const ScoreBar& bar, Id part, std::vector<ScoreHit>* hits) const
{
    const auto& track = *cue.track(staff.track);
    const auto left = std::max(system.x, system.position(bar.start));
    const auto right = std::min(system.right, system.position(bar.end));
    if (right <= left)
        return;
    const auto xAt = [&](Tick tick) { return system.notePosition ? system.notePosition(tick) : system.position(tick) + 6; };
    const float centre = (left + right) / 2;
    g.setColour(ui::scoreInk);
    if (bar.count > 1) {
        const float half = std::max(6.0f, std::min(27.0f, (right - left) / 2 - 9));
        hline(g, centre - half, centre + half, staff.y, 3);
        vline(g, centre - half, staff.y - 4, staff.y + 4);
        vline(g, centre + half, staff.y - 4, staff.y + 4);
        if (!staff.lower) {
            const auto count = String(bar.count);
            const auto range = String(bar.number) + "-" + String(bar.number + bar.count - 1);
            label(g, count, centre - 14, staff.y - 26, 28, 14, Justification::centred, 12, true);
            label(g, range, centre - half, staff.y + 10, 2 * half, 12, Justification::centred, 9);
        }
        return;
    }

    struct Head {
        const PlacedNote* source{};
        Tick start{}, end{};
        Rhythm duration;
        float x{}, y{};
        Spelling written;
        bool continuation{}, tied{}, selected{};
    };
    std::vector<Head> heads;
    std::array<std::vector<std::pair<Tick, Tick>>, 2> occupied;
    const auto transpose = transposeFor(track, cue.score.format(part), part);
    const bool percussion = track.kind != TrackKind::pitched || track.clef == "Percussion";
    for (const auto& event : notesBetween(staff.track, bar.start, bar.end)) {
        if (event.end <= bar.start || !belongsOnStaff(staff, event.note->pitch, part))
            continue;
        auto start = std::max(bar.start, event.start);
        const auto end = std::min(bar.end, event.end);
        occupied[event.note->voice - 1].emplace_back(start, end);
        for (const auto length : notatedLengths(end - start)) {
            const auto y = noteY(staff, event.note->pitch, start, part);
            const auto fifths = keyFifths(cue, start, transpose);
            const bool selected = system.live && cue.selection == Selection{SelectionKind::region, event.region}
                && std::ranges::find(cue.noteSelection, event.note->id) != cue.noteSelection.end();
            heads.push_back({&event, start, start + length, rhythm(length), xAt(start), y,
                             spell(event.note->pitch - transpose, fifths), start != event.start,
                             start + length < event.end, selected});
            start += length;
        }
    }
    const auto* meter = ui::conductorAt(cue, Lane::meter, bar.start);
    const auto visibleRests = [&](const WrittenRest* rest) {
        if (staff.lower || rest->tick >= bar.end || rest->tick + rest->length <= bar.start)
            return false;
        const auto& events = occupied[rest->voice - 1];
        return std::ranges::none_of(events, [&](const auto& event) {
            return event.first < rest->tick + rest->length && event.second > rest->tick;
        });
    };
    std::vector<const WrittenRest*> writtenRests;
    for (const auto* rest : music.at(staff.track).rests) {
        if (!visibleRests(rest))
            continue;
        writtenRests.push_back(rest);
        occupied[rest->voice - 1].emplace_back(std::max(bar.start, rest->tick), std::min(bar.end, rest->tick + rest->length));
    }
    const bool twoVoices = !occupied[0].empty() && !occupied[1].empty();
    const auto restY = [&](int voice) { return staff.y + (twoVoices ? (voice == 1 ? -9.0f : 10.0f) : 0.0f); };
    for (const auto* rest : writtenRests) {
        auto start = std::max(bar.start, rest->tick);
        const auto end = std::min(bar.end, rest->tick + rest->length);
        const auto y = restY(rest->voice);
        for (const auto length : restLengths(start, end, bar.start, *meter)) {
            const auto x = xAt(start);
            if (x >= left && x < right) {
                drawRest(g, rhythm(length), x, y);
                if (hits)
                    hits->push_back({ScoreHit::Kind::rest, rest->id, 0, rest->track, rest->tick, {x - 7, y - 9, 14, 18}});
            }
            start += length;
        }
    }

    if (occupied[0].empty() && occupied[1].empty()) {
        drawRest(g, {0}, centre, staff.y);
    } else {
        for (int voice = 0; voice < 2; ++voice) {
            if (occupied[voice].empty())
                continue;
            const auto y = restY(voice + 1);
            auto fillGap = [&](Tick start, Tick end) {
                if (end - start < quarter / 8)
                    return;
                if (start == bar.start && end == bar.end) {
                    drawRest(g, {0}, centre, y);
                    return;
                }
                for (const auto length : restLengths(start, end, bar.start, *meter)) {
                    const auto x = xAt(start);
                    if (x >= left && x + 6 < right)
                        drawRest(g, rhythm(length), x, y);
                    start += length;
                }
            };
            auto& events = occupied[voice];
            std::ranges::sort(events);
            auto at = bar.start;
            for (const auto& [start, end] : events) {
                fillGap(at, start);
                at = std::max(at, end);
            }
            fillGap(at, bar.end);
        }
    }

    std::ranges::stable_sort(heads, [](const Head& a, const Head& b) {
        return std::tuple(a.start, a.source->note->voice, a.end, a.y)
             < std::tuple(b.start, b.source->note->voice, b.end, b.y);
    });
    struct Chord {
        std::size_t first{}, last{};
        int voice{}, flags{};
        bool up{};
        float x{}, inner{}, outer{};
        bool visible{};
    };
    std::vector<Chord> chords;
    std::array<std::vector<std::size_t>, 2> voices;
    for (std::size_t first = 0; first < heads.size();) {
        const auto& head = heads[first];
        const auto voice = head.source->note->voice;
        auto last = first + 1;
        while (last < heads.size() && heads[last].start == head.start
               && heads[last].source->note->voice == voice && heads[last].end == head.end)
            ++last;
        const auto middle = (head.y + heads[last - 1].y) / 2;
        voices[voice - 1].push_back(chords.size());
        chords.push_back({first, last, voice, std::max(0, head.duration.power - 2),
                          twoVoices ? voice == 1 : middle >= staff.y});
        first = last;
    }

    std::vector<std::vector<std::size_t>> beamGroups;
    const auto unit = beatLength(meter->denominator);
    const auto beat = meter->numerator >= 6 && meter->numerator % 3 == 0 ? 3 * unit : unit;
    for (const auto& voice : voices) {
        for (std::size_t first = 0; first < voice.size();) {
            auto last = first + 1;
            const auto& chord = chords[voice[first]];
            const auto& start = heads[chord.first];
            const auto nextBeat = bar.start + ((start.start - bar.start) / beat + 1) * beat;
            while (chord.flags && last < voice.size()) {
                const auto& previous = chords[voice[last - 1]];
                const auto& next = chords[voice[last]];
                const auto& note = heads[next.first];
                if (next.flags != chord.flags || note.duration.triplet != start.duration.triplet
                    || note.start != heads[previous.first].end || note.start >= nextBeat)
                    break;
                ++last;
            }
            auto& group = beamGroups.emplace_back(voice.begin() + first, voice.begin() + last);
            if (!twoVoices && group.size() > 1) {
                float total = 0;
                for (const auto index : group) {
                    const auto& item = chords[index];
                    total += (heads[item.first].y + heads[item.last - 1].y) / 2 - staff.y;
                }
                for (const auto index : group)
                    chords[index].up = total >= 0;
            }
            first = last;
        }
    }

    std::map<int, int> accidentals;
    int activeKey = 100;
    for (auto& chord : chords) {
        const auto& root = heads[chord.first];
        const auto up = chord.up;
        float previousY = -10000;
        bool shifted = false;
        int accidentalColumn = 0;
        const auto fifths = keyFifths(cue, root.start, transpose);
        if (fifths != activeKey) {
            activeKey = fifths;
            accidentals.clear();
        }
        const auto symbol = noteheadGlyph(root.duration.power, percussion);
        const auto halfWidth = symbol.width / 2;
        chord.x = root.x + (up ? halfWidth - stemWidth : -halfWidth);
        chord.inner = up ? -10000.0f : 10000.0f;
        chord.outer = up ? root.y - 14 : heads[chord.last - 1].y + 14;
        for (auto i = chord.first; i < chord.last; ++i) {
            const auto& head = heads[i];
            const auto& note = *head.source->note;
            if (head.x + 5 < left || head.x >= right)
                continue;
            const float interval = head.y - previousY;
            shifted = interval > 0 && interval <= space / 2 && !shifted;
            previousY = head.y;
            const auto shift = (up ? 1 : -1) * (symbol.width - stemWidth);
            const auto x = head.x + (shifted ? shift : 0.0f);
            const bool topAnchor = up != shifted;
            const auto stemY = head.y + (topAnchor ? symbol.upY : symbol.downY);
            chord.inner = up ? std::max(chord.inner, stemY + 0.16f) : std::min(chord.inner, stemY - 0.16f);
            chord.visible = true;
            g.setColour(head.selected ? ui::accent.darker(0.55f) : ui::scoreInk);
            for (auto line = staff.y - 3 * space; line >= head.y - 0.1f; line -= space)
                hline(g, x - 5, x + 5, line, 0.65f);
            for (auto line = staff.y + 3 * space; line <= head.y + 0.1f; line += space)
                hline(g, x - 5, x + 5, line, 0.65f);
            glyph(g, symbol.code, x - halfWidth, head.y);
            if (!percussion) {
                const auto step = head.written.step;
                const auto found = accidentals.find(step);
                const auto current = found == accidentals.end() ? signatureAccidental(fifths, letterOf(step)) : found->second;
                if (head.written.accidental != current && !head.continuation) {
                    constexpr std::array<juce_wchar, 3> accidentalsGlyph{0xe260, 0xe261, 0xe262};
                    glyph(g, accidentalsGlyph[head.written.accidental + 1], x - 10.0f - accidentalColumn * 4, head.y);
                    ++accidentalColumn;
                    accidentals[step] = head.written.accidental;
                }
            }
            if (head.duration.dot)
                g.fillEllipse(x + halfWidth + 1, head.y - 2.4f, 1.6f, 1.6f);
            if (!head.continuation && i == chord.first) {
                const auto aboveStaff = std::min(head.y, staff.y - staffHalf);
                const bool above = !up || note.articulation == Articulation::legato;
                articulation(g, note, x, above ? aboveStaff : std::max(heads[chord.last - 1].y, staff.y + staffHalf),
                             aboveStaff, above);
            }
            if (head.tied) {
                const auto limit = head.end < system.bars.back().end ? system.right : right;
                const auto end = std::min(limit - 1, xAt(head.end) - 4);
                tie(g, x + 3, end, head.y + (up ? 2.2f : -2.2f), !up);
            }
            if (head.continuation && head.start == system.bars.front().start)
                tie(g, left + 1, x - 2, head.y + (up ? 2.2f : -2.2f), !up);
            if (hits)
                hits->push_back({ScoreHit::Kind::note, note.id, head.source->region, staff.track, head.source->start,
                                 {x - 5, head.y - 4, 11, 9}});
        }
    }

    for (const auto& group : beamGroups) {
        const auto first = std::ranges::find_if(group, [&](auto index) { return chords[index].visible; });
        if (first == group.end() || heads[chords[*first].first].duration.power == 0)
            continue;
        const auto last = std::find_if(group.rbegin(), group.rend(), [&](auto index) { return chords[index].visible; });
        const auto& firstStem = chords[*first];
        const auto& lastStem = chords[*last];
        const bool beam = group.size() > 1;
        auto outer = firstStem.outer;
        if (beam)
            for (const auto index : group)
                if (chords[index].visible)
                    outer = firstStem.up ? std::min(outer, chords[index].outer) : std::max(outer, chords[index].outer);
        for (const auto index : group) {
            const auto& stem = chords[index];
            if (!stem.visible)
                continue;
            g.setColour(heads[stem.first].selected ? ui::accent.darker(0.55f) : ui::scoreInk);
            const float top = std::min(outer, stem.inner), bottom = std::max(outer, stem.inner);
            g.fillRect(stem.x, top, stemWidth, bottom - top);
            if (stem.flags && !beam) {
                // Stem-side flag anchors from the same Bravura metadata.
                constexpr std::array<float, 3> upY{-0.04f, -0.088f, 0.376f};
                constexpr std::array<float, 3> downY{0.132f, 0.128f, -0.448f};
                const auto offset = (stem.up ? upY : downY)[static_cast<std::size_t>(stem.flags - 1)] * space;
                glyph(g, static_cast<juce_wchar>(0xe240 + 2 * (stem.flags - 1) + (stem.up ? 0 : 1)),
                      stem.x + 0.06f, outer + offset);
            }
        }
        g.setColour(ui::scoreInk);
        if (beam)
            for (int flag = 0; flag < firstStem.flags; ++flag)
                hline(g, firstStem.x, lastStem.x + stemWidth, outer + (firstStem.up ? 1 : -1) * flag * 2.7f, 1.7f);
        if (heads[firstStem.first].duration.triplet)
            label(g, "3", (firstStem.x + lastStem.x) / 2 - 5, outer + (firstStem.up ? -13.0f : 1.0f), 10, 12,
                  Justification::centred, 9);
    }
}

void ScoreEngraving::drawStaff(Graphics& g, const ScoreSystem& system, const ScoreStaff& staff, Id part,
                              std::vector<ScoreHit>* hits) const
{
    const auto& track = *cue.track(staff.track);
    const bool percussion = track.kind != TrackKind::pitched || track.clef == "Percussion";
    const auto staveLeft = system.x - signatureWidth + 2;
    const auto from = system.bars.front().start;
    const auto& format = cue.score.format(part);
    const bool active = system.live && cue.selectedTrack() == staff.track;
    g.setColour(ui::scoreInk);
    if (!part && !staff.lower) {
        const auto name = asText(system.fullNames || track.shortName.empty() ? track.name : track.shortName);
        if (system.live) {
            const auto colour = ui::familyColour(track.section);
            if (active) {
                g.setColour(colour.withAlpha(0.16f));
                g.fillRect(0.0f, staff.y - 11, staveLeft - 3, 22.0f);
            }
            g.setColour(colour);
            g.fillRect(2.0f, staff.y - 7, 2.0f, 14.0f);
        }
        g.setColour(ui::scoreInk);
        label(g, name, 8, staff.y - 9, staveLeft - 14, 18, Justification::centredRight, 11, active);
    }
    for (int line = percussion ? 0 : -2; line <= (percussion ? 0 : 2); ++line)
        hline(g, staveLeft, system.right, staff.y + line * space);
    vline(g, staveLeft, staff.y - (percussion ? 0 : staffHalf), staff.y + staffHalf);
    juce_wchar clef = 0xe050;
    float offset = space;
    if (staff.lower || track.clef == "Bass") { clef = 0xe062; offset = -space; }
    if (track.clef == "Alto") { clef = 0xe05c; offset = 0; }
    if (track.clef == "Tenor") { clef = 0xe05c; offset = -space; }
    if (percussion) { clef = 0xe069; offset = 0; }
    glyph(g, clef, staveLeft + 4, staff.y + offset);

    auto keySignature = [&](Tick tick, float x) {
        if (percussion)
            return;
        const auto fifths = keyFifths(cue, tick, transposeFor(track, format, part));
        const auto& order = fifths < 0 ? flatOrder : sharpOrder;
        const int reference = staffReference(track, staff.lower);
        for (int i = 0; i < std::abs(fifths); ++i) {
            int step = reference + (order[i] - letterOf(reference) + 7) % 7;
            const int upperLimit = fifths < 0 ? 3 : 4;
            if (step > reference + upperLimit)
                step -= 7;
            glyph(g, fifths < 0 ? 0xe260 : 0xe262, x + 4.3f * i, staff.y - (step - reference) * space / 2);
        }
    };
    auto meterSignature = [&](const Event& meter, float x) {
        auto digits = [&](int number, float y) {
            if (number >= 10)
                glyph(g, static_cast<juce_wchar>(0xe080 + number / 10), x - 2, y);
            glyph(g, static_cast<juce_wchar>(0xe080 + number % 10), x + (number >= 10 ? 2.5f : 0), y);
        };
        digits(meter.numerator, staff.y - space);
        digits(meter.denominator, staff.y + space);
    };
    keySignature(from, staveLeft + 18);
    if (const auto* meter = system.live || system.fullNames ? ui::conductorAt(cue, Lane::meter, from)
                                                          : signatureChange(cue, Lane::meter, from))
        meterSignature(*meter, system.x - 11);

    {
        Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(Rectangle<float>(system.x, system.top, system.right - system.x,
                                            system.bottom - system.top).getSmallestIntegerContainer());
        for (const auto& bar : system.bars) {
            g.setColour(ui::scoreInk);
            const auto x = system.position(bar.start);
            if (x >= system.x && x < system.right)
                vline(g, x, staff.y - (percussion ? 3 : staffHalf), staff.y + (percussion ? 3 : staffHalf) + 1, system.live);
            if (!system.live && bar.start != from) {
                const auto* key = signatureChange(cue, Lane::key, bar.start);
                if (key)
                    keySignature(bar.start, x + 4);
                if (const auto* meter = signatureChange(cue, Lane::meter, bar.start))
                    meterSignature(*meter, x + (key ? 38 : 4));
            }
            drawStaffBar(g, system, staff, bar, part, hits);
        }
    }
    if (!system.live) {
        g.setColour(ui::scoreInk);
        const float reach = percussion ? 3 : staffHalf;
        endBarline(g, system.right, staff.y - reach, staff.y + reach, system.finalSystem && cue.score.finalBarline);
    }
}

void ScoreEngraving::drawSystem(Graphics& g, const ScoreSystem& system, Id part, std::vector<ScoreHit>* hits) const
{
    if (system.bars.empty())
        return;
    for (const auto& staff : system.staves)
        if (g.clipRegionIntersects(Rectangle<float>(0, staff.y - 42, system.right, 84).getSmallestIntegerContainer()))
            drawStaff(g, system, staff, part, hits);

    g.setColour(ui::scoreInk);
    if (!part) {
        for (std::size_t first = 0; first < system.staves.size();) {
            const auto& top = system.staves[first];
            const auto& family = cue.track(top.track)->section;
            std::size_t last = first + 1;
            while (last < system.staves.size() && cue.track(system.staves[last].track)->section == family)
                ++last;
            if (last > first + 1) {
                const auto end = system.staves[last - 1].y;
                const auto x = system.x - signatureWidth - 1;
                vline(g, x, top.y - staffHalf, end + staffHalf);
                hline(g, x, x + 4, top.y - staffHalf, 1.2f);
                hline(g, x, x + 4, end + staffHalf, 1.2f);
                for (const auto& bar : system.bars) {
                    const auto at = system.position(bar.start);
                    if (at >= system.x && at < system.right)
                        vline(g, at, top.y - staffHalf, end + staffHalf, system.live);
                }
                if (!system.live && system.finalSystem && cue.score.finalBarline)
                    endBarline(g, system.right, top.y - staffHalf, end + staffHalf, true);
            }
            first = last;
        }
    }
    for (std::size_t i = 1; i < system.staves.size(); ++i) {
        const auto& lower = system.staves[i];
        if (!lower.lower)
            continue;
        const auto& upper = system.staves[i - 1];
        const auto x = system.x - signatureWidth + 1;
        Path brace;
        brace.startNewSubPath(x, upper.y - staffHalf);
        const auto mid = (upper.y + lower.y) / 2;
        brace.cubicTo(x - 9, upper.y - 4, x - 1, mid - 5, x - 7, mid);
        brace.cubicTo(x - 1, mid + 5, x - 9, lower.y + 4, x, lower.y + staffHalf);
        g.strokePath(brace, PathStrokeType(0.85f));
    }
    for (const auto& event : cue.events) {
        if (event.tick <= system.bars.front().start || event.tick >= system.bars.back().end
            || (event.lane != Lane::key && event.lane != Lane::meter))
            continue;
        if (!system.live && std::ranges::any_of(system.bars, [&event](const ScoreBar& bar) { return bar.start == event.tick; }))
            continue;
        const auto x = system.position(event.tick);
        if (x < system.x || x >= system.right)
            continue;
        // Repeat the opening signatures on every system. Within a system the
        // shared conductor change is labeled above the bar it affects.
        label(g, ui::eventLabel(event), x + 3, system.top + 48, std::min(90.0f, system.right - x - 3), 13,
              Justification::centredRight, 9, true);
    }
    if (system.staves.empty())
        label(g, "Add an instrument in Arrange to write a score.", system.x, system.top + markHeight,
              system.right - system.x, 17, Justification::centred);
    drawMarks(g, system, part, hits);
}

} // namespace daw
