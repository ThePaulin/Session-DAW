#include "Workspace.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace daw {
using namespace juce;

namespace {
constexpr int inspectorWidth = 294;
constexpr int frame = 16;
constexpr int toolbarY = 162;
constexpr int timelineY = 205;
constexpr int statusHeight = 29;
const StringArray clefs{"Treble", "Bass", "Alto", "Tenor", "Percussion", "Grand Staff"};
const auto separator = String::fromUTF8(" · ");
const String rangeField{"Sounding range (MIDI min-max)"};
const StringArray trackKinds{"Pitched", "Unpitched", "Staff only"};

String resourceType(ResourceKind kind)
{
    switch (kind) {
        case ResourceKind::plugin: return "Plug-in";
        case ResourceKind::library: return "Library";
        case ResourceKind::media: return "Media";
    }
    return {};
}

String durationLabel(Tick ticks)
{
    if (ticks % quarter == 0)
        return String(ticks / quarter);
    const auto decimal = String(static_cast<double>(ticks) / quarter, 6).trimCharactersAtEnd("0");
    if (std::llround(decimal.getDoubleValue() * quarter) == ticks)
        return decimal;
    const auto divisor = std::gcd(ticks, quarter);
    return String(ticks / divisor) + "/" + String(quarter / divisor);
}

std::optional<double> decimalValue(String text)
{
    text = text.trim();
    if (text.isEmpty() || text.length() > 20 || !text.containsOnly("0123456789.")
        || text.indexOfAnyOf("0123456789") < 0 || text.indexOfChar('.') != text.lastIndexOfChar('.'))
        return {};
    return text.getDoubleValue();
}

std::optional<Tick> durationValue(String text)
{
    auto value = decimalValue(text);
    if (text.containsChar('/')) {
        const auto parts = StringArray::fromTokens(text, "/", {});
        if (parts.size() != 2)
            return {};
        const auto top = decimalValue(parts[0]);
        const auto bottom = decimalValue(parts[1]);
        if (!top || !bottom || *bottom <= 0)
            return {};
        value = *top / *bottom;
    }
    if (!value || *value <= 0 || *value > static_cast<double>(endOfTimeline) / quarter)
        return {};
    return std::max<Tick>(1, std::llround(*value * quarter));
}

std::optional<int> integerValue(String text)
{
    text = text.trim();
    const auto digits = text.startsWithChar('-') ? text.substring(1) : text;
    if (digits.isEmpty() || digits.length() > 8 || !digits.containsOnly("0123456789"))
        return {};
    return text.getIntValue();
}

String transportPosition(const TimeMap& map, Tick tick)
{
    const auto at = map.barBeatAt(tick);
    return String(at.bar) + "." + String(at.beat);
}

String timeLabelFor(double seconds)
{
    const auto centiseconds = static_cast<int>(seconds * 100.0);
    return String(centiseconds / 6000).paddedLeft('0', 2) + ":"
        + String((centiseconds / 100) % 60).paddedLeft('0', 2) + "."
        + String(centiseconds % 100).paddedLeft('0', 2);
}

} // namespace

ClockReading DeviceClock::read() const
{
    const bool running = active.load(std::memory_order_acquire);
    const auto nanos = elapsedNanos.load(std::memory_order_relaxed);
    const auto wall = std::chrono::steady_clock::now().time_since_epoch();
    return {nanos / 1.0e9, std::chrono::duration<double>(wall).count(), running};
}

void DeviceClock::audioDeviceAboutToStart(AudioIODevice* device)
{
    reset(device->getCurrentSampleRate());
}

void DeviceClock::reset(double sampleRate)
{
    rate = sampleRate;
    baseNanos = elapsedNanos.load(std::memory_order_relaxed);
    samples = 0;
    active.store(rate > 0, std::memory_order_release);
}

void DeviceClock::audioDeviceStopped() { active.store(false, std::memory_order_release); }

void DeviceClock::audioDeviceIOCallbackWithContext(const float* const*, int, float* const* output,
                                                   int channels, int frames, const AudioIODeviceCallbackContext&)
{
    for (int channel = 0; channel < channels; ++channel)
        if (output[channel] != nullptr)
            std::fill_n(output[channel], frames, 0.0f);
    if (rate > 0) {
        samples += frames;
        elapsedNanos.store(baseNanos + std::llround(samples * 1.0e9 / rate), std::memory_order_relaxed);
    }
}

class Workspace::Theme final : public LookAndFeel_V4 {
public:
    Theme()
    {
        setColour(TextButton::buttonColourId, ui::raised);
        setColour(TextButton::textColourOffId, ui::ink);
        setColour(TextButton::textColourOnId, ui::accent);
        setColour(PopupMenu::backgroundColourId, ui::panel);
        setColour(PopupMenu::textColourId, ui::ink);
        setColour(PopupMenu::highlightedBackgroundColourId, ui::raised.brighter(0.20f));
        setColour(PopupMenu::highlightedTextColourId, ui::ink);
        setColour(TextEditor::backgroundColourId, ui::background);
        setColour(TextEditor::outlineColourId, ui::line);
        setColour(TextEditor::focusedOutlineColourId, ui::accent);
        setColour(TextEditor::textColourId, ui::ink);
        setColour(TextEditor::highlightColourId, ui::accent.withAlpha(0.35f));
        setColour(TextEditor::highlightedTextColourId, ui::ink);
        setColour(ComboBox::backgroundColourId, ui::background);
        setColour(ComboBox::textColourId, ui::ink);
        setColour(ComboBox::outlineColourId, ui::line);
        setColour(ComboBox::arrowColourId, ui::muted);
        setColour(Label::textColourId, ui::ink);
        setColour(AlertWindow::backgroundColourId, ui::panel);
        setColour(AlertWindow::textColourId, ui::ink);
    }

    Font getTextButtonFont(TextButton&, int) override { return ui::font(13, true); }

    void drawButtonBackground(Graphics& g, Button& button, const Colour& base, bool hover, bool down) override
    {
        const auto rect = button.getLocalBounds().toFloat().reduced(0.5f);
        const auto chosen = button.getToggleState();
        auto colour = chosen ? ui::accent.withAlpha(0.15f) : base;
        if (hover || down)
            colour = colour.brighter(down ? 0.24f : 0.13f);
        if (!button.isEnabled())
            colour = colour.withMultipliedAlpha(0.34f);
        g.setColour(colour);
        g.fillRoundedRectangle(rect, 5.0f);
        g.setColour(chosen || button.hasKeyboardFocus(false) ? ui::accent.withAlpha(0.75f) : ui::line);
        g.drawRoundedRectangle(rect, 5.0f, 1.0f);
    }
};

struct Workspace::Inspector final : Component {
    struct Field {
        String name;
        std::unique_ptr<Label> label;
        std::unique_ptr<Component> input;
    };
    struct InspectorButton { std::unique_ptr<TextButton> button; int span; };

    void heading(String category, String name, String note)
    {
        kicker = std::move(category);
        title = std::move(name);
        caption = std::move(note);
    }

    void text(const String& name, const String& initial, bool enabled = true)
    {
        auto edit = std::make_unique<TextEditor>(name);
        edit->setText(initial, false);
        edit->setFont(ui::font(14));
        edit->setIndents(9, 4);
        edit->setTitle(name);
        edit->setEnabled(enabled);
        edit->onReturnKey = [this] { if (apply) defer(apply); };
        addField(name, std::move(edit));
    }

