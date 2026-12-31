#include "SyncEditor.h"
#include "Project.h"
#include "Timeline.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace daw {
using namespace juce;

namespace {
void label(Label& component, const String& text)
{
    component.setText(text, dontSendNotification);
    component.setFont(ui::font(12, true));
    component.setColour(Label::textColourId, ui::muted);
    component.setBorderSize(BorderSize<int>());
}

std::optional<double> decimal(String text)
{
    text = text.trim();
    if (text.isEmpty() || text.length() > 16 || !text.containsOnly("0123456789.")
        || text.indexOfAnyOf("0123456789") < 0 || text.indexOfChar('.') != text.lastIndexOfChar('.'))
        return {};
    return text.getDoubleValue();
}

std::optional<BarBeat> targetBeat(String value)
{
    value = value.trim();
    if (value.indexOfChar('.') != value.lastIndexOfChar('.'))
        return {};
    const auto dot = value.indexOfChar('.');
    const auto bar = dot < 0 ? value : value.substring(0, dot);
    const auto beat = dot < 0 ? String("1") : value.substring(dot + 1);
    if (bar.isEmpty() || beat.isEmpty() || bar.length() > 7 || beat.length() > 2
        || !bar.containsOnly("0123456789") || !beat.containsOnly("0123456789"))
        return {};
    return BarBeat{bar.getIntValue(), beat.getIntValue(), 0};
}
} // namespace

struct SyncEditor::Row final : Component {
    Row(const Event& marker, const Picture& picture, std::function<void()> change, bool selected)
        : id(marker.id), include(asText(marker.text))
    {
        include.setToggleState(selected, dontSendNotification);
        include.setColour(ToggleButton::textColourId, ui::ink);
        include.setTooltip(asText(marker.text));
        include.onClick = change;
        code.setText(asText(picture.timecodeAt(*marker.frame)), dontSendNotification);
        code.setFont(ui::readoutFont(12));
        code.setColour(Label::textColourId, ui::muted);
        tolerance.setText("1", false);
        tolerance.setTitle("Tolerance in frames for " + asText(marker.text));
        tolerance.onTextChange = change;
        priority.addItem("Low", 1);
        priority.addItem("Normal", 2);
        priority.addItem("High", 4);
        priority.setSelectedId(2, dontSendNotification);
        priority.setTitle("Priority for " + asText(marker.text));
        priority.onChange = change;
        target.setTitle("Optional target bar and beat for " + asText(marker.text));
        target.setTextToShowWhenEmpty("Any beat", ui::muted);
        target.onTextChange = change;
        for (auto* item : std::array<Component*, 5>{&include, &code, &tolerance, &priority, &target})
            addAndMakeVisible(*item);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(0, 2);
        include.setBounds(area.removeFromLeft(std::max(90, getWidth() - 370)));
        code.setBounds(area.removeFromLeft(112));
        tolerance.setBounds(area.removeFromLeft(78));
        area.removeFromLeft(12);
        priority.setBounds(area.removeFromLeft(78));
        area.removeFromLeft(12);
        target.setBounds(area.removeFromLeft(78));
    }

    Id id;
    ToggleButton include;
    Label code;
    TextEditor tolerance, target;
    ComboBox priority;
};

SyncEditor::SyncEditor(Session cue, Commit apply) : input(std::move(cue)), commit(std::move(apply))
{
    setOpaque(true);
    label(minimumLabel, "Minimum BPM");
    label(desiredLabel, "Desired BPM");
    label(maximumLabel, "Maximum BPM");
    label(metersLabel, "Allowed meter edits");
    label(locksLabel, "Locked regions (end exclusive)");
    label(resultLabel, "Proposal");
    minimum.setText("75", false);
    desired.setText("120", false);
    maximum.setText("165", false);
    meters.setTextToShowWhenEmpty("Keep current meter map", ui::muted);
    meters.setTooltip("Enter allowed signatures separated by commas, such as 3/4, 4/4, 6/8.");
    locks.setMultiLine(true);
    locks.setReturnKeyStartsNewLine(true);
    locks.setTextToShowWhenEmpty("One per line, for example: both 1.1 3.1\nUse tempo, meter, or both followed by the start and end.", ui::muted);
    results.setMultiLine(true);
    results.setReadOnly(true);
    results.setScrollbarsShown(true);
    results.setText("Choose the picture hits and preview a fit.", false);
    for (auto pair : {std::pair{&minimum, &minimumLabel}, {&desired, &desiredLabel},
                      {&maximum, &maximumLabel}, {&meters, &metersLabel}, {&locks, &locksLabel}}) {
        pair.first->setTitle(pair.second->getText());
        pair.first->onTextChange = [this] { invalidate(); };
        addAndMakeVisible(*pair.first);
        addAndMakeVisible(*pair.second);
    }
    std::vector<Event> markers;
    std::ranges::copy_if(input.events, std::back_inserter(markers), [](const auto& event) { return event.frame.has_value(); });
    std::stable_sort(markers.begin(), markers.end(), [](const auto& a, const auto& b) { return a.frame < b.frame; });
    const bool hasSelection = std::ranges::any_of(markers, [this](const auto& marker) {
        return input.selection == Selection{SelectionKind::conductor, marker.id};
    });
    for (const auto& marker : markers) {
        auto row = std::make_unique<Row>(marker, *input.picture, [this] { invalidate(); },
            !hasSelection || input.selection == Selection{SelectionKind::conductor, marker.id});
        hitList.addAndMakeVisible(*row);
        rows.push_back(std::move(row));
    }
    hitsViewport.setViewedComponent(&hitList, false);
    hitsViewport.setScrollBarsShown(true, false);
    for (auto* component : std::array<Component*, 6>{&hitsViewport, &resultLabel, &results, &chooseAll, &calculateButton, &applyButton})
        addAndMakeVisible(*component);
    chooseAll.onClick = [this] {
        const bool all = std::ranges::all_of(rows, [](const auto& row) { return row->include.getToggleState(); });
        for (auto& row : rows)
            row->include.setToggleState(!all, dontSendNotification);
        invalidate();
    };
    calculateButton.onClick = [this] { calculate(); };
    applyButton.onClick = [this] {
        if (!proposal.feasible)
            return;
        results.setText(commit(input, proposal) ? "Applied. Undo is available in the session."
            : "The session changed since this calculator opened. Reopen it to preview the current conductor map.", false);
        applyButton.setEnabled(false);
    };
    invalidate();
    setSize(752, 660);
}

