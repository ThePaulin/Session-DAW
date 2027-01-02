#include "Workspace.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <numeric>
#include <limits>
#include <stdexcept>

namespace daw {
using namespace juce;

namespace {
constexpr int frame = 8;
constexpr int timelineY = 116;
constexpr int statusHeight = 24;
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
    deviceBlock.store(std::max(1, device->getCurrentBufferSizeSamples()));
    reset(device->getCurrentSampleRate());
}

AudioSetup DeviceClock::setup() const { return {deviceRate.load(), deviceBlock.load()}; }

void DeviceClock::reset(double sampleRate)
{
    rate = sampleRate;
    if (rate > 0)
        deviceRate.store(rate);
    baseNanos = elapsedNanos.load(std::memory_order_relaxed);
    samples = 0;
    active.store(rate > 0, std::memory_order_release);
}

void DeviceClock::audioDeviceStopped() { active.store(false, std::memory_order_release); }

void DeviceClock::audioDeviceIOCallbackWithContext(const float* const*, int, float* const* output,
                                                   int channels, int frames, const AudioIODeviceCallbackContext&)
{
    int elapsedFrames = frames;
    if (engine && rate > 0)
        elapsedFrames = engine->render(output, channels, frames, rate);
    else
        for (int channel = 0; channel < channels; ++channel)
            if (output[channel] != nullptr)
                std::fill_n(output[channel], frames, 0.0f);
#if SESSION_DAW_TESTS
    if (captureTestOnset) {
        for (int channel = 0; channel < channels; ++channel)
            if (auto* data = output[channel]) {
                if (std::any_of(data, data + frames, [](float sample) { return std::abs(sample) > 0.0001f; })) {
                    double empty = 0;
                    testOnset.compare_exchange_strong(empty, midiNow());
                }
                std::fill_n(data, frames, 0.0f);
            }
    }
#endif
    if (rate > 0) {
        samples += elapsedFrames;
        elapsedNanos.store(baseNanos + std::llround(samples * 1.0e9 / rate), std::memory_order_relaxed);
    }
}

class Workspace::Theme final : public LookAndFeel_V4 {
public:
    Theme()
    {
        setColour(TextButton::buttonColourId, ui::control);
        setColour(TextButton::textColourOffId, ui::ink);
        setColour(TextButton::textColourOnId, ui::focus);
        setColour(PopupMenu::backgroundColourId, ui::panel);
        setColour(PopupMenu::textColourId, ui::ink);
        setColour(PopupMenu::highlightedBackgroundColourId, ui::raised.brighter(0.20f));
        setColour(PopupMenu::highlightedTextColourId, ui::ink);
        setColour(TextEditor::backgroundColourId, ui::background);
        setColour(TextEditor::outlineColourId, ui::line);
        setColour(TextEditor::focusedOutlineColourId, ui::focus);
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
        setColour(Slider::trackColourId, ui::accent);
        setColour(Slider::backgroundColourId, ui::control);
        setColour(Slider::thumbColourId, ui::ink);
        setColour(ToggleButton::tickColourId, ui::accent);
        setColour(ToggleButton::tickDisabledColourId, ui::disabled);
    }

    Font getTextButtonFont(TextButton& button, int) override
    {
        return button.getComponentID() == "readout" ? ui::readoutFont(12) : ui::font(12);
    }

    void drawButtonText(Graphics& g, TextButton& button, bool, bool) override
    {
        const auto id = button.getToggleState() ? TextButton::textColourOnId : TextButton::textColourOffId;
        g.setColour(button.isEnabled() ? button.findColour(id) : ui::disabled);
        if (button.getComponentID() == "record") {
            const auto centre = button.getLocalBounds().toFloat().getCentre();
            g.fillEllipse(centre.x - 4.5f, centre.y - 4.5f, 9.0f, 9.0f);
            return;
        }
        g.setFont(getTextButtonFont(button, button.getHeight()));
        g.drawFittedText(button.getButtonText(), button.getLocalBounds().reduced(3, 0), Justification::centred, 1);
    }

