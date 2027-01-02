#include "WorkspaceViews.h"
#include "DesignTokens.h"
#include "Project.h"

#include <algorithm>
#include <cmath>

namespace daw {
using namespace juce;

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