SyncEditor::~SyncEditor()
{
    cancelSearch.store(true);
    if (job.joinable())
        job.join();
    hitsViewport.setViewedComponent(nullptr, false);
}

void SyncEditor::invalidate()
{
    StringArray values{minimum.getText(), desired.getText(), maximum.getText(), meters.getText(), locks.getText()};
    for (const auto& row : rows) {
        values.add(row->include.getToggleState() ? "1" : "0");
        values.add(row->tolerance.getText());
        values.add(String(row->priority.getSelectedId()));
        values.add(row->target.getText());
    }
    if (values == formValues)
        return;
    formValues = std::move(values);
    ++revision;
    proposal = {};
    applyButton.setEnabled(false);
    calculateButton.setEnabled(!rows.empty() && !busy);
    chooseAll.setEnabled(!rows.empty());
    const bool all = std::ranges::all_of(rows, [](const auto& row) { return row->include.getToggleState(); });
    chooseAll.setButtonText(all && !rows.empty() ? "Clear Selection" : "Select All");
    results.setText(rows.empty() ? "Add a frame-locked marker in Arrange to start."
                                : "Choose the picture hits and preview a fit.", false);
}

void SyncEditor::calculate()
{
    invalidate();
    SyncOptions options;
    const auto low = decimal(minimum.getText());
    const auto goal = decimal(desired.getText());
    const auto high = decimal(maximum.getText());
    if (!low || !goal || !high) {
        results.setText("Enter numeric minimum, desired and maximum tempos.", false);
        return;
    }
    options.minimum = *low;
    options.desired = *goal;
    options.maximum = *high;
    for (const auto& token : StringArray::fromTokens(meters.getText(), ", ", {})) {
        if (token.trim().isEmpty())
            continue;
        const auto parts = StringArray::fromTokens(token.trim(), "/", {});
        if (parts.size() != 2 || !parts[0].containsOnly("0123456789") || !parts[1].containsOnly("0123456789")
            || parts[0].length() > 2 || parts[1].length() > 2) {
            results.setText("Enter allowed meters such as 3/4, 4/4, 6/8.", false);
            return;
        }
        const SyncMeter meter{parts[0].getIntValue(), parts[1].getIntValue()};
        if (std::ranges::find(options.meters, meter) == options.meters.end())
            options.meters.push_back(meter);
    }
    const TimeMap time(input);
    for (const auto& line : StringArray::fromLines(locks.getText())) {
        if (line.trim().isEmpty())
            continue;
        auto parts = StringArray::fromTokens(line.trim(), " \t", {});
        parts.removeEmptyStrings();
        const auto kind = parts[0].toLowerCase();
        const auto start = ui::parsePosition(time, parts[1]);
        const auto end = ui::parsePosition(time, parts[2]);
        if (parts.size() != 3 || !start || !end || (kind != "tempo" && kind != "meter" && kind != "both")) {
            results.setText("Enter one lock per line using a lane, a start and an exclusive end, such as both 1.1 3.1.", false);
            return;
        }
        options.locks.push_back({*start, *end, kind != "meter", kind != "tempo"});
    }
    for (const auto& row : rows) {
        if (!row->include.getToggleState())
            continue;
        const auto tolerance = decimal(row->tolerance.getText());
        const auto target = targetBeat(row->target.getText());
        if (!tolerance || (!target && row->target.getText().trim().isNotEmpty())) {
            results.setText("Enter a numeric tolerance and leave the target blank or enter a bar or beat such as 4.2.", false);
            return;
        }
        options.hits.push_back({row->id, *tolerance, row->priority.getSelectedId(), target});
    }
    proposal = {};
    applyButton.setEnabled(false);
    calculateButton.setEnabled(false);
    busy = true;
    results.setText("Searching tempo and meter combinations...", false);
    const SafePointer<SyncEditor> safe(this);
    const auto version = revision;
    if (job.joinable())
        job.join();
    job = std::thread([this, safe, version, options = std::move(options)] {
        auto fit = calculateSync(input, options, &cancelSearch);
        if (!cancelSearch.load())
            MessageManager::callAsync([safe, version, fit = std::move(fit)]() mutable {
                if (!safe)
                    return;
                safe->busy = false;
                safe->calculateButton.setEnabled(!safe->rows.empty());
                if (version == safe->revision)
                    safe->showResult(std::move(fit));
            });
    });
}