    void choice(const String& name, StringArray options, const String& selected)
    {
        auto combo = std::make_unique<ComboBox>(name);
        if (!options.contains(selected))
            options.add(selected);
        combo->addItemList(options, 1);
        combo->setSelectedItemIndex(options.indexOf(selected), dontSendNotification);
        combo->setTitle(name);
        addField(name, std::move(combo));
    }

    String get(const String& name) const
    {
        for (const auto& field : fields) {
            if (field.name != name)
                continue;
            if (const auto* edit = dynamic_cast<const TextEditor*>(field.input.get()))
                return edit->getText().trim();
            if (const auto* combo = dynamic_cast<const ComboBox*>(field.input.get()))
                return combo->getText();
        }
        return {};
    }

    void action(const String& label, Action event, int span = 2)
    {
        auto button = std::make_unique<TextButton>(label);
        button->onClick = [this, event = std::move(event)] { defer(event); };
        addAndMakeVisible(*button);
        buttons.push_back({std::move(button), span});
    }

    void commit(Action event)
    {
        apply = std::move(event);
        action("Apply Changes", apply);
    }

    void layout(int width)
    {
        int y = caption.isEmpty() ? 76 : 97;
        for (auto& field : fields) {
            field.label->setBounds(15, y, width - 30, 20);
            field.input->setBounds(15, y + 22, width - 30, 29);
            y += 55;
        }
        if (!fields.empty())
            y += 9;
        int column = 0;
        const int half = (width - 37) / 2;
        for (auto& control : buttons) {
            if (control.span == 2 && column) {
                y += 37;
                column = 0;
            }
            control.button->setBounds(15 + column * (half + 7), y,
                                      control.span == 2 ? width - 30 : half, 29);
            column += control.span;
            if (column == 2) {
                column = 0;
                y += 37;
            }
        }
        setSize(width, y + (column ? 48 : 12));
    }

    void paint(Graphics& g) override
    {
        g.setColour(ui::muted);
        g.setFont(ui::font(11, true));
        g.drawText(kicker, 15, 12, getWidth() - 30, 19, Justification::centredLeft);
        g.setColour(ui::ink);
        g.setFont(ui::font(21, true));
        g.drawFittedText(title, 15, 33, getWidth() - 30, 29, Justification::centredLeft, 1);
        g.setColour(ui::muted);
        g.setFont(ui::font(12));
        g.drawFittedText(caption, 15, 66, getWidth() - 30, 19, Justification::centredLeft, 1);
    }

    String kicker, title, caption;
    std::vector<Field> fields;
    std::vector<InspectorButton> buttons;
    Action apply;

private:
    void addField(const String& name, std::unique_ptr<Component> input)
    {
        auto label = std::make_unique<Label>(String{}, name);
        label->setFont(ui::font(11, true));
        label->setColour(Label::textColourId, ui::muted);
        label->setBorderSize(BorderSize<int>{});
        addAndMakeVisible(*label);
        addAndMakeVisible(*input);
        fields.push_back({name, std::move(label), std::move(input)});
    }

    void defer(Action action)
    {
        const SafePointer<Inspector> safe(this);
        MessageManager::callAsync([safe, action = std::move(action)] {
            if (safe)
                action();
        });
    }
};

Workspace::Workspace(File appData, bool useAudio)
    : theme(std::make_unique<Theme>()), templates(std::move(appData)), audioEnabled(useAudio)
{
    setLookAndFeel(theme.get());
    setWantsKeyboardFocus(true);
    for (auto* button : {&newButton, &openButton, &saveButton, &templatesButton, &resourcesButton,
                         &playButton, &startButton, &previousButton, &nextButton, &locateButton,
                         &undoButton, &redoButton, &addTrackButton, &addRegionButton, &addEventButton,
                         &itemsButton, &zoomOutButton, &zoomInButton})
        addAndMakeVisible(*button);
    for (std::size_t index = 0; index < tabs.size(); ++index) {
        addAndMakeVisible(tabs[index]);
        tabs[index].onClick = [this, index] { changeView(static_cast<Timeline::View>(index)); };
    }
    for (auto* label : {&nameLabel, &timeLabel, &clockLabel, &statusLabel}) {
        label->setBorderSize(BorderSize<int>{});
        addAndMakeVisible(*label);
    }
    nameLabel.setFont(ui::font(14, true));
    timeLabel.setFont(ui::font(15, true));
    clockLabel.setJustificationType(Justification::centredRight);
    clockLabel.setFont(ui::font(12));
    clockLabel.setColour(Label::textColourId, ui::muted);
    statusLabel.setFont(ui::font(12));
    playButton.setColour(TextButton::buttonColourId, Colour(0xff254341));
    startButton.setTooltip("Return to start (Home)");
    locateButton.setTooltip("Locate to a bar and beat");
    previousButton.setTooltip("Previous marker");
    nextButton.setTooltip("Next marker");
    zoomInButton.setTooltip("Zoom in horizontally");
    zoomOutButton.setTooltip("Zoom out horizontally");
    addEventButton.setTooltip("Add a conductor event at the playhead");
    resourcesButton.setTooltip("View and relink external resources");
    addAndMakeVisible(timeline);
    addAndMakeVisible(inspectorViewport);
    inspectorViewport.setScrollBarsShown(true, false);
    inspectorViewport.setScrollBarThickness(9);
    inspectorViewport.getVerticalScrollBar().setColour(ScrollBar::thumbColourId, ui::line.brighter(0.2f));

    timeline.select = [this](Selection item) { chooseSelection(item); };
    timeline.seek = [this](Tick tick) { seek(tick); };
    timeline.createRegion = [this](Id track, Tick tick) { addRegion(track, tick); };
    timeline.editRegion = [this](Region region) { updateRegion(std::move(region)); };
    timeline.createEvent = [this](Lane lane, Tick tick) { addEvent(lane, tick); };
    newButton.onClick = [this] { protectEdits([this] { startFrom(templates.defaultChoice()); }); };
    openButton.onClick = [this] { open(); };
    saveButton.onClick = [this] { save(); };
    templatesButton.onClick = [this] { showTemplates(); };
    resourcesButton.onClick = [this] { showResources(); };
    playButton.onClick = [this] { playPause(); };
    startButton.onClick = [this] { seek(0, true); };
    previousButton.onClick = [this] { navigateEvent(-1); };
    nextButton.onClick = [this] { navigateEvent(1); };
    locateButton.onClick = [this] { locate(); };
    undoButton.onClick = [this] { undo(false); };
    redoButton.onClick = [this] { undo(true); };
    addTrackButton.onClick = [this] { addTrack(); };
    addRegionButton.onClick = [this] { addRegion(session().selectedTrack(), currentTick()); };
    addEventButton.onClick = [this] { showAddEvent(); };
    itemsButton.onClick = [this] { showItems(); };
    zoomInButton.onClick = [this] { timeline.zoom(1.32); };
    zoomOutButton.onClick = [this] { timeline.zoom(1.0 / 1.32); };

    changeView(Timeline::View::arrange);
    setSize(1280, 800);
    replace(factoryOrchestra());
    if (audioEnabled) {
        clockError = devices.initialiseWithDefaultDevices(0, 2);
        devices.addAudioCallback(&clock);
        startFrom(templates.defaultChoice());
        startTimerHz(30);
    }
}

