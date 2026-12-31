#include "WorkspaceViews.h"
#include "DesignTokens.h"
#include "Project.h"
#include "Timeline.h"

#include <algorithm>
#include <cmath>

namespace daw {
using namespace juce;

namespace {
constexpr int staffHeight = 30;
constexpr int scoreHeaderHeight = 84;
constexpr int sectionGap = 8;

Font scoreFont(float size, bool bold = false)
{
    return Font(FontOptions(Font::getDefaultSerifFontName(), size, bold ? Font::bold : Font::plain));
}

int staffCount(const Track& track) { return track.clef == "Grand Staff" ? 2 : 1; }
}

ScoreLayout::ScoreLayout(const Session& cue, const Timeline& owner) : session(cue), timeline(owner)
{
    setTitle("Orchestra staff layout preview");
}

void ScoreLayout::setCueTitle(String name)
{
    title = std::move(name);
    repaint();
}

void ScoreLayout::refresh(int width, int minimumHeight)
{
    int height = scoreHeaderHeight + 36;
    std::string_view previous;
    for (const auto& track : session.tracks) {
        if (previous != track.section)
            height += sectionGap;
        height += staffHeight * staffCount(track);
        previous = track.section;
    }
    setSize(width, std::max(height, minimumHeight));
    repaint();
}

int ScoreLayout::rosterWidth() const { return std::clamp(getWidth() / 7, 108, 152); }

Rectangle<int> ScoreLayout::paperBounds() const
{
    const auto paper = getLocalBounds().withTrimmedLeft(rosterWidth()).reduced(12, 8);
    return paper.withSizeKeepingCentre(std::min(1040, paper.getWidth()), paper.getHeight());
}

Range<int> ScoreLayout::measureColumns() const
{
    const auto manuscript = paperBounds().reduced(16, 0);
    const auto labelWidth = std::clamp(manuscript.getWidth() / 4, 74, 146);
    return manuscript.reduced(4, 0).withTrimmedLeft(labelWidth).getHorizontalRange();
}

void ScoreLayout::paint(Graphics& g)
{
    g.fillAll(ui::background);
    auto roster = getLocalBounds().withWidth(rosterWidth());
    g.setColour(ui::panel);
    g.fillRect(roster);
    g.setColour(ui::line);
    g.drawVerticalLine(roster.getRight() - 1, 0, static_cast<float>(getHeight()));
    roster = roster.reduced(10, 8);
    g.setFont(ui::font(13, true));
    g.setColour(ui::ink);
    g.drawText("Orchestra", roster.removeFromTop(26), Justification::centredLeft);

    const auto paper = paperBounds();
    g.setColour(ui::paper);
    g.fillRect(paper);
    auto manuscript = paper.reduced(16, 0);
    manuscript.removeFromTop(16);
    g.setColour(ui::scoreInk);
    g.setFont(scoreFont(20, true));
    g.drawFittedText(title, manuscript.removeFromTop(28), Justification::centred, 1);
    g.setFont(scoreFont(13));
    g.drawText("Full score / Staff layout preview", manuscript.removeFromTop(20), Justification::centred);
    const int measureTop = manuscript.getY() + 1;
    manuscript.removeFromTop(scoreHeaderHeight - 76);

    const auto columns = measureColumns();
    const auto barlines = timeline.visibleMeasures(columns);
    g.setFont(scoreFont(11));
    int lastLabel = columns.getStart() - 24;
    for (const auto& bar : barlines) {
        const auto left = bar.x + 7;
        const auto width = std::min(52, columns.getEnd() - left);
        if (bar.x - lastLabel >= 24 && width >= 8) {
            g.drawText(String(bar.number), left, measureTop, width, 13, Justification::centredLeft);
            lastLabel = bar.x;
        }
    }

    const auto selected = session.selectedTrack();
    std::string_view previous;
    for (const auto& track : session.tracks) {
        if (previous != track.section) {
            manuscript.removeFromTop(sectionGap);
            g.setFont(ui::font(12));
            g.setColour(ui::familyColour(track.section));
            g.drawFittedText(asText(track.section), roster.removeFromTop(23), Justification::centredLeft, 1);
        }
        previous = track.section;
        auto block = manuscript.removeFromTop(staffHeight * staffCount(track));
        const auto label = block.withRight(columns.getStart() - 4);
        if (track.id == selected) {
            g.setColour(ui::accent.withAlpha(0.14f));
            g.fillRect(label);
        }
        g.setColour(ui::scoreInk);
        g.setFont(scoreFont(12, track.id == selected));
        g.drawFittedText(asText(track.name), label.reduced(4, 0), Justification::centredLeft, 1);
        const auto left = static_cast<float>(columns.getStart());
        const auto right = static_cast<float>(columns.getEnd());
        for (int staff = 0; staff < staffCount(track); ++staff) {
            const int centre = block.getY() + staffHeight * staff + staffHeight / 2;
            const int lines = track.clef == "Percussion" ? 1 : 5;
            for (int line = 0; line < lines; ++line)
                g.drawHorizontalLine(centre + (line - lines / 2) * 4, left, right);
        }
        for (const auto& bar : barlines)
            g.drawVerticalLine(bar.x, static_cast<float>(block.getY() + staffHeight / 2 - 8),
                               static_cast<float>(block.getBottom() - staffHeight / 2 + 9));
    }
    if (session.tracks.empty()) {
        g.setColour(ui::scoreInk);
        g.drawText("Add an instrument in Arrange to lay out the score.", manuscript.removeFromTop(24), Justification::centred);
    }
    if (columns.contains(timeline.playheadX())) {
        g.setColour(ui::accent);
        g.drawVerticalLine(timeline.playheadX(), static_cast<float>(measureTop), static_cast<float>(manuscript.getY()));
    }
}

StageLayout::StageLayout(const Session& cue) : session(cue)
{
    setTitle("Orchestral spatial stage preview");
}

void StageLayout::paint(Graphics& g)
{
    g.fillAll(ui::background);
    auto area = getLocalBounds().reduced(8);
    auto legend = area.removeFromLeft(std::clamp(getWidth() / 5, 128, ui::trackHeaderWidth));
    area.removeFromLeft(8);
    g.setColour(ui::panel);
    g.fillRoundedRectangle(legend.toFloat(), ui::panelRadius);
    g.fillRoundedRectangle(area.toFloat(), ui::panelRadius);
    g.setColour(ui::line);
    g.drawRoundedRectangle(legend.toFloat().reduced(0.5f), ui::panelRadius, 1.0f);
    g.drawRoundedRectangle(area.toFloat().reduced(0.5f), ui::panelRadius, 1.0f);

    legend = legend.reduced(10, 8);
    auto heading = area.removeFromTop(34).reduced(12, 0);
    g.setColour(ui::ink);
    g.setFont(ui::font(13, true));
    g.drawText("Stage roster", legend.removeFromTop(25), Justification::centredLeft);
    g.drawText("Orchestral Spatial Stage", heading, Justification::centredLeft);
    g.setFont(ui::font(11));
    g.setColour(ui::muted);
    g.drawText("Layout preview", heading, Justification::centredRight);

    const auto floor = area.reduced(14, 0).toFloat();
    const Point<float> origin{floor.getCentreX(), floor.getBottom() - 24.0f};
    const float radiusX = std::max(1.0f, floor.getWidth() * 0.47f);
    const float radiusY = std::max(1.0f, origin.y - floor.getY() - 12.0f);
    auto point = [&](float radius, float angle) {
        return origin + Point<float>{radius * radiusX * std::sin(angle), -radius * radiusY * std::cos(angle)};
    };
    constexpr float halfPi = MathConstants<float>::halfPi;
    g.setColour(ui::strongLine);
    for (float radius : {0.28f, 0.52f, 0.76f, 1.0f}) {
        Path arc;
        arc.startNewSubPath(point(radius, -halfPi));
        for (int step = 1; step <= 40; ++step)
            arc.lineTo(point(radius, -halfPi + MathConstants<float>::pi * step / 40.0f));
        g.strokePath(arc, PathStrokeType(1.0f));
    }
    for (float pan : {-1.0f, -0.66f, -0.33f, 0.0f, 0.33f, 0.66f, 1.0f})
        g.drawLine(Line<float>(origin, point(1.0f, pan * halfPi)), 1.0f);
    for (int degrees : {-90, 0, 90}) {
        const auto p = point(1.0f, degrees / 90.0f * halfPi);
        g.setFont(ui::readoutFont(10));
        g.setColour(ui::muted);
        g.drawText((degrees > 0 ? "+" : "") + String(degrees) + String::fromUTF8("°"),
                   roundToInt(p.x) - 18, roundToInt(origin.y) + 4, 36, 16, Justification::centred);
    }

    constexpr std::array<std::string_view, 5> families{"Strings", "Woodwinds", "Brass", "Percussion", "Keyboards / Harp"};
    const auto* selected = session.track(session.selectedTrack());
    auto drawZone = [&](std::string_view name, int count, float near, float far, float left, float right, bool active) {
        if (count == 0)
            return;
        const auto colour = ui::familyColour(name);
        auto row = legend.removeFromTop(24);
        g.setColour(colour);
        g.fillRect(row.removeFromLeft(3).reduced(0, 5));
        g.setFont(ui::readoutFont(11));
        g.drawText(String(count), row.removeFromRight(24), Justification::centredRight);
        g.setFont(ui::font(11, active));
        g.setColour(ui::ink);
        g.drawFittedText(asText(std::string(name)), row.reduced(5, 0), Justification::centredLeft, 1);

        Path wedge;
        wedge.startNewSubPath(point(far, left));
        constexpr int subdivisions = 16;
        for (int i = 1; i <= subdivisions; ++i)
            wedge.lineTo(point(far, left + (right - left) * i / subdivisions));
        for (int i = subdivisions; i >= 0; --i)
            wedge.lineTo(point(near, left + (right - left) * i / subdivisions));
        wedge.closeSubPath();
        g.setColour(colour.withAlpha(active ? 0.38f : ui::familyFill));
        g.fillPath(wedge);
        g.setColour(colour);
        g.strokePath(wedge, PathStrokeType(active ? 1.6f : 1.0f));
        const auto centre = point((near + far) / 2.0f, (left + right) / 2.0f);
        const auto width = std::min(124.0f, wedge.getBounds().getWidth() - 6.0f);
        if (width > 28.0f && wedge.getBounds().getHeight() > 14.0f) {
            g.setColour(ui::ink);
            g.setFont(ui::font(12, true));
            g.drawFittedText(asText(std::string(name)), Rectangle<float>(width, 18).withCentre(centre).toNearestInt(),
                             Justification::centred, 1);
        }
    };
    int assigned = 0;
    auto zone = [&](std::string_view family, float near, float far, float left, float right) {
        const auto count = static_cast<int>(std::ranges::count(session.tracks, family, &Track::section));
        assigned += count;
        drawZone(family, count, near, far, left, right, selected && selected->section == family);
    };
    zone(families[0], 0.24f, 0.49f, -1.32f, 1.32f);
    zone(families[1], 0.53f, 0.69f, -0.74f, 0.74f);
    zone(families[2], 0.72f, 0.86f, -0.71f, 0.71f);
    zone(families[3], 0.89f, 1.00f, -0.47f, 0.47f);
    zone(families[4], 0.57f, 0.92f, -1.39f, -0.82f);
    drawZone("Other Instruments", static_cast<int>(session.tracks.size()) - assigned,
             0.57f, 0.92f, 0.82f, 1.39f, selected && std::ranges::find(families, selected->section) == families.end());
}

} // namespace daw