    void drawButtonBackground(Graphics& g, Button& button, const Colour& base, bool hover, bool down) override
    {
        const auto rect = button.getLocalBounds().toFloat().reduced(0.5f);
        const auto tab = button.getComponentID() == "view-tab";
        const auto chosen = button.getToggleState();
        const bool recording = button.getComponentID() == "record" && chosen;
        const auto radius = tab ? rect.getHeight() / 2.0f : ui::controlRadius;
        auto colour = recording ? ui::record.withAlpha(0.24f)
            : chosen ? (tab ? ui::accent : base.interpolatedWith(ui::accent, 0.16f)) : base;
        if (hover || down)
            colour = colour.brighter(down ? 0.24f : 0.13f);
        if (!button.isEnabled())
            colour = colour.withMultipliedAlpha(0.34f);
        g.setColour(colour);
        g.fillRoundedRectangle(rect, radius);
        if (!tab || button.hasKeyboardFocus(false)) {
            g.setColour(button.hasKeyboardFocus(false) ? ui::focus : recording ? ui::record
                                                                   : hover ? ui::strongLine : ui::line);
            g.drawRoundedRectangle(rect, radius, 1.0f);
        }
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

void Workspace::InspectorViewport::paint(Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour(ui::panel);
    g.fillRoundedRectangle(bounds, ui::panelRadius);
    g.setColour(ui::line);
    g.drawRoundedRectangle(bounds.reduced(0.5f), ui::panelRadius, 1.0f);
}

class Workspace::PatchWindow final : public DocumentWindow {
public:
    PatchWindow(Route selected, std::shared_ptr<PluginVoice> instance, AudioProcessorEditor* editor, Action close)
        : DocumentWindow(instance->plugin->getName(), ui::panel, DocumentWindow::closeButton),
          route(selected), voice(std::move(instance)), onClose(std::move(close))
    {
        setUsingNativeTitleBar(true);
        setResizable(editor->isResizable(), false);
        setContentOwned(editor, true);
        centreAroundComponent(nullptr, getWidth(), getHeight());
        setVisible(true);
    }
    ~PatchWindow() override { clearContentComponent(); }
    void closeButtonPressed() override { MessageManager::callAsync(onClose); }
    Route route;
    std::shared_ptr<PluginVoice> voice;
    Action onClose;
};

Workspace::Workspace(File appData, bool useAudio)
    : theme(std::make_unique<Theme>()), templates(std::move(appData)),
      midiRouter([this](const auto& event) { deliverMidi(event); },
                 [this](const auto& result) { reportAllocation(result); }),
      audioEnabled(useAudio)
{
    setLookAndFeel(theme.get());
    setWantsKeyboardFocus(true);
    for (auto* button : {&newButton, &openButton, &saveButton, &templatesButton, &resourcesButton,
                         &playButton, &startButton, &stopButton, &loopButton, &previousButton, &nextButton, &locateButton,
                         &undoButton, &redoButton, &addTrackButton, &addRegionButton, &addEventButton,
                         &itemsButton, &noteButton, &articulationButton, &slotButton, &zoomOutButton, &zoomInButton,
                         &syncButton, &inspectorButton, &midiButton, &recordButton, &scorePartButton, &scorePrintButton})
        addAndMakeVisible(*button);
    for (std::size_t index = 0; index < tabs.size(); ++index) {
        addAndMakeVisible(tabs[index]);
        tabs[index].setComponentID("view-tab");
        tabs[index].setColour(TextButton::buttonColourId, ui::raised);
        tabs[index].setColour(TextButton::textColourOnId, ui::background);
        tabs[index].onClick = [this, index] { changeView(static_cast<Timeline::View>(index)); };
    }
    for (auto* label : {&nameLabel, &readouts, &clockLabel, &statusLabel}) {
        label->setBorderSize(BorderSize<int>{});
        addAndMakeVisible(*label);
    }
    for (auto* control : std::array<Component*, 5>{&picturePreview, &pictureScrubber, &frameBack, &frameForward, &sourceCode})
        addChildComponent(*control);
    frameBack.setTooltip("Previous picture frame (Alt or Option + Left)");
    frameForward.setTooltip("Next picture frame (Alt or Option + Right)");
    sourceCode.setTooltip("Locate by source timecode");
    sourceCode.setComponentID("readout");
    pictureScrubber.setTitle("Scrub picture frames");
    picturePreview.thumbnailsChanged = [this](const auto& frames) { timeline.setPictureThumbnails(frames); };
    pictureScrubber.onValueChange = [this] { seekFrame(std::llround(pictureScrubber.getValue())); };
    frameBack.onClick = [this] { stepPicture(-1); };
    frameForward.onClick = [this] { stepPicture(1); };
    sourceCode.onClick = [this] { locatePicture(); };
    syncButton.onClick = [this] { showSync(); };
    nameLabel.setFont(ui::font(12));
    nameLabel.setColour(Label::textColourId, ui::muted);
    readouts.setFont(ui::readoutFont(12));
    readouts.setJustificationType(Justification::centred);
    readouts.setTitle("Tempo, time, time signature, key and picture frame rate");
    clockLabel.setJustificationType(Justification::centredRight);
    clockLabel.setFont(ui::font(12));
    clockLabel.setColour(Label::textColourId, ui::muted);
    statusLabel.setFont(ui::font(12));
    playButton.setColour(TextButton::textColourOnId, ui::play);
    startButton.setTooltip("Return to start (Home)");
    stopButton.setTooltip("Stop playback and return to the start of the cue");
    recordButton.setComponentID("record");
    recordButton.setTitle("Record MIDI");
    recordButton.setColour(TextButton::textColourOffId, ui::record);
    recordButton.setColour(TextButton::textColourOnId, ui::record);
    recordButton.setTooltip("Start or finish MIDI recording (Shift+R)");
    recordButton.onClick = [this] { toggleRecord(); };
    midiButton.onClick = [this] { showMidi(); };
    midiButton.setTooltip("Select track inputs, manage device groups and inspect chord assignments");
    loopButton.setTooltip("Enable or disable the loop range set in the Video inspector");
    inspectorButton.setTooltip("Show or hide the inspector and picture preview");
    locateButton.setTooltip("Locate to a bar and beat");
    locateButton.setComponentID("readout");
    previousButton.setTooltip("Previous marker");
    nextButton.setTooltip("Next marker");
    zoomInButton.setTooltip("Zoom in horizontally");
    zoomOutButton.setTooltip("Zoom out horizontally");
    addEventButton.setTooltip("Add a conductor event at the playhead");
    resourcesButton.setTooltip("View and relink external resources");
    addAndMakeVisible(timeline, 0);
    addAndMakeVisible(inspectorViewport);
    inspectorViewport.setScrollBarsShown(true, false);
    inspectorViewport.setScrollBarThickness(9);
    inspectorViewport.getVerticalScrollBar().setColour(ScrollBar::thumbColourId, ui::line.brighter(0.2f));
    inspectorButton.setToggleState(inspectorOpen, dontSendNotification);
    inspectorButton.onClick = [this] {
        auto& open = view == Timeline::View::space ? spacePictureOpen : inspectorOpen;
        open = !open;
        inspectorButton.setToggleState(open, dontSendNotification);
        updateInspectorVisibility();
        resized();
        repaint();
    };

    timeline.globalLayoutChanged = [this] { resized(); repaint(); };
    timeline.select = [this](Selection item) { chooseSelection(item); };
    timeline.arm = [this](Id track) { toggleArm(track); };
    wireMix();
    timeline.notes.inputLabel = [this](const Track& track) { return midiInputLabel(track); };
    timeline.seek = [this](Tick tick) { seek(tick); };
    timeline.scrubPicture = [this](Tick tick) { scrubPicture(tick); };
    timeline.seekEvent = [this](const Event& event) { seekEvent(event); };
    timeline.importPicture = [this] { importPicture(); };
    timeline.createRegion = [this](Id track, Tick tick) { addRegion(track, tick); };
    timeline.editRegion = [this](Region region) { updateRegion(std::move(region)); };
    timeline.createEvent = [this](Lane lane, Tick tick) { addEvent(lane, tick); };
    timeline.openRegion = [this](Id id) {
        chooseSelection({SelectionKind::region, id});
        changeView(Timeline::View::edit);
        seek(session().region(id)->start, true);
    };
    timeline.notes.edit = [this](const auto& label, const auto& change) { return edit(label, change); };
    timeline.scorePage.enter = [this](Id track, Tick tick, int pitch, Tick length, int voice) {
        enterScoreNote(track, tick, pitch, length, voice);
    };
    timeline.scorePage.enterRest = [this](Id track, Tick tick, Tick length, int voice) { enterScoreRest(track, tick, length, voice); };
    timeline.scorePage.selectItem = [this](const ScoreHit& item, bool additive) { selectScoreItem(item, additive); };
    timeline.scorePalette.action = timeline.scorePage.action = [this](int tool, Component& anchor) { scoreAction(tool, anchor); };
    scorePartButton.onClick = [this] { scoreAction(scorePart, scorePartButton); };
    scorePrintButton.onClick = [this] { showScorePrint(scorePrintButton); };
    timeline.notes.select = [this](auto ids) { chooseNotes(std::move(ids)); };
    timeline.notes.unavailable = [this](Route route) {
        return instruments.info(route).status == SlotStatus::unavailable;
    };
    noteButton.onClick = [this] { timeline.notes.showActions(noteButton); };
    articulationButton.onClick = [this] { showArticulations(); };
    slotButton.onClick = [this] { showSlots(session().selectedTrack()); };
    newButton.onClick = [this] { protectEdits([this] { startFrom(templates.defaultChoice()); }); };
    openButton.onClick = [this] { open(); };
    saveButton.onClick = [this] { save(); };
    templatesButton.onClick = [this] { showTemplates(); };
    resourcesButton.onClick = [this] { showResources(); };
    playButton.onClick = [this] { playPause(); };
    startButton.onClick = [this] { seek(0, true); };
    stopButton.onClick = [this] {
        if (transport.isPlaying() || startDeadline != 0.0)
            playPause();
        seek(0, true);
    };
    loopButton.onClick = [this] {
        if (const auto& clip = session().picture; clip && clip->loop) {
            const bool enabled = !clip->loop->enabled;
            edit(enabled ? "Enable picture loop" : "Disable picture loop", [enabled](Session& cue) {
                cue.picture->loop->enabled = enabled;
            });
        }
    };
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
        startMidiPorts();
        clock.engine = &playback;
        clockError = devices.initialiseWithDefaultDevices(0, 2);
        devices.addAudioCallback(&clock);
        startFrom(templates.defaultChoice());
        startTimerHz(60);
    }
}

Workspace::~Workspace()
{
    stopTimer();
    scorePreview.reset();
    midiPorts.reset();
    if (syncWindow) {
        syncWindow->getContentComponent()->setLookAndFeel(nullptr);
        syncWindow->exitModalState(0);
    }
    if (clock.engine)
        devices.removeAudioCallback(&clock);
    closeEffectEditor(false);
    closePatchEditor(false);
    slots.reset();
    inspectorViewport.setViewedComponent(nullptr, false);
    setLookAndFeel(nullptr);
}

void Workspace::paint(Graphics& g)
{
    g.fillAll(ui::background);
    g.setColour(ui::panel);
    g.fillRect(0, 0, getWidth(), 74);
    g.fillRect(0, getHeight() - statusHeight, getWidth(), statusHeight);
    g.setColour(ui::line);
    for (const int y : {35, 73, getHeight() - statusHeight})
        g.drawHorizontalLine(y, 0.0f, static_cast<float>(getWidth()));

    g.setColour(ui::accent);
    for (const auto bar : {Rectangle<float>(12, 14, 2, 10), Rectangle<float>(17, 10, 2, 18),
                           Rectangle<float>(22, 16, 2, 7)})
        g.fillRoundedRectangle(bar, 1.0f);
    g.setColour(ui::ink);
    g.setFont(ui::font(13, true));
    g.drawText("Session DAW", 32, 0, 98, 35, Justification::centredLeft);
    g.setColour(ui::raised);
    g.fillRoundedRectangle(tabs.front().getBounds().getUnion(tabs.back().getBounds()).expanded(2, 1).toFloat(), 13.0f);
    g.setColour(ui::background);
    g.fillRoundedRectangle(readouts.getBounds().toFloat(), ui::controlRadius);

    g.setColour(ui::line);
    g.drawRect(timeline.getBounds().expanded(1), 1);
}

void Workspace::resized()
{
    if (getWidth() == 0 || getHeight() == 0)
        return;
    auto place = [](Component& c, Rectangle<int>& row, int width, int gap = 4) {
        c.setBounds(row.removeFromLeft(width));
        row.removeFromLeft(gap);
    };
    auto files = Rectangle<int>(128, 6, getWidth() - 136, 24);
    place(newButton, files, 48);
    place(openButton, files, 48);
    place(saveButton, files, 48);
    place(templatesButton, files, 73);
    place(resourcesButton, files, 72, 12);
    nameLabel.setBounds(files);

    auto transportRow = Rectangle<int>(frame + 2, 42, getWidth() - 2 * frame - 2, 25);
    const bool compact = getWidth() < 1060;
    for (auto& tab : tabs)
        place(tab, transportRow, 56, 2);
    transportRow.removeFromLeft(8);
    place(startButton, transportRow, 30);
    place(playButton, transportRow, 66);
    place(stopButton, transportRow, 41);
    place(recordButton, transportRow, 31);
    place(loopButton, transportRow, 41, 8);
    place(locateButton, transportRow, 68, 8);
    inspectorButton.setBounds(transportRow.removeFromRight(72));
    if (!compact) {
        transportRow.removeFromRight(4);
        syncButton.setBounds(transportRow.removeFromRight(86));
    }
    transportRow.removeFromRight(8);
    readouts.setBounds(transportRow);

    const bool scoreView = view == Timeline::View::score;
    auto toolbar = Rectangle<int>(frame, scoreView ? 78 : 82, getWidth() - 2 * frame, scoreView ? 22 : 26);
    if (view == Timeline::View::arrange) {
        place(addTrackButton, toolbar, 98);
        place(addRegionButton, toolbar, 74);
    }
    if (view == Timeline::View::edit) {
        place(noteButton, toolbar, 62);
        place(articulationButton, toolbar, 84);
    }
    if (scoreView) {
        place(scorePartButton, toolbar, 126);
        place(scorePrintButton, toolbar, 65, 10);
    }
    if (view == Timeline::View::edit || view == Timeline::View::arrange)
        place(slotButton, toolbar, 54, 12);
    if (view == Timeline::View::edit || view == Timeline::View::arrange)
        place(midiButton, toolbar, 86);
    place(addEventButton, toolbar, 76);
    place(itemsButton, toolbar, 72);
    place(previousButton, toolbar, 70);
    place(nextButton, toolbar, 70);
    if (compact)
        place(syncButton, toolbar, 86);
    zoomInButton.setBounds(toolbar.removeFromRight(29));
    toolbar.removeFromRight(4);
    zoomOutButton.setBounds(toolbar.removeFromRight(29));
    toolbar.removeFromRight(8);
    redoButton.setBounds(toolbar.removeFromRight(54));
    toolbar.removeFromRight(4);
    undoButton.setBounds(toolbar.removeFromRight(54));

    const int top = scoreView ? timelineY - 12 : timelineY;
    const int dockWidth = scoreView ? std::clamp(getWidth() / 6, 208, 224) : ui::inspectorWidth;
    const Rectangle<int> work(frame, top, getWidth() - 2 * frame, getHeight() - top - statusHeight - frame);
    timeline.setBounds(work);
    const bool pictureSelected = session().selection.kind == SelectionKind::picture;
    const bool dockOpen = view == Timeline::View::space
        ? spacePictureOpen && (session().picture || pictureSelected) : inspectorOpen;
    timeline.setInspectorInset(dockOpen ? dockWidth + frame : 0);
    auto inspectorArea = work.withTrimmedTop(timeline.globalHeight() + frame).withTrimmedBottom(frame)
        .removeFromRight(dockWidth);
    if (picturePreview.isVisible()) {
        picturePreview.setBounds(inspectorArea.removeFromTop(scoreView ? dockWidth * 9 / 16 : 148));
        auto controls = inspectorArea.removeFromTop(29).reduced(0, 2);
        place(frameBack, controls, 28);
        place(frameForward, controls, 28);
        sourceCode.setBounds(controls.removeFromRight(91));
        pictureScrubber.setBounds(controls.reduced(4, 0));
        inspectorArea.removeFromTop(5);
    }
    inspectorViewport.setBounds(inspectorArea);
    if (inspector)
        inspector->layout(inspectorViewport.getWidth() - 10);
    auto statusArea = Rectangle<int>(frame, getHeight() - statusHeight, getWidth() - frame * 2, statusHeight);
    clockLabel.setBounds(statusArea.removeFromRight(220));
    statusLabel.setBounds(statusArea);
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
    const auto reading = clock.read();
    if (reading.wallSeconds >= nextMidiScan)
        scanMidi();
    serviceMidi();
    const auto seconds = transport.update(reading);
    const auto tick = timing.tickAt(seconds);
    const bool wrapped = transport.isPlaying() && tick < displayedTick;
    if (clock.setup() != audioSetup)
        synchroniseAudio();
    if (reading.audioActive != hadAudio) {
        hadAudio = reading.audioActive;
        setPlaybackPosition(seconds, transport.isPlaying());
    }
    if (wrapped || reading.wallSeconds >= nextLookahead)
        primePlayback(tick, transport.isPlaying(), wrapped);
    const bool instrumentsChanged = instruments.service();
    const bool effectsChanged = effects.service();
    if (instrumentsChanged || effectsChanged) {
        preparePlayback();
        replayMonitor();
    }
    if (startDeadline != 0.0
        && (reading.wallSeconds >= startDeadline || !primePlayback(tick, true)))
        startPlayback(clock.read());
    playback.collect();
    if (slots)
        slots->refresh();
    if (view == Timeline::View::edit)
        timeline.notes.repaint();
    if (view == Timeline::View::space)
        timeline.stage.updateAudioReadouts();
    if (tick == endOfTimeline && transport.isPlaying()) {
        finishRecord();
        transport.pause(reading);
        setPlaybackPosition(seconds, false);
        playButton.setButtonText("Play");
    }
    playButton.setToggleState(transport.isPlaying(), dontSendNotification);
    displayPosition(seconds, transport.isPlaying(), wrapped);
    clockLabel.setText(reading.audioActive ? "Audio device clock" : String("System clock") + separator + "no audio device", dontSendNotification);
    clockLabel.setTooltip(clockError);
}

Tick Workspace::currentTick() { return timing.tickAt(transport.update(clock.read())); }

void Workspace::setPlaybackPosition(double seconds, bool playing)
{
    auto loop = session().picture ? session().picture->playbackLoop() : TimeLoop{};
    if (loop.enabled() && clock.read().audioActive) {
        const auto rate = clock.setup().rate;
        loop.in = std::round(loop.in * rate) / rate;
        loop.out = std::round(loop.out * rate) / rate;
    }
    transport.setLoop(loop);
    playback.setTransport(seconds, playing, loop);
}

void Workspace::displayPosition(double seconds, bool follow, bool discontinuity)
{
    const auto tick = timing.tickAt(seconds);
    if (tick != displayedTick || follow || discontinuity) {
        displayedTick = tick;
        timeline.setPlayhead(tick, follow);
    }
    updateReadouts(seconds, tick);
    if (const auto& clip = session().picture) {
        const auto sampleRounding = hadAudio && transport.isPlaying() ? 0.5 / clock.setup().rate : 0.0;
        const auto frame = clip->displayedFrame(seconds + sampleRounding);
        if (frame != requestedFrame || discontinuity || transport.isPlaying() != previewPlaying) {
            previewPlaying = transport.isPlaying();
            requestedFrame = frame;
            if (pictureSource)
                picturePreview.setMessage(frame ? "Decoding picture..." : "Playhead is outside picture.");
            picturePreview.showFrame(frame, previewPlaying, discontinuity);
            if (frame)
                pictureScrubber.setValue(static_cast<double>(*frame), dontSendNotification);
            sourceCode.setButtonText(frame ? asText(clip->timecodeAt(*frame)) : String::fromUTF8("—"));
        }
    }
}

void Workspace::updateReadouts(double seconds, Tick tick)
{
    locateButton.setButtonText(transportPosition(timing, tick));
    auto time = timeLabelFor(seconds);
    auto rate = String{};
    if (const auto& clip = session().picture) {
        rate = "   " + ui::frameRateLabel(clip->rate);
        const auto sampleRounding = hadAudio && transport.isPlaying() ? 0.5 / clock.setup().rate : 0.0;
        if (const auto frame = clip->displayedFrame(seconds + sampleRounding))
            time = asText(clip->timecodeAt(*frame));
    }
    const auto* tempo = ui::conductorAt(session(), Lane::tempo, tick);
    const auto* meter = ui::conductorAt(session(), Lane::meter, tick);
    const auto* key = ui::conductorAt(session(), Lane::key, tick);
    const auto bpm = tempo ? String(tempo->bpm, 2) + " BPM" : String{};
    readouts.setText(bpm + "  " + time + "  " + (meter ? ui::eventLabel(*meter) : String{})
                         + "  " + (key ? ui::eventLabel(*key) : String{}) + rate, dontSendNotification);
}

void Workspace::seek(Tick tick, bool follow)
{
    seekSeconds(timing.secondsAt(tick), follow);
}

void Workspace::seekSeconds(double seconds, bool follow)
{
    finishRecord();
    seconds = std::clamp(seconds, 0.0, timing.secondsAt(endOfTimeline));
    const auto now = clock.read();
    transport.seek(seconds, now);
    setPlaybackPosition(seconds, transport.isPlaying());
    primePlayback(timing.tickAt(seconds), transport.isPlaying() || startDeadline != 0.0, true);
    displayPosition(seconds, follow, true);
}

void Workspace::seekEvent(const Event& event, bool follow)
{
    seekSeconds(eventSeconds(event, session(), timing), follow);
}

void Workspace::playPause()
{
    finishRecord();
    const auto reading = clock.read();
    auto seconds = transport.update(reading);
    auto tick = timing.tickAt(seconds);
    if (transport.isPlaying() || startDeadline != 0.0) {
        startDeadline = 0.0;
        transport.pause(reading);
        setPlaybackPosition(seconds, false);
        playButton.setButtonText("Play");
    } else {
        const auto loop = session().picture ? session().picture->playbackLoop() : TimeLoop{};
        if (loop.enabled() && seconds >= loop.out) {
            seekSeconds(loop.in, true);
            tick = timing.tickAt(loop.in);
        } else if (tick == endOfTimeline) {
            seek(0, true);
            tick = 0;
        }
        if (primePlayback(tick, true, true)) {
            startDeadline = reading.wallSeconds + 0.5;
            playButton.setButtonText("Preparing");
        } else {
            startPlayback(clock.read());
        }
    }
    timerCallback();
}

void Workspace::startPlayback(const ClockReading& reading)
{
    startDeadline = 0.0;
    const auto seconds = transport.update(reading);
    transport.play(reading);
    setPlaybackPosition(seconds, true);
    playButton.setButtonText("Pause");
}

void Workspace::changeView(Timeline::View selected)
{
    view = selected;
    selectedScoreItem.reset();
    editScoreLayout = false;
    if (view == Timeline::View::score && timeline.scorePage.part() && session().selectedTrack()
        && session().selectedTrack() != timeline.scorePage.part())
        timeline.setScorePart(0);
    for (std::size_t index = 0; index < tabs.size(); ++index)
        tabs[index].setToggleState(index == static_cast<std::size_t>(view), dontSendNotification);
    timeline.setView(view);
    inspectorButton.setButtonText(view == Timeline::View::space ? "Picture" : "Inspector");
    inspectorButton.setToggleState(view == Timeline::View::space ? spacePictureOpen : inspectorOpen, dontSendNotification);
    addTrackButton.setVisible(view == Timeline::View::arrange);
    addRegionButton.setVisible(view == Timeline::View::arrange);
    for (auto* button : {&noteButton, &articulationButton})
        button->setVisible(view == Timeline::View::edit);
    slotButton.setVisible(view == Timeline::View::edit || view == Timeline::View::arrange);
    midiButton.setVisible(view == Timeline::View::edit || view == Timeline::View::arrange);
    scorePartButton.setVisible(view == Timeline::View::score);
    scorePrintButton.setVisible(view == Timeline::View::score);
    refresh();
    resized();
    if (view == Timeline::View::score)
        timeline.scorePage.reveal();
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
    syncButton.setEnabled(session().picture.has_value());
    const auto& picture = session().picture;
    loopButton.setEnabled(picture && picture->loop.has_value());
    loopButton.setToggleState(picture && picture->loop && picture->loop->enabled, dontSendNotification);
    updateInspectorVisibility();
    if (picture)
        pictureScrubber.setRange(0, static_cast<double>(std::max<Frame>(1, picture->frames - 1)), 1);
    slotButton.setEnabled(session().selectedTrack() != 0);
    noteButton.setEnabled(session().selection.kind == SelectionKind::region);
    articulationButton.setEnabled(!session().noteSelection.empty());
    timeline.setCueTitle(cueName);
    timeline.refresh();
    scorePartButton.setButtonText(timeline.scorePage.part() ? timeline.scorePage.engraving.heading(timeline.scorePage.part()) : "Full Score");
    const auto seconds = transport.update(clock.read());
    updateReadouts(seconds, timing.tickAt(seconds));
    buildInspector();
    resized();
}

void Workspace::updateInspectorVisibility()
{
    const bool inSpace = view == Timeline::View::space;
    const bool hasPicture = session().picture.has_value();
    const bool canShowPicture = hasPicture || session().selection.kind == SelectionKind::picture;
    inspectorButton.setEnabled(!inSpace || canShowPicture);
    inspectorViewport.setVisible(inSpace ? spacePictureOpen && canShowPicture : inspectorOpen);
    const bool showPreview = inSpace ? spacePictureOpen && canShowPicture
        : inspectorOpen && (session().selection.kind == SelectionKind::picture || (hasPicture && view != Timeline::View::score));
    for (auto* component : std::array<Component*, 5>{&picturePreview, &pictureScrubber, &frameBack, &frameForward, &sourceCode}) {
        component->setVisible(showPreview);
        component->setEnabled(hasPicture);
    }
}

void Workspace::chooseSelection(Selection item)
{
    const bool revealPicture = view == Timeline::View::space && item.kind == SelectionKind::picture && !spacePictureOpen;
    if (revealPicture) {
        spacePictureOpen = true;
        inspectorButton.setToggleState(true, dontSendNotification);
    }
    const bool hadScoreFocus = editScoreLayout || selectedScoreItem.has_value();
    editScoreLayout = false;
    selectedScoreItem.reset();
    timeline.scorePage.focusItem(0);
    if (hadScoreFocus) {
        if (session().selection == item)
            buildInspector();
    }
    if (session().selection == item && !revealPicture)
        return;
    history.select(item);
    refresh();
}

void Workspace::chooseNotes(std::vector<Id> ids)
{
    history.selectNotes(std::move(ids));
    articulationButton.setEnabled(!session().noteSelection.empty());
    timeline.notes.repaint();
    timeline.scorePage.repaint();
    buildInspector();
}

void Workspace::synchroniseAudio()
{
    const auto next = clock.setup();
    if (audioSetup != next)
        closeEffectEditor(true);
    audioSetup = next;
    instruments.synchronise(session(), audioSetup);
    effects.synchronise(session(), audioSetup);
    refreshRoomTone();
    updateMonitorPlan();
    if (patchEditor && !instruments.voices().contains(patchEditor->route))
        closePatchEditor(false);
    preparePlayback();
    replayMonitor();
    nextLookahead = 0;
    if (slots)
        slots->refresh();
}

bool Workspace::primePlayback(Tick tick, bool active, bool rearm)
{
    nextLookahead = clock.read().wallSeconds + 0.25;
    if (!active)
        return false;
    bool pending = instruments.prime(session(), timing, tick, rearm);
    if (const auto& picture = session().picture) {
        const auto loop = picture->playbackLoop();
        const auto remaining = loop.out - timing.secondsAt(tick);
        if (loop.enabled() && remaining > 0 && remaining < 0.6)
            pending |= instruments.prime(session(), timing, timing.tickAt(loop.in), false);
    }
    return pending;
}

bool Workspace::edit(const std::string& label, const std::function<void(Session&)>& change)
{
    if (midiPorts)
        midiPorts->drain();
    midiRouter.flush(midiNow(), true);
    const auto seconds = transport.update(clock.read());
    const auto at = timing.tickAt(seconds);
    const auto oldEvents = session().events;
    const auto oldPicture = session().picture;
    const auto problem = history.edit(label, change);
    if (!problem.empty()) {
        status(asText(problem), true);
        return false;
    }
    const auto tempoChanged = [&] {
        std::vector<Event> oldTempo, newTempo;
        const auto tempo = [](const Event& event) { return event.lane == Lane::tempo; };
        std::ranges::copy_if(oldEvents, std::back_inserter(oldTempo), tempo);
        std::ranges::copy_if(session().events, std::back_inserter(newTempo), tempo);
        return oldTempo != newTempo;
    }();
    if (session().events != oldEvents)
        timing = TimeMap(session());
    if (session().picture != oldPicture)
        refreshPictureSource();
    if (tempoChanged)
        seek(at);
    else if (session().picture != oldPicture)
        seekSeconds(seconds);
    synchroniseAudio();
    refresh();
    status(asText(label));
    return true;
}

void Workspace::undo(bool redo)
{
    finishRecord();
    midiRouter.flush(midiNow(), true);
    const auto seconds = transport.update(clock.read());
    const auto at = timing.tickAt(seconds);
    const auto oldMusicalTime = timing.secondsAt(at);
    const auto label = redo ? history.redoLabel() : history.undoLabel();
    if (redo ? history.redo() : history.undo()) {
        timing = TimeMap(session());
        refreshPictureSource();
        synchroniseAudio();
        seekSeconds(timing.secondsAt(at) == oldMusicalTime ? seconds : timing.secondsAt(at));
        refresh();
        status((redo ? "Redid " : "Undid ") + asText(label));
    }
}

Session Workspace::snapshot()
{
    auto result = session();
    const auto seconds = transport.update(clock.read());
    result.playhead = timing.tickAt(seconds);
    if (result.picture)
        result.playheadSeconds = std::min(seconds, timing.secondsAt(endOfTimeline));
    else
        result.playheadSeconds.reset();
    return result;
}

void Workspace::replace(Session incoming, File file, String name)
{
    take.reset();
    recordButton.setToggleState(false, dontSendNotification);
    timeline.setRecording(false);
    midiRouter.reset(midiNow());
    playback.resetMonitor();
    liveNotes.clear();
    liveControllers.clear();
    monitoredVoices.clear();
    allocation = {};
    ++cueGeneration;
    selectedScoreItem.reset();
    timeline.scorePage.focusItem(0);
    if (scorePreview)
        scorePreview->setVisible(false);
    timeline.setScorePart(0);
    ++importRequest;
    if (syncWindow)
        syncWindow->exitModalState(0);
    closePatchEditor(false);
    closeEffectEditor(false);
    if (slots)
        slots->setVisible(false);
    instruments.reset();
    effects.reset();
    roomTonePath.clear();
    roomToneError.clear();
    roomTone.reset();
    playback.newMixerCue();
    timeline.stage.reset();
    startDeadline = 0.0;
    transport.pause(clock.read());
    history.replace(std::move(incoming));
    saved = session();
    timing = TimeMap(session());
    synchroniseAudio();
    projectFile = std::move(file);
    cueName = std::move(name);
    playButton.setButtonText("Play");
    refreshPictureSource();
    seekSeconds(session().playheadSeconds.value_or(timing.secondsAt(session().playhead)), true);
    refresh();
    timeline.revealTrack(session().selectedTrack());
    timerCallback();
}

bool Workspace::saveProject(const File& file)
{
    finishRecord();
    closePatchEditor(true);
    closeEffectEditor(true);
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
    auto identity = String(static_cast<int>(selected.kind)) + ":" + String(selected.id);
    if (view == Timeline::View::score)
        identity += ":score:" + String(static_cast<int>(editScoreLayout)) + ":" + String(selectedScoreItem ? selectedScoreItem->id : 0)
            + ":" + String(timeline.scorePage.part()) + ":" + String(session().noteSelection.empty() ? 0 : session().noteSelection.front());
    const bool sameSelection = inspector && inspector->getComponentID() == identity;
    inspectorViewport.setViewedComponent(nullptr, false);
    inspector = std::make_unique<Inspector>();
    inspector->setComponentID(identity);
    auto& form = *inspector;
    if (view == Timeline::View::score && selected.kind != SelectionKind::picture && selected.kind != SelectionKind::conductor) {
        buildScoreInspector(form);
    } else if (selected.kind == SelectionKind::track) {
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
        form.action("Articulation Slots", [this, track] { showSlots(track.id); });
        form.action("Add MIDI Region", [this, track] { addRegion(track.id, currentTick()); });
    } else if (selected.kind == SelectionKind::region && view == Timeline::View::edit
               && !session().noteSelection.empty()) {
        buildNoteInspector(form, *session().region(selected.id));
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
        form.action("Articulation Slots", [this, region] { showSlots(region.track); });
    } else if (selected.kind == SelectionKind::picture) {
        configurePicture(form);
    } else if (selected.kind == SelectionKind::conductor) {
        const auto event = *session().event(selected.id);
        const auto resolved = eventTick(event, session(), timing);
        form.heading(ui::laneName(event.lane).toUpperCase(), ui::eventLabel(event),
                     event.frame ? "Source  " + asText(session().picture->timecodeAt(*event.frame))
                                 : "Bar " + ui::positionLabel(timing, resolved));
        form.text("Position (bar.beat+ticks)", ui::positionLabel(timing, resolved), !isInitial(event));
        if (event.lane == Lane::marker && session().picture) {
            const auto& picture = *session().picture;
            form.choice("Marker anchor", {"Musical beat", "Picture frame"},
                        event.frame ? "Picture frame" : "Musical beat");
            const auto frame = event.frame ? event.frame : picture.displayedFrame(timing.secondsAt(event.tick));
            form.text("Source timecode", frame ? asText(picture.timecodeAt(*frame)) : String{});
        }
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
            if (event.lane == Lane::marker && session().picture && inspector->get("Marker anchor") == "Picture frame") {
                updated.frame = session().picture->sourceFrame(inspector->get("Source timecode").toStdString());
                if (!updated.frame) {
                    status("Enter a source timecode within the picture.", true);
                    return;
                }
                updated.tick = 0;
            } else {
                const auto position = ui::parsePosition(timing, inspector->get("Position (bar.beat+ticks)"));
                if (!position) {
                    status("Enter a position such as 2.1.", true);
                    return;
                }
                updated.tick = *position;
                updated.frame.reset();
            }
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
        form.action("Go to Event", [this, event] { seekEvent(event); });
        form.action("Previous", [this, event] { navigateEvent(-1, event.lane); }, 1);
        form.action("Next", [this, event] { navigateEvent(1, event.lane); }, 1);
        if (!isInitial(event))
            form.action("Remove Event", [this] { removeSelected(); });
    } else {
        form.heading("INSPECTOR", "Cue", "Select an instrument, region or conductor event.");
    }
    inspectorViewport.setViewedComponent(inspector.get(), false);
    if (inspectorViewport.getWidth() > 0)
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
        for (auto& effect : copy.mix.effects)
            effect.id = cue.allocateId();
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
                for (auto& note : region.notes)
                    note.id = cue.allocateId();
                for (auto& point : region.controllers)
                    point.id = cue.allocateId();
                cue.regions.push_back(std::move(region));
            }
        }
        const auto layout = std::ranges::find(cue.score.parts, id, &PartFormat::track);
        if (layout != cue.score.parts.end()) {
            auto part = *layout;
            part.track = copy.id;
            cue.score.parts.push_back(std::move(part));
        }
        const auto rests = cue.score.rests;
        for (auto rest : rests)
            if (rest.track == id) {
                rest.id = cue.allocateId();
                rest.track = copy.id;
                cue.score.rests.push_back(rest);
            }
        const auto marks = cue.score.text;
        for (auto mark : marks)
            if (mark.track == id) {
                mark.id = cue.allocateId();
                mark.track = copy.id;
                cue.score.text.push_back(std::move(mark));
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
        for (auto& note : copy.notes)
            note.id = cue.allocateId();
        for (auto& point : copy.controllers)
            point.id = cue.allocateId();
        cue.regions.push_back(copy);
        cue.selection = {SelectionKind::region, copy.id};
    });
}