Workspace::~Workspace()
{
    stopTimer();
    if (audioEnabled)
        devices.removeAudioCallback(&clock);
    inspectorViewport.setViewedComponent(nullptr, false);
    setLookAndFeel(nullptr);
}

void Workspace::paint(Graphics& g)
{
    g.fillAll(ui::background);
    g.setColour(ui::panel);
    g.fillRect(0, 0, getWidth(), 119);
    g.setColour(ui::line);
    g.drawHorizontalLine(54, 0.0f, static_cast<float>(getWidth()));
    g.drawHorizontalLine(118, 0.0f, static_cast<float>(getWidth()));
    g.drawHorizontalLine(getHeight() - statusHeight, 0.0f, static_cast<float>(getWidth()));
    g.setColour(ui::accent.withAlpha(0.18f));
    g.fillRoundedRectangle(17.0f, 14.0f, 26.0f, 26.0f, 6.0f);
    g.setColour(ui::accent);
    g.fillRoundedRectangle(23.0f, 22.0f, 3.0f, 10.0f, 1.0f);
    g.fillRoundedRectangle(29.0f, 19.0f, 3.0f, 16.0f, 1.0f);
    g.fillRoundedRectangle(35.0f, 24.0f, 3.0f, 6.0f, 1.0f);
    g.setColour(ui::ink);
    g.setFont(ui::font(15, true));
    g.drawText("Session DAW", 52, 0, 105, 54, Justification::centredLeft);
    g.setColour(ui::line);
    g.drawVerticalLine(158, 16.0f, 38.0f);
    g.setColour(ui::panel);
    g.fillRoundedRectangle(inspectorViewport.getBounds().toFloat(), 6.0f);
    g.setColour(ui::line);
    g.drawRoundedRectangle(inspectorViewport.getBounds().toFloat().reduced(0.5f), 6.0f, 1.0f);
    g.drawRect(timeline.getBounds().expanded(1), 1);
}

void Workspace::resized()
{
    auto place = [](Component& c, Rectangle<int>& row, int width, int gap = 7) {
        c.setBounds(row.removeFromLeft(width));
        row.removeFromLeft(gap);
    };
    auto files = Rectangle<int>(getWidth() - 416, 13, 400, 28);
    place(newButton, files, 60);
    place(openButton, files, 62);
    place(saveButton, files, 62);
    place(templatesButton, files, 91);
    place(resourcesButton, files, 91);
    nameLabel.setBounds(174, 0, std::max(0, getWidth() - 606), 54);

    auto transportRow = Rectangle<int>(frame, 71, getWidth() - 2 * frame, 32);
    place(startButton, transportRow, 37);
    place(playButton, transportRow, 72, 12);
    place(previousButton, transportRow, 79);
    place(nextButton, transportRow, 79, 18);
    place(locateButton, transportRow, 125, 10);
    place(timeLabel, transportRow, 128);
    clockLabel.setBounds(transportRow.removeFromRight(206));

    auto nav = Rectangle<int>(frame, 128, getWidth() - 2 * frame, 29);
    for (auto& tab : tabs)
        place(tab, nav, 88);
    redoButton.setBounds(nav.removeFromRight(67));
    nav.removeFromRight(7);
    undoButton.setBounds(nav.removeFromRight(67));

    const auto workWidth = getWidth() - 3 * frame - inspectorWidth;
    auto toolbar = Rectangle<int>(frame, toolbarY + 8, workWidth, 27);
    if (view == Timeline::View::arrange) {
        place(addTrackButton, toolbar, 102);
        place(addRegionButton, toolbar, 82);
    }
    place(addEventButton, toolbar, 81);
    place(itemsButton, toolbar, 84);
    zoomInButton.setBounds(toolbar.removeFromRight(29));
    toolbar.removeFromRight(6);
    zoomOutButton.setBounds(toolbar.removeFromRight(29));

    const int contentHeight = getHeight() - timelineY - statusHeight - 9;
    timeline.setBounds(frame, timelineY, workWidth, contentHeight);
    inspectorViewport.setBounds(timeline.getRight() + frame, toolbarY + 8, inspectorWidth,
                                contentHeight + timelineY - toolbarY - 8);
    if (inspector)
        inspector->layout(inspectorViewport.getWidth() - 10);
    statusLabel.setBounds(frame, getHeight() - statusHeight, getWidth() - frame * 2, statusHeight);
}

void Workspace::status(const String& message, bool error)
{
    statusLabel.setColour(Label::textColourId, error ? ui::amber : ui::muted);
    statusLabel.setText(message, dontSendNotification);
}

void Workspace::report(const Result& result, const String& message)
{
    status(result.failed() ? result.getErrorMessage() : message, result.failed());
}

void Workspace::timerCallback()
{
    const auto tick = currentTick();
    const auto reading = clock.read();
    if (tick == endOfTimeline && transport.isPlaying()) {
        transport.pause(reading);
        playButton.setButtonText("Play");
    }
    if (tick != displayedTick) {
        displayedTick = tick;
        timeline.setPlayhead(tick, transport.isPlaying());
        locateButton.setButtonText(transportPosition(timing, tick));
        timeLabel.setText(timeLabelFor(timing.secondsAt(tick)), dontSendNotification);
    }
    clockLabel.setText(reading.audioActive ? "Audio device clock" : String("System clock") + separator + "no audio device", dontSendNotification);
    clockLabel.setTooltip(clockError);
}

Tick Workspace::currentTick() { return timing.tickAt(transport.update(clock.read())); }

void Workspace::seek(Tick tick, bool follow)
{
    tick = std::clamp<Tick>(tick, 0, endOfTimeline);
    transport.seek(timing.secondsAt(tick), clock.read());
    displayedTick = tick;
    timeline.setPlayhead(tick, follow);
    locateButton.setButtonText(transportPosition(timing, tick));
    timeLabel.setText(timeLabelFor(timing.secondsAt(tick)), dontSendNotification);
}

void Workspace::playPause()
{
    if (transport.isPlaying())
        transport.pause(clock.read());
    else {
        if (currentTick() == endOfTimeline)
            seek(0, true);
        transport.play(clock.read());
    }
    playButton.setButtonText(transport.isPlaying() ? "Pause" : "Play");
    timerCallback();
}

void Workspace::changeView(Timeline::View selected)
{
    view = selected;
    for (std::size_t index = 0; index < tabs.size(); ++index)
        tabs[index].setToggleState(index == static_cast<std::size_t>(view), dontSendNotification);
    timeline.setView(view);
    addTrackButton.setVisible(view == Timeline::View::arrange);
    addRegionButton.setVisible(view == Timeline::View::arrange);
    resized();
}

void Workspace::refresh()
{
    const bool changed = !saved.sameContent(session());
    nameLabel.setText(cueName + (changed ? String::fromUTF8("  •") : String{}), dontSendNotification);
    undoButton.setEnabled(!history.undoLabel().empty());
    redoButton.setEnabled(!history.redoLabel().empty());
    undoButton.setTooltip(asText(history.undoLabel()));
    redoButton.setTooltip(asText(history.redoLabel()));
    addRegionButton.setEnabled(session().selectedTrack() != 0);
    timeline.refresh();
    buildInspector();
}

void Workspace::chooseSelection(Selection item)
{
    if (session().selection == item)
        return;
    history.select(item);
    addRegionButton.setEnabled(session().selectedTrack() != 0);
    timeline.repaint();
    buildInspector();
}

