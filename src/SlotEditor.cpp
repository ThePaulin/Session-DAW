#include "SlotEditor.h"
#include "Timeline.h"

namespace daw {
using namespace juce;

SlotEditor::SlotEditor(const Session& cue, InstrumentHost& instruments, LookAndFeel& theme)
    : DocumentWindow("Articulation Slots", ui::panel, DocumentWindow::closeButton),
      session(cue), host(instruments)
{
    setLookAndFeel(&theme);
    setUsingNativeTitleBar(true);
    setResizable(true, false);
    setResizeLimits(680, 425, 1050, 800);
    content.setOpaque(true);
    for (auto* child : std::initializer_list<Component*>{&catalog, &details, &library, &routingLabel,
            &expressionLabel, &modulationLabel, &channel,
            &expression, &modulation, &browse, &load, &disable, &patch, &clear, &link, &unlink, &apply})
        content.addAndMakeVisible(child);
    catalog.setRowHeight(34);
    catalog.setColour(ListBox::backgroundColourId, ui::background);
    catalog.setOutlineThickness(1);
    catalog.setColour(ListBox::outlineColourId, ui::line);
    details.setFont(ui::font(13));
    library.setFont(ui::font(12));
    library.setColour(Label::textColourId, ui::muted);
    routingLabel.setText("MIDI settings", dontSendNotification);
    routingLabel.setFont(ui::font(12, true));
    expressionLabel.setText("Expression", dontSendNotification);
    modulationLabel.setText("Modulation", dontSendNotification);
    for (auto* label : {&expressionLabel, &modulationLabel}) {
        label->setFont(ui::font(12));
        label->setColour(Label::textColourId, ui::muted);
    }
    for (int value = 1; value <= 16; ++value)
        channel.addItem("Ch " + String(value), value);
    expression.setTitle("Initial expression (CC 11)");
    modulation.setTitle("Initial modulation (CC 1)");
    for (auto* slider : {&expression, &modulation}) {
        slider->setRange(0, 127, 1);
        slider->setTextBoxStyle(Slider::TextBoxRight, false, 40, 22);
    }
    expression.setTooltip("Initial expression (CC 11)");
    modulation.setTooltip("Initial modulation (CC 1)");
    browse.onClick = [this] { assign(route(), browse); };
    load.onClick = [this] { activate(route()); };
    disable.onClick = [this] { deactivate(route()); };
    patch.onClick = [this] { openEditor(route()); };
    clear.onClick = [this] { remove(route()); };
    link.onClick = [this] { linkLibrary(route()); };
    unlink.onClick = [this] { clearLibrary(route()); };
    apply.onClick = [this] {
        routing(route(), channel.getSelectedId(), roundToInt(expression.getValue()), roundToInt(modulation.getValue()));
    };
    content.setOpaque(false);
    setContentNonOwned(&content, false);
    centreWithSize(765, 510);
}

SlotEditor::~SlotEditor()
{
    catalog.setModel(nullptr);
    clearContentComponent();
    setLookAndFeel(nullptr);
}

int SlotEditor::getNumRows() { return static_cast<int>(Articulation::count); }

Route SlotEditor::route() const
{
    return {instrument, static_cast<Articulation>(std::max(0, catalog.getSelectedRow()))};
}

void SlotEditor::show(Route selected)
{
    instrument = selected.track;
    catalog.updateContent();
    catalog.selectRow(static_cast<int>(selected.articulation));
    updateDetails(true);
    setVisible(true);
    toFront(true);
}

void SlotEditor::refresh()
{
    if (!isVisible())
        return;
    if (!session.track(instrument)) {
        setVisible(false);
        return;
    }
    catalog.repaint();
    updateDetails(false);
}

void SlotEditor::paintListBoxItem(int row, Graphics& g, int width, int height, bool selected)
{
    const auto* track = session.track(instrument);
    if (!track)
        return;
    const auto art = static_cast<Articulation>(row);
    const auto status = host.info({instrument, art}).status;
    if (selected)
        g.fillAll(ui::accent.withAlpha(0.13f));
    else if (row % 2 == 0)
        g.fillAll(ui::panel);
    g.setColour(ui::line);
    g.drawHorizontalLine(height - 1, 0.0f, static_cast<float>(width));
    g.setFont(ui::font(12, selected));
    g.setColour(articulationApplies(*track, art) ? ui::ink : ui::muted);
    g.drawText(asText(std::string(articulationName(art))), 12, 0, width - 113, height, Justification::centredLeft);
    g.setColour(status == SlotStatus::unavailable ? ui::amber
              : status == SlotStatus::ready || status == SlotStatus::loading ? ui::accent : ui::muted);
    g.drawText(slotStatusName(status), width - 97, 0, 85, height, Justification::centredRight);
}

void SlotEditor::selectedRowsChanged(int) { updateDetails(true); }

void SlotEditor::listBoxItemDoubleClicked(int, const MouseEvent&)
{
    if (patch.isEnabled())
        openEditor(route());
    else if (load.isEnabled())
        activate(route());
}

void SlotEditor::closeButtonPressed() { setVisible(false); }

void SlotEditor::updateDetails(bool controls)
{
    const auto selected = route();
    const auto* track = session.track(selected.track);
    if (!track)
        return;
    const auto art = asText(std::string(articulationName(selected.articulation)));
    setName(asText(track->name) + " - Articulation Slots");
    const auto info = host.info(selected);
    const auto* slot = patchFor(*track, selected.articulation);
    auto text = art + "\n" + (slot ? asText(slot->name) + String::fromUTF8("  ·  ") : String{}) + slotStatusName(info.status);
    if (info.detail.isNotEmpty())
        text += "\n" + info.detail;
    if (!articulationApplies(*track, selected.articulation))
        text += "\nOutside this instrument's usual techniques";
    details.setText(text, dontSendNotification);
    details.setColour(Label::textColourId, info.status == SlotStatus::unavailable ? ui::amber : ui::ink);
    const auto path = slot && !slot->libraryPath.empty()
        ? asText(slot->libraryPath) : String("No library location linked");
    library.setText(path, dontSendNotification);
    library.setTooltip(path);
    browse.setButtonText(slot ? "Change / Relink VST3..." : "Assign VST3...");
    load.setEnabled(slot && (info.status == SlotStatus::disabled || info.status == SlotStatus::unavailable));
    disable.setEnabled(info.status == SlotStatus::ready || info.status == SlotStatus::loading);
    patch.setEnabled(info.status == SlotStatus::ready);
    for (auto* component : std::initializer_list<Component*>{&clear, &link, &channel, &expression, &modulation, &apply})
        component->setEnabled(slot != nullptr);
    unlink.setEnabled(slot && !slot->libraryPath.empty());
    if (controls) {
        channel.setSelectedId(slot ? slot->channel : 1, dontSendNotification);
        expression.setValue(slot ? slot->expression : 127, dontSendNotification);
        modulation.setValue(slot ? slot->modulation : 0, dontSendNotification);
    }
}

void SlotEditor::resized()
{
    DocumentWindow::resized();
    auto area = content.getLocalBounds().reduced(13);
    if (area.getWidth() < 300)
        return;
    catalog.setBounds(area.removeFromLeft(std::clamp(area.getWidth() / 2, 273, 375)));
    area.removeFromLeft(14);
    details.setBounds(area.removeFromTop(100));
    auto row = [&](Component& a, Component& b) {
        auto line = area.removeFromTop(31);
        a.setBounds(line.removeFromLeft((line.getWidth() - 8) / 2));
        line.removeFromLeft(8);
        b.setBounds(line);
        area.removeFromTop(7);
    };
    row(browse, patch);
    row(load, disable);
    row(clear, link);
    row(library, unlink);
    routingLabel.setBounds(area.removeFromTop(25));
    channel.setBounds(area.removeFromTop(28).removeFromLeft(96));
    auto setSlider = [&](Label& label, Slider& slider) {
        auto line = area.removeFromTop(27);
        label.setBounds(line.removeFromLeft(81));
        slider.setBounds(line);
    };
    setSlider(expressionLabel, expression);
    setSlider(modulationLabel, modulation);
    apply.setBounds(area.removeFromTop(29));
}

} // namespace daw