void Workspace::configurePicture(Inspector& form)
{
    const auto& clip = session().picture;
    if (!clip) {
        form.heading("VIDEO TRACK", "Picture", "H.264 MOV or MP4");
        form.action("Import Picture", [this] { importPicture(); });
        return;
    }

    const auto rate = clip->rate.denominator == 1 ? String(clip->rate.numerator)
        : String(static_cast<double>(clip->rate.numerator) / clip->rate.denominator, 3).trimCharactersAtEnd("0");
    form.heading("VIDEO TRACK", asText(clip->path).fromLastOccurrenceOf("/", false, false)
                     .fromLastOccurrenceOf("\\", false, false),
                 rate + " fps   " + String(clip->frames) + " frames");
    form.text("Source start timecode", asText(clip->startTimecode));
    form.text("Placement (signed frames)", String(clip->offset));
    form.choice("Picture loop", {"Off", "On"}, clip->loop && clip->loop->enabled ? "On" : "Off");
    form.text("Loop in (source frame)", clip->loop ? String(clip->loop->in) : String{});
    form.text("Loop out (exclusive source frame)", clip->loop ? String(clip->loop->out) : String{});
    form.commit([this] {
        auto picture = *session().picture;
        const auto timecode = inspector->get("Source start timecode").toStdString();
        const auto offset = integerValue(inspector->get("Placement (signed frames)"));
        const auto in = inspector->get("Loop in (source frame)");
        const auto out = inspector->get("Loop out (exclusive source frame)");
        const bool enabled = inspector->get("Picture loop") == "On";
        if (!parseTimecode(picture.rate, timecode) || !offset) {
            status("Enter a valid source timecode and a signed placement in whole frames.", true);
            return;
        }
        picture.startTimecode = timecode;
        picture.offset = *offset;
        if (enabled || in.isNotEmpty() || out.isNotEmpty()) {
            const auto start = in.isEmpty() ? std::optional<int>(std::max(0, -*offset)) : integerValue(in);
            const auto end = out.isEmpty() ? std::optional<int>(static_cast<int>(picture.frames)) : integerValue(out);
            if (!start || !end) {
                status("Enter whole source frame numbers for loop in and out.", true);
                return;
            }
            picture.loop = FrameLoop{*start, *end, enabled};
        } else {
            picture.loop.reset();
        }
        edit("Edit picture timing", [picture](Session& cue) { cue.picture = picture; });
    });
    form.action("Add Frame Marker", [this] { addPictureMarker(); });
    form.action("Replace Picture", [this] { importPicture(); }, 1);
    form.action("Relink Picture", [this] { importPicture(true); }, 1);
    form.action("Remove Picture", [this] { removePicture(); });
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
            cue.score.removeTrack(selected.id);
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
    } else if (selected.kind == SelectionKind::picture) {
        removePicture();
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
    auto position = transport.update(clock.read());
    const auto selected = session().selection;
    const auto* chosen = selected.kind == SelectionKind::conductor ? session().event(selected.id) : nullptr;
    if (chosen && lane && chosen->lane == *lane && lane != Lane::marker)
        position = eventSeconds(*chosen, session(), timing);
    const Event* nearest = nullptr;
    auto best = direction > 0 ? std::numeric_limits<double>::infinity() : -std::numeric_limits<double>::infinity();
    for (const auto& event : session().events) {
        if (lane && event.lane != *lane)
            continue;
        const auto seconds = eventSeconds(event, session(), timing);
        if (seconds < 0 || seconds > timing.secondsAt(endOfTimeline))
            continue;
        if ((direction > 0 && seconds > position && seconds < best)
            || (direction < 0 && seconds < position && seconds > best)) {
            nearest = &event;
            best = seconds;
        }
    }
    if (nearest) {
        seekEvent(*nearest);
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
    finishRecord();
    closePatchEditor(true);
    closeEffectEditor(true);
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
    closePatchEditor(true);
    closeEffectEditor(true);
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
    if (session().picture)
        popup.addItem("Frame-locked marker at playhead", [this] { addPictureMarker(); });
    menu(std::move(popup), addEventButton);
}

void Workspace::showItems()
{
    PopupMenu popup;
    const auto selected = session().selection;
    for (const auto lane : {Lane::tempo, Lane::meter, Lane::key, Lane::marker}) {
        PopupMenu events;
        std::vector<Event> ordered;
        std::ranges::copy_if(session().events, std::back_inserter(ordered), [lane](const auto& item) { return item.lane == lane; });
        std::stable_sort(ordered.begin(), ordered.end(), [this](const auto& a, const auto& b) {
            return eventSeconds(a, session(), timing) < eventSeconds(b, session(), timing);
        });
        for (const auto& item : ordered) {
            const auto position = item.frame ? asText(session().picture->timecodeAt(*item.frame))
                : ui::positionLabel(timing, item.tick);
            events.addItem(position + "   " + ui::eventLabel(item), true,
                           selected == Selection{SelectionKind::conductor, item.id}, [this, item] {
                seekEvent(item);
                chooseSelection({SelectionKind::conductor, item.id});
            });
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
    popup.addItem("Video Track", [this] { chooseSelection({SelectionKind::picture, 0}); });
    menu(std::move(popup), itemsButton);
}

bool Workspace::keyPressed(const KeyPress& key)
{
    if (view == Timeline::View::edit && timeline.notes.command(key))
        return true;
    const auto letter = CharacterFunctions::toLowerCase(key.getTextCharacter());
    if (key.getModifiers().isCommandDown()) {
        switch (letter) {
            case 'n': newButton.onClick(); return true;
            case 'o': open(); return true;
            case 's': save(key.getModifiers().isShiftDown()); return true;
            case 'p':
                if (view == Timeline::View::score) {
                    const auto part = timeline.scorePage.part();
                    showScorePreview(part ? ScoreOutput::part : ScoreOutput::conductor, part);
                    return true;
                }
                break;
            case 'z': undo(key.getModifiers().isShiftDown()); return true;
            case 'y': undo(true); return true;
            default: break;
        }
    }
    const auto code = key.getKeyCode();
    if (session().picture && key.getModifiers().isAltDown() && (code == KeyPress::leftKey || code == KeyPress::rightKey))
        stepPicture(code == KeyPress::leftKey ? -1 : 1);
    else if (code == KeyPress::spaceKey)
        playPause();
    else if (letter == 'r' && key.getModifiers().getRawFlags() == ModifierKeys::shiftModifier)
        toggleRecord();
    else if (code == KeyPress::homeKey)
        seek(0, true);
    else if (code == KeyPress::deleteKey || code == KeyPress::backspaceKey) {
        if (view == Timeline::View::score && session().selection.kind != SelectionKind::conductor
            && session().selection.kind != SelectionKind::picture)
            removeScoreItem();
        else
            removeSelected();
    }
    else if (view == Timeline::View::score && (code == KeyPress::upKey || code == KeyPress::downKey)
             && !session().noteSelection.empty()) {
        const auto delta = (code == KeyPress::upKey ? 1 : -1) * (key.getModifiers().isShiftDown() ? 12 : 1);
        scoreEditSelected("Transpose score notes", [delta](Note& note) { note.pitch = std::clamp(note.pitch + delta, 0, 127); });
    }
    else
        return false;
    return true;
}

void Workspace::buildScoreInspector(Inspector& form)
{
    const auto part = timeline.scorePage.part();
    const auto& engraving = timeline.scorePage.engraving;
    const auto* region = session().selection.kind == SelectionKind::region ? session().region(session().selection.id) : nullptr;
    const auto& selected = session().noteSelection;
    const auto* instrument = session().track(session().selectedTrack());
    auto layoutButton = [&] {
        form.action("Page Layout...", [this] { editScoreLayout = true; buildInspector(); });
    };

    if (!editScoreLayout && region && instrument && !selected.empty()) {
        const auto note = *std::ranges::find(region->notes, selected.front(), &Note::id);
        const bool single = selected.size() == 1;
        const bool written = part || !session().score.conductor.concertPitch;
        const auto display = engraving.displayedPitch(*instrument, note, part);
        const String pitchField = written ? "Written pitch (MIDI)" : "Concert pitch (MIDI)";
        const auto name = display >= 0 && display <= 127 ? MidiMessage::getMidiNoteName(display, true, true, 4) : String(display);
        const int transpose = note.pitch - display;
        form.heading("SCORE INSPECTOR", single ? name : String(static_cast<int>(selected.size())) + " notes", asText(instrument->name));
        if (single) {
            form.text(pitchField, String(display));
            form.text("Position (bar.beat+ticks)", ui::positionLabel(timing, region->start + note.start));
            form.text("Duration (quarter notes)", durationLabel(note.length));
        }
        form.choice("Voice", {"1", "2"}, String(note.voice));
        form.commit([this, regionId = region->id, pitchField, transpose, single] {
            const auto* original = session().region(regionId);
            if (!original)
                return;
            const int voice = inspector->get("Voice").getIntValue();
            if (!single) {
                scoreEditSelected("Edit notation voice", [voice](Note& item) { item.voice = voice; });
                return;
            }
            const auto pitch = integerValue(inspector->get(pitchField));
            const auto tick = ui::parsePosition(timing, inspector->get("Position (bar.beat+ticks)"));
            const auto length = durationValue(inspector->get("Duration (quarter notes)"));
            if (!pitch || *pitch + transpose < 0 || *pitch + transpose > 127 || !tick || !length
                || *tick < original->start || *tick >= endOfTimeline || *length > endOfTimeline - *tick) {
                status("Enter a playable MIDI value and a position at or after the region start.", true);
                return;
            }
            const auto offset = *tick - original->start;
            scoreEditSelected("Edit score note", [=](Note& item) {
                item.pitch = *pitch + transpose;
                item.start = offset;
                item.length = *length;
                item.voice = voice;
            });
            seek(*tick, true);
        });
        form.action("Articulation...", [this] { showArticulations(&scorePartButton); }, 1);
        form.action("Delete", [this] { removeScoreItem(); }, 1);
        layoutButton();
        return;
    }
    if (!editScoreLayout && selectedScoreItem) {
        const auto id = selectedScoreItem->id;
        const auto rest = std::ranges::find(session().score.rests, id, &WrittenRest::id);
        const auto mark = std::ranges::find(session().score.text, id, &ScoreText::id);
        if (rest != session().score.rests.end()) {
            form.heading("SCORE INSPECTOR", "Written Rest", instrument ? asText(instrument->name) : String{});
            form.text("Position (bar.beat+ticks)", ui::positionLabel(timing, rest->tick));
            form.text("Duration (quarter notes)", durationLabel(rest->length));
            form.choice("Voice", {"1", "2"}, String(rest->voice));
            form.commit([this, original = *rest]() mutable {
                const auto tick = ui::parsePosition(timing, inspector->get("Position (bar.beat+ticks)"));
                const auto length = durationValue(inspector->get("Duration (quarter notes)"));
                const auto voice = inspector->get("Voice").getIntValue();
                if (!tick || !length || *tick >= endOfTimeline || *length > endOfTimeline - *tick) {
                    status("Enter a rest position and duration inside the cue.", true);
                    return;
                }
                if (std::ranges::any_of(session().regions, [&](const Region& region) {
                    return region.track == original.track && std::ranges::any_of(region.notes, [&](const Note& note) {
                        const auto start = region.start + note.start;
                        return note.voice == voice && start < *tick + *length && start + note.length > *tick;
                    });
                })) {
                    status("Choose an empty span or another voice for the rest.", true);
                    return;
                }
                original.tick = *tick;
                original.length = *length;
                original.voice = voice;
                if (edit("Edit written rest", [original](Session& cue) {
                    const auto item = std::ranges::find(cue.score.rests, original.id, &WrittenRest::id);
                    if (item != cue.score.rests.end())
                        *item = original;
                }))
                    seek(*tick, true);
            });
            form.action("Delete Rest", [this] { removeScoreItem(); });
            layoutButton();
            return;
        }
        if (mark != session().score.text.end()) {
            auto name = asText(mark->text);
            if (name.isEmpty())
                name = mark->kind == ScoreTextKind::crescendo ? "Crescendo" : "Diminuendo";
            form.heading("SCORE INSPECTOR", name, instrument ? asText(instrument->name) : String("All staves"));
            form.action("Edit Marking...", [this, item = *mark] { editScoreText(item.kind, item); });
            form.action("Delete Marking", [this] { removeScoreItem(); });
            layoutButton();
            return;
        }
    }
    const auto& format = session().score.format(part);
    const StringArray pageSizes{"US Letter", "A4", "US Tabloid", "A3", "Orchestral Part (9 x 12 in)"};
    form.heading("SCORE INSPECTOR", "Page Layout", engraving.heading(part));
    form.text("Cue identifier", asText(session().score.cueId));
    form.choice("Paper size", pageSizes, pageSizes[static_cast<int>(format.paper)]);
    form.choice("Orientation", {"Portrait", "Landscape"}, format.landscape ? "Landscape" : "Portrait");
    form.text("Staff spacing (34-80)", String(format.staffSpacing));
    form.text("Bars per system (1-8)", String(format.barsPerSystem));
    form.text("Measure number interval (0-16)", String(format.measureNumbers));
    form.choice("Film cues and timecode", {"Show", "Hide"}, format.showFilm ? "Show" : "Hide");
    if (part)
        form.choice("Multimeasure rests", {"Group", "Show each bar"}, format.groupRests ? "Group" : "Show each bar");
    else {
        form.choice("Conductor pitch", {"Concert", "Written"}, format.concertPitch ? "Concert" : "Written");
        form.text("Score credit", asText(session().score.credit));
        form.text("Edition", asText(session().score.edition));
        form.choice("End of cue", {"Final barline", "Continues"}, session().score.finalBarline ? "Final barline" : "Continues");
    }
    const auto barNumbers = [&](const std::vector<Tick>& positions) {
        StringArray labels;
        for (const auto tick : positions)
            labels.add(String(timing.barBeatAt(tick).bar));
        return labels.joinIntoString(", ");
    };
    form.text("System breaks (bar numbers)", barNumbers(format.systemBreaks));
    form.text("Page turns (bar numbers)", barNumbers(format.pageTurns));
    form.commit([this, part, pageSizes] {
        auto format = session().score.format(part);
        const auto spacing = integerValue(inspector->get("Staff spacing (34-80)"));
        const auto bars = integerValue(inspector->get("Bars per system (1-8)"));
        const auto interval = integerValue(inspector->get("Measure number interval (0-16)"));
        if (!spacing || !bars || !interval) {
            status("Enter whole numbers for spacing, bars and measure labels.", true);
            return;
        }
        format.paper = static_cast<ScorePaper>(pageSizes.indexOf(inspector->get("Paper size")));
        format.staffSpacing = *spacing;
        format.barsPerSystem = *bars;
        format.measureNumbers = *interval;
        format.landscape = inspector->get("Orientation") == "Landscape";
        format.showFilm = inspector->get("Film cues and timecode") == "Show";
        if (part)
            format.groupRests = inspector->get("Multimeasure rests") == "Group";
        else
            format.concertPitch = inspector->get("Conductor pitch") == "Concert";
        const auto readBreaks = [&](const String& field, std::vector<Tick>& positions) {
            positions.clear();
            for (const auto& value : StringArray::fromTokens(inspector->get(field), ",", {})) {
                if (value.trim().isEmpty())
                    continue;
                const auto bar = integerValue(value);
                const auto tick = bar ? timing.tickAtBarBeat(*bar, 1) : std::nullopt;
                if (!tick || *tick <= 0 || *tick >= endOfTimeline)
                    return false;
                positions.push_back(*tick);
            }
            std::ranges::sort(positions);
            positions.erase(std::ranges::unique(positions).begin(), positions.end());
            return true;
        };
        if (!readBreaks("Page turns (bar numbers)", format.pageTurns)
            || !readBreaks("System breaks (bar numbers)", format.systemBreaks)) {
            status("Enter break locations from bar 2 onward as comma-separated bar numbers.", true);
            return;
        }
        const auto cueId = inspector->get("Cue identifier").trim().toStdString();
        const auto credit = inspector->get("Score credit").trim().toStdString();
        const auto edition = inspector->get("Edition").trim().toStdString();
        const auto finalBarline = inspector->get("End of cue") == "Final barline";
        edit("Edit score page layout", [part, format, cueId, credit, edition, finalBarline](Session& cue) {
            cue.score.cueId = cueId;
            cue.score.editFormat(part) = format;
            if (!part) {
                cue.score.credit = credit;
                cue.score.edition = edition;
                cue.score.finalBarline = finalBarline;
            }
        });
    });
    form.action("Preview...", [this, part] { showScorePreview(part ? ScoreOutput::part : ScoreOutput::conductor, part); });
    if (editScoreLayout)
        form.action("Back to Selection", [this] { editScoreLayout = false; buildInspector(); });
}

void Workspace::buildNoteInspector(Inspector& form, const Region& region)
{
    const auto count = session().noteSelection.size();
    const auto first = *std::ranges::find(region.notes, session().noteSelection.front(), &Note::id);
    const auto track = session().track(region.track);
    const auto single = count == 1;
    const auto current = instruments.info({region.track, first.articulation});
    const auto articulation = asText(std::string(articulationName(first.articulation)));
    form.heading("NOTE EDITOR", single ? MidiMessage::getMidiNoteName(first.pitch, true, true, 4) : String(count) + " notes",
        single ? articulation + separator + slotStatusName(current.status) : asText(track->name));
    if (single) {
        form.text("Start (bar.beat+ticks)", ui::positionLabel(timing, region.start + first.start));
        form.text("Length (quarter notes)", durationLabel(first.length));
        form.text("Sounding pitch (MIDI)", String(first.pitch));
    }
    form.text("Velocity (1-127)", single ? String(first.velocity) : String{});
    form.commit([this, regionId = region.id, first, single] {
        const auto* original = session().region(regionId);
        if (!original)
            return;
        const auto velocity = integerValue(inspector->get("Velocity (1-127)"));
        auto adjusted = first;
        if (!velocity || *velocity < 1 || *velocity > 127) {
            status("Enter a velocity from 1 to 127.", true);
            return;
        }
        if (single) {
            const auto start = ui::parsePosition(timing, inspector->get("Start (bar.beat+ticks)"));
            const auto length = durationValue(inspector->get("Length (quarter notes)"));
            const auto pitch = integerValue(inspector->get("Sounding pitch (MIDI)"));
            if (!start || !length || !pitch || *pitch < 0 || *pitch > 127
                || *start < original->start || *start >= original->start + original->length
                || *length > original->start + original->length - *start) {
                status("Enter a valid pitch and a position and length inside this MIDI region.", true);
                return;
            }
            adjusted.start = *start - original->start;
            adjusted.length = *length;
            adjusted.pitch = *pitch;
        }
        adjusted.velocity = *velocity;
        edit(single ? "Edit note" : "Edit selected velocities", [regionId, adjusted, single](Session& cue) {
            auto& item = *std::ranges::find(cue.regions, regionId, &Region::id);
            for (auto& note : item.notes)
                if (std::ranges::find(cue.noteSelection, note.id) != cue.noteSelection.end()) {
                    if (single)
                        note = adjusted;
                    else
                        note.velocity = adjusted.velocity;
                }
        });
    });
    form.action("Assign Articulation", [this] { showArticulations(); });
    form.action("Articulation Slots", [this, trackId = region.track] { showSlots(trackId); });
    if (current.detail.isNotEmpty())
        form.action("Show Patch Status", [this, trackId = region.track] { showSlots(trackId); });
}

void Workspace::showArticulations(Component* anchor)
{
    const auto trackId = session().selectedTrack();
    const auto* track = session().track(trackId);
    if (!track || session().noteSelection.empty())
        return;
    PopupMenu catalog;
    catalog.addSectionHeader("Assign to selected notes");
    for (int index = 0; index < static_cast<int>(Articulation::count); ++index) {
        const auto articulation = static_cast<Articulation>(index);
        auto title = asText(std::string(articulationName(articulation)));
        title += separator + slotStatusName(instruments.info({trackId, articulation}).status);
        if (!articulationApplies(*track, articulation))
            title += separator + "Atypical";
        catalog.addItem(title, [this, articulation] { assignArticulation(articulation); });
    }
    menu(std::move(catalog), anchor ? *anchor : articulationButton);
}

void Workspace::assignArticulation(Articulation articulation)
{
    if (session().noteSelection.empty() || session().selection.kind != SelectionKind::region)
        return;
    const auto id = session().selection.id;
    const Route route{session().selectedTrack(), articulation};
    if (!edit("Assign " + std::string(articulationName(articulation)), [id, articulation](Session& cue) {
        auto& region = *std::ranges::find(cue.regions, id, &Region::id);
        for (auto& note : region.notes)
            if (std::ranges::find(cue.noteSelection, note.id) != cue.noteSelection.end())
                note.articulation = articulation;
    }))
        return;
    instruments.request(route, true);
    const auto info = instruments.info(route);
    status(asText(std::string(articulationName(articulation))) + separator
           + (info.detail.isEmpty() ? slotStatusName(info.status) : info.detail),
           info.status == SlotStatus::unavailable);
    buildInspector();
}

void Workspace::showSlots(Id trackId)
{
    const auto* track = session().track(trackId);
    if (!track)
        return;
    if (!slots) {
        slots = std::make_unique<SlotEditor>(session(), instruments, *theme);
        slots->assign = [this](auto route, auto& anchor) { chooseInstrument(route, anchor); };
        slots->activate = [this](Route route) { instruments.request(route, true); slots->refresh(); };
        slots->deactivate = [this](Route route) {
            if (patchEditor && patchEditor->route == route)
                closePatchEditor(true);
            instruments.deactivate(route);
            preparePlayback();
            slots->refresh();
        };
        slots->openEditor = [this](Route route) { openPatchEditor(route); };
        slots->remove = [this](Route route) { setPatch(route, {}, "Remove VST3 patch"); };
        slots->linkLibrary = [this](Route route) {
            const auto generation = cueGeneration;
            chooseFile("Locate Sample Library", File::getSpecialLocation(File::userHomeDirectory), "*",
                       FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories
                           | FileBrowserComponent::canSelectFiles,
                       [this, route, generation](const File& path) {
                           const auto* track = session().track(route.track);
                           if (generation != cueGeneration || !track)
                               return;
                           if (const auto* previous = patchFor(*track, route.articulation)) {
                               auto patch = *previous;
                               patch.libraryPath = path.getFullPathName().toStdString();
                               setPatch(route, std::move(patch), "Relink sample library");
                               instruments.request(route, true);
                           }
                       });
        };
        slots->clearLibrary = [this](Route route) {
            if (const auto* track = session().track(route.track)) {
                if (const auto* previous = patchFor(*track, route.articulation)) {
                    auto patch = *previous;
                    patch.libraryPath.clear();
                    setPatch(route, std::move(patch), "Clear sample library link");
                }
            }
        };
        slots->routing = [this](Route route, int channel, int expression, int modulation) {
            if (const auto* track = session().track(route.track)) {
                if (const auto* previous = patchFor(*track, route.articulation)) {
                    auto patch = *previous;
                    patch.channel = channel;
                    patch.expression = expression;
                    patch.modulation = modulation;
                    setPatch(route, std::move(patch), "Set patch MIDI routing");
                }
            }
        };
    }
    Articulation articulation{};
    if (session().selectedTrack() == trackId && !session().noteSelection.empty()) {
        const auto& notes = session().region(session().selection.id)->notes;
        articulation = std::ranges::find(notes, session().noteSelection.front(), &Note::id)->articulation;
    }
    slots->show({trackId, articulation});
}

void Workspace::chooseInstrument(Route route, Component& anchor)
{
    PopupMenu choices;
    const auto generation = cueGeneration;
    choices.addItem("Browse for VST3...", [this, route, generation] {
        const auto dirs = instruments.locations();
        auto home = File::getSpecialLocation(File::userHomeDirectory);
        for (int index = 0; index < dirs.getNumPaths(); ++index)
            if (dirs[index].isDirectory())
                home = dirs[index];
        chooseFile("Choose VST3 Instrument", home, "*.vst3",
                   FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
                       | FileBrowserComponent::canSelectDirectories,
                   [this, route, generation](const File& path) {
                       if (cueGeneration == generation)
                           scanInstrument(route, path);
                   });
    });
    const auto installed = instruments.installedBundles();
    if (!installed.isEmpty()) {
        choices.addSeparator();
        choices.addSectionHeader("Installed VST3 bundles");
        for (const auto& path : installed)
            choices.addItem(File(path).getFileNameWithoutExtension(), [this, route, path, generation] {
                if (cueGeneration == generation)
                    scanInstrument(route, File(path));
            });
    }
    menu(std::move(choices), anchor);
}

void Workspace::scanInstrument(Route route, const File& path)
{
    if (!path.hasFileExtension(".vst3") || !path.exists()) {
        status("Choose an installed .vst3 bundle.", true);
        return;
    }
    const SafePointer<Workspace> safe(this);
    const auto generation = cueGeneration;
    if (instruments.scan(path, [safe, route, generation](auto choices, const String& error) {
        if (!safe || safe->cueGeneration != generation || !safe->session().track(route.track))
            return;
        if (error.isNotEmpty()) {
            safe->status(error, true);
            if (safe->slots && safe->slots->isVisible())
                AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon, "VST3 Instrument", error, {}, safe->slots.get());
        } else if (choices.size() == 1) {
            safe->applyInstrument(route, choices.front());
        } else if (safe->slots) {
            PopupMenu menu;
            menu.addSectionHeader("Choose an instrument from this bundle");
            for (const auto& choice : choices)
                menu.addItem(choice.name, [safe, route, choice, generation] {
                    if (safe && safe->cueGeneration == generation)
                        safe->applyInstrument(route, choice);
                });
            safe->menu(std::move(menu), *safe->slots);
        }
    })) {
        status("Scanning " + path.getFileNameWithoutExtension() + "...");
    } else {
        status("A VST3 scan is already running.", true);
    }
}

void Workspace::applyInstrument(Route route, const PluginDescription& description)
{
    const auto* track = session().track(route.track);
    if (!track || description.pluginFormatName != "VST3" || !description.isInstrument)
        return;
    if (patchEditor && patchEditor->route == route)
        closePatchEditor(true);
    track = session().track(route.track);
    Patch patch;
    patch.articulation = route.articulation;
    if (const auto* previous = patchFor(*track, route.articulation)) {
        PluginDescription old;
        const auto xml = parseXML(asText(previous->descriptor));
        if (xml && old.loadFromXml(*xml) && old.uniqueId == description.uniqueId
            && old.name == description.name && old.manufacturerName == description.manufacturerName)
            patch = *previous;
    }
    patch.descriptor = description.createXml()->toString().toStdString();
    patch.name = description.name.toStdString();
    patch.path = description.fileOrIdentifier.toStdString();
    setPatch(route, std::move(patch), "Assign VST3 instrument");
    if (route.articulation == Articulation::sustain)
        instruments.request(route, true);
    if (slots && slots->isVisible() && slots->route() == route)
        slots->show(route);
}

void Workspace::setPatch(Route route, std::optional<Patch> patch, const std::string& label)
{
    if (patchEditor && patchEditor->route == route) {
        closePatchEditor(patch.has_value());
        if (patch)
            if (const auto* track = session().track(route.track))
                if (const auto* saved = patchFor(*track, route.articulation))
                    patch->state = saved->state;
    }
    edit(label, [route, patch = std::move(patch)](Session& cue) {
        const auto track = std::ranges::find(cue.tracks, route.track, &Track::id);
        if (track == cue.tracks.end())
            return;
        std::erase_if(track->patches, [route](const Patch& slot) { return slot.articulation == route.articulation; });
        if (patch)
            track->patches.push_back(*patch);
        std::ranges::sort(track->patches, {}, &Patch::articulation);
    });
}

void Workspace::openPatchEditor(Route route)
{
    if (patchEditor && patchEditor->route == route) {
        patchEditor->toFront(true);
        return;
    }
    closePatchEditor(true);
    const auto found = instruments.voices().find(route);
    if (found == instruments.voices().end())
        return;
    auto voice = found->second;
    AudioProcessorEditor* editor;
    {
        const ScopedLock lock(voice->plugin->getCallbackLock());
        editor = voice->plugin->createEditorIfNeeded();
        if (!editor)
            editor = new GenericAudioProcessorEditor(*voice->plugin);
    }
    patchEditor = std::make_unique<PatchWindow>(route, std::move(voice), editor,
        [safe = SafePointer<Workspace>(this), route] {
            if (safe && safe->patchEditor && safe->patchEditor->route == route)
                safe->closePatchEditor(true);
        });
}

void Workspace::closePatchEditor(bool saveState)
{
    auto editor = std::move(patchEditor);
    if (!editor || !saveState)
        return;
    const auto route = editor->route;
    const auto* track = session().track(route.track);
    const auto* configured = track ? patchFor(*track, route.articulation) : nullptr;
    if (!configured)
        return;
    auto patch = *configured;
    auto voice = editor->voice;
    editor.reset();
    MemoryBlock blob;
    {
        const ScopedLock lock(voice->plugin->getCallbackLock());
        voice->plugin->getStateInformation(blob);
    }
    const auto savedState = blob.getSize() == 0 ? std::string{} : blob.toBase64Encoding().toStdString();
    if (patch.state.text() != savedState) {
        patch.state = savedState;
        instruments.updateSavedState(route, savedState);
        setPatch(route, std::move(patch), "Save articulation patch");
    }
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
    require(session() == factory && session().tracks.size() == 22 && session().resources.empty(),
            "factory roster and empty plug-in setup");
    const auto dragMouse = [&](Point<float> at, Point<float> down, int clicks, bool dragged) {
        const auto now = Time::getCurrentTime();
        return MouseEvent(Desktop::getInstance().getMainMouseSource(), at, ModifierKeys::leftButtonModifier,
                          0, 0, 0, 0, 0, &timeline, &timeline, now, down, now, clicks, dragged);
    };
    const float firstTrackY = static_cast<float>(timeline.globalHeight() + 20 + 14);
    const Point<float> create{static_cast<float>(timeline.xFor(quarter / 4)), firstTrackY};
    timeline.mouseDown(dragMouse(create, create, 2, false));
    timeline.mouseUp(dragMouse(create, create, 2, false));
    require(session().regions.size() == 1, "double-click an empty timeline cell to create a region");
    const auto dragId = session().selection.id;
    const Point<float> from{static_cast<float>(timeline.xFor(quarter)), firstTrackY}, moved{from.x + 48, firstTrackY + 28};
    timeline.mouseDown(dragMouse(from, from, 1, false));
    timeline.mouseDrag(dragMouse(moved, from, 1, true));
    timeline.mouseUp(dragMouse(moved, from, 1, true));
    require(session().region(dragId)->track == session().tracks[1].id
            && session().region(dragId)->start == 5 * quarter / 4, "drag moves a region in time and between tracks");
    const auto& dragged = *session().region(dragId);
    const Point<float> edge{static_cast<float>(timeline.xFor(dragged.start + dragged.length) - 4), moved.y};
    const Point<float> trimmed{edge.x - 24, edge.y};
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
    require(session().tracks.size() == factory.tracks.size() + 2, "duplicate roster instrument");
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
    auto capture = [&](const String& name, const Image& image) {
        const auto imageFile = artifacts.getChildFile(name + ".png");
        require(!imageFile.exists() || imageFile.deleteFile(), "replace previous acceptance screenshot");
        FileOutputStream stream(imageFile);
        require(stream.openedOk() && PNGImageFormat().writeImageToStream(image, stream), "write view screenshot");
    };
    auto requireAlignedScoreLine = [&](const Image& image, Tick tick, Colour ruler, Colour score) {
        const auto x = timeline.getX() + timeline.xFor(tick);
        require(image.getPixelAt(x, timeline.getY() + 22) == ruler, "ruler line at the shared tick position");
        const auto top = timeline.getY() + timeline.globalHeight() + 80;
        int alignedPixels = 0;
        for (int y = top; y < top + 50; ++y)
            if (image.getPixelAt(x, y) == score && image.getPixelAt(x + 1, y) == ui::paper)
                ++alignedPixels;
        require(alignedPixels >= 6, "score line aligns with the ruler line at the shared tick position");
    };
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
        const auto video = timeline.videoLaneBounds();
        require(!video.isEmpty() && video.getRight() == timeline.getWidth()
                && timeline.getY() + video.getBottom() <= inspectorViewport.getY(),
                "video lane is pinned above the inspector in every view");
        const auto videoHeader = Point<float>(12, static_cast<float>(video.getCentreY()));
        timeline.mouseDown(dragMouse(videoHeader, videoHeader, 1, false));
        require(session().selection.kind == SelectionKind::picture && picturePreview.isVisible(),
                "video lane opens picture controls in every view");
        require(getIndexOfChildComponent(&picturePreview) > getIndexOfChildComponent(&timeline)
                    && getIndexOfChildComponent(&sourceCode) > getIndexOfChildComponent(&timeline),
                "picture preview and source timecode are layered above the full-width timeline");
        if (view == Timeline::View::score) {
            for (const auto tick : {Tick{0}, 4 * quarter, 7 * quarter})
                requireAlignedScoreLine(render, tick, ui::line, ui::scoreInk);
            const auto tempo = Point<float>(static_cast<float>(timeline.xFor(0) + 6),
                                            static_cast<float>(timeline.laneBounds(Lane::tempo).getCentreY()));
            timeline.mouseDown(dragMouse(tempo, tempo, 1, false));
            const auto* selectedEvent = session().event(session().selection.id);
            require(session().selection.kind == SelectionKind::conductor && selectedEvent && selectedEvent->lane == Lane::tempo,
                    "the compact score drawer selects the conductor lane it paints");
        }
        chooseSelection(before.selection);
        if (artifacts != File{}) {
            capture(names[i], render);
            const auto normal = getBounds();
            setSize(960, 650);
            if (view == Timeline::View::arrange)
                timeline.revealTrack(session().selectedTrack());
            capture(names[i] + "-compact", createComponentSnapshot(getLocalBounds()));
            setBounds(normal);
        }
    }

    changeView(Timeline::View::score);
    seek(0, true);
    timeline.zoom(1.32);
    const auto zoomed = createComponentSnapshot(getLocalBounds());
    requireAlignedScoreLine(zoomed, 0, ui::accent, ui::accent);
    requireAlignedScoreLine(zoomed, 7 * quarter, ui::line, ui::scoreInk);
    playButton.onClick();
    require(transport.isPlaying(), "start playback in Score");
    auto later = clock.read();
    later.wallSeconds += timing.secondsAt(25 * quarter);
    const auto playingTime = transport.update(later);
    displayPosition(playingTime, transport.isPlaying());
    require(timeline.xFor(0) < 0, "score playback follows into a later section of the cue");
    const auto following = createComponentSnapshot(getLocalBounds());
    const auto playingTick = timing.tickAt(playingTime);
    requireAlignedScoreLine(following, playingTick, ui::accent, ui::accent);
    requireAlignedScoreLine(following, timing.nextBar(playingTick), ui::line, ui::scoreInk);
    if (artifacts != File{})
        capture("score-playback-follow", following);
    playButton.onClick();
    timeline.zoom(1.0 / 1.32);
    seek(before.playhead, true);

    inspectorButton.onClick();
    require(!inspectorViewport.isVisible() && !picturePreview.isVisible(), "inspector toggle hides the dock");
    inspectorButton.onClick();
    require(inspectorViewport.isVisible(), "inspector toggle restores the dock");
    auto* globalTracks = dynamic_cast<TextButton*>(timeline.findChildWithID("global-tracks"));
    require(globalTracks != nullptr, "find the global tracks drawer control");
    const auto expandedHeight = timeline.globalHeight();
    globalTracks->onClick();
    require(timeline.videoLaneBounds().isEmpty() && timeline.globalHeight() < expandedHeight
                && currentTick() == before.playhead && session().selection == before.selection,
            "collapse the global tracks without moving the playhead or changing selection");
    globalTracks->onClick();
    require(timeline.globalHeight() == expandedHeight && !timeline.videoLaneBounds().isEmpty(),
            "restore pinned global tracks");

    const auto first = templates.folder().getChildFile("Chamber.orchestra");
    const auto second = templates.folder().getChildFile("Studio.orchestra");
    require(templates.save(first, session()).wasOk(), "save first user template");
    changeView(Timeline::View::arrange);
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