bool Workspace::edit(const std::string& label, const std::function<void(Session&)>& change)
{
    const auto at = currentTick();
    const auto oldEvents = session().events;
    const auto problem = history.edit(label, change);
    if (!problem.empty()) {
        status(asText(problem), true);
        return false;
    }
    if (session().events != oldEvents) {
        timing = TimeMap(session());
        seek(at);
    }
    refresh();
    status(asText(label));
    return true;
}

void Workspace::undo(bool redo)
{
    const auto at = currentTick();
    const auto label = redo ? history.redoLabel() : history.undoLabel();
    if (redo ? history.redo() : history.undo()) {
        timing = TimeMap(session());
        seek(at);
        refresh();
        status((redo ? "Redid " : "Undid ") + asText(label));
    }
}

Session Workspace::snapshot()
{
    auto result = session();
    result.playhead = currentTick();
    return result;
}

void Workspace::replace(Session incoming, File file, String name)
{
    transport.pause(clock.read());
    history.replace(std::move(incoming));
    saved = session();
    timing = TimeMap(session());
    projectFile = std::move(file);
    cueName = std::move(name);
    playButton.setButtonText("Play");
    seek(session().playhead, true);
    refresh();
    timeline.revealTrack(session().selectedTrack());
    timerCallback();
}

bool Workspace::saveProject(const File& file)
{
    const auto result = writeDocument(file, snapshot(), DocumentKind::project);
    report(result, "Saved " + file.getFileName());
    if (result.failed())
        return false;
    projectFile = file;
    cueName = file.getFileNameWithoutExtension();
    saved = session();
    refresh();
    return true;
}

bool Workspace::openProject(const File& file)
{
    Session loaded;
    const auto result = readDocument(file, loaded, DocumentKind::project);
    report(result, "Opened " + file.getFileName());
    if (result.failed())
        return false;
    replace(std::move(loaded), file, file.getFileNameWithoutExtension());
    const auto missing = std::ranges::count_if(session().resources, [](const Resource& item) {
        return resourceStatus(item) == ResourceStatus::missing;
    });
    if (missing != 0)
        status("Opened " + file.getFileName() + separator + String(missing) + " missing resources", true);
    return true;
}

void Workspace::startFrom(const TemplateChoice& choice)
{
    Session initial;
    const auto result = templates.newSession(choice, initial);
    if (result.failed()) {
        report(result, {});
        return;
    }
    replace(std::move(initial));
    status("New cue from " + choice.name);
}

void Workspace::buildInspector()
{
    const auto previousY = inspectorViewport.getViewPositionY();
    const auto selected = session().selection;
    const bool sameSelection = inspector && inspector->getComponentID() == String(static_cast<int>(selected.kind))
        + ":" + String(selected.id);
    inspectorViewport.setViewedComponent(nullptr, false);
    inspector = std::make_unique<Inspector>();
    inspector->setComponentID(String(static_cast<int>(selected.kind)) + ":" + String(selected.id));
    auto& form = *inspector;
    if (selected.kind == SelectionKind::track) {
        const auto track = *session().track(selected.id);
        form.heading("INSTRUMENT", asText(track.name), asText(track.section));
        form.text("Name", asText(track.name));
        form.text("Abbreviation", asText(track.shortName));
        form.text("Section", asText(track.section));
        form.choice("Configuration", trackKinds, trackKinds[static_cast<int>(track.kind)]);
        form.choice("Staff clef", clefs, asText(track.clef));
        form.text("Written to sounding (semitones)", String(track.transposition));
        form.text(rangeField, String(track.low) + "-" + String(track.high));
        form.commit([this, track] {
            auto updated = track;
            updated.name = inspector->get("Name").toStdString();
            updated.shortName = inspector->get("Abbreviation").toStdString();
            updated.section = inspector->get("Section").toStdString();
            updated.kind = static_cast<TrackKind>(trackKinds.indexOf(inspector->get("Configuration")));
            updated.clef = inspector->get("Staff clef").toStdString();
            const auto transpose = integerValue(inspector->get("Written to sounding (semitones)"));
            const auto range = StringArray::fromTokens(inspector->get(rangeField), "-", {});
            const auto low = integerValue(range[0]);
            const auto high = integerValue(range[1]);
            if (!transpose || range.size() != 2 || !low || !high) {
                status("Enter a semitone offset and a MIDI range such as 48-84.", true);
                return;
            }
            updated.transposition = *transpose;
            updated.low = *low;
            updated.high = *high;
            if (edit("Edit instrument", [updated](Session& cue) {
                const auto track = std::ranges::find(cue.tracks, updated.id, &Track::id);
                if (track->section == updated.section) {
                    *track = updated;
                    return;
                }
                cue.tracks.erase(track);
                const auto sectionEnd = std::find_if(cue.tracks.rbegin(), cue.tracks.rend(), [&](const Track& other) {
                    return other.section == updated.section;
                });
                cue.tracks.insert(sectionEnd == cue.tracks.rend() ? cue.tracks.end() : sectionEnd.base(), updated);
            }))
                timeline.revealTrack(updated.id);
        });
        form.action("Move Up", [this, track] { moveTrack(track.id, -1); }, 1);
        form.action("Move Down", [this, track] { moveTrack(track.id, 1); }, 1);
        form.action("Duplicate", [this, track] { duplicateTrack(track.id); }, 1);
        form.action("Remove", [this] { removeSelected(); }, 1);
        form.action("Add MIDI Region", [this, track] { addRegion(track.id, currentTick()); });
    } else if (selected.kind == SelectionKind::region) {
        const auto region = *session().region(selected.id);
        form.heading("MIDI REGION", asText(region.name), asText(session().track(region.track)->name));
        form.text("Name", asText(region.name));
        form.text("Start (bar.beat+ticks)", ui::positionLabel(timing, region.start));
        form.text("Length (quarter notes)", durationLabel(region.length));
        StringArray instruments;
        String selectedTrack;
        for (const auto& track : session().tracks) {
            auto label = String(instruments.size() + 1) + "  " + asText(track.name);
            if (track.id == region.track)
                selectedTrack = label;
            instruments.add(label);
        }
        form.choice("Instrument", instruments, selectedTrack);
        form.commit([this, region, instruments] {
            const auto start = ui::parsePosition(timing, inspector->get("Start (bar.beat+ticks)"));
            const auto length = durationValue(inspector->get("Length (quarter notes)"));
            const auto trackIndex = instruments.indexOf(inspector->get("Instrument"));
            if (!start || !length || trackIndex < 0) {
                status("Enter a valid start and a positive length in quarter notes.", true);
                return;
            }
            auto updated = region;
            updated.name = inspector->get("Name").toStdString();
            updated.track = session().tracks[static_cast<std::size_t>(trackIndex)].id;
            updated.start = *start;
            updated.length = *length;
            updateRegion(std::move(updated));
        });
        form.action("Go to Start", [this, region] { seek(region.start, true); });
        form.action("Duplicate", [this, region] { duplicateRegion(region.id); }, 1);
        form.action("Remove", [this] { removeSelected(); }, 1);
    } else if (selected.kind == SelectionKind::conductor) {
        const auto event = *session().event(selected.id);
        form.heading(ui::laneName(event.lane).toUpperCase(), ui::eventLabel(event),
                     "Bar " + ui::positionLabel(timing, event.tick));
        form.text("Position (bar.beat+ticks)", ui::positionLabel(timing, event.tick), !isInitial(event));
        if (event.lane == Lane::tempo)
            form.text("Tempo (BPM)", String(event.bpm, 12).trimCharactersAtEnd("0").trimCharactersAtEnd("."));
        else if (event.lane == Lane::meter)
            form.text("Time signature", ui::eventLabel(event));
        else if (event.lane == Lane::key) {
            StringArray keys;
            for (const auto key : keySignatures)
                keys.add(String::fromUTF8(key.data(), static_cast<int>(key.size())));
            form.choice("Key signature", keys, asText(event.text));
        } else
            form.text("Marker name", asText(event.text));
        form.commit([this, event] {
            auto updated = event;
            const auto position = ui::parsePosition(timing, inspector->get("Position (bar.beat+ticks)"));
            if (!position) {
                status("Enter a position such as 2.1.", true);
                return;
            }
            updated.tick = *position;
            if (event.lane == Lane::tempo) {
                const auto bpm = decimalValue(inspector->get("Tempo (BPM)"));
                if (!bpm) {
                    status("Enter a tempo in BPM.", true);
                    return;
                }
                updated.bpm = *bpm;
            } else if (event.lane == Lane::meter) {
                const auto parts = StringArray::fromTokens(inspector->get("Time signature"), "/", {});
                const auto numerator = integerValue(parts[0]);
                const auto denominator = integerValue(parts[1]);
                if (parts.size() != 2 || !numerator || !denominator) {
                    status("Enter a time signature such as 3/4 or 6/8.", true);
                    return;
                }
                updated.numerator = *numerator;
                updated.denominator = *denominator;
            } else {
                updated.text = inspector->get(event.lane == Lane::key ? "Key signature" : "Marker name").toStdString();
            }
            edit("Edit conductor event", [updated](Session& cue) {
                *std::ranges::find(cue.events, updated.id, &Event::id) = updated;
            });
        });
        form.action("Go to Event", [this, event] { seek(event.tick, true); });
        form.action("Previous", [this, event] { navigateEvent(-1, event.lane); }, 1);
        form.action("Next", [this, event] { navigateEvent(1, event.lane); }, 1);
        if (!isInitial(event))
            form.action("Remove Event", [this] { removeSelected(); });
    } else {
        form.heading("INSPECTOR", "Cue", "Select an instrument, region or conductor event.");
    }
    inspectorViewport.setViewedComponent(inspector.get(), false);
    inspector->layout(inspectorViewport.getWidth() - 10);
    if (sameSelection)
        inspectorViewport.setViewPosition(0, previousY);
}

