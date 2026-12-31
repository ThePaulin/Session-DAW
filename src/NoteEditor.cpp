#include "NoteEditor.h"
#include "Timeline.h"
#include "Project.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <tuple>

namespace daw {
using namespace juce;
namespace {
constexpr int staffHeader = 28;
constexpr int rollHeader = 26;
constexpr int velocityLane = 1;
constexpr int ccBase = 2;
const std::array<int, 7> naturals{0, 2, 4, 5, 7, 9, 11};
const std::array<int, 12> sharpSteps{0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
const std::array<int, 12> flatSteps{0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6};
const std::array<Tick, 6> grids{quarter, quarter / 2, quarter / 3, quarter / 4, quarter / 6, quarter / 8};

int naturalPitch(int step)
{
    const int octave = (step >= 0 ? step : step - 6) / 7;
    return octave * 12 + naturals[static_cast<std::size_t>(step - octave * 7)];
}

int diatonic(int pitch, bool flats)
{
    const int octave = (pitch >= 0 ? pitch : pitch - 11) / 12;
    return octave * 7 + (flats ? flatSteps : sharpSteps)[static_cast<std::size_t>(pitch - octave * 12)];
}

bool useFlats(const Session& cue, Tick tick)
{
    const Event* key = nullptr;
    for (const auto& event : cue.events)
        if (event.lane == Lane::key && event.tick <= tick)
            key = &event;
    if (key == nullptr)
        return false;
    const auto index = std::ranges::find(keySignatures, key->text) - keySignatures.begin();
    return index < 7 || (index >= 15 && index < 22);
}

String noteName(int pitch)
{
    return MidiMessage::getMidiNoteName(pitch, true, true, 4);
}

String articulationLabel(Articulation a) { return asText(std::string(articulationName(a))); }

String ccName(int number)
{
    const auto* name = MidiMessage::getControllerName(number);
    return "CC " + String(number) + (name == nullptr ? String{} : "  " + String(name));
}

Colour noteColour(Articulation articulation, Colour family)
{
    switch (articulation) {
        case Articulation::legato: return ui::strings;
        case Articulation::spiccato: return ui::accent;
        case Articulation::marcato: return Colour{0xff45a6c2};
        case Articulation::pizzicato: return ui::brass;
        case Articulation::tremolo: return ui::woodwinds;
        default: return family;
    }
}
}

NoteEditor::NoteEditor(Timeline& owner, const Session& cue, const TimeMap& map)
    : timeline(owner), session(cue), timing(map)
{
    setWantsKeyboardFocus(true);
    grid.addItemList({"1/4", "1/8", "1/8 triplet", "1/16", "1/16 triplet", "1/32"}, 1);
    grid.setSelectedId(4);
    grid.setTooltip("Grid and quantization");
    lane.addItem("Velocity", velocityLane);
    for (auto cc : {1, 7, 10, 11, 64})
        lane.addItem(ccName(cc), cc + ccBase);
    lane.addSeparator();
    for (int cc = 0; cc < 128; ++cc)
        if (cc != 1 && cc != 7 && cc != 10 && cc != 11 && cc != 64)
            lane.addItem(ccName(cc), cc + ccBase);
    lane.setSelectedId(11 + ccBase);
    lane.onChange = [this] { focusedController = 0; repaint(); };
    addAndMakeVisible(grid);
    addAndMakeVisible(lane);
}

const Region* NoteEditor::region() const
{
    return session.selection.kind == SelectionKind::region ? session.region(session.selection.id) : nullptr;
}

const Track* NoteEditor::track() const
{
    if (const auto* item = region())
        return session.track(item->track);
    return nullptr;
}

void NoteEditor::refresh()
{
    const auto* item = region();
    if (regionShown != (item ? item->id : 0)) {
        regionShown = item ? item->id : 0;
        focusedController = 0;
        if (const auto* instrument = track()) {
            lastPitch = item->notes.empty() ? (instrument->low + instrument->high) / 2 : item->notes.front().pitch;
            fitPitches();
        }
        drag.reset();
    }
    grid.setVisible(item != nullptr);
    lane.setVisible(item != nullptr);
    repaint();
}

void NoteEditor::setPlayhead(Tick tick)
{
    playhead = tick;
    repaint();
}

Rectangle<int> NoteEditor::bounds(Pane pane) const
{
    const int left = timeline.editorLeft();
    const int staffHeight = std::clamp(getHeight() / 3, 92, 152);
    const int laneHeight = std::clamp(getHeight() / 5, 56, 116);
    if (pane == Pane::staff)
        return {left, staffHeader, getWidth() - left, staffHeight - staffHeader};
    if (pane == Pane::roll)
        return {left, staffHeight + rollHeader, getWidth() - left,
                std::max(1, getHeight() - staffHeight - rollHeader - laneHeight)};
    return {left, getHeight() - laneHeight, getWidth() - left, laneHeight};
}

void NoteEditor::resized()
{
    grid.setBounds(timeline.editorLeft() + 57, bounds(Pane::roll).getY() - rollHeader + 3, 91, 20);
    lane.setBounds(12, bounds(Pane::lane).getY() + 9, timeline.editorLeft() - 24, 24);
    highestPitch = std::max(highestPitch, visiblePitches() - 1);
}

int NoteEditor::visiblePitches() const { return std::clamp(bounds(Pane::roll).getHeight() / keyHeight, 1, 128); }

void NoteEditor::fitPitches()
{
    const auto* item = region();
    if (!item)
        return;
    int low = lastPitch, high = lastPitch;
    bool found = false;
    for (const auto& note : item->notes) {
        if (note.start >= item->length)
            continue;
        low = found ? std::min(low, note.pitch) : note.pitch;
        high = found ? std::max(high, note.pitch) : note.pitch;
        found = true;
    }
    keyHeight = std::clamp(bounds(Pane::roll).getHeight() / (high - low + 5), 4, 8);
    highestPitch = std::clamp((low + high + visiblePitches()) / 2, visiblePitches() - 1, 127);
    repaint();
}

int NoteEditor::staffStep(const Note& note) const
{
    const auto& instrument = *track();
    if (instrument.kind == TrackKind::unpitched)
        return 35;
    return diatonic(note.pitch - instrument.transposition, useFlats(session, region()->start + note.start));
}

int NoteEditor::staffY(int pitch) const
{
    const auto& instrument = *track();
    int middle = 41; // B4, middle line in treble clef.
    if (instrument.clef == "Bass") middle = 29;
    if (instrument.clef == "Alto") middle = 35;
    if (instrument.clef == "Tenor") middle = 33;
    if (instrument.clef == "Grand Staff" && pitch < 35) middle = 29;
    if (instrument.kind == TrackKind::unpitched) middle = 35;
    return staffCentre(pitch) - (pitch - middle) * 3;
}

int NoteEditor::staffCentre(int step) const
{
    const auto middle = bounds(Pane::staff).getCentreY();
    return track()->clef == "Grand Staff" ? middle + (step < 35 ? 16 : -16) : middle;
}

std::pair<int, int> NoteEditor::displayedStep(const Note& note) const
{
    const auto area = bounds(Pane::staff);
    int step = staffStep(note), octave = 0;
    while (staffY(step) < area.getY() + 8) {
        step -= 7;
        ++octave;
    }
    while (staffY(step) > area.getBottom() - 8) {
        step += 7;
        --octave;
    }
    return {step, octave};
}

int NoteEditor::pitchAt(int y, Pane pane) const
{
    if (pane == Pane::staff) {
        if (track()->kind == TrackKind::unpitched)
            return lastPitch;
        const int reference = track()->clef == "Grand Staff" && y < bounds(pane).getCentreY() ? 42 : 28;
        const int pitch = naturalPitch(reference + roundToInt((staffY(reference) - y) / 3.0)) + track()->transposition;
        return std::clamp(pitch, 0, 127);
    }
    return std::clamp(highestPitch - (y - bounds(Pane::roll).getY()) / keyHeight, 0, 127);
}

int NoteEditor::valueY(int value, int maximum) const
{
    auto area = bounds(Pane::lane).reduced(0, 8);
    return area.getBottom() - 1 - value * (area.getHeight() - 1) / maximum;
}

int NoteEditor::valueAt(int y, int minimum) const
{
    auto area = bounds(Pane::lane).reduced(0, 8);
    return std::clamp(roundToInt(127.0 * (area.getBottom() - 1 - y) / std::max(1, area.getHeight() - 1)), minimum, 127);
}

Tick NoteEditor::step() const { return grids[static_cast<std::size_t>(grid.getSelectedId() - 1)]; }

Tick NoteEditor::tickAt(int x, bool raw) const
{
    const auto offset = timeline.tickFor(x) - region()->start;
    const auto unit = step();
    return std::clamp<Tick>(raw ? offset : ((offset + unit / 2) / unit) * unit, 0, region()->length - 1);
}

Rectangle<int> NoteEditor::noteBounds(const Note& note, Pane pane) const
{
    const auto* item = region();
    const int x = timeline.xFor(item->start + note.start);
    if (pane == Pane::staff)
        return {x, staffY(displayedStep(note).first) - 4, 11, 9};
    if (pane == Pane::lane)
        return {x - 3, valueY(note.velocity), 7, bounds(pane).getBottom() - 6 - valueY(note.velocity)};
    const int end = timeline.xFor(item->start + std::min(item->length, note.start + note.length));
    return {x, bounds(pane).getY() + (highestPitch - note.pitch) * keyHeight + 1,
            std::max(3, end - x), keyHeight - 1};
}

const Note* NoteEditor::hit(Point<int> point, Pane pane) const
{
    if (pane == Pane::lane && lane.getSelectedId() != velocityLane)
        return nullptr;
    const auto& notes = region()->notes;
    for (auto it = notes.rbegin(); it != notes.rend(); ++it)
        if (it->start < region()->length && noteBounds(*it, pane).expanded(pane == Pane::staff ? 3 : 1).contains(point))
            return &*it;
    return nullptr;
}

const Controller* NoteEditor::controllerHit(Point<int> point) const
{
    if (lane.getSelectedId() == velocityLane)
        return nullptr;
    for (const auto& cc : region()->controllers)
        if (cc.number == lane.getSelectedId() - ccBase && cc.tick < region()->length
            && std::abs(timeline.xFor(region()->start + cc.tick) - point.x) <= 6
            && std::abs(valueY(cc.value) - point.y) <= 8)
            return &cc;
    return nullptr;
}

std::vector<Note> NoteEditor::selected() const
{
    std::vector<Note> notes;
    if (const auto* item = region())
        for (const auto& note : item->notes)
            if (std::ranges::find(session.noteSelection, note.id) != session.noteSelection.end())
                notes.push_back(note);
    return notes;
}

void NoteEditor::drawStaffNote(Graphics& g, const Note& note, bool picked) const
{
    const auto area = noteBounds(note, Pane::staff).toFloat();
    const auto y = area.getCentreY();
    const auto x = area.getCentreX();
    const auto [written, octave] = displayedStep(note);
    const auto centre = staffCentre(written);
    const auto muted = unavailable && unavailable({region()->track, note.articulation});
    const auto colour = muted ? ui::amber : picked ? ui::focus : ui::ink;
    const auto end = static_cast<float>(timeline.xFor(region()->start + std::min(region()->length, note.start + note.length)));
    if (end > x + 8.0f) {
        g.setColour(colour.withAlpha(0.22f));
        g.drawLine(x + 6.0f, y, end, y, 1.0f);
    }
    g.setColour(colour);
    for (int line = centre - 18; line >= y - 1; line -= 6)
        g.drawHorizontalLine(line, x - 7, x + 7);
    for (int line = centre + 18; line <= y + 1; line += 6)
        g.drawHorizontalLine(line, x - 7, x + 7);

    const auto len = std::min(note.length, region()->length - note.start);
    const auto shape = area.reduced(1.1f, 1.6f);
    if (track()->kind == TrackKind::unpitched) {
        g.drawLine(shape.getX(), shape.getY(), shape.getRight(), shape.getBottom(), 1.2f);
        g.drawLine(shape.getRight(), shape.getY(), shape.getX(), shape.getBottom(), 1.2f);
    } else if (len >= 2 * quarter) {
        g.drawEllipse(shape, 1.4f);
    } else {
        g.fillEllipse(shape);
    }
    int flags = 0;
    if (len < quarter)
        flags = len <= quarter / 8 ? 3 : len <= quarter / 4 ? 2 : 1;
    if (len < 4 * quarter) {
        const float direction = y <= centre ? 1.0f : -1.0f;
        const float stemX = direction > 0 ? shape.getX() + 0.5f : shape.getRight() - 0.5f;
        g.drawLine(stemX, y, stemX, y + direction * 20.0f, 1.0f);
        for (int flag = 0; flag < flags; ++flag) {
            const auto tip = y + direction * (20.0f - flag * 4.0f);
            Path tail;
            tail.startNewSubPath(stemX, tip);
            tail.quadraticTo(stemX + 8, tip - direction * 3, stemX + 6, tip - direction * 8);
            g.strokePath(tail, PathStrokeType(1.1f));
        }
    }
    for (const auto base : {4 * quarter, 2 * quarter, quarter, quarter / 2, quarter / 4})
        if (len == base * 3 / 2)
            g.fillEllipse(x + 6, y - 1, 2.5f, 2.5f);

    const auto accidental = note.pitch - track()->transposition - naturalPitch(staffStep(note));
    g.setFont(ui::font(13, true));
    if (accidental != 0 && track()->kind != TrackKind::unpitched)
        g.drawText(String::fromUTF8(accidental > 0 ? "♯" : "♭"), roundToInt(x) - 18, roundToInt(y) - 9,
                   12, 18, Justification::centredRight);
    const auto accentY = std::max(bounds(Pane::staff).getY() + 8, roundToInt(y) - 10);
    if (note.articulation == Articulation::staccato)
        g.fillEllipse(x - 1.4f, static_cast<float>(accentY), 2.8f, 2.8f);
    else if (note.articulation == Articulation::tenuto)
        g.drawHorizontalLine(accentY, x - 3, x + 3);
    else if (note.articulation != Articulation::sustain) {
        g.setFont(ui::font(9, true));
        g.drawText(note.articulation == Articulation::accent ? ">" : articulationLabel(note.articulation),
                   roundToInt(x) - 32, accentY - 8, 64, 10, Justification::centred);
    }
    if (octave != 0) {
        g.setFont(ui::font(9, true));
        const auto label = std::abs(octave) == 1 ? (octave > 0 ? "8va" : "8vb")
                        : String(octave > 0 ? "+" : "-") + String(std::abs(octave)) + " oct";
        g.drawText(label, roundToInt(x) + 7, roundToInt(y) - 10, 33, 12, Justification::centredLeft);
    }
}

void NoteEditor::paint(Graphics& g)
{
    g.fillAll(ui::panel);
    const auto* item = region();
    if (!item) {
        g.setColour(ui::muted);
        g.setFont(ui::font(15));
        auto sidebar = getLocalBounds().reduced(18);
        if (const auto* selected = session.track(session.selectedTrack()); selected && inputLabel) {
            g.setColour(ui::ink);
            g.drawText(asText(selected->name), sidebar.removeFromTop(26), Justification::centredLeft);
            g.setColour(selected->input.armed ? ui::record : ui::muted);
            g.drawFittedText(inputLabel(*selected), sidebar.removeFromTop(26), Justification::centredLeft, 1);
        }
        g.setColour(ui::muted);
        g.drawText(recording ? "Recording MIDI..." : "Select a MIDI region from Arrange or Navigate.",
                   sidebar.removeFromTop(30), Justification::centredLeft);
        return;
    }
    const auto header = timeline.editorLeft();
    g.setColour(ui::raised);
    g.fillRect(0, 0, getWidth(), staffHeader);
    g.setColour(ui::ink);
    g.setFont(ui::font(11, true));
    g.drawText("Notation", 12, 0, header - 24, staffHeader, Justification::centredLeft);
    g.drawFittedText(asText(track()->name) + "  /  " + asText(item->name), header + 8, 0, getWidth() - header - 16,
                     staffHeader, Justification::centredLeft, 1);
    const auto staff = bounds(Pane::staff);
    const auto roll = bounds(Pane::roll);
    const auto expression = bounds(Pane::lane);
    const auto family = ui::familyColour(track()->section);
    g.setColour(ui::background);
    g.fillRect(staff);
    g.setColour(ui::raised);
    g.fillRect(0, roll.getY() - rollHeader, getWidth(), rollHeader);
    g.setColour(ui::ink);
    g.setFont(ui::font(11, true));
    g.drawText("MIDI Editor", 12, roll.getY() - rollHeader, header - 24, rollHeader, Justification::centredLeft);
    g.setColour(ui::muted);
    g.setFont(ui::font(11));
    g.drawText("Grid", header + 10, roll.getY() - rollHeader, 44, rollHeader, Justification::centredLeft);
    g.drawText(asText(track()->clef) + " clef", 12, staff.getY() + 8, header - 24, 16, Justification::centredLeft);
    if (const auto* patch = patchFor(*track(), Articulation::sustain)) {
        g.drawFittedText("Output  " + asText(patch->name), 12, staff.getY() + 25, header - 24, 16,
                         Justification::centredLeft, 1);
        g.setFont(ui::readoutFont(10));
        g.drawText("Channel " + String(patch->channel), 12, staff.getY() + 42, header - 24, 16, Justification::centredLeft);
    }
    if (inputLabel) {
        g.setColour(track()->input.armed ? ui::record : ui::muted);
        g.setFont(ui::font(11));
        g.drawFittedText(inputLabel(*track()), 12, staff.getY() + 60, header - 24, 16, Justification::centredLeft, 1);
    }
    for (int i = 0; i < visiblePitches() + 1; ++i) {
        const auto pitch = highestPitch - i;
        if (pitch < 0)
            break;
        const auto y = roll.getY() + i * keyHeight;
        if (y + keyHeight > roll.getBottom())
            break;
        const bool black = naturalPitch(diatonic(pitch, false)) != pitch;
        g.setColour(black ? ui::background : ui::panel.brighter(0.035f));
        g.fillRect(header, y, getWidth() - header, keyHeight);
        g.setColour(ui::muted);
        g.fillRect(header - 48, y, 47, keyHeight - 1);
        if (black) {
            g.setColour(ui::background);
            g.fillRect(header - 48, y, 28, keyHeight - 1);
        }
        g.setColour(ui::line);
        g.drawHorizontalLine(y + keyHeight - 1, static_cast<float>(header - 48), static_cast<float>(getWidth()));
        if (pitch % 12 == 0) {
            g.setColour(ui::muted);
            g.setFont(ui::readoutFont(10));
            g.drawText(noteName(pitch), 12, y - 2, header - 24, 10, Justification::centredLeft);
        }
    }
    g.setColour(ui::background);
    g.fillRect(expression);
    g.setColour(ui::line);
    g.drawRect(staff.withLeft(0));
    g.drawRect(roll.withLeft(0));
    g.drawRect(expression.withLeft(0));
    g.drawVerticalLine(header - 1, staffHeader, static_cast<float>(getHeight()));
    const int startX = timeline.xFor(item->start);
    const int endX = timeline.xFor(item->start + item->length);
    Graphics::ScopedSaveState context(g);
    RectangleList<int> editorLanes(staff);
    editorLanes.add(roll);
    editorLanes.add(expression);
    g.reduceClipRegion(editorLanes);
    g.setColour(ui::background.withAlpha(0.63f));
    g.fillRect(header, staffHeader, std::max(0, std::min(startX, getWidth()) - header), getHeight() - staffHeader);
    g.fillRect(std::max(header, endX), staffHeader, std::max(0, getWidth() - std::max(header, endX)), getHeight() - staffHeader);
    const auto layer = staff.getUnion(expression);
    timeline.drawEditorGrid(g, layer);
    g.setColour(ui::muted.withAlpha(0.5f));
    auto drawStaff = [&](int centre) {
        for (int i = -2; i <= 2; ++i)
            g.drawHorizontalLine(centre + i * 6, static_cast<float>(staff.getX()), static_cast<float>(staff.getRight()));
    };
    drawStaff(staffCentre(42));
    if (track()->clef == "Grand Staff")
        drawStaff(staffCentre(28));
    g.setColour(ui::line);
    for (auto value : {0, 64, 127})
        g.drawHorizontalLine(valueY(value), static_cast<float>(expression.getX()), static_cast<float>(expression.getRight()));

    auto draw = [&](const Note& note, bool picked) {
        if (note.start >= item->length)
            return;
        const auto colour = noteColour(note.articulation, family);
        const bool missing = unavailable && unavailable({item->track, note.articulation});
        {
            Graphics::ScopedSaveState state(g);
            g.reduceClipRegion(staff);
            drawStaffNote(g, note, picked);
        }
        {
            Graphics::ScopedSaveState state(g);
            g.reduceClipRegion(roll);
            const auto rect = noteBounds(note, Pane::roll).toFloat();
            g.setColour(missing ? ui::amber : colour.withAlpha(picked ? 1.0f : 0.70f));
            g.fillRoundedRectangle(rect, 2.0f);
            if (note.articulation != Articulation::sustain && rect.getWidth() >= 12.0f) {
                g.setColour(ui::ink.withAlpha(0.76f));
                g.fillEllipse(rect.getX() + 3, rect.getCentreY() - 1, 2, 2);
            }
            if (picked || missing) {
                g.setColour(picked ? ui::focus : ui::ink);
                g.drawRoundedRectangle(rect, 2.0f, 1.0f);
            }
        }
        if (lane.getSelectedId() == velocityLane) {
            Graphics::ScopedSaveState state(g);
            g.reduceClipRegion(expression);
            g.setColour(colour.withAlpha(picked ? 1.0f : 0.65f));
            g.fillRect(noteBounds(note, Pane::lane).reduced(picked ? 1 : 2, 0));
        }
    };
    for (const auto& note : item->notes) {
        if (drag && std::ranges::find(drag->preview, note.id, &Note::id) != drag->preview.end())
            continue;
        draw(note, std::ranges::find(session.noteSelection, note.id) != session.noteSelection.end());
    }
    if (drag)
        for (const auto& note : drag->preview)
            draw(note, true);

    if (lane.getSelectedId() != velocityLane) {
        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(expression);
        std::vector<Controller> points;
        for (const auto& point : item->controllers)
            if (point.number == lane.getSelectedId() - ccBase && point.tick < item->length
                && (!drag || drag->mode != DragMode::controller || drag->controller.id != point.id))
                points.push_back(point);
        if (drag && drag->mode == DragMode::controller)
            for (const auto& point : drag->curve) {
                std::erase_if(points, [&](const auto& other) { return other.tick == point.tick; });
                points.push_back(point);
            }
        std::ranges::sort(points, {}, &Controller::tick);
        Point<float> last;
        bool first = true;
        for (const auto& cc : points) {
            const Point<float> at{static_cast<float>(timeline.xFor(item->start + cc.tick)),
                                  static_cast<float>(valueY(cc.value))};
            if (!first) {
                g.setColour(ui::muted);
                g.drawLine(last.x, last.y, at.x, last.y, 1.0f);
                g.drawLine(at.x, last.y, at.x, at.y, 1.0f);
            }
            g.setColour(cc.id == focusedController && cc.id != 0 ? ui::focus : ui::ink);
            g.fillEllipse(at.x - 3, at.y - 3, 6, 6);
            last = at;
            first = false;
        }
        if (!first) {
            g.setColour(ui::muted);
            g.drawLine(last.x, last.y, static_cast<float>(endX), last.y, 1.0f);
        }
    }
    if (drag && drag->mode == DragMode::select) {
        const auto box = Rectangle<int>(drag->start, drag->end);
        g.setColour(ui::accent.withAlpha(0.13f));
        g.fillRect(box);
        g.setColour(ui::accent);
        g.drawRect(box);
    }
    g.setColour(ui::accent.withAlpha(0.8f));
    g.drawVerticalLine(timeline.xFor(playhead), staffHeader, static_cast<float>(getHeight()));
}

void NoteEditor::enter(Tick offset, int pitch)
{
    const auto& item = *region();
    lastPitch = pitch;
    const auto span = std::min(step(), item.length - offset);
    edit("Enter note", [id = item.id, offset, pitch, span](Session& cue) {
        auto& current = *std::ranges::find(cue.regions, id, &Region::id);
        const auto note = cue.allocateId();
        current.notes.push_back({note, offset, span, pitch});
        cue.noteSelection = {note};
    });
}

void NoteEditor::changeNotes(const std::string& label, const std::vector<Note>& notes)
{
    if (notes.empty())
        return;
    edit(label, [id = region()->id, &notes](Session& cue) {
        auto& item = *std::ranges::find(cue.regions, id, &Region::id);
        for (const auto& note : notes)
            if (auto found = std::ranges::find(item.notes, note.id, &Note::id); found != item.notes.end())
                *found = note;
    });
}

void NoteEditor::eraseSelection()
{
    if (focusedController != 0) {
        const auto remove = std::exchange(focusedController, 0);
        edit("Delete controller point", [id = region()->id, remove](Session& cue) {
            auto& item = *std::ranges::find(cue.regions, id, &Region::id);
            std::erase_if(item.controllers, [remove](const Controller& point) { return point.id == remove; });
        });
    } else if (!session.noteSelection.empty()) {
        edit("Delete notes", [id = region()->id](Session& cue) {
            auto& item = *std::ranges::find(cue.regions, id, &Region::id);
            std::erase_if(item.notes, [&](const Note& note) {
                return std::ranges::find(cue.noteSelection, note.id) != cue.noteSelection.end();
            });
            cue.noteSelection.clear();
        });
    }
}

void NoteEditor::quantize()
{
    auto notes = selected();
    const auto unit = step();
    for (auto& note : notes) {
        if (note.start < region()->length) {
            const auto latest = std::max<Tick>(0, region()->length - std::min(note.length, region()->length));
            const auto limit = (latest / unit) * unit;
            note.start = std::min(((note.start + unit / 2) / unit) * unit, limit);
        }
    }
    changeNotes("Quantize note starts", notes);
}

void NoteEditor::split()
{
    const auto at = playhead - region()->start;
    if (at <= 0 || at >= region()->length || session.noteSelection.empty())
        return;
    edit("Split at playhead", [id = region()->id, at, notes = selected()](Session& cue) {
        auto& item = *std::ranges::find(cue.regions, id, &Region::id);
        for (auto note : notes) {
            if (at <= note.start || at >= note.start + note.length)
                continue;
            auto& original = *std::ranges::find(item.notes, note.id, &Note::id);
            original.length = at - note.start;
            note.id = cue.allocateId();
            note.length -= original.length;
            note.start = at;
            cue.noteSelection.push_back(note.id);
            item.notes.push_back(note);
        }
    });
}

void NoteEditor::join()
{
    auto notes = selected();
    std::ranges::sort(notes, [](const Note& a, const Note& b) {
        return std::tie(a.pitch, a.articulation, a.start, a.id) < std::tie(b.pitch, b.articulation, b.start, b.id);
    });
    if (notes.size() < 2)
        return;
    edit("Join adjacent notes", [id = region()->id, notes = std::move(notes)](Session& cue) {
        auto& item = *std::ranges::find(cue.regions, id, &Region::id);
        auto previous = notes.front();
        std::vector<Id> remove;
        for (const auto& note : std::views::drop(notes, 1)) {
            if (note.pitch != previous.pitch || note.articulation != previous.articulation
                || note.start > previous.start + previous.length) {
                previous = note;
                continue;
            }
            previous.length = std::max(previous.start + previous.length, note.start + note.length) - previous.start;
            std::ranges::find(item.notes, previous.id, &Note::id)->length = previous.length;
            remove.push_back(note.id);
        }
        std::erase_if(item.notes, [&](const Note& n) { return std::ranges::find(remove, n.id) != remove.end(); });
    });
}

void NoteEditor::copy()
{
    clipboard = selected();
    if (clipboard.empty())
        return;
    const auto start = std::ranges::min(clipboard, {}, &Note::start).start;
    for (auto& note : clipboard)
        note.start -= start;
}

void NoteEditor::paste(bool duplicate)
{
    auto notes = duplicate ? selected() : clipboard;
    if (notes.empty())
        return;
    Tick start = std::max<Tick>(0, playhead - region()->start);
    if (duplicate) {
        start = 0;
        const auto first = std::ranges::min(notes, {}, &Note::start).start;
        for (auto& note : notes) {
            start = std::max(start, note.start + note.length);
            note.start -= first;
        }
    }
    edit(duplicate ? "Duplicate notes" : "Paste notes", [id = region()->id, start, notes = std::move(notes)](Session& cue) {
        auto& item = *std::ranges::find(cue.regions, id, &Region::id);
        std::vector<Id> pasted;
        for (auto note : notes) {
            note.start += start;
            if (note.start >= item.length)
                continue;
            note.id = cue.allocateId();
            note.length = std::min(note.length, item.length - note.start);
            item.notes.push_back(note);
            pasted.push_back(note.id);
        }
        if (!pasted.empty())
            cue.noteSelection = std::move(pasted);
    });
}

bool NoteEditor::command(const KeyPress& key)
{
    if (!region())
        return false;
    const auto code = key.getKeyCode();
    const auto letter = CharacterFunctions::toLowerCase(key.getTextCharacter());
    if (key.getModifiers().isCommandDown()) {
        switch (letter) {
            case 'a': {
                std::vector<Id> ids;
                for (const auto& note : region()->notes)
                    if (note.start < region()->length)
                        ids.push_back(note.id);
                focusedController = 0;
                select(std::move(ids));
                return true;
            }
            case 'c': copy(); return true;
            case 'x': if (focusedController == 0) { copy(); eraseSelection(); } return true;
            case 'v': paste(false); return true;
            case 'd': paste(true); return true;
            default: return false;
        }
    }
    if (code == KeyPress::deleteKey || code == KeyPress::backspaceKey)
        eraseSelection();
    else if (letter == 'n')
        enter(std::clamp<Tick>(playhead - region()->start, 0, region()->length - 1), lastPitch);
    else if (letter == 'q')
        quantize();
    else if (letter == 's')
        split();
    else if (letter == 'j')
        join();
    else if (code == KeyPress::leftKey || code == KeyPress::rightKey || code == KeyPress::upKey || code == KeyPress::downKey) {
        auto notes = selected();
        const auto stepSize = step();
        for (auto& note : notes) {
            if (code == KeyPress::leftKey || code == KeyPress::rightKey)
                note.start = std::clamp<Tick>(note.start + (code == KeyPress::leftKey ? -stepSize : stepSize),
                    0, std::max<Tick>(0, region()->length - note.length));
            else
                note.pitch = std::clamp(note.pitch + (code == KeyPress::upKey ? 1 : -1)
                                       * (key.getModifiers().isShiftDown() ? 12 : 1), 0, 127);
        }
        changeNotes("Nudge notes", notes);
    } else
        return false;
    return true;
}

void NoteEditor::showActions(Component& anchor)
{
    if (!region())
        return;
    PopupMenu actions;
    const bool hasNotes = !session.noteSelection.empty();
    actions.addItem(1, "Enter note at playhead (N)");
    actions.addItem(2, "Quantize starts (Q)", hasNotes);
    actions.addItem(3, "Split at playhead (S)", hasNotes);
    actions.addItem(4, "Join adjacent notes (J)", session.noteSelection.size() > 1);
    actions.addItem(5, "Copy notes", hasNotes);
    actions.addItem(6, "Paste at playhead", !clipboard.empty());
    actions.addItem(7, "Duplicate after selection", hasNotes);
    actions.addItem(8, "Delete selection", hasNotes || focusedController != 0);
    actions.addSeparator();
    actions.addItem(9, "Fit all pitches");
    actions.showMenuAsync(PopupMenu::Options().withTargetComponent(anchor), [safe = SafePointer<NoteEditor>(this)](int id) {
        if (!safe || !safe->region())
            return;
        switch (id) {
            case 1: safe->command(KeyPress('n', {}, 'n')); break;
            case 2: safe->quantize(); break;
            case 3: safe->split(); break;
            case 4: safe->join(); break;
            case 5: safe->copy(); break;
            case 6: safe->paste(false); break;
            case 7: safe->paste(true); break;
            case 8: safe->eraseSelection(); break;
            case 9: safe->fitPitches(); break;
            default: break;
        }
    });
}

void NoteEditor::extendCurve(Drag& gesture, int x, int y, bool raw)
{
    const auto tick = tickAt(x, raw);
    const auto value = valueAt(y);
    const auto number = gesture.controller.number;
    const auto previous = gesture.curve.empty() ? Controller{0, tick, number, value} : gesture.curve.back();
    const auto put = [&](Tick time, int amount) {
        std::erase_if(gesture.curve, [time](const auto& point) { return point.tick == time; });
        gesture.curve.push_back({gesture.controller.id, time, number, amount});
    };
    if (gesture.controller.id != 0)
        gesture.curve.clear();
    else if (!raw && tick != previous.tick) {
        const auto unit = step() * (tick > previous.tick ? 1 : -1);
        for (auto at = previous.tick + unit; unit > 0 ? at < tick : at > tick; at += unit)
            put(at, roundToInt(previous.value + (value - previous.value)
                * static_cast<double>(at - previous.tick) / static_cast<double>(tick - previous.tick)));
    }
    put(tick, value);
}

void NoteEditor::finishController(const Drag& gesture)
{
    if (gesture.curve.empty())
        return;
    const auto old = gesture.controller.id;
    const auto id = region()->id;
    const auto first = std::ranges::min(gesture.curve, {}, &Controller::tick).tick;
    const auto last = std::ranges::max(gesture.curve, {}, &Controller::tick).tick;
    const auto number = gesture.controller.number;
    edit(old ? "Edit controller point" : "Draw controller points", [&](Session& cue) {
        auto& item = *std::ranges::find(cue.regions, id, &Region::id);
        std::erase_if(item.controllers, [&](const auto& point) {
            return point.id == old || (point.number == number && point.tick >= first && point.tick <= last);
        });
        for (auto point : gesture.curve) {
            if (point.id == 0)
                point.id = cue.allocateId();
            focusedController = point.id;
            item.controllers.push_back(point);
        }
    });
}

void NoteEditor::mouseDown(const MouseEvent& e)
{
    if (!region() || e.x < timeline.editorLeft() || e.y < staffHeader)
        return;
    if (isShowing())
        grabKeyboardFocus();
    const auto position = e.getPosition();
    const auto pane = bounds(Pane::lane).contains(position) ? Pane::lane
        : bounds(Pane::staff).contains(position) ? Pane::staff : Pane::roll;
    const auto right = e.mods.isPopupMenu();
    if (pane == Pane::lane && lane.getSelectedId() != velocityLane) {
        const auto* cc = controllerHit(position);
        focusedController = cc ? cc->id : 0;
        if (right) {
            if (cc)
                eraseSelection();
            return;
        }
        if (!cc && (timeline.tickFor(e.x) < region()->start || timeline.tickFor(e.x) >= region()->start + region()->length))
            return;
        drag = Drag{DragMode::controller, pane, position, position};
        drag->controller = cc ? *cc : Controller{0, 0, lane.getSelectedId() - ccBase, 0};
        if (!cc)
            extendCurve(*drag, e.x, e.y, e.mods.isAltDown());
        repaint();
        return;
    }
    focusedController = 0;
    if (const auto* found = hit(position, pane)) {
        const auto note = *found;
        auto ids = session.noteSelection;
        const auto existing = std::ranges::find(ids, note.id);
        if (right) {
            select({note.id});
            eraseSelection();
            return;
        }
        if (e.mods.isShiftDown()) {
            if (existing == ids.end())
                ids.push_back(note.id);
            else {
                ids.erase(existing);
                select(std::move(ids));
                return;
            }
        } else if (existing == ids.end()) {
            ids = {note.id};
        }
        select(std::move(ids));
        lastPitch = note.pitch;
        const auto rect = noteBounds(note, pane);
        const auto mode = pane == Pane::lane ? DragMode::velocity
            : pane == Pane::roll && rect.getWidth() >= 9 && e.x > rect.getRight() - 5 ? DragMode::resize : DragMode::move;
        drag = Drag{mode, pane, position, position, selected(), {}, note};
    } else if (!right && pane != Pane::lane) {
        const auto tick = timeline.tickFor(e.x);
        if (e.getNumberOfClicks() > 1 && tick >= region()->start && tick < region()->start + region()->length) {
            enter(tickAt(e.x, e.mods.isAltDown()), pitchAt(e.y, pane));
        } else {
            drag = Drag{DragMode::select, pane, position, position};
            drag->additive = e.mods.isShiftDown();
            if (!drag->additive)
                select({});
        }
    }
}

void NoteEditor::mouseDrag(const MouseEvent& e)
{
    if (!drag || !region())
        return;
    auto& gesture = *drag;
    gesture.end = e.getPosition();
    if (gesture.mode == DragMode::controller) {
        extendCurve(gesture, e.x, e.y, e.mods.isAltDown());
    } else if (gesture.mode != DragMode::select && !gesture.original.empty()) {
        gesture.preview = gesture.original;
        const auto delta = timeline.tickFor(e.x) - timeline.tickFor(gesture.start.x);
        const auto unit = step();
        const auto position = gesture.anchor.start + (gesture.mode == DragMode::resize ? gesture.anchor.length : 0);
        const auto movement = e.mods.isAltDown() || e.x == gesture.start.x ? delta
            : std::llround(static_cast<double>(position + delta) / unit) * unit - position;
        if (gesture.mode == DragMode::velocity) {
            const auto difference = valueAt(e.y, 1) - gesture.anchor.velocity;
            for (auto& note : gesture.preview)
                note.velocity = std::clamp(note.velocity + difference, 1, 127);
        } else if (gesture.mode == DragMode::resize) {
            Tick left = -endOfTimeline, right = endOfTimeline;
            for (const auto& note : gesture.original) {
                left = std::max(left, 1 - note.length);
                right = std::min(right, std::max<Tick>(0, region()->length - note.start - note.length));
            }
            for (auto& note : gesture.preview)
                note.length += std::clamp<Tick>(movement, left, right);
        } else {
            Tick left = -endOfTimeline, right = endOfTimeline;
            int low = -127, high = 127;
            for (const auto& note : gesture.original) {
                left = std::max(left, -note.start);
                right = std::min(right, std::max<Tick>(0, region()->length - note.length - note.start));
                low = std::max(low, -note.pitch);
                high = std::min(high, 127 - note.pitch);
            }
            const auto pitches = pitchAt(e.y, gesture.pane) - pitchAt(gesture.start.y, gesture.pane);
            for (auto& note : gesture.preview) {
                note.start += std::clamp<Tick>(movement, left, right);
                note.pitch += std::clamp(pitches, low, high);
            }
        }
    }
    repaint();
}

void NoteEditor::mouseUp(const MouseEvent&)
{
    if (!drag || !region())
        return;
    auto gesture = std::move(*drag);
    drag.reset();
    if (gesture.mode == DragMode::controller) {
        finishController(gesture);
    } else if (gesture.mode == DragMode::select && gesture.start != gesture.end) {
        const auto box = Rectangle<int>(gesture.start, gesture.end);
        auto ids = gesture.additive ? session.noteSelection : std::vector<Id>{};
        for (const auto& note : region()->notes)
            if (note.start < region()->length && noteBounds(note, gesture.pane).intersects(box))
                ids.push_back(note.id);
        select(std::move(ids));
    } else if (!gesture.preview.empty()) {
        const auto* action = gesture.mode == DragMode::velocity ? "Edit velocity"
                            : gesture.mode == DragMode::resize ? "Resize notes" : "Move notes";
        changeNotes(action, gesture.preview);
    }
    repaint();
}

void NoteEditor::mouseMove(const MouseEvent& e)
{
    if (!region() || e.x < timeline.editorLeft() || e.y < staffHeader)
        return;
    const auto position = e.getPosition();
    const auto pane = bounds(Pane::lane).contains(position) ? Pane::lane
        : bounds(Pane::staff).contains(position) ? Pane::staff : Pane::roll;
    if (const auto* note = hit(position, pane))
        setTooltip(noteName(note->pitch) + String::fromUTF8("  •  ") + articulationLabel(note->articulation)
                   + String::fromUTF8("  •  Velocity ") + String(note->velocity));
    else if (const auto* cc = controllerHit(position))
        setTooltip(ccName(cc->number) + String::fromUTF8("  •  ") + String(cc->value));
    else
        setTooltip(pane == Pane::lane ? "Draw or drag points. Right-click a point to delete."
                                    : "Double-click to enter a note. Shift-click or drag a box to select several.");
}

void NoteEditor::mouseWheelMove(const MouseEvent& event, const MouseWheelDetails& wheel)
{
    if (wheel.deltaX != 0 || event.mods.isShiftDown() || !bounds(Pane::roll).contains(event.getPosition())) {
        timeline.mouseWheelMove(event, wheel);
        return;
    }
    highestPitch = std::clamp(highestPitch + roundToInt(wheel.deltaY * 16), visiblePitches() - 1, 127);
    repaint();
}

} // namespace daw
