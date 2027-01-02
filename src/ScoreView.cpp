#include "ScoreView.h"
#include "DesignTokens.h"
#include "Project.h"
#include "Timeline.h"

#include <algorithm>
#include <cmath>

namespace daw {
using namespace juce;

namespace {
constexpr int staffTop = 125;
constexpr int signatureGutter = 66;
constexpr int paperPadding = 12;
}

ScorePalette::ScorePalette()
{
    setTitle("Notation palette");
    addAndMakeVisible(viewport);
    viewport.setViewedComponent(&content, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setScrollBarThickness(7);
    section("Note & Rest Input", 3, {{scoreSelect, "Select", "Select and locate"}, {scoreNote, "Note", "Place a note"},
        {scoreRest, "Rest", "Place a written rest"}, {scoreDurationBase, "1", "Whole note"},
        {scoreDurationBase + 1, "1/2", "Half note"}, {scoreDurationBase + 2, "1/4", "Quarter note"},
        {scoreDurationBase + 3, "1/8", "Eighth note"}, {scoreDurationBase + 4, "1/16", "Sixteenth note"},
        {scoreDurationBase + 5, "1/8 ³", "Eighth-note triplet"}, {scoreDurationBase + 6, "1/32", "Thirty-second note"},
        {scoreAccidental, "♯ / ♭", "Chromatic alteration"}, {scoreVoice, "Voice", "Notation voice"}});
    section("Articulations & Ornaments", 3, {
        {scoreArticulationBase + static_cast<int>(Articulation::staccato), "·", "Staccato"},
        {scoreArticulationBase + static_cast<int>(Articulation::tenuto), "–", "Tenuto"},
        {scoreArticulationBase + static_cast<int>(Articulation::accent), ">", "Accent"},
        {scoreArticulationBase + static_cast<int>(Articulation::marcato), "^", "Marcato"},
        {scoreOrnament, "Ornaments", "Fermata, trill and turn"}, {scoreArticulation, "More…", "Articulation catalog"}});
    section("Dynamics", 2, {{scoreDynamics, "p  f", "Dynamic mark"},
        {scoreHairpin, "<  >", "Crescendo and diminuendo"}});
    section("Playing Techniques & Text", 2, {{scoreTechnique, "Technique", "Playing technique"},
        {scoreText, "Text", "Annotation"}, {scoreRehearsal, "Rehearsal", "Boxed rehearsal mark"}});
    section("Staff & Signatures", 2, {{scoreClef, "Clef", "Change the selected track’s clef"},
        {scoreKey, "Key", "Insert or change the key signature"}, {scoreMeter, "Meter", "Insert or change the time signature"}});
}

void ScorePalette::section(const String& name, int columns,
                           std::initializer_list<std::tuple<int, const char*, const char*>> items)
{
    const auto index = groups.size();
    auto& group = groups.emplace_back();
    group.columns = columns;
    group.heading = std::make_unique<TextButton>(name);
    group.heading->setColour(TextButton::buttonColourId, ui::panel);
    group.heading->onClick = [this, index] {
        auto& section = groups[index];
        section.open = !section.open;
        layout();
    };
    content.addAndMakeVisible(*group.heading);
    for (const auto& [tool, label, name] : items) {
        auto button = std::make_unique<TextButton>(String::fromUTF8(label));
        button->setTitle(String::fromUTF8(name));
        button->setTooltip(String::fromUTF8(name));
        button->setRadioGroupId(tool >= scoreDurationBase && tool < scoreArticulationBase ? 552
                              : tool >= scoreSelect && tool <= scoreRest ? 551 : 0);
        if (button->getRadioGroupId()) {
            button->setClickingTogglesState(true);
            button->setToggleState(tool == scoreSelect || tool == scoreDurationBase + 2, dontSendNotification);
        }
        auto* anchor = button.get();
        button->onClick = [this, anchor, tool] { if (action) action(tool, *anchor); };
        content.addAndMakeVisible(*button);
        group.items.push_back(std::move(button));
    }
}

void ScorePalette::paint(Graphics& g)
{
    g.fillAll(ui::panel);
    g.setColour(ui::line);
    g.drawVerticalLine(getWidth() - 1, 0, static_cast<float>(getHeight()));
    g.setColour(ui::ink);
    g.setFont(ui::font(13, true));
    g.drawText("Notation Palette", 9, 0, getWidth() - 17, 28, Justification::centredLeft);
}

void ScorePalette::resized()
{
    viewport.setBounds(getLocalBounds().withTrimmedTop(28));
    layout();
}

void ScorePalette::layout()
{
    const auto width = std::max(0, viewport.getWidth() - 7);
    int y = 3;
    for (auto& group : groups) {
        group.heading->setBounds(4, y, width - 7, 22);
        group.heading->setToggleState(group.open, dontSendNotification);
        y += 25;
        const auto cell = std::max(0, (width - 8) / group.columns);
        for (int i = 0; i < static_cast<int>(group.items.size()); ++i) {
            auto& button = group.items[i];
            button->setVisible(group.open);
            if (group.open)
                button->setBounds(4 + i % group.columns * cell, y + i / group.columns * 24, cell - 3, 22);
        }
        if (group.open)
            y += (static_cast<int>(group.items.size()) + group.columns - 1) / group.columns * 24 + 6;
    }
    content.setSize(width, y);
}

ScoreLayout::ScoreLayout(const Session& cue, const TimeMap& map, Timeline& owner)
    : engraving(cue, map), session(cue), timing(map), timeline(owner)
{
    setTitle("Interactive score");
    setWantsKeyboardFocus(true);
    addChildComponent(bubble);
    for (auto* button : {&lengthButton, &articulationButton})
        bubble.addAndMakeVisible(*button);
    lengthButton.onClick = [this] { if (action) action(scoreDuration, lengthButton); };
    articulationButton.onClick = [this] { if (action) action(scoreArticulation, articulationButton); };
}

void ScoreLayout::rebuild()
{
    if (partId && !session.track(partId))
        partId = 0;
    engraving.rebuild();
    hits.clear();
    repaint();
}

void ScoreLayout::setCueTitle(String name)
{
    if (title != name) {
        title = std::move(name);
        repaint();
    }
}

void ScoreLayout::setPart(Id id)
{
    partId = session.track(id) ? id : 0;
    hits.clear();
    hideActions();
}

std::vector<ScoreStaff> ScoreLayout::staves() const { return engraving.stavesFor(partId, staffTop); }

int ScoreLayout::trackY(Id id) const
{
    const auto rows = staves();
    const auto item = std::ranges::find(rows, id, &ScoreStaff::track);
    return item == rows.end() ? -1 : roundToInt(item->y);
}

bool ScoreLayout::reveal()
{
    const auto y = trackY(session.selectedTrack());
    if (y < 0)
        return false;
    auto* viewport = findParentComponentOfClass<Viewport>();
    if (viewport && (y < viewport->getViewPositionY() + 18
                    || y > viewport->getViewPositionY() + viewport->getHeight() - 22))
        viewport->setViewPosition(0, std::max(0, y - 62));
    return true;
}

void ScoreLayout::refresh(int width, int minimumHeight, int paletteWidth)
{
    palette = paletteWidth;
    const auto rows = staves();
    const auto musicHeight = rows.empty() ? staffTop + 58 : roundToInt(rows.back().y) + 48;
    setSize(width, std::max(musicHeight, minimumHeight));
    repaint();
}

Rectangle<int> ScoreLayout::paperBounds() const
{
    const auto available = getLocalBounds().withTrimmedLeft(palette).reduced(10, 8);
    return available.withSizeKeepingCentre(std::min(1060, available.getWidth()), available.getHeight());
}

Rectangle<int> ScoreLayout::manuscriptBounds() const { return paperBounds().reduced(paperPadding, 0); }

Range<int> ScoreLayout::measureColumns() const
{
    const auto manuscript = manuscriptBounds();
    const auto nameGutter = partId ? 6 : std::clamp(manuscript.getWidth() / 5, 62, 112);
    return manuscript.withTrimmedLeft(nameGutter + signatureGutter).getHorizontalRange();
}

void ScoreLayout::paint(Graphics& g)
{
    // Keep hit geometry from other vertical bands when only a portion repaints.
    const auto clip = g.getClipBounds().toFloat();
    std::erase_if(hits, [&](const ScoreHit& hit) { return clip.expanded(44).intersects(hit.bounds); });
    g.fillAll(ui::background);
    const auto paper = paperBounds();
    const auto manuscript = manuscriptBounds();
    g.setColour(ui::paper);
    g.fillRect(paper);
    g.setColour(ui::scoreInk);
    g.setFont(scoreFont(22, true));
    g.drawFittedText(title, manuscript.withY(16).withHeight(25), Justification::centred, 1);
    g.setFont(scoreFont(13));
    const auto id = asText(session.score.cueId);
    g.drawFittedText((id.isNotEmpty() ? id + " / " : String{}) + engraving.heading(partId),
                     manuscript.withY(40).withHeight(16), Justification::centred, 1);

    const auto columns = measureColumns();
    if (columns.isEmpty())
        return;
    const auto origin = manuscript.getX();
    const auto from = timeline.tickFor(columns.getStart()), to = timeline.tickFor(columns.getEnd());
    auto rows = staves();
    ScoreSystem system{engraving.barsBetween(from, std::min(endOfTimeline, to + 1)), std::move(rows),
        static_cast<float>(columns.getStart() - origin), static_cast<float>(columns.getEnd() - origin), 57.0f,
        static_cast<float>(paper.getBottom() - 4),
        [this, origin](Tick tick) { return static_cast<float>(timeline.xFor(tick) - origin); }, true, true};
    std::vector<ScoreHit> drawn;
    {
        Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(manuscript);
        g.setOrigin(origin, 0);
        engraving.drawSystem(g, system, partId, &drawn);
    }
    for (auto& item : drawn) {
        item.bounds.translate(static_cast<float>(origin), 0);
        if (item.id == focusedItem && item.kind != ScoreHit::Kind::note) {
            g.setColour(ui::accent.darker(0.22f));
            g.drawRoundedRectangle(item.bounds.expanded(2, 1), ui::controlRadius, 1.0f);
        }
        if (clip.expanded(44).intersects(item.bounds))
            hits.push_back(item);
    }
    if (columns.contains(timeline.playheadX())) {
        g.setColour(ui::accent);
        g.drawVerticalLine(timeline.playheadX(), 57.0f, static_cast<float>(paper.getBottom() - 12));
    }
}

void ScoreLayout::showActions(const ScoreHit& item)
{
    constexpr int width = 137, height = 23;
    const auto area = paperBounds();
    const auto x = std::clamp(roundToInt(item.bounds.getRight()) + 5, area.getX(), std::max(area.getX(), area.getRight() - width));
    const auto y = std::max(area.getY(), roundToInt(item.bounds.getY()) - height - 13);
    bubble.setBounds(x, y, width, height);
    lengthButton.setBounds(0, 0, 61, height);
    articulationButton.setBounds(61, 0, 76, height);
    bubble.setVisible(true);
    bubble.toFront(false);
}

std::optional<ScoreHit> ScoreLayout::hit(ScoreHit::Kind kind, Id id) const
{
    const auto item = std::ranges::find_if(hits, [kind, id](const ScoreHit& candidate) {
        return candidate.kind == kind && candidate.id == id;
    });
    return item == hits.end() ? std::nullopt : std::optional{*item};
}

void ScoreLayout::mouseDown(const MouseEvent& e)
{
    hideActions();
    const auto where = e.position;
    if (!paperBounds().contains(e.getPosition()))
        return;
    if (isShowing())
        grabKeyboardFocus();
    if (tool == Tool::select || e.mods.isPopupMenu()) {
        const auto closest = std::find_if(hits.rbegin(), hits.rend(), [&](const auto& item) { return item.bounds.contains(where); });
        if (closest != hits.rend()) {
            const auto target = *closest;
            if (selectItem)
                selectItem(target, e.mods.isShiftDown());
            if (target.kind == ScoreHit::Kind::note)
                showActions(target);
            return;
        }
    }
    const auto columns = measureColumns();
    const auto raw = timeline.tickFor(e.x);
    const auto step = std::min(duration, quarter / 2);
    const auto origin = timing.barStart(raw);
    const auto tick = std::min(endOfTimeline, origin + ((raw - origin + step / 2) / step) * step);
    const auto rows = staves();
    const auto staff = std::ranges::min_element(rows, [&](const ScoreStaff& a, const ScoreStaff& b) {
        return std::abs(a.y - where.y) < std::abs(b.y - where.y);
    });
    if (staff != rows.end() && where.y >= rows.front().y - 23 && where.y <= rows.back().y + 24) {
        if (columns.contains(e.x) && tick < endOfTimeline && !e.mods.isPopupMenu()) {
            if ((tool == Tool::note || (tool == Tool::select && e.getNumberOfClicks() > 1)) && enter) {
                enter(staff->track, tick, engraving.pitchAt(*staff, where.y, tick, partId, accidental), duration, voice);
                return;
            }
            if (tool == Tool::rest && enterRest) {
                enterRest(staff->track, tick, duration, voice);
                return;
            }
        }
        if (timeline.select)
            timeline.select({SelectionKind::track, staff->track});
    }
    if (columns.contains(e.x) && timeline.seek)
        timeline.seek(tool == Tool::select && where.y < staffTop - 23 ? timing.barStart(raw) : tick);
}

void ScoreLayout::mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel)
{
    if (wheel.deltaX != 0 || e.mods.isShiftDown())
        timeline.mouseWheelMove(e.getEventRelativeTo(&timeline), wheel);
    else
        Component::mouseWheelMove(e, wheel);
}

} // namespace daw