void Workspace::addTrack()
{
    const auto* selected = session().track(session().selectedTrack());
    const Track base = selected ? *selected : Track{};
    edit("Add instrument", [base](Session& cue) {
        Track track;
        track.id = cue.allocateId();
        track.name = "New Instrument";
        track.section = base.section.empty() ? "Other Instruments" : base.section;
        auto insertion = std::ranges::find(cue.tracks, base.id, &Track::id);
        if (insertion != cue.tracks.end())
            ++insertion;
        cue.tracks.insert(insertion, track);
        cue.selection = {SelectionKind::track, track.id};
    });
    timeline.revealTrack(session().selectedTrack());
}

void Workspace::duplicateTrack(Id id)
{
    edit("Duplicate instrument", [id](Session& cue) {
        auto existing = std::ranges::find(cue.tracks, id, &Track::id);
        if (existing == cue.tracks.end())
            return;
        auto copy = *existing;
        copy.id = cue.allocateId();
        copy.name += " Copy";
        cue.tracks.insert(std::next(existing), copy);
        const auto resources = cue.resources;
        for (auto item : resources) {
            if (item.track == id) {
                item.id = cue.allocateId();
                item.track = copy.id;
                cue.resources.push_back(std::move(item));
            }
        }
        const auto regions = cue.regions;
        for (auto region : regions) {
            if (region.track == id) {
                region.id = cue.allocateId();
                region.track = copy.id;
                cue.regions.push_back(std::move(region));
            }
        }
        cue.selection = {SelectionKind::track, copy.id};
    });
    timeline.revealTrack(session().selectedTrack());
}

void Workspace::moveTrack(Id id, int direction)
{
    edit("Reorder instrument", [id, direction](Session& cue) {
        const auto found = std::ranges::find(cue.tracks, id, &Track::id);
        const auto index = std::distance(cue.tracks.begin(), found);
        const auto target = index + direction;
        if (found != cue.tracks.end() && target >= 0 && target < static_cast<std::ptrdiff_t>(cue.tracks.size())
            && cue.tracks[static_cast<std::size_t>(target)].section == found->section)
            std::iter_swap(found, cue.tracks.begin() + target);
    });
}

void Workspace::addRegion(Id track, Tick tick)
{
    if (!session().track(track) || tick >= endOfTimeline) {
        status("Choose an instrument and a position inside the timeline.", true);
        return;
    }
    edit("Add MIDI region", [track, tick, this](Session& cue) {
        const auto id = cue.allocateId();
        cue.regions.push_back({id, track, "MIDI Region", tick, std::min(timing.nextBar(tick), endOfTimeline) - tick});
        cue.selection = {SelectionKind::region, id};
    });
}

void Workspace::updateRegion(Region region)
{
    edit("Edit MIDI region", [region = std::move(region)](Session& cue) {
        if (auto existing = std::ranges::find(cue.regions, region.id, &Region::id); existing != cue.regions.end())
            *existing = region;
    });
}

void Workspace::duplicateRegion(Id id)
{
    const auto* source = session().region(id);
    if (source == nullptr)
        return;
    edit("Duplicate MIDI region", [copy = *source](Session& cue) mutable {
        copy.id = cue.allocateId();
        copy.start += copy.length;
        copy.name += " Copy";
        cue.regions.push_back(copy);
        cue.selection = {SelectionKind::region, copy.id};
    });
}

void Workspace::addEvent(Lane lane, Tick tick)
{
    if (lane == Lane::meter)
        tick = timing.barStart(tick);
    for (const auto& event : session().events) {
        if (lane != Lane::marker && event.lane == lane && event.tick == tick) {
            chooseSelection({SelectionKind::conductor, event.id});
            return;
        }
    }
    Event event;
    event.lane = lane;
    event.tick = tick;
    if (lane == Lane::marker) {
        event.text = "Cue Marker";
    } else {
        for (const auto& previous : session().events) {
            if (previous.lane == lane && previous.tick < tick) {
                event.bpm = previous.bpm;
                event.numerator = previous.numerator;
                event.denominator = previous.denominator;
                event.text = previous.text;
            }
        }
    }
    edit("Add conductor event", [event](Session& cue) mutable {
        event.id = cue.allocateId();
        cue.events.push_back(event);
        cue.selection = {SelectionKind::conductor, event.id};
    });
}