void SyncEditor::showResult(SyncProposal fit)
{
    proposal = std::move(fit);
    String text = asText(proposal.message);
    if (!proposal.hits.empty()) {
        text += "\n\nHit, target beat, source timecode, predicted frame and error\n";
        for (const auto& hit : proposal.hits) {
            const auto& marker = *input.event(hit.marker);
            const auto beat = String(hit.beat.bar) + "." + String(hit.beat.beat);
            text += asText(marker.text) + "   |   " + beat + "   |   "
                + asText(input.picture->timecodeAt(hit.targetFrame)) + "   |   "
                + String(hit.predictedFrame, 3) + "   |   " + (hit.error > 0.0005 ? "+" : "")
                + String(hit.error, 3) + " fr   " + (hit.within ? "OK" : hit.targetMatched ? "Outside tolerance" : "Target beat unavailable")
                + "\n";
        }

        auto proposed = input;
        auto changes = proposal;
        changes.feasible = true;
        applySync(proposed, changes);
        const TimeMap map(proposed), before(input);
        text += "\nConductor edits\n";
        bool changed = false;
        for (const auto& event : proposal.conductor) {
            const auto* old = input.event(event.id);
            if (!old || *old != event) {
                text += ui::positionLabel(map, event.tick) + "   " + ui::laneName(event.lane)
                    + "   " + (event.lane == Lane::tempo ? String(event.bpm, 6) + " BPM" : ui::eventLabel(event)) + "\n";
                changed = true;
            }
        }
        for (const auto& event : input.events)
            if ((event.lane == Lane::tempo || event.lane == Lane::meter) && !proposed.event(event.id)) {
                text += ui::positionLabel(before, event.tick) + "   Remove " + ui::eventLabel(event) + "\n";
                changed = true;
            }
        if (!changed)
            text += "The existing conductor map satisfies this candidate.\n";
    }
    results.setText(text, false);
    results.moveCaretToTop(false);
    applyButton.setEnabled(proposal.feasible);
}

void SyncEditor::resized()
{
    auto area = getLocalBounds().reduced(16);
    auto controls = area.removeFromTop(63);
    for (auto pair : {std::pair{&minimum, &minimumLabel}, {&desired, &desiredLabel}, {&maximum, &maximumLabel}}) {
        auto column = controls.removeFromLeft(120).reduced(0, 2);
        pair.second->setBounds(column.removeFromTop(20));
        pair.first->setBounds(column.removeFromTop(28).withTrimmedRight(12));
    }
    metersLabel.setBounds(controls.removeFromTop(22));
    meters.setBounds(controls.removeFromTop(28));
    locksLabel.setBounds(area.removeFromTop(20));
    locks.setBounds(area.removeFromTop(60));
    area.removeFromTop(12);
    auto bottom = area.removeFromBottom(34);
    applyButton.setBounds(bottom.removeFromRight(130));
    bottom.removeFromRight(8);
    calculateButton.setBounds(bottom.removeFromRight(120));
    chooseAll.setBounds(bottom.removeFromLeft(125));
    area.removeFromBottom(10);
    hitHeader = area.removeFromTop(23);
    hitsViewport.setBounds(area.removeFromTop(std::clamp(static_cast<int>(rows.size()) * 30, 34, 150)));
    const auto width = hitsViewport.getWidth() - hitsViewport.getScrollBarThickness();
    hitList.setSize(width, static_cast<int>(rows.size()) * 30);
    int y = 0;
    for (auto& row : rows) {
        row->setBounds(0, y, width, 30);
        y += 30;
    }
    area.removeFromTop(10);
    resultLabel.setBounds(area.removeFromTop(23));
    results.setBounds(area);
}

void SyncEditor::paint(Graphics& g)
{
    g.fillAll(ui::panel);
    auto columns = hitHeader.withTrimmedRight(hitsViewport.getScrollBarThickness());
    g.setFont(ui::font(12, true));
    g.setColour(ui::muted);
    g.drawText("Picture markers", columns.removeFromLeft(std::max(90, columns.getWidth() - 370)), Justification::centredLeft);
    g.drawText("Source timecode", columns.removeFromLeft(112), Justification::centredLeft);
    g.drawText("Tol. (frames)", columns.removeFromLeft(90), Justification::centredLeft);
    g.drawText("Priority", columns.removeFromLeft(90), Justification::centredLeft);
    g.drawText("Target beat", columns, Justification::centredLeft);
}

} // namespace daw
