#include "Timeline.h"
#include "Project.h"

#include <algorithm>
#include <cmath>

namespace daw {
using namespace juce;

namespace ui {
String laneName(Lane lane)
{
    switch (lane) {
        case Lane::tempo: return "Tempo";
        case Lane::meter: return "Time Signature";
        case Lane::key: return "Key";
        case Lane::marker: return "Marker";
    }
    return {};
}

Colour laneColour(Lane lane)
{
    switch (lane) {
        case Lane::tempo: return strings;
        case Lane::meter: return muted;
        case Lane::key: return muted;
        case Lane::marker: return ink;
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

const Event* conductorAt(const Session& session, Lane lane, Tick tick)
{
    for (auto event = session.events.rbegin(); event != session.events.rend(); ++event)
        if (event->lane == lane && event->tick <= tick)
            return &*event;
    return nullptr;
}

String frameRateLabel(FrameRate rate)
{
    if (rate.denominator == 1)
        return String(rate.numerator) + " fps";
    return String(static_cast<double>(rate.numerator) / rate.denominator, 2) + " fps";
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
constexpr int headerWidth = ui::trackHeaderWidth;
constexpr int rulerHeight = 28;
constexpr int scrollbar = 10;
constexpr int sectionHeight = 20;
constexpr int trackHeight = 28;
constexpr int armX = headerWidth - 92;
Rectangle<int> armBounds(int y) { return {armX, y + 5, 18, 18}; }
Rectangle<int> mixBounds(int y, bool solo) { return {armX - (solo ? 20 : 40), y + 5, 18, 18}; }
constexpr std::array lanes{Lane::marker, Lane::tempo, Lane::meter, Lane::key};
}

Timeline::Timeline(const Session& document, const TimeMap& map)
    : notes(*this, document, map), scorePage(document, map, *this), stage(document), session(document), timing(map)
{
    addChildComponent(notes);
    addChildComponent(stage);
    addChildComponent(scoreViewport);
    addChildComponent(scorePalette);
    scoreViewport.setViewedComponent(&scorePage, false);
    scoreViewport.setScrollBarsShown(true, false);
    scoreViewport.setScrollBarThickness(scrollbar);
    scoreViewport.getVerticalScrollBar().setColour(ScrollBar::thumbColourId, ui::strongLine);
    addAndMakeVisible(globalTracks);
    globalTracks.setComponentID("global-tracks");
    globalTracks.setTooltip("Show or hide the pinned global tracks");
    globalTracks.onClick = [this] {
        const bool collapsed = !globalTracks.getToggleState();
        globalTracks.setToggleState(collapsed, dontSendNotification);
        globalTracks.setButtonText(collapsed ? "Global Tracks  +" : "Global Tracks");
        resized();
        repaint();
        if (globalLayoutChanged)
            globalLayoutChanged();
    };
    for (auto* bar : {&horizontal, &vertical}) {
        addAndMakeVisible(*bar);
        bar->setAutoHide(false);
        bar->setColour(ScrollBar::thumbColourId, ui::strongLine);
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
    scorePage.rebuild();
    scorePage.refresh(gridBounds().getRight(), scoreViewport.getHeight(), scorePalette.getWidth());
    stage.refresh();
    repaint();
}

void Timeline::setView(View newView)
{
    view = newView;
    vertical.setVisible(view == View::arrange);
    notes.setVisible(view == View::edit);
    scoreViewport.setVisible(view == View::score);
    scorePalette.setVisible(view == View::score);
    scorePage.hideActions();
    stage.setVisible(view == View::space);
    notes.refresh();
    resized();
    repaint();
}

void Timeline::setInspectorInset(int width)
{
    if (inspectorInset == width)
        return;
    inspectorInset = width;
    resized();
    repaint();
}

void Timeline::setCueTitle(String title) { scorePage.setCueTitle(std::move(title)); }

void Timeline::setScorePart(Id part)
{
    scorePage.setPart(part);
    scoreViewport.setViewPosition(0, 0);
    resized();
    repaint();
}

void Timeline::setPictureThumbnails(const std::vector<PictureThumbnail>& frames)
{
    thumbnails = frames;
    repaint(videoLaneBounds());
}

void Timeline::setPlayhead(Tick position, bool follow)
{
    playhead = position;
    notes.setPlayhead(position);
    updateScrollbars();
    const auto columns = workspaceColumns();
    if (follow && (playheadX() < columns.getStart() || playheadX() > columns.getEnd() - 12))
        horizontal.setCurrentRangeStart(std::max(0.0, static_cast<double>(position) / quarter - 0.5));
    repaint();
    if (view == View::score)
        scorePage.repaint();
}

void Timeline::zoom(double multiplier)
{
    const auto x = playheadX();
    const auto columns = workspaceColumns();
    pixelsPerQuarter = std::clamp(pixelsPerQuarter * multiplier, 14.0, 270.0);
    updateScrollbars();
    if (columns.contains(x))
        horizontal.setCurrentRangeStart(std::max(0.0, static_cast<double>(playhead) / quarter
                                        - (x - columns.getStart()) / pixelsPerQuarter));
    repaint();
    notes.repaint();
    scorePage.hideActions();
    scorePage.repaint();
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

int Timeline::conductorLaneHeight() const { return view == View::score ? 16 : 24; }

int Timeline::videoLaneTop() const { return rulerHeight + static_cast<int>(lanes.size()) * conductorLaneHeight(); }

Rectangle<int> Timeline::laneBounds(Lane lane) const
{
    if (globalTracks.getToggleState())
        return {};
    const auto index = std::ranges::find(lanes, lane) - lanes.begin();
    const auto height = conductorLaneHeight();
    return {0, rulerHeight + static_cast<int>(index) * height, getWidth(), height};
}

Rectangle<int> Timeline::videoLaneBounds() const
{
    if (globalTracks.getToggleState())
        return {};
    return {0, videoLaneTop(), getWidth(), view == View::score ? 36 : 50};
}

int Timeline::globalHeight() const { return std::max(rulerHeight, videoLaneBounds().getBottom()); }

Rectangle<int> Timeline::gridBounds() const
{
    return {headerWidth, 0, std::max(0, getWidth() - inspectorInset - scrollbar - headerWidth),
            std::max(0, getHeight() - scrollbar)};
}

Range<int> Timeline::conductorColumns() const
{
    if (view == View::score)
        return scorePage.measureColumns();
    return Range<int>::withStartAndLength(headerWidth, std::max(0, getWidth() - headerWidth));
}

Range<int> Timeline::workspaceColumns() const
{
    return view == View::score ? conductorColumns() : gridBounds().getHorizontalRange();
}

int Timeline::editorLeft() const { return headerWidth; }

void Timeline::drawEditorGrid(Graphics& g, Rectangle<int> bounds) const { paintGrid(g, bounds, false); }

void Timeline::resized()
{
    const int top = globalHeight();
    const int bottom = gridBounds().getBottom();
    const int right = gridBounds().getRight();
    globalTracks.setBounds(8, 3, 116, rulerHeight - 6);
    vertical.setBounds(right, top, scrollbar, std::max(0, bottom - top));
    notes.setBounds(0, top, right, std::max(0, bottom - top));
    scoreViewport.setBounds(0, top, right + scrollbar, std::max(0, bottom - top));
    // Reserve the vertical scrollbar gutter so the score never has an independent horizontal offset.
    const auto paletteWidth = std::clamp(right / 5, 132, 191);
    scorePage.refresh(right, scoreViewport.getHeight(), paletteWidth);
    scorePalette.setBounds(0, top, paletteWidth, std::max(0, bottom - top));
    stage.setBounds(0, top, right + scrollbar, std::max(0, bottom - top));
    const auto columns = workspaceColumns();
    horizontal.setBounds(columns.getStart(), bottom, columns.getLength(), scrollbar);
    updateScrollbars();
}

void Timeline::updateScrollbars()
{
    Tick last = playhead;
    for (const auto& region : session.regions)
        last = std::max(last, region.start + region.length);
    for (const auto& event : session.events)
        last = std::max(last, eventTick(event, session, timing));
    for (const auto& rest : session.score.rests)
        last = std::max(last, rest.tick + rest.length);
    for (const auto& mark : session.score.text)
        last = std::max(last, mark.tick + mark.length);
    if (session.picture)
        last = std::max(last, timing.tickAt(session.picture->secondsAt(session.picture->frames)));
    const auto page = std::max(1.0, conductorColumns().getLength() / pixelsPerQuarter);
    const auto extent = std::max({64.0, static_cast<double>(last) / quarter + page + 16.0,
                                  horizontal.getCurrentRangeStart() + page});
    horizontal.setRangeLimits(0, extent, dontSendNotification);
    horizontal.setCurrentRange(horizontal.getCurrentRangeStart(), page, dontSendNotification);
    const auto visible = std::max(1, getHeight() - globalHeight() - scrollbar);
    vertical.setRangeLimits(0, std::max(visible, contentHeight), dontSendNotification);
    vertical.setCurrentRange(vertical.getCurrentRangeStart(), visible, dontSendNotification);
}

void Timeline::scrollBarMoved(ScrollBar*, double)
{
    repaint();
    notes.repaint();
    scorePage.hideActions();
    scorePage.repaint();
}

int Timeline::toX(Tick tick) const
{
    return conductorColumns().getStart() + roundToInt(
        (static_cast<double>(tick) / quarter - horizontal.getCurrentRangeStart()) * pixelsPerQuarter);
}

Tick Timeline::toTick(int x, bool snap) const
{
    const auto position = static_cast<Tick>(std::llround((horizontal.getCurrentRangeStart()
        + (x - conductorColumns().getStart()) / pixelsPerQuarter) * quarter));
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
    return {toX(tick) + 1, lane.getY() + 2, available, lane.getHeight() - 4};
}

Rectangle<int> Timeline::regionBounds(const Region& region, int y) const
{
    return {toX(region.start) + 1, y + 2,
            std::max(4, toX(region.start + region.length) - toX(region.start) - 2), trackHeight - 4};
}

const Timeline::Row* Timeline::rowAt(int y) const
{
    if (y < globalHeight() || y >= getHeight() - scrollbar || view != View::arrange)
        return nullptr;
    const auto relative = y - globalHeight() + roundToInt(vertical.getCurrentRangeStart());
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
    const int y = globalHeight() + row->top - roundToInt(vertical.getCurrentRangeStart());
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

std::vector<Timeline::MeasureLine> Timeline::visibleMeasures(Range<int> columns) const
{
    std::vector<MeasureLine> measures;
    if (columns.isEmpty())
        return measures;
    const auto first = timing.barStart(toTick(columns.getStart(), false));
    const auto last = toTick(columns.getEnd(), false);
    for (auto bar = first; bar <= last; bar = timing.nextBar(bar)) {
        const auto x = toX(bar);
        if (columns.contains(x))
            measures.push_back({x, timing.barBeatAt(bar).bar});
    }
    return measures;
}

void Timeline::paintGrid(Graphics& g, Rectangle<int> bounds, bool ruler) const
{
    Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(bounds);
    if (!ruler && pixelsPerQuarter >= 36.0) {
        const auto left = toTick(bounds.getX(), false);
        const auto right = toTick(bounds.getRight(), false);
        g.setColour(ui::line.withAlpha(0.46f));
        for (auto beat = timing.nextBeat(left); beat <= right; beat = timing.nextBeat(beat)) {
            const int x = toX(beat);
            g.drawVerticalLine(x, static_cast<float>(bounds.getY()), static_cast<float>(bounds.getBottom()));
        }
    }
    int lastText = -100;
    for (const auto [x, number] : visibleMeasures(bounds.getHorizontalRange())) {
        g.setColour(ui::line);
        g.drawVerticalLine(x, static_cast<float>(bounds.getY()), static_cast<float>(bounds.getBottom()));
        if (ruler && x - lastText >= 22) {
            g.setFont(ui::font(12, true));
            g.setColour(ui::muted);
            g.drawText(String(number), x + 7, 0, 60, rulerHeight, Justification::centredLeft);
            lastText = x;
        }
    }
}

void Timeline::paintArrange(Graphics& g) const
{
    const auto grid = gridBounds();
    const int top = globalHeight();
    const auto list = grid.withTop(top).withLeft(0);
    Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(list);
    if (rows.empty()) {
        g.setFont(ui::font(13));
        g.setColour(ui::muted);
        g.drawText("Add an instrument to start arranging.", list.reduced(12).removeFromTop(28), Justification::centredLeft);
    }
    const auto scroll = roundToInt(vertical.getCurrentRangeStart());
    for (const auto& row : rows) {
        const int y = top + row.top - scroll;
        const Rectangle<int> bounds(0, y, grid.getRight(), row.height);
        if (!bounds.intersects(list))
            continue;
        const auto shade = ui::familyColour(row.section);
        if (row.track == 0) {
            g.setColour(shade.withAlpha(0.08f));
            g.fillRect(bounds);
            g.setColour(shade.withAlpha(ui::familyFill));
            g.fillRect(bounds.withWidth(headerWidth));
            g.setFont(ui::font(11, true));
            g.setColour(ui::ink);
            g.drawFittedText(asText(row.section).toUpperCase(), 15, y, headerWidth - 20, row.height,
                             Justification::centredLeft, 1);
        } else if (const auto* track = session.track(row.track)) {
            const bool selected = row.track == session.selectedTrack();
            g.setColour(selected ? ui::panel.interpolatedWith(ui::accent, 0.16f) : ui::panel);
            g.fillRect(bounds.withWidth(headerWidth));
            g.setColour(shade);
            g.fillRect(0, y + 1, 3, row.height - 2);
            const auto* patch = patchFor(*track, Articulation::sustain);
            const int labelWidth = armX - 56;
            g.setFont(ui::font(11.5f, selected));
            g.setColour(ui::ink);
            g.drawFittedText(asText(track->name), 15, y, labelWidth, row.height, Justification::centredLeft, 1);
            const bool armed = track->input.armed;
            const auto button = armBounds(y).toFloat();
            g.setColour(armed ? ui::record.withAlpha(recording ? 0.80f : 0.21f) : ui::control);
            g.fillRoundedRectangle(button, ui::controlRadius);
            g.setColour(armed ? ui::record : ui::line);
            g.drawRoundedRectangle(button.reduced(0.5f), ui::controlRadius, 1.0f);
            g.setColour(armed ? ui::ink : track->kind == TrackKind::staffOnly ? ui::disabled : ui::muted);
            g.setFont(ui::font(10, true));
            g.drawText("R", button.toNearestInt(), Justification::centred);
            for (const bool solo : {false, true}) {
                const auto mixButton = mixBounds(y, solo).toFloat();
                const bool on = solo ? track->mix.solo : track->mix.mute;
                const auto accent = solo ? ui::amber : ui::accent;
                g.setColour(on ? accent.withAlpha(0.27f) : ui::control);
                g.fillRoundedRectangle(mixButton, ui::controlRadius);
                g.setColour(on ? accent : ui::line);
                g.drawRoundedRectangle(mixButton.reduced(0.5f), ui::controlRadius, 1);
                g.setColour(on ? ui::ink : ui::muted);
                g.drawText(solo ? "S" : "M", mixButton.toNearestInt(), Justification::centred);
            }
            if (patch) {
                const Rectangle<float> badge(headerWidth - 68.0f, y + 6.0f, 62.0f, row.height - 12.0f);
                g.setColour(ui::control);
                g.fillRoundedRectangle(badge, ui::controlRadius);
                g.setColour(ui::muted);
                g.setFont(ui::font(10));
                g.drawText(asText(patch->name), badge.toNearestInt().reduced(4, 0), Justification::centred, true);
            }
        }
        g.setColour(ui::line);
        g.drawHorizontalLine(bounds.getBottom() - 1, 0.0f, static_cast<float>(bounds.getRight()));
    }
    paintGrid(g, grid.withTop(top), false);
    g.reduceClipRegion(grid.withTop(top));
    auto paintRegion = [&](const Region& region, int y, Colour colour, bool selected) {
        const auto bounds = regionBounds(region, y).toFloat();
        g.setColour(colour.withAlpha(ui::familyFill));
        g.fillRoundedRectangle(bounds, ui::panelRadius);
        g.setColour(selected ? ui::focus : colour);
        g.drawRoundedRectangle(bounds.reduced(0.5f), ui::panelRadius, 1.0f);
        Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(bounds.toNearestInt().reduced(2));
        if (bounds.getWidth() > 28) {
            g.setFont(ui::font(11.5f, selected));
            g.setColour(ui::ink);
            g.drawFittedText(asText(region.name), bounds.toNearestInt().reduced(5, 0).removeFromTop(14),
                             Justification::centredLeft, 1);
            g.setColour(colour.withAlpha(0.8f));
            for (const auto& note : region.notes) {
                if (note.start >= region.length)
                    continue;
                const auto x = toX(region.start + note.start);
                const auto end = toX(region.start + std::min(region.length, note.start + note.length));
                const auto bottom = bounds.getBottom() - 3.0f - 6.0f * note.pitch / 127.0f;
                g.fillRect(static_cast<float>(x), bottom, static_cast<float>(std::max(1, end - x)), 1.0f);
            }
        }
    };
    for (const auto& row : rows) {
        const int y = top + row.top - scroll;
        if (row.track == 0 || y + row.height <= top || y >= grid.getBottom())
            continue;
        const auto shade = ui::familyColour(row.section);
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

void Timeline::paintVideo(Graphics& g) const
{
    const auto row = videoLaneBounds();
    const auto columns = conductorColumns();
    const Rectangle<int> grid(columns.getStart(), row.getY(), columns.getLength(), row.getHeight());
    g.setColour(session.selection.kind == SelectionKind::picture ? ui::raised : ui::panel);
    g.fillRect(row);
    g.setColour(ui::ink);
    g.setFont(ui::font(12, true));
    g.drawText("Video", row.withWidth(columns.getStart()).reduced(15, 0), Justification::centredLeft);
    paintGrid(g, grid, false);
    g.setColour(ui::line);
    g.drawHorizontalLine(row.getBottom() - 1, 0.0f, static_cast<float>(row.getRight()));
    if (const auto& picture = session.picture) {
        const auto start = toX(timing.tickAt(picture->secondsAt(0)));
        const auto end = toX(timing.tickAt(picture->secondsAt(picture->frames)));
        const Rectangle<int> clip(start + 1, row.getY() + 3, std::max(2, end - start - 1), row.getHeight() - 6);
        auto visible = clip.getIntersection(grid);
        if (visible.isEmpty())
            return;
        g.setColour(ui::strings.withAlpha(ui::familyFill));
        g.fillRoundedRectangle(visible.toFloat(), ui::controlRadius);
        g.setColour(ui::strings);
        g.drawRoundedRectangle(visible.toFloat().reduced(0.5f), ui::controlRadius, 1.0f);
        auto content = visible.reduced(2, 2);
        auto title = content.removeFromTop(15).reduced(5, 0);
        if (title.getWidth() >= 120) {
            g.setFont(ui::readoutFont(10));
            g.setColour(ui::muted);
            g.drawText(ui::frameRateLabel(picture->rate), title.removeFromRight(68), Justification::centredRight);
        }
        g.setColour(ui::ink);
        g.setFont(ui::font(11.5f, true));
        g.drawFittedText(asText(picture->path).fromLastOccurrenceOf("/", false, false)
                             .fromLastOccurrenceOf("\\", false, false),
                         title, Justification::centredLeft, 1);
        {
            Graphics::ScopedSaveState state(g);
            g.reduceClipRegion(content);
            for (const auto& frame : thumbnails) {
                const auto x = toX(timing.tickAt(picture->secondsAt(frame.frame)));
                const int halfTile = std::clamp(clip.getWidth() / 16 - 1, 1, content.getHeight() * 8 / 9);
                const Rectangle<int> tile(x - halfTile, content.getY(), 2 * halfTile, content.getHeight());
                if (tile.intersects(content)) {
                    Graphics::ScopedSaveState tileClip(g);
                    g.reduceClipRegion(tile);
                    g.drawImageWithin(frame.image, tile.getX(), tile.getY(), tile.getWidth(), tile.getHeight(),
                                      RectanglePlacement::fillDestination);
                }
            }
        }
        if (visible.getWidth() >= 154) {
            auto codes = visible.reduced(3, 2).removeFromBottom(14);
            g.setFont(ui::readoutFont(10));
            auto timestamp = [&](const std::string& value, Rectangle<int> bounds) {
                g.setColour(ui::background.withAlpha(0.85f));
                g.fillRect(bounds);
                g.setColour(ui::ink);
                g.drawText(asText(value), bounds, Justification::centred);
            };
            if (start >= grid.getX())
                timestamp(picture->startTimecode, codes.removeFromLeft(70));
            if (end <= grid.getRight())
                timestamp(picture->timecodeAt(picture->frames - 1), codes.removeFromRight(70));
        }
        if (picture->loop) {
            const auto in = toX(timing.tickAt(picture->secondsAt(picture->loop->in)));
            const auto out = toX(timing.tickAt(picture->secondsAt(picture->loop->out)));
            const Rectangle<int> range(in, row.getBottom() - 4, std::max(1, out - in), 2);
            g.setColour(ui::accent.withAlpha(picture->loop->enabled ? 1.0f : 0.35f));
            g.fillRect(range.getIntersection(grid));
        }
    } else {
        g.setColour(ui::muted);
        g.setFont(ui::font(11.5f));
        g.drawText("Double-click to import picture", grid.reduced(8, 0), Justification::centredLeft);
    }
}

void Timeline::paint(Graphics& g)
{
    g.fillAll(ui::background);
    const auto grid = gridBounds();
    const auto columns = conductorColumns();
    const Rectangle<int> conductor(columns.getStart(), 0, columns.getLength(), globalHeight());
    g.setColour(ui::raised);
    g.fillRect(0, 0, getWidth(), rulerHeight);
    paintGrid(g, conductor.withHeight(rulerHeight), true);

    const bool expanded = !globalTracks.getToggleState();
    if (expanded) {
        for (const auto lane : lanes) {
            const auto bounds = laneBounds(lane);
            g.setColour(ui::panel);
            g.fillRect(bounds);
            g.setColour(ui::laneColour(lane));
            g.fillRoundedRectangle(15.0f, bounds.getCentreY() - 3.0f, 6.0f, 6.0f, 2.0f);
            g.setFont(ui::font(12));
            g.setColour(ui::ink);
            g.drawText(ui::laneName(lane), 28, bounds.getY(), 112, bounds.getHeight(), Justification::centredLeft);
            if (lane != Lane::marker)
                if (const auto* active = ui::conductorAt(session, lane, playhead)) {
                    g.setColour(ui::muted);
                    g.setFont(ui::readoutFont(10));
                    g.drawFittedText(ui::eventLabel(*active), 130, bounds.getY(), std::max(0, conductor.getX() - 140), bounds.getHeight(),
                                     Justification::centredRight, 1);
                }
            g.setColour(ui::line);
            g.drawHorizontalLine(bounds.getBottom() - 1, 0.0f, static_cast<float>(bounds.getRight()));
        }
        const auto eventArea = conductor.withTop(rulerHeight).withBottom(videoLaneTop());
        paintGrid(g, eventArea, false);
        paintVideo(g);
        const auto bpmY = [&](double bpm) {
            return laneBounds(Lane::tempo).getBottom() - 3.0f - 10.0f * static_cast<float>(
                std::clamp((std::log2(bpm) - std::log2(30.0)) / 4.0, 0.0, 1.0));
        };
        {
            Graphics::ScopedSaveState state(g);
            g.reduceClipRegion(laneBounds(Lane::tempo).getIntersection(eventArea));
            const Event* previous = nullptr;
            g.setColour(ui::strings.withAlpha(0.7f));
            for (const auto& tempo : session.events) {
                if (tempo.lane != Lane::tempo)
                    continue;
                const auto x = static_cast<float>(toX(tempo.tick));
                if (previous && x >= columns.getStart() && toX(previous->tick) < columns.getEnd()) {
                    const auto y = bpmY(previous->bpm);
                    g.drawLine(static_cast<float>(std::max(columns.getStart(), toX(previous->tick))), y,
                               std::min(static_cast<float>(columns.getEnd()), x), y, 1.0f);
                    g.drawLine(x, y, x, bpmY(tempo.bpm), 1.0f);
                }
                previous = &tempo;
            }
            if (previous && toX(previous->tick) < columns.getEnd())
                g.drawLine(static_cast<float>(std::max(columns.getStart(), toX(previous->tick))), bpmY(previous->bpm),
                           static_cast<float>(columns.getEnd()), bpmY(previous->bpm), 1.0f);
        }
        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(eventArea);
        auto paintEvent = [&](const Event& event) {
            const auto bounds = eventBounds(event);
            if (!bounds.intersects(conductor))
                return;
            const auto colour = event.frame ? ui::accent : ui::laneColour(event.lane);
            const bool selected = session.selection == Selection{SelectionKind::conductor, event.id};
            if (selected) {
                g.setColour(ui::accent.withAlpha(0.16f));
                g.fillRoundedRectangle(bounds.toFloat(), ui::controlRadius);
                g.setColour(ui::focus);
                g.drawRoundedRectangle(bounds.toFloat().reduced(0.5f), ui::controlRadius, 1.0f);
            }
            g.setColour(colour);
            if (event.lane == Lane::marker) {
                Path flag;
                const auto x = static_cast<float>(bounds.getX());
                const auto y = static_cast<float>(bounds.getY() + 3);
                flag.addTriangle(x + 1, y, x + 7, y, x + 4, y + 5);
                g.fillPath(flag);
            } else if (event.lane == Lane::tempo) {
                g.fillEllipse(bounds.getX() - 3.0f, bpmY(event.bpm) - 2.0f, 4.0f, 4.0f);
            }
            if (bounds.getWidth() >= 16) {
                g.setFont(ui::font(11, selected));
                g.setColour(ui::ink);
                g.drawFittedText(ui::eventLabel(event), bounds.reduced(8, 0), Justification::centredLeft, 1);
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
    }

    if (view == View::arrange)
        paintArrange(g);
    const auto bottom = view == View::arrange ? grid.getBottom() : globalHeight();
    g.setColour(ui::line);
    g.drawVerticalLine(columns.getStart() - 1, 0.0f, static_cast<float>(bottom));
    g.drawHorizontalLine(globalHeight() - 1, 0.0f, static_cast<float>(getWidth()));

    const auto x = playheadX();
    if (columns.contains(x)) {
        g.setColour(ui::accent);
        g.drawVerticalLine(x, 0.0f, static_cast<float>(globalHeight()));
        if (view == View::arrange && x < grid.getRight())
            g.drawVerticalLine(x, static_cast<float>(globalHeight()), static_cast<float>(bottom));
        Path flag;
        flag.addTriangle(static_cast<float>(x - 4), 0.0f, static_cast<float>(x + 4), 0.0f,
                         static_cast<float>(x), 8.0f);
        g.fillPath(flag);
    }
}

void Timeline::mouseDown(const MouseEvent& e)
{
    const auto columns = conductorColumns();
    const int right = e.y < globalHeight() ? columns.getEnd() : gridBounds().getRight();
    if (e.x >= right || e.y >= gridBounds().getBottom())
        return;
    if (e.y < rulerHeight) {
        if (columns.contains(e.x)) {
            scrubbing = true;
            pictureScrub = session.picture.has_value() && scrubPicture;
            if (pictureScrub)
                scrubPicture(toTick(e.x, false));
            else
                seek(toTick(e.x, !e.mods.isAltDown()));
        }
        return;
    }
    if (!globalTracks.getToggleState() && e.y < videoLaneTop()) {
        const auto lane = lanes[static_cast<std::size_t>((e.y - rulerHeight) / conductorLaneHeight())];
        if (!columns.contains(e.x))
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
    if (videoLaneBounds().contains(e.getPosition())) {
        select({SelectionKind::picture, 0});
        if (!session.picture && e.getNumberOfClicks() > 1 && importPicture)
            importPicture();
        if (session.picture && columns.contains(e.x) && scrubPicture) {
            scrubbing = pictureScrub = true;
            scrubPicture(toTick(e.x, false));
        }
        return;
    }
    const auto* row = rowAt(e.y);
    if (!row || row->track == 0)
        return;
    const auto y = globalHeight() + row->top - roundToInt(vertical.getCurrentRangeStart());
    if (armBounds(y).contains(e.getPosition()) && arm) {
        arm(row->track);
        return;
    }
    for (const bool solo : {false, true})
        if (mixBounds(y, solo).contains(e.getPosition()) && toggleMix) {
            toggleMix(row->track, solo);
            return;
        }
    if (const auto* item = regionAt(e.getPosition())) {
        if (e.getNumberOfClicks() > 1 && openRegion) {
            openRegion(item->id);
            return;
        }
        const auto original = *item;
        const auto bounds = regionBounds(original, globalHeight() + row->top - roundToInt(vertical.getCurrentRangeStart()));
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
        const auto columns = conductorColumns();
        const auto x = std::clamp(e.x, columns.getStart(), columns.getEnd());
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
    String tooltip;
    if (const auto* row = rowAt(e.y); row && row->track && e.x < headerWidth) {
        const auto y = globalHeight() + row->top - roundToInt(vertical.getCurrentRangeStart());
        if (mixBounds(y, false).contains(e.getPosition()))
            tooltip = "Mute " + asText(session.track(row->track)->name);
        else if (mixBounds(y, true).contains(e.getPosition()))
            tooltip = "Solo " + asText(session.track(row->track)->name);
        if (tooltip.isNotEmpty())
            cursor = MouseCursor::PointingHandCursor;
    }
    if (const auto* item = regionAt(e.getPosition())) {
        const auto left = toX(item->start);
        const auto right = toX(item->start + item->length);
        cursor = right - left >= 16 && (e.x < left + 7 || e.x >= right - 7)
            ? MouseCursor::LeftRightResizeCursor : MouseCursor::DraggingHandCursor;
    }
    setTooltip(tooltip);
    setMouseCursor(cursor);
}

#if SESSION_DAW_TESTS
Rectangle<int> Timeline::trackMixButton(Id track, bool solo) const
{
    const auto row = std::ranges::find(rows, track, &Row::track);
    if (row == rows.end())
        return {};
    return mixBounds(globalHeight() + row->top - roundToInt(vertical.getCurrentRangeStart()), solo);
}
#endif

void Timeline::mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel)
{
    if (wheel.deltaX != 0 || e.y < globalHeight() || view != View::arrange)
        horizontal.setCurrentRangeStart(horizontal.getCurrentRangeStart()
                                        - (wheel.deltaX != 0 ? wheel.deltaX : wheel.deltaY) * 10);
    else
        vertical.setCurrentRangeStart(vertical.getCurrentRangeStart() - wheel.deltaY * 125);
}

} // namespace daw