void Workspace::removeSelected()
{
    const auto selected = session().selection;
    if (selected.kind == SelectionKind::track) {
        edit("Remove instrument", [selected](Session& cue) {
            const auto found = std::ranges::find(cue.tracks, selected.id, &Track::id);
            const auto position = std::distance(cue.tracks.begin(), found);
            cue.tracks.erase(found);
            std::erase_if(cue.regions, [selected](const Region& item) { return item.track == selected.id; });
            std::erase_if(cue.resources, [selected](const Resource& item) { return item.track == selected.id; });
            cue.selection = {};
            if (!cue.tracks.empty()) {
                const auto index = std::min(static_cast<std::size_t>(position), cue.tracks.size() - 1);
                cue.selection = {SelectionKind::track, cue.tracks[index].id};
            }
        });
    } else if (selected.kind == SelectionKind::region) {
        const auto track = session().selectedTrack();
        edit("Remove MIDI region", [selected, track](Session& cue) {
            std::erase_if(cue.regions, [selected](const Region& item) { return item.id == selected.id; });
            cue.selection = {SelectionKind::track, track};
        });
    } else if (selected.kind == SelectionKind::conductor) {
        if (isInitial(*session().event(selected.id))) {
            status("The opening tempo, time signature and key signature are required.", true);
            return;
        }
        edit("Remove conductor event", [selected](Session& cue) {
            std::erase_if(cue.events, [selected](const Event& item) { return item.id == selected.id; });
            cue.selection = {};
        });
    }
}

void Workspace::navigateEvent(int direction, std::optional<Lane> lane)
{
    auto tick = currentTick();
    const auto selected = session().selection;
    const auto* chosen = selected.kind == SelectionKind::conductor ? session().event(selected.id) : nullptr;
    if (chosen && lane && chosen->lane == *lane && lane != Lane::marker)
        tick = chosen->tick;
    const Event* nearest = nullptr;
    for (const auto& event : session().events) {
        if (lane && event.lane != *lane)
            continue;
        if (direction > 0 && event.tick > tick) {
            nearest = &event;
            break;
        }
        if (direction < 0 && event.tick < tick)
            nearest = &event;
    }
    if (nearest) {
        seek(nearest->tick, true);
        chooseSelection({SelectionKind::conductor, nearest->id});
    } else {
        status(direction > 0 ? "No later event on this conductor track." : "No earlier event on this conductor track.");
    }
}

void Workspace::locate()
{
    auto* prompt = new AlertWindow("Locate", "Enter a bar and beat, for example 12.1.",
                                  MessageBoxIconType::NoIcon, this);
    prompt->setLookAndFeel(theme.get());
    prompt->addTextEditor("position", ui::positionLabel(timing, currentTick()), "Position");
    prompt->addButton("Go", 1, KeyPress(KeyPress::returnKey));
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, prompt](int option) {
        if (safe && option == 1) {
            if (const auto beat = ui::parsePosition(safe->timing, prompt->getTextEditorContents("position")))
                safe->seek(*beat, true);
            else
                safe->status("Enter a valid bar and beat.", true);
        }
    }), true);
}

void Workspace::protectEdits(Action proceed)
{
    if (saved.sameContent(session())) {
        proceed();
        return;
    }
    auto* prompt = new AlertWindow("Save cue?", "Save changes to " + cueName + " before continuing?",
                                  MessageBoxIconType::QuestionIcon, this);
    prompt->setLookAndFeel(theme.get());
    prompt->addButton("Save", 1, KeyPress(KeyPress::returnKey));
    prompt->addButton("Discard", 2);
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, proceed = std::move(proceed)](int option) mutable {
        if (!safe)
            return;
        if (option == 1)
            safe->save(false, std::move(proceed));
        else if (option == 2)
            proceed();
    }), true);
}

void Workspace::requestClose(Action close) { protectEdits(std::move(close)); }

void Workspace::chooseFile(const String& title, const File& initial, const String& filter, int flags, FileAction action)
{
    chooser = std::make_unique<FileChooser>(title, initial, filter, true, false, this);
    const SafePointer<Workspace> safe(this);
    chooser->launchAsync(flags, [safe, action = std::move(action)](const FileChooser& chosen) {
        if (safe && chosen.getResult() != File{})
            action(chosen.getResult());
    });
}

void Workspace::chooseSaveFile(const String& title, const File& initial, const String& extension, FileAction action)
{
    chooseFile(title, initial, "*." + extension,
               FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
               [this, extension, action = std::move(action)](const File& selected) {
        const auto target = selected.hasFileExtension(extension) ? selected : selected.withFileExtension(extension);
        if (target == selected || !target.exists()) {
            action(target);
            return;
        }
        auto* prompt = new AlertWindow("Replace file?", target.getFileName() + " already exists.",
                                      MessageBoxIconType::QuestionIcon, this);
        prompt->setLookAndFeel(theme.get());
        prompt->addButton("Replace", 1, KeyPress(KeyPress::returnKey));
        prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
        const SafePointer<Workspace> safe(this);
        prompt->enterModalState(true, ModalCallbackFunction::create([safe, action, target](int option) {
            if (safe && option == 1)
                action(target);
        }), true);
    });
}

void Workspace::save(bool saveAs, Action then)
{
    if (projectFile != File{} && !saveAs) {
        if (saveProject(projectFile) && then)
            then();
        return;
    }
    const auto initial = projectFile == File{} ? File::getSpecialLocation(File::userDocumentsDirectory)
        .getChildFile(cueName + ".sessiondaw") : projectFile;
    chooseSaveFile("Save Session DAW Cue", initial, "sessiondaw", [this, then = std::move(then)](const File& file) {
        if (saveProject(file) && then) {
            const SafePointer<Workspace> safe(this);
            MessageManager::callAsync([safe, then] { if (safe) then(); });
        }
    });
}

void Workspace::open()
{
    protectEdits([this] {
        const auto initial = projectFile == File{} ? File::getSpecialLocation(File::userDocumentsDirectory)
                                                   : projectFile.getParentDirectory();
        chooseFile("Open Session DAW Cue", initial, "*.sessiondaw",
                   FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                   [this](const File& file) { openProject(file); });
    });
}

void Workspace::menu(PopupMenu popup, Component& anchor)
{
    popup.setLookAndFeel(theme.get());
    popup.showMenuAsync(PopupMenu::Options().withTargetComponent(anchor).withDeletionCheck(*this));
}

void Workspace::showTemplates()
{
    PopupMenu popup, openMenu, defaultMenu;
    const auto current = templates.defaultChoice();
    for (const auto& choice : templates.choices()) {
        const auto label = choice.name + (choice.isFactory() ? "  (Built In)" : String{});
        openMenu.addItem(label, true, false, [this, choice] {
            protectEdits([this, choice] { startFrom(choice); });
        });
        defaultMenu.addItem(label, true, choice.file == current.file, [this, choice] {
            report(templates.setDefault(choice), "Default orchestra set to " + choice.name);
        });
    }
    popup.addSubMenu("New Cue from Template", openMenu);
    popup.addSubMenu("Default for New Cues", defaultMenu);
    popup.addItem("Save Orchestra as Template...", [this] { saveTemplate(); });
    popup.addItem("Restore Factory Default", [this] {
        report(templates.setDefault(templates.choices().front()), "Factory Orchestra is the default");
    });
    popup.addSeparator();
    popup.addItem("Show Templates Folder", [this] {
        const auto result = templates.folder().createDirectory();
        if (result.wasOk())
            templates.folder().revealToUser();
        else
            report(result, {});
    });
    menu(std::move(popup), templatesButton);
}

void Workspace::saveTemplate()
{
    if (const auto result = templates.folder().createDirectory(); result.failed()) {
        report(result, {});
        return;
    }
    chooseSaveFile("Save Orchestra Template", templates.folder().getChildFile(cueName + ".orchestra"),
                   "orchestra", [this](const File& file) {
        report(templates.save(file, session()), "Saved orchestra template " + file.getFileNameWithoutExtension());
    });
}

