#include "Timeline.h"
#include "Project.h"

#include <algorithm>
#include <cmath>

namespace daw {
using namespace juce;

namespace ui {
Font font(float size, bool bold) { return Font(FontOptions(size, bold ? Font::bold : Font::plain)); }

String laneName(Lane lane)
{
    switch (lane) {
        case Lane::tempo: return "Tempo";
        case Lane::meter: return "Time Signature";
        case Lane::key: return "Key Signature";
        case Lane::marker: return "Markers";
    }
    return {};
}

Colour laneColour(Lane lane)
{
    switch (lane) {
        case Lane::tempo: return Colour{0xff76dbc9};
        case Lane::meter: return Colour{0xff91bdf5};
        case Lane::key: return Colour{0xffc9a6fc};
        case Lane::marker: return amber;
    }
    return ink;
}

String eventLabel(const Event& event)
{
    switch (event.lane) {
        case Lane::tempo: return String(event.bpm, 3).trimCharactersAtEnd("0").trimCharactersAtEnd(".") + " BPM";
        case Lane::meter: return String(event.numerator) + "/" + String(event.denominator);
        case Lane::key:
        case Lane::marker: return asText(event.text);
    }
    return {};
}

String positionLabel(const TimeMap& map, Tick tick)
{
    const auto at = map.barBeatAt(tick);
    return String(at.bar) + "." + String(at.beat) + (at.offset ? "+" + String(at.offset) : String{});
}

std::optional<Tick> parsePosition(const TimeMap& map, const String& input)
{
    const auto parts = StringArray::fromTokens(input.trim(), ".+", {});
    if (parts.size() < 2 || parts.size() > 3)
        return std::nullopt;
    for (const auto& part : parts)
        if (part.isEmpty() || !part.containsOnly("0123456789") || part.length() > 9)
            return std::nullopt;
    return map.tickAtBarBeat(parts[0].getIntValue(), parts[1].getIntValue(), parts[2].getLargeIntValue());
}
}

namespace {
constexpr int headerWidth = 212;
constexpr int rulerHeight = 31;
constexpr int laneHeight = 32;
constexpr int rosterTop = rulerHeight + 4 * laneHeight;
constexpr int pictureLaneHeight = 37;
constexpr int scrollbar = 13;
constexpr int sectionHeight = 25;
constexpr int trackHeight = 34;

Colour sectionColour(const std::string& section)
{
    if (section == "Woodwinds") return Colour{0xff79c9bc};
    if (section == "Brass") return Colour{0xffe5ae73};
    if (section == "Percussion") return Colour{0xffbba4e8};
    if (section == "Strings") return Colour{0xff8caee3};
    return Colour{0xffadc4ce};
}
}

Timeline::Timeline(const Session& document, const TimeMap& map)
    : notes(*this, document, map), session(document), timing(map)
{
    addChildComponent(notes);
    for (auto* bar : {&horizontal, &vertical}) {
        addAndMakeVisible(*bar);
        bar->setAutoHide(false);
        bar->setColour(ScrollBar::thumbColourId, ui::line.brighter(0.15f));
        bar->addListener(this);
    }
    setTitle("Session timeline and conductor tracks");
}

void Timeline::refresh()
{
    rows.clear();
    contentHeight = 0;
    std::string section;
    for (const auto& track : session.tracks) {
        if (section != track.section) {
            section = track.section;
            rows.push_back({0, contentHeight, sectionHeight, section});
            contentHeight += sectionHeight;
        }
        rows.push_back({track.id, contentHeight, trackHeight, section});
        contentHeight += trackHeight;
    }
    updateScrollbars();
    notes.refresh();
    repaint();
}

void Timeline::setView(View newView)
{
    view = newView;
    vertical.setVisible(view == View::arrange);
    notes.setVisible(view == View::edit);
    notes.refresh();
    resized();
    repaint();
}

void Timeline::setPlayhead(Tick position, bool follow)
{
    playhead = position;
    notes.setPlayhead(position);
    updateScrollbars();
    if (follow && (toX(position) < headerWidth || toX(position) > gridBounds().getRight() - 12))
        horizontal.setCurrentRangeStart(std::max(0.0, static_cast<double>(position) / quarter - 0.5));
    repaint();
}

void Timeline::zoom(double multiplier)
{
    const auto x = toX(playhead);
    pixelsPerQuarter = std::clamp(pixelsPerQuarter * multiplier, 14.0, 270.0);
    updateScrollbars();
    if (x >= headerWidth && x < gridBounds().getRight())
        horizontal.setCurrentRangeStart(std::max(0.0, static_cast<double>(playhead) / quarter
                                        - (x - headerWidth) / pixelsPerQuarter));
    repaint();
    notes.repaint();
}

void Timeline::revealTrack(Id track)
{
    const auto row = std::ranges::find(rows, track, &Row::track);
    if (row == rows.end() || track == 0)
        return;
    const auto shown = vertical.getCurrentRange();
    if (row->top < shown.getStart())
        vertical.setCurrentRangeStart(row->top);
    else if (row->top + row->height > shown.getEnd())
        vertical.setCurrentRangeStart(row->top + row->height - shown.getLength());
}

Rectangle<int> Timeline::laneBounds(Lane lane) const
{
    return {0, rulerHeight + static_cast<int>(lane) * laneHeight, getWidth() - scrollbar, laneHeight};
}

Rectangle<int> Timeline::gridBounds() const
{
    return {headerWidth, 0, std::max(0, getWidth() - scrollbar - headerWidth), getHeight() - scrollbar};
}

int Timeline::editorLeft() const { return headerWidth; }
int Timeline::trackTop() const { return rosterTop + (view == View::arrange ? pictureLaneHeight : 0); }

void Timeline::drawEditorGrid(Graphics& g, Rectangle<int> bounds) const { paintGrid(g, bounds, false); }

void Timeline::resized()
{
    horizontal.setBounds(headerWidth, getHeight() - scrollbar, gridBounds().getWidth(), scrollbar);
    vertical.setBounds(getWidth() - scrollbar, trackTop(), scrollbar,
                       std::max(0, getHeight() - trackTop() - scrollbar));
    notes.setBounds(0, rosterTop, gridBounds().getRight(), std::max(0, gridBounds().getBottom() - rosterTop));
    updateScrollbars();
}

void Timeline::updateScrollbars()
{
    Tick last = playhead;
    for (const auto& region : session.regions)
        last = std::max(last, region.start + region.length);
    for (const auto& event : session.events)
        last = std::max(last, eventTick(event, session, timing));
    if (session.picture)
        last = std::max(last, timing.tickAt(session.picture->secondsAt(session.picture->frames)));
    const auto page = std::max(1.0, gridBounds().getWidth() / pixelsPerQuarter);
    const auto extent = std::max({64.0, static_cast<double>(last) / quarter + page + 16.0,
                                  horizontal.getCurrentRangeStart() + page});
    horizontal.setRangeLimits(0, extent, dontSendNotification);
    horizontal.setCurrentRange(horizontal.getCurrentRangeStart(), page, dontSendNotification);
    const auto visible = std::max(1, getHeight() - trackTop() - scrollbar);
    vertical.setRangeLimits(0, std::max(visible, contentHeight), dontSendNotification);
    vertical.setCurrentRange(vertical.getCurrentRangeStart(), visible, dontSendNotification);
}

void Timeline::scrollBarMoved(ScrollBar*, double) { repaint(); notes.repaint(); }

int Timeline::toX(Tick tick) const
{
    return headerWidth + roundToInt((static_cast<double>(tick) / quarter - horizontal.getCurrentRangeStart())
                                    * pixelsPerQuarter);
}

Tick Timeline::toTick(int x, bool snap) const
{
    const auto position = static_cast<Tick>(std::llround((horizontal.getCurrentRangeStart()
        + (x - headerWidth) / pixelsPerQuarter) * quarter));
    const auto grid = quarter / 4;
    return std::clamp<Tick>(snap ? ((position + grid / 2) / grid) * grid : position, 0, endOfTimeline);
}

Rectangle<int> Timeline::eventBounds(const Event& event) const
{
    const auto label = ui::eventLabel(event);
    const auto tick = eventTick(event, session, timing);
    const int width = std::clamp(16 + 7 * label.length(), 42, 190);
    int available = width;
    // Leave each later event selectable even when its label is close to an earlier one.
    auto next = endOfTimeline;
    for (const auto& item : session.events)
        if (item.lane == event.lane) {
            const auto at = eventTick(item, session, timing);
            if (at > tick)
                next = std::min(next, at);
        }
    if (next < endOfTimeline)
        available = std::max(4, std::min(width, toX(next) - toX(tick) - 2));
    const auto lane = laneBounds(event.lane);
    return {toX(tick) + 1, lane.getY() + 5, available, laneHeight - 10};
}

Rectangle<int> Timeline::regionBounds(const Region& region, int y) const
{
    return {toX(region.start) + 1, y + 5,
            std::max(4, toX(region.start + region.length) - toX(region.start) - 2), trackHeight - 10};
}

const Timeline::Row* Timeline::rowAt(int y) const
{
    if (y < trackTop() || y >= getHeight() - scrollbar || view != View::arrange)
        return nullptr;
    const auto relative = y - trackTop() + roundToInt(vertical.getCurrentRangeStart());
    for (const auto& row : rows)
        if (relative >= row.top && relative < row.top + row.height)
            return &row;
    return nullptr;
}

const Region* Timeline::regionAt(Point<int> point) const
{
    const auto* row = rowAt(point.y);
    if (row == nullptr || row->track == 0 || point.x < headerWidth)
        return nullptr;
    const int y = trackTop() + row->top - roundToInt(vertical.getCurrentRangeStart());
    // Very short and overlapping regions remain editable through the Regions menu.
    const auto selected = session.selection;
    if (selected.kind == SelectionKind::region)
        if (const auto* item = session.region(selected.id); item && item->track == row->track
            && regionBounds(*item, y).contains(point))
            return item;
    for (auto item = session.regions.rbegin(); item != session.regions.rend(); ++item)
        if (item->track == row->track && regionBounds(*item, y).contains(point))
            return &*item;
    return nullptr;
}

void Timeline::paintGrid(Graphics& g, Rectangle<int> bounds, bool ruler) const
{
    Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(bounds);
    const auto left = toTick(headerWidth, false);
    const auto right = toTick(gridBounds().getRight(), false);
    if (!ruler && pixelsPerQuarter >= 36.0) {
        g.setColour(ui::line.withAlpha(0.46f));
        for (auto beat = timing.nextBeat(left); beat <= right; beat = timing.nextBeat(beat)) {
            const int x = toX(beat);
            g.drawVerticalLine(x, static_cast<float>(bounds.getY()), static_cast<float>(bounds.getBottom()));
        }
    }
    int lastText = -100;
    for (auto bar = timing.barStart(left); bar <= right; bar = timing.nextBar(bar)) {
        const int x = toX(bar);
        g.setColour(ui::line);
        g.drawVerticalLine(x, static_cast<float>(bounds.getY()), static_cast<float>(bounds.getBottom()));
        if (ruler && x >= headerWidth && x - lastText >= 22) {
            g.setFont(ui::font(12, true));
            g.setColour(ui::muted);
            g.drawText(String(timing.barBeatAt(bar).bar), x + 7, 0, 60, rulerHeight, Justification::centredLeft);
            lastText = x;
        }
    }
}

void Timeline::paintShell(Graphics& g) const
{
    Rectangle<int> area(0, rosterTop, getWidth(), getHeight() - rosterTop - scrollbar);
    g.setColour(ui::panel);
    g.fillRect(area);
    auto content = area.reduced(30).removeFromTop(105);
    const auto* track = session.track(session.selectedTrack());
    const auto* region = session.selection.kind == SelectionKind::region ? session.region(session.selection.id) : nullptr;
    String title, context;
    switch (view) {
        case View::edit:
            title = "Region Editor";
            context = region ? asText(region->name) + String::fromUTF8("  ·  ") + asText(track->name) : "Select a MIDI region in Arrange.";
            break;
        case View::score:
            title = "Conductor Score";
            context = track ? asText(track->name) + String::fromUTF8("  ·  ") + asText(track->clef) + " clef" : "Full orchestra";
            break;
        case View::space:
            title = "Orchestra Stage";
            context = track ? asText(track->section) + String::fromUTF8("  ·  ") + asText(track->name)
                            : String(static_cast<int>(session.tracks.size())) + " instruments";
            break;
        case View::arrange: break;
    }
    g.setFont(ui::font(25, true));
    g.setColour(ui::ink);
    g.drawText(title, content.removeFromTop(37), Justification::centredLeft);
    g.setFont(ui::font(14));
    g.setColour(ui::muted);
    g.drawText(context, content.removeFromTop(27), Justification::centredLeft);
}

void Timeline::paint(Graphics& g)
{
    g.fillAll(ui::background);
    const auto grid = gridBounds();
    g.setColour(ui::raised);
    g.fillRect(0, 0, getWidth(), rulerHeight);
    g.setFont(ui::font(12, true));
    g.setColour(ui::ink);
    g.drawText("Conductor", 15, 0, headerWidth - 20, rulerHeight, Justification::centredLeft);
    for (int index = 0; index < 4; ++index) {
        const auto lane = static_cast<Lane>(index);
        const auto bounds = laneBounds(lane);
        g.setColour(index % 2 == 0 ? ui::panel : ui::background.brighter(0.018f));
        g.fillRect(bounds);
        const auto colour = ui::laneColour(lane);
        g.setColour(colour);
        g.fillRoundedRectangle(15.0f, bounds.getCentreY() - 3.0f, 6.0f, 6.0f, 2.0f);
        g.setFont(ui::font(12, true));
        g.drawText(ui::laneName(lane), 28, bounds.getY(), 126, laneHeight, Justification::centredLeft);
        const Event* active = nullptr;
        for (const auto& event : session.events)
            if (event.lane == lane && event.tick <= playhead)
                active = &event;
        if (active && lane != Lane::marker) {
            g.setColour(ui::muted);
            g.setFont(ui::font(11));
            g.drawText(ui::eventLabel(*active), 112, bounds.getY(), 88, laneHeight, Justification::centredRight);
        }
        g.setColour(ui::line);
        g.drawHorizontalLine(bounds.getBottom() - 1, 0.0f, static_cast<float>(bounds.getRight()));
    }
    if (view == View::edit) {
        g.setColour(ui::panel);
        g.fillRect(grid.withLeft(0).withTop(rosterTop));
    } else if (view != View::arrange) {
        paintShell(g);
    } else {
        const auto list = grid.withTop(trackTop()).withLeft(0);
        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(list);
        if (rows.empty()) {
            g.setFont(ui::font(14));
            g.setColour(ui::muted);
            g.drawText("Add an instrument to start arranging.", list.reduced(18).removeFromTop(30), Justification::centredLeft);
        }
        for (const auto& row : rows) {
            const int y = trackTop() + row.top - roundToInt(vertical.getCurrentRangeStart());
            const Rectangle<int> bounds(0, y, grid.getRight(), row.height);
            if (!bounds.intersects(list))
                continue;
            const auto shade = sectionColour(row.section);
            const bool selected = row.track != 0 && row.track == session.selectedTrack();
            g.setColour(row.track == 0 ? ui::raised : selected ? ui::accent.withAlpha(0.09f) : ui::panel);
            g.fillRect(bounds.withWidth(row.track == 0 ? grid.getRight() : headerWidth));
            if (row.track == 0) {
                g.setFont(ui::font(11, true));
                g.setColour(shade);
                g.drawText(asText(row.section), 15, y, headerWidth - 18, row.height, Justification::centredLeft);
            } else if (const auto* track = session.track(row.track)) {
                g.setFont(ui::font(13, selected));
                g.setColour(shade.withAlpha(selected ? 1.0f : 0.60f));
                g.fillRoundedRectangle(15.0f, y + 8.0f, 3.0f, 18.0f, 1.0f);
                g.setColour(ui::ink);
                g.drawFittedText(asText(track->name), 28, y, headerWidth - 37, row.height, Justification::centredLeft, 1);
            }
            g.setColour(ui::line.withAlpha(0.7f));
            g.drawHorizontalLine(bounds.getBottom() - 1, 0.0f, static_cast<float>(bounds.getRight()));
        }
        paintGrid(g, grid.withTop(trackTop()), false);
        g.reduceClipRegion(grid.withTop(trackTop()));
        auto paintRegion = [&](const Region& region, int y, Colour colour, bool selected) {
            auto bounds = regionBounds(region, y).toFloat();
            g.setColour(colour.withAlpha(selected ? 0.38f : 0.22f));
            g.fillRoundedRectangle(bounds, 4.0f);
            g.setColour(colour.withAlpha(selected ? 1.0f : 0.62f));
            g.drawRoundedRectangle(bounds.reduced(0.5f), 4.0f, selected ? 1.7f : 1.0f);
            if (bounds.getWidth() > 28) {
                g.setFont(ui::font(12, selected));
                g.setColour(ui::ink);
                g.drawFittedText(asText(region.name), bounds.toNearestInt().reduced(7, 0), Justification::centredLeft, 1);
            }
        };
        for (const auto& row : rows) {
            const int y = trackTop() + row.top - roundToInt(vertical.getCurrentRangeStart());
            if (row.track == 0 || y + row.height <= trackTop() || y >= grid.getBottom())
                continue;
            const auto shade = sectionColour(row.section);
            const Region* chosen = nullptr;
            for (const auto& region : session.regions) {
                if (region.track != row.track || !regionBounds(region, y).intersects(grid))
                    continue;
                if (session.selection == Selection{SelectionKind::region, region.id})
                    chosen = &region;
                else
                    paintRegion(region, y, shade, false);
            }
            if (chosen && (!drag || drag->original.id != chosen->id))
                paintRegion(*chosen, y, shade, true);
            if (drag && drag->preview.track == row.track)
                paintRegion(drag->preview, y, shade, true);
        }
    }
    if (view == View::arrange) {
        const auto row = grid.withLeft(0).withTop(rosterTop).withBottom(trackTop());
        g.setColour(session.selection.kind == SelectionKind::picture ? ui::raised : ui::panel);
        g.fillRect(row);
        g.setColour(ui::ink);
        g.setFont(ui::font(12, true));
        g.drawText("Video", 15, rosterTop, headerWidth - 20, pictureLaneHeight, Justification::centredLeft);
        paintGrid(g, row.withLeft(headerWidth), false);
        g.setColour(ui::line);
        g.drawHorizontalLine(row.getBottom() - 1, 0.0f, static_cast<float>(row.getRight()));
        if (const auto& picture = session.picture) {
            const auto start = toX(timing.tickAt(picture->secondsAt(0)));
            const auto end = toX(timing.tickAt(picture->secondsAt(picture->frames)));
            auto clip = Rectangle<int>(start + 1, rosterTop + 5, std::max(2, end - start - 1), pictureLaneHeight - 10);
            clip = clip.getIntersection(row.withLeft(headerWidth));
            g.setColour(ui::accent.withAlpha(0.17f));
            g.fillRoundedRectangle(clip.toFloat(), 4.0f);
            if (picture->loop) {
                const auto in = toX(timing.tickAt(picture->secondsAt(picture->loop->in)));
                const auto out = toX(timing.tickAt(picture->secondsAt(picture->loop->out)));
                const auto range = Rectangle<int>(in, row.getBottom() - 5, std::max(1, out - in), 3);
                g.setColour(ui::accent.withAlpha(picture->loop->enabled ? 1.0f : 0.35f));
                g.fillRect(range.getIntersection(row.withLeft(headerWidth)));
            }
            g.setColour(ui::accent);
            g.drawFittedText(asText(picture->path).fromLastOccurrenceOf("/", false, false)
                                 .fromLastOccurrenceOf("\\", false, false),
                             clip.reduced(8, 0), Justification::centredLeft, 1);
        } else {
            g.setColour(ui::muted);
            g.drawText("Double-click to import picture", row.withLeft(headerWidth).reduced(10, 0), Justification::centredLeft);
        }
    }
    paintGrid(g, grid.withHeight(rulerHeight), true);
    paintGrid(g, grid.withTop(rulerHeight).withBottom(rosterTop), false);
    g.setColour(ui::line);
    g.drawVerticalLine(headerWidth - 1, 0.0f, static_cast<float>(view == View::arrange ? grid.getBottom() : rosterTop));
    Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(grid);
    auto paintEvent = [&](const Event& event) {
        const auto bounds = eventBounds(event);
        if (!bounds.intersects(grid))
            return;
        const auto colour = event.frame ? ui::accent : ui::laneColour(event.lane);
        const bool selected = session.selection == Selection{SelectionKind::conductor, event.id};
        g.setColour(colour.withAlpha(selected ? 0.34f : 0.16f));
        g.fillRoundedRectangle(bounds.toFloat(), 4.0f);
        g.setColour(colour);
        if (selected)
            g.drawRoundedRectangle(bounds.toFloat().reduced(0.5f), 4.0f, 1.2f);
        if (bounds.getWidth() >= 16) {
            g.setFont(ui::font(12, selected));
            g.drawFittedText(ui::eventLabel(event), bounds.reduced(7, 0), Justification::centredLeft, 1);
        }
    };
    const Event* selectedEvent = nullptr;
    for (const auto& event : session.events)
        if (session.selection == Selection{SelectionKind::conductor, event.id})
            selectedEvent = &event;
        else
            paintEvent(event);
    if (selectedEvent)
        paintEvent(*selectedEvent);
    const auto x = toX(playhead);
    g.setColour(ui::accent.withAlpha(0.9f));
    g.drawVerticalLine(x, 0.0f, static_cast<float>(view == View::arrange ? grid.getBottom() : rosterTop));
    Path flag;
    flag.addTriangle(static_cast<float>(x - 4), 0.0f, static_cast<float>(x + 4), 0.0f,
                     static_cast<float>(x), 8.0f);
    g.fillPath(flag);
}

void Timeline::mouseDown(const MouseEvent& e)
{
    if (e.x >= gridBounds().getRight() || e.y >= gridBounds().getBottom())
        return;
    if (e.y < rulerHeight) {
        if (e.x >= headerWidth) {
            scrubbing = true;
            pictureScrub = session.picture.has_value() && scrubPicture;
            if (pictureScrub)
                scrubPicture(toTick(e.x, false));
            else
                seek(toTick(e.x, !e.mods.isAltDown()));
        }
        return;
    }
    if (e.y < rosterTop) {
        const auto lane = static_cast<Lane>((e.y - rulerHeight) / laneHeight);
        if (e.x < headerWidth)
            return;
        for (auto event = session.events.rbegin(); event != session.events.rend(); ++event) {
            if (event->lane == lane && eventBounds(*event).contains(e.getPosition())) {
                select({SelectionKind::conductor, event->id});
                if (e.getNumberOfClicks() > 1 && seekEvent)
                    seekEvent(*event);
                return;
            }
        }
        if (e.getNumberOfClicks() > 1)
            createEvent(lane, toTick(e.x, true));
        else
            seek(toTick(e.x, !e.mods.isAltDown()));
        return;
    }
    if (view == View::arrange && e.y < trackTop()) {
        select({SelectionKind::picture, 0});
        if (!session.picture && e.getNumberOfClicks() > 1 && importPicture)
            importPicture();
        if (session.picture && e.x >= headerWidth && scrubPicture) {
            scrubbing = pictureScrub = true;
            scrubPicture(toTick(e.x, false));
        }
        return;
    }
    const auto* row = rowAt(e.y);
    if (!row || row->track == 0)
        return;
    if (const auto* item = regionAt(e.getPosition())) {
        if (e.getNumberOfClicks() > 1 && openRegion) {
            openRegion(item->id);
            return;
        }
        const auto original = *item;
        const auto bounds = regionBounds(original, trackTop() + row->top - roundToInt(vertical.getCurrentRangeStart()));
        auto mode = DragMode::move;
        if (bounds.getWidth() >= 16) {
            if (e.x < bounds.getX() + 6) mode = DragMode::left;
            else if (e.x >= bounds.getRight() - 6) mode = DragMode::right;
        }
        select({SelectionKind::region, original.id});
        drag = Drag{original, original, mode, e.x};
    } else {
        const auto track = row->track;
        select({SelectionKind::track, track});
        if (e.x >= headerWidth) {
            seek(toTick(e.x, !e.mods.isAltDown()));
            if (e.getNumberOfClicks() > 1)
                createRegion(track, toTick(e.x, true));
        }
    }
}

void Timeline::mouseDrag(const MouseEvent& e)
{
    if (scrubbing) {
        const auto x = std::clamp(e.x, headerWidth, gridBounds().getRight());
        if (pictureScrub)
            scrubPicture(toTick(x, false));
        else
            seek(toTick(x, !e.mods.isAltDown()));
        return;
    }
    if (!drag)
        return;
    const auto& original = drag->original;
    auto& preview = drag->preview;
    if (std::abs(e.getDistanceFromDragStartX()) < 2 && std::abs(e.getDistanceFromDragStartY()) < 2) {
        preview = original;
        repaint();
        return;
    }
    const auto delta = static_cast<Tick>(std::llround((e.x - drag->x) / pixelsPerQuarter * quarter));
    auto snap = [&](Tick tick) {
        const auto grid = quarter / 4;
        return e.mods.isAltDown() ? tick : ((tick + grid / 2) / grid) * grid;
    };
    if (drag->mode == DragMode::move) {
        preview.start = std::clamp<Tick>(snap(original.start + delta), 0, endOfTimeline - original.length);
        if (const auto* row = rowAt(e.y); row && row->track)
            preview.track = row->track;
    } else if (drag->mode == DragMode::left) {
        const auto end = original.start + original.length;
        preview.start = std::clamp<Tick>(snap(original.start + delta), 0, end - 1);
        preview.length = end - preview.start;
    } else {
        const auto end = std::clamp<Tick>(snap(original.start + original.length + delta), original.start + 1, endOfTimeline);
        preview.length = end - original.start;
    }
    repaint();
}

void Timeline::mouseUp(const MouseEvent&)
{
    scrubbing = false;
    if (drag) {
        const auto movement = *drag;
        drag.reset();
        if (movement.original != movement.preview)
            editRegion(movement.preview);
        repaint();
    }
}

void Timeline::mouseMove(const MouseEvent& e)
{
    auto cursor = MouseCursor::NormalCursor;
    if (const auto* item = regionAt(e.getPosition())) {
        const auto left = toX(item->start);
        const auto right = toX(item->start + item->length);
        cursor = right - left >= 16 && (e.x < left + 7 || e.x >= right - 7)
            ? MouseCursor::LeftRightResizeCursor : MouseCursor::DraggingHandCursor;
    }
    setMouseCursor(cursor);
}

void Timeline::mouseWheelMove(const MouseEvent&, const MouseWheelDetails& wheel)
{
    if (wheel.deltaX != 0 || view != View::arrange)
        horizontal.setCurrentRangeStart(horizontal.getCurrentRangeStart()
                                        - (wheel.deltaX != 0 ? wheel.deltaX : wheel.deltaY) * 10);
    else
        vertical.setCurrentRangeStart(vertical.getCurrentRangeStart() - wheel.deltaY * 125);
}

} // namespace daw