void Workspace::showResources()
{
    PopupMenu popup;
    popup.addSectionHeader("External references");
    for (const auto& item : session().resources) {
        const auto availability = resourceStatus(item);
        const String state = availability == ResourceStatus::located ? "Located"
            : availability == ResourceStatus::missing ? "Missing" : "Unassigned";
        PopupMenu actions;
        if (!item.path.empty())
            actions.addSectionHeader(asText(item.path));
        actions.addItem("Relink...", [this, id = item.id] { relinkResource(id); });
        actions.addItem("Remove Reference", [this, id = item.id] {
            edit("Remove external reference", [id](Session& cue) {
                std::erase_if(cue.resources, [id](const Resource& resource) { return resource.id == id; });
            });
        });
        popup.addSubMenu(resourceType(item.kind) + separator + asText(item.name) + separator + state, actions);
    }
    if (session().resources.empty())
        popup.addItem(-1, "No external references", false);
    popup.addSeparator();
    popup.addItem("Add Plug-in Reference...", [this] { addResource(ResourceKind::plugin); });
    popup.addItem("Add Library Reference...", [this] { addResource(ResourceKind::library); });
    popup.addItem("Add Media Reference...", [this] { addResource(ResourceKind::media); });
    popup.addItem("Rescan References", [this] {
        const auto missing = std::ranges::count_if(session().resources, [](const Resource& item) {
            return resourceStatus(item) == ResourceStatus::missing;
        });
        status(String(missing) + " missing external references", missing > 0);
    });
    menu(std::move(popup), resourcesButton);
}

void Workspace::addResource(ResourceKind kind)
{
    const auto track = kind == ResourceKind::media ? 0 : session().selectedTrack();
    auto* prompt = new AlertWindow("Add " + resourceType(kind) + " Reference",
                                  "Add a name and an optional file or folder path.", MessageBoxIconType::NoIcon, this);
    prompt->setLookAndFeel(theme.get());
    prompt->addTextEditor("name", {}, "Name");
    prompt->addTextEditor("path", {}, "Path");
    prompt->addButton("Add Reference", 1, KeyPress(KeyPress::returnKey));
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, prompt, kind, track](int option) {
        if (!safe || option != 1)
            return;
        const auto name = prompt->getTextEditorContents("name").trim().toStdString();
        const auto path = prompt->getTextEditorContents("path").trim();
        if (path.isNotEmpty() && !isAbsoluteResourcePath(path)) {
            safe->status("Enter an absolute path or leave the reference unassigned.", true);
            return;
        }
        safe->edit("Add external reference", [&](Session& cue) {
            cue.resources.push_back({cue.allocateId(), track, kind, name, {}, path.toStdString(), {}});
        });
    }), true);
}

void Workspace::relinkResource(Id id)
{
    const auto* item = session().resource(id);
    if (!item)
        return;
    auto initial = localResourceFile(*item);
    if (initial == File{})
        initial = File::getSpecialLocation(File::userDocumentsDirectory);
    int flags = FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles;
    if (item->kind != ResourceKind::media)
        flags |= FileBrowserComponent::canSelectDirectories;
    chooseFile("Relink " + asText(item->name), initial, "*", flags, [this, id](const File& file) {
        edit("Relink external reference", [id, file](Session& cue) {
            const auto found = std::ranges::find(cue.resources, id, &Resource::id);
            if (found != cue.resources.end())
                found->path = file.getFullPathName().toStdString();
        });
    });
}

void Workspace::showAddEvent()
{
    PopupMenu popup;
    for (const auto lane : {Lane::tempo, Lane::meter, Lane::key, Lane::marker})
        popup.addItem(ui::laneName(lane), [this, lane] { addEvent(lane, currentTick()); });
    menu(std::move(popup), addEventButton);
}

void Workspace::showItems()
{
    PopupMenu popup;
    const auto selected = session().selection;
    for (const auto lane : {Lane::tempo, Lane::meter, Lane::key, Lane::marker}) {
        PopupMenu events;
        for (const auto& item : session().events) {
            if (item.lane == lane) {
                events.addItem(ui::positionLabel(timing, item.tick) + "   " + ui::eventLabel(item), true,
                               selected == Selection{SelectionKind::conductor, item.id}, [this, item] {
                    seek(item.tick, true);
                    chooseSelection({SelectionKind::conductor, item.id});
                });
            }
        }
        popup.addSubMenu(ui::laneName(lane), events, events.getNumItems() != 0);
    }
    PopupMenu regions;
    for (const auto& item : session().regions) {
        auto title = ui::positionLabel(timing, item.start) + "   " + asText(item.name) + separator
            + asText(session().track(item.track)->name);
        regions.addItem(title, true, selected == Selection{SelectionKind::region, item.id}, [this, item] {
            seek(item.start, true);
            chooseSelection({SelectionKind::region, item.id});
            timeline.revealTrack(item.track);
        });
    }
    popup.addSeparator();
    popup.addSubMenu("MIDI Regions", regions, regions.getNumItems() > 0);
    menu(std::move(popup), itemsButton);
}

bool Workspace::keyPressed(const KeyPress& key)
{
    const auto letter = CharacterFunctions::toLowerCase(key.getTextCharacter());
    if (key.getModifiers().isCommandDown()) {
        switch (letter) {
            case 'n': newButton.onClick(); return true;
            case 'o': open(); return true;
            case 's': save(key.getModifiers().isShiftDown()); return true;
            case 'z': undo(key.getModifiers().isShiftDown()); return true;
            case 'y': undo(true); return true;
            default: break;
        }
    }
    const auto code = key.getKeyCode();
    if (code == KeyPress::spaceKey)
        playPause();
    else if (code == KeyPress::homeKey)
        seek(0, true);
    else if (code == KeyPress::deleteKey || code == KeyPress::backspaceKey)
        removeSelected();
    else
        return false;
    return true;
}

} // namespace daw

#if SESSION_DAW_TESTS
namespace daw {
void Workspace::verifyInterface(const juce::File& artifacts)
{
    using namespace juce;
    auto require = [](bool condition, const char* message) {
        if (!condition)
            throw std::runtime_error(message);
    };
    auto formText = [&](const String& name, const String& value) {
        for (const auto& field : inspector->fields) {
            if (field.name == name) {
                if (auto* editor = dynamic_cast<TextEditor*>(field.input.get())) {
                    editor->setText(value, false);
                    return;
                }
                if (auto* combo = dynamic_cast<ComboBox*>(field.input.get())) {
                    combo->setText(value, dontSendNotification);
                    return;
                }
            }
        }
        throw std::runtime_error("Missing inspector input " + name.toStdString());
    };
    auto apply = [&] { auto action = inspector->apply; action(); };
    const auto factory = factoryOrchestra();
    require(session() == factory && session().tracks.size() == 20 && session().resources.empty(),
            "factory roster and empty plug-in setup");
    const auto dragMouse = [&](Point<float> at, Point<float> down, int clicks, bool dragged) {
        const auto now = Time::getCurrentTime();
        return MouseEvent(Desktop::getInstance().getMainMouseSource(), at, ModifierKeys::leftButtonModifier,
                          0, 0, 0, 0, 0, &timeline, &timeline, now, down, now, clicks, dragged);
    };
    const float firstTrackY = static_cast<float>(timeline.laneBounds(Lane::marker).getBottom() + 42);
    const Point<float> create{224, firstTrackY};
    timeline.mouseDown(dragMouse(create, create, 2, false));
    timeline.mouseUp(dragMouse(create, create, 2, false));
    require(session().regions.size() == 1, "double-click an empty timeline cell to create a region");
    const auto dragId = session().selection.id;
    const Point<float> from{260, firstTrackY}, moved{308, firstTrackY + 34};
    timeline.mouseDown(dragMouse(from, from, 1, false));
    timeline.mouseDrag(dragMouse(moved, from, 1, true));
    timeline.mouseUp(dragMouse(moved, from, 1, true));
    require(session().region(dragId)->track == session().tracks[1].id
            && session().region(dragId)->start == 5 * quarter / 4, "drag moves a region in time and between tracks");
    const Point<float> edge{448, moved.y}, trimmed{424, moved.y};
    timeline.mouseDown(dragMouse(edge, edge, 1, false));
    timeline.mouseDrag(dragMouse(trimmed, edge, 1, true));
    timeline.mouseUp(dragMouse(trimmed, edge, 1, true));
    require(session().region(dragId)->length == 13 * quarter / 4, "right-edge drag trims a region");
    undoButton.onClick();
    require(session().region(dragId)->length == 15 * quarter / 4, "trim is an undoable action");
    startFrom(templates.choices().front());
    addTrackButton.onClick();
    const auto added = session().selectedTrack();
    formText("Name", "Harp");
    formText("Abbreviation", "Hp.");
    formText("Section", "Other Instruments");
    formText(rangeField, "23-103");
    apply();
    require(session().track(added)->name == "Harp" && session().track(added)->section == "Other Instruments"
            && session().track(added)->low == 23, "roster metadata editing through inspector");
    duplicateTrack(added);
    const auto duplicate = session().selectedTrack();
    require(session().tracks.size() == 22, "duplicate roster instrument");
    moveTrack(duplicate, -1);
    require(session().tracks[session().tracks.size() - 2].id == duplicate, "reorder roster instrument");
    removeSelected();
    require(!session().track(duplicate) && session().track(added), "remove roster instrument");
    chooseSelection({SelectionKind::track, added});
    addRegionButton.onClick();
    const auto regionId = session().selection.id;
    formText("Name", "Harp entrance");
    formText("Start (bar.beat+ticks)", "2.1");
    formText("Length (quarter notes)", "5/7");
    apply();
    require(session().region(regionId)->start == 4 * quarter && session().region(regionId)->length == 5 * quarter / 7,
            "region position and fractional length through inspector");
    duplicateRegion(regionId);
    const auto duplicateRegionId = session().selection.id;
    require(session().region(duplicateRegionId)->start == 4 * quarter + 5 * quarter / 7, "duplicate MIDI region");
    removeSelected();
    require(session().regions.size() == 1 && session().region(regionId), "remove MIDI region");
    addEvent(Lane::tempo, 4 * quarter);
    const auto tempoId = session().selection.id;
    formText("Tempo (BPM)", "96");
    apply();
    addEvent(Lane::meter, 4 * quarter);
    formText("Time signature", "3/4");
    apply();
    addEvent(Lane::key, 4 * quarter);
    formText("Key signature", "D minor");
    apply();
    addEvent(Lane::marker, 7 * quarter);
    const auto markerId = session().selection.id;
    formText("Marker name", "Entrance");
    apply();
    require(timing.secondsAt(7 * quarter) == 3.875 && timing.barBeatAt(7 * quarter).bar == 3,
            "inspector conductor edits advance musical and elapsed timelines");
    undoButton.onClick();
    require(session().event(markerId)->text == "Cue Marker", "undo the conductor edit");
    redoButton.onClick();
    require(session().event(markerId)->text == "Entrance", "redo the conductor edit");

    chooseSelection({SelectionKind::region, regionId});
    seek(5 * quarter / 4, true);
    const auto before = snapshot();
    const auto cueFile = templates.folder().getParentDirectory().getChildFile("Gate Cue.sessiondaw");
    require(cueFile.getParentDirectory().createDirectory().wasOk(), "create cue test destination");
    require(saveProject(cueFile), "save cue through workspace");
    startFrom(templates.choices().front());
    require(openProject(cueFile) && snapshot() == before, "reopen cue with the same timing, playhead and region selection");
    require(timing.secondsAt(7 * quarter) == 3.875 && timing.barBeatAt(7 * quarter).bar == 3,
            "rebuild conductor timing on reopen");
    require(session().event(tempoId)->bpm == 96, "persist edited tempo");
    const std::array<String, 4> names{"arrange", "edit", "score", "space"};
    if (artifacts != File{})
        require(artifacts.createDirectory().wasOk(), "create rendered acceptance output directory");
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        tabs[i].onClick();
        require(tabs[i].getToggleState() && session().selection == before.selection && currentTick() == before.playhead,
                "navigation preserves shared transport and selection");
        const auto render = createComponentSnapshot(getLocalBounds());
        for (const auto lane : {Lane::tempo, Lane::meter, Lane::key, Lane::marker}) {
            const auto y = timeline.getY() + timeline.laneBounds(lane).getCentreY();
            require(render.getPixelAt(timeline.getX() + 17, y) == ui::laneColour(lane),
                    "all four conductor lanes are painted in every view");
        }
        if (artifacts != File{}) {
            const auto imageFile = artifacts.getChildFile(names[i] + ".png");
            require(!imageFile.exists() || imageFile.deleteFile(), "replace previous acceptance screenshot");
            FileOutputStream stream(imageFile);
            require(stream.openedOk() && PNGImageFormat().writeImageToStream(render, stream), "write view screenshot");
        }
    }

    const auto first = templates.folder().getChildFile("Chamber.orchestra");
    const auto second = templates.folder().getChildFile("Studio.orchestra");
    require(templates.save(first, session()).wasOk(), "save first user template");
    chooseSelection({SelectionKind::track, added});
    formText("Name", "Concert Harp");
    apply();
    require(templates.save(second, session()).wasOk(), "save second user template");
    const auto list = templates.choices();
    require(list.size() == 3 && list[0].isFactory() && list[1].file == first && list[2].file == second,
            "both user templates appear beside the built-in factory template");
    require(templates.setDefault(list[1]).wasOk(), "choose first template as default");
    const TemplateLibrary restarted(templates.folder().getParentDirectory());
    require(restarted.defaultChoice().file == first, "default template survives preferences reload");
    saved = session(); // The acceptance fixture has already persisted these edits as a template.
    newButton.onClick();
    require(session().track(added)->name == "Harp" && session().regions.empty() && session().events.size() == 3,
            "new cue uses independent first roster and fresh cue data");
    require(templates.setDefault(list[2]).wasOk(), "switch default template");
    newButton.onClick();
    require(session().track(added)->name == "Concert Harp", "second template remains independent");
    require(templates.setDefault(list.front()).wasOk() && restarted.defaultChoice().isFactory(),
            "restore permanently available factory default");
    newButton.onClick();
    require(session() == factory, "factory default reopens the original blank orchestra");
    startFrom(list[1]);
    require(session().track(added)->name == "Harp", "open a user template while the factory is default");
}
} // namespace daw
#endif
