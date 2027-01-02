#include "WorkspaceViews.h"
#include "DesignTokens.h"
#include "Project.h"

#include <algorithm>
#include <cmath>

namespace daw {
using namespace juce;

namespace {
void title(Graphics& g, String text, Rectangle<int> bounds)
{
    g.setColour(ui::ink);
    g.setFont(ui::font(13, true));
    g.drawFittedText(text, bounds, Justification::centredLeft, 1);
}

void panel(Graphics& g, Rectangle<int> area, Colour colour = ui::panel)
{
    g.setColour(colour);
    g.fillRoundedRectangle(area.toFloat(), ui::panelRadius);
    g.setColour(ui::line);
    g.drawRoundedRectangle(area.toFloat().reduced(0.5f), ui::panelRadius, 1.0f);
}

struct Fader : Slider {
    Fader(String name, double min, double max, double step, String units = {},
          SliderStyle style = LinearHorizontal, bool readout = true)
        : Slider(name)
    {
        setTitle(name);
        setSliderStyle(style);
        setTextBoxStyle(readout ? TextBoxRight : NoTextBox, false, 69, 20);
        setRange(min, max, step);
        setTextValueSuffix(units);
        setColour(Slider::trackColourId, ui::accent);
        setColour(Slider::thumbColourId, ui::ink);
        setColour(Slider::textBoxOutlineColourId, ui::line);
        onDragStart = [this] { dragging = true; };
        onDragEnd = [this] {
            dragging = false;
            if (commit)
                commit(getValue());
        };
        onValueChange = [this] {
            if (!dragging && commit)
                commit(getValue());
        };
    }

    void show(double value)
    {
        if (!dragging)
            setValue(value, dontSendNotification);
    }

    std::function<void(double)> commit;
    bool dragging{};
};

void label(Label& control, String value, bool bold = false)
{
    control.setText(value, dontSendNotification);
    control.setFont(ui::font(11, bold));
    control.setColour(Label::textColourId, bold ? ui::ink : ui::muted);
}

String targetName(const Session& cue, const MixTarget& target)
{
    if (target.kind == MixKind::room) return "Room Return";
    if (target.kind == MixKind::master) return "Master";
    if (target.kind == MixKind::section) return asText(target.section);
    if (const auto* track = cue.track(target.track)) return asText(track->name);
    return "Instrument";
}

bool sameSlotList(const std::vector<Id>& ids, const MixChannel& channel)
{
    return ids.size() == channel.effects.size()
        && std::equal(ids.begin(), ids.end(), channel.effects.begin(), [](Id id, const auto& slot) { return id == slot.id; });
}

StagePoint offset(StagePoint point, StagePoint delta)
{
    return {std::clamp(point.x + delta.x, -1.0, 1.0), std::clamp(point.depth + delta.depth, 0.0, 1.0)};
}

void instrumentIcon(Graphics& g, Point<float> centre, Colour colour, std::string_view family)
{
    g.setColour(colour);
    if (family == "Strings") {
        Path body;
        body.addEllipse(centre.x - 3.6f, centre.y - 0.3f, 7.2f, 6.0f);
        body.addEllipse(centre.x - 2.6f, centre.y - 3.5f, 5.2f, 5.5f);
        g.fillPath(body);
        g.drawLine(centre.x, centre.y + 2, centre.x, centre.y - 7, 1.5f);
    } else if (family == "Percussion") {
        g.drawEllipse(centre.x - 5, centre.y - 4, 10, 6, 1.4f);
        g.drawLine(centre.x - 5, centre.y - 1, centre.x - 3, centre.y + 5, 1.3f);
        g.drawLine(centre.x + 5, centre.y - 1, centre.x + 3, centre.y + 5, 1.3f);
        g.drawLine(centre.x - 3, centre.y + 5, centre.x + 3, centre.y + 5, 1.3f);
    } else if (family == "Brass") {
        g.drawEllipse(centre.x - 5, centre.y - 2, 7, 7, 1.4f);
        Path bell;
        bell.addTriangle(centre.x - 2, centre.y + 1, centre.x + 5, centre.y - 5, centre.x + 6, centre.y + 1);
        g.fillPath(bell);
    } else if (family == "Keyboards / Harp") {
        Path harp;
        harp.addTriangle(centre.x - 4, centre.y + 5, centre.x - 4, centre.y - 6, centre.x + 5, centre.y - 2);
        g.strokePath(harp, PathStrokeType(1.3f));
    } else {
        g.drawLine(centre.x - 5, centre.y + 3, centre.x + 5, centre.y - 4, 2.2f);
        for (int dot = 0; dot < 3; ++dot)
            g.fillEllipse(centre.x - 3 + dot * 3.0f, centre.y + 3 - dot * 2.0f, 1.4f, 1.4f);
    }
}
} // namespace

struct StageLayout::Controls {
    explicit Controls(StageLayout& parent, const Session& document);
    void refresh();
    void resized();
    void layoutRoom();
    void layoutRack();
    void setTarget(MixTarget);
    void changeChannel(const std::string&, const std::function<void(MixChannel&)>&);
    void paintFloor(Graphics&);
    Point<float> point(StagePoint position) const;
    StagePoint fromPoint(Point<float> position) const;
    std::vector<MixTarget> targets() const;
    void rebuildBuses(const std::vector<MixTarget>&);
    void rebuildRack(const MixChannel&);

    struct FxRow final : Component {
        FxRow(Id effect, int position) : id(effect)
        {
            addAndMakeVisible(order);
            addAndMakeVisible(name);
            addAndMakeVisible(info);
            addAndMakeVisible(bypass);
            addAndMakeVisible(menu);
            bypass.setTooltip("Bypass this insert and keep its latency aligned");
            menu.setTooltip("Edit, reorder, relink or remove this insert");
            label(order, String(position), true);
            order.setJustificationType(Justification::centred);
        }
        void paint(Graphics& g) override { panel(g, getLocalBounds(), ui::raised); }
        void resized() override
        {
            auto row = getLocalBounds().reduced(5, 3);
            menu.setBounds(row.removeFromRight(23).reduced(0, 3));
            bypass.setBounds(row.removeFromRight(45).reduced(1, 3));
            order.setBounds(row.removeFromLeft(15));
            name.setBounds(row.removeFromTop(17));
            info.setBounds(row);
        }
        Id id;
        TextButton name, bypass{"On"}, menu{String::fromUTF8("⋯")};
        Label order, info;
    };

    struct Bus final : Component {
        Bus(MixTarget path, String caption, Colour tint)
            : target(std::move(path)), select(caption), colour(tint)
        {
            addAndMakeVisible(select);
            addAndMakeVisible(level);
            level.setColour(Slider::trackColourId, colour);
            level.setDoubleClickReturnValue(true, 0);
        }
        void resized() override
        {
            select.setBounds(getLocalBounds().withHeight(22).reduced(1, 0));
            level.setBounds(14, 24, 22, getHeight() - 40);
        }
        void paint(Graphics& g) override
        {
            g.setColour(ui::line);
            g.drawVerticalLine(getWidth() - 1, 24, static_cast<float>(getHeight() - 4));
            g.setColour(colour);
            g.fillRoundedRectangle(select.getBounds().toFloat().removeFromTop(2).reduced(3, 0), 1);
            const auto db = Decibels::decibelsToGain(0.0f);
            const auto draw = [&](int x, float value) {
                auto bar = Rectangle<float>(static_cast<float>(x), 28, 3, static_cast<float>(getHeight() - 48));
                g.setColour(ui::control);
                g.fillRect(bar);
                const auto amount = std::clamp((Decibels::gainToDecibels(value, -48.0f) + 48.0f) / 48.0f, 0.0f, 1.0f);
                g.setColour(value >= db ? ui::record : value >= 0.5f ? ui::amber : ui::play);
                g.fillRect(bar.removeFromBottom(bar.getHeight() * amount));
            };
            draw(4, peak.left);
            draw(9, peak.right);
            g.setColour(ui::ink);
            g.setFont(ui::readoutFont(9));
            g.drawFittedText(String(level.getValue(), 1), getLocalBounds().removeFromBottom(15), Justification::centred, 1);
        }

        MixTarget target;
        TextButton select;
        Fader level{"Bus level", -72, 12, 0.1, " dB", Slider::LinearVertical, false};
        Colour colour;
        StereoPeak peak;
    };

    struct Drag {
        MixTarget target;
        int mic{-1};
        StagePoint start, current;
        Point<float> grabbed;
    };

    StageLayout& owner;
    const Session& cue;
    Component roomBody, rackBody, busBody;
    Viewport roomViewport, rackViewport, busViewport;
    ComboBox roomModel, mode, targetMenu;
    ToggleButton stageOn{"Spatial placement"}, continuous{"Continue when stopped"};
    TextButton importTone{"Choose WAV / AIFF / FLAC"}, toneMute{"Mute Room Sound"}, clearTone{"Clear"},
        expand{"Expand"}, insert{"+ Add VST3 Effect"}, mute{"Mute"}, solo{"Solo"}, trimView{"Channel"};
    Fader size{"Room Size", 5, 150, 1, String::fromUTF8("k m³")},
        decay{"Decay", 0.1, 12, 0.1, " s"}, early{"Early Reflections", 0, 100, 1, "%"},
        wet{"Room Return", 0, 100, 1, "%"}, player{"Player Ambience", -72, 0, 1, " dB"},
        air{"Air / Floor Noise", -72, 0, 1, " dB"}, tone{"Room Tone Level", -72, 0, 1, " dB"},
        balance{"Balance", -100, 100, 1, "%"}, send{"Room Send", 0, 200, 1, "%"},
        instrumentLevel{"Instrument Level", -72, 12, 0.1, " dB"};
    std::array<Label, 7> roomLabels;
    Label roomHeading, roomFile, latency, rackEmpty, balanceLabel, sendLabel, levelLabel;
    std::vector<std::unique_ptr<FxRow>> rows;
    std::vector<Id> slotIds;
    std::vector<std::unique_ptr<Bus>> buses;
    std::vector<MixTarget> options;
    MixTarget selected, rackTarget;
    Id observedTrack{};
    int selectedMic{-1};
    bool expanded{}, showTrims{};
    std::optional<Drag> drag;
    Rectangle<int> leftArea, centreArea, rightArea, floor;
};

StageLayout::Controls::Controls(StageLayout& parent, const Session& document) : owner(parent), cue(document)
{
    for (auto* viewport : {&roomViewport, &rackViewport, &busViewport}) {
        owner.addAndMakeVisible(*viewport);
        viewport->setScrollBarThickness(7);
        viewport->getVerticalScrollBar().setColour(ScrollBar::thumbColourId, ui::strongLine);
        viewport->getHorizontalScrollBar().setColour(ScrollBar::thumbColourId, ui::strongLine);
    }
    roomViewport.setScrollBarsShown(true, false);
    rackViewport.setScrollBarsShown(true, false);
    busViewport.setScrollBarsShown(false, true);
    roomViewport.setViewedComponent(&roomBody, false);
    rackViewport.setViewedComponent(&rackBody, false);
    busViewport.setViewedComponent(&busBody, false);
    std::array<Fader*, 7> roomFaders{&size, &decay, &early, &wet, &player, &air, &tone};
    for (std::size_t i = 0; i < roomFaders.size(); ++i) {
        roomBody.addAndMakeVisible(*roomFaders[i]);
        roomBody.addAndMakeVisible(roomLabels[i]);
        label(roomLabels[i], roomFaders[i]->getTitle());
    }
    for (auto* component : std::array<Component*, 8>{&roomModel, &stageOn, &continuous, &importTone,
                                                     &toneMute, &clearTone, &roomHeading, &roomFile})
        roomBody.addAndMakeVisible(*component);
    for (auto* component : std::array<Component*, 14>{&mode, &expand, &targetMenu, &insert, &mute, &solo, &balance,
        &send, &instrumentLevel, &latency, &balanceLabel, &sendLabel, &levelLabel, &trimView})
        owner.addAndMakeVisible(*component);
    rackBody.addAndMakeVisible(rackEmpty);
    label(rackEmpty, "No inserts on this path");
    label(roomHeading, "Room Sound", true);
    label(roomFile, "No room-tone file");
    label(balanceLabel, "Balance");
    label(sendLabel, "Room Send");
    label(levelLabel, "Level");
    label(latency, {});
    importTone.setTooltip("Choose a short recording of the occupied room");
    toneMute.setTooltip("Mute the occupied-room layer independently of the room return");
    roomModel.addItemList({"Scoring Stage", "Concert Hall", "Small Studio", "External Return"}, 1);
    mode.addItemList({"Instruments", "Sections", "Microphones"}, 1);
    mode.setSelectedId(1, dontSendNotification);
    mode.setTitle("Stage placement mode");
    roomModel.setTitle("Room model");
    targetMenu.setTitle("Mixer path");
    for (auto* toggle : {&stageOn, &continuous})
        toggle->setColour(ToggleButton::textColourId, ui::ink);

    auto parameter = [&](Fader& fader, double RoomMix::*member, double factor = 1.0) {
        fader.commit = [this, member, factor, name = fader.getTitle().toStdString()](double value) {
            owner.edit("Set " + name, [=](Session& session) { session.mix.acoustics.*member = value / factor; });
        };
    };
    parameter(size, &RoomMix::size);
    parameter(decay, &RoomMix::decay);
    parameter(early, &RoomMix::reflections, 100);
    parameter(wet, &RoomMix::wet, 100);
    parameter(player, &RoomMix::playerLevel);
    parameter(air, &RoomMix::airLevel);
    parameter(tone, &RoomMix::toneLevel);
    roomModel.onChange = [this] {
        const auto model = static_cast<RoomModel>(roomModel.getSelectedId() - 1);
        owner.edit("Choose room model", [model](Session& cue) {
            auto& room = cue.mix.acoustics;
            room.model = model;
            if (model == RoomModel::stage) { room.size = 75; room.decay = 2.2; room.reflections = 0.28; room.wet = 0.22; }
            if (model == RoomModel::hall) { room.size = 120; room.decay = 3.8; room.reflections = 0.19; room.wet = 0.28; }
            if (model == RoomModel::studio) { room.size = 18; room.decay = 0.7; room.reflections = 0.46; room.wet = 0.17; }
            if (model == RoomModel::external) room.wet = 0.22;
        });
    };
    stageOn.onClick = [this] {
        owner.edit("Toggle spatial placement", [enabled = stageOn.getToggleState()](Session& cue) {
            cue.mix.stageEnabled = enabled;
        });
    };
    continuous.onClick = [this] {
        owner.edit("Set stopped room sound", [enabled = continuous.getToggleState()](Session& cue) {
            cue.mix.acoustics.continuous = enabled;
        });
    };
    toneMute.onClick = [this] {
        owner.edit("Toggle room sound mute", [](Session& cue) { cue.mix.acoustics.toneMuted = !cue.mix.acoustics.toneMuted; });
    };
    importTone.onClick = [this] { if (owner.loadTone) owner.loadTone(); };
    clearTone.onClick = [this] {
        owner.edit("Clear room-tone file", [](Session& cue) { cue.mix.acoustics.tonePath.clear(); });
    };
    expand.onClick = [this] {
        expanded = !expanded;
        expand.setButtonText(expanded ? "Restore" : "Expand");
        resized();
        owner.repaint();
    };
    mode.onChange = [this] { selectedMic = -1; owner.repaint(); };
    targetMenu.onChange = [this] {
        const auto index = targetMenu.getSelectedId() - 1;
        if (index >= 0 && index < static_cast<int>(options.size()))
            setTarget(options[static_cast<std::size_t>(index)]);
    };
    mute.onClick = [this] { changeChannel("Toggle mute", [](MixChannel& path) { path.mute = !path.mute; }); };
    solo.onClick = [this] { changeChannel("Toggle solo", [](MixChannel& path) { path.solo = !path.solo; }); };
    balance.commit = [this](double value) {
        changeChannel("Set mixer balance", [value](MixChannel& path) { path.balance = value / 100; });
    };
    instrumentLevel.commit = [this](double value) {
        changeChannel("Set instrument level", [value](MixChannel& path) { path.level = value; });
    };
    send.commit = [this](double value) {
        const auto track = selected.track;
        owner.edit("Set instrument room send", [track, value](Session& cue) {
            if (const auto found = std::ranges::find(cue.tracks, track, &Track::id); found != cue.tracks.end())
                found->roomSend = value / 100;
        });
    };
    insert.onClick = [this] { if (owner.addEffect) owner.addEffect(selected, insert); };
    trimView.setTooltip("Show or hide channel balance, level and room send");
    trimView.onClick = [this] {
        showTrims = !showTrims;
        trimView.setToggleState(showTrims, dontSendNotification);
        resized();
        owner.repaint();
    };
}

void StageLayout::Controls::changeChannel(const std::string& name, const std::function<void(MixChannel&)>& update)
{
    owner.edit(name, [target = selected, update](Session& cue) {
        if (auto* path = cue.editChannel(target))
            update(*path);
    });
}

void StageLayout::Controls::setTarget(MixTarget target)
{
    selected = std::move(target);
    selectedMic = -1;
    if (selected.kind == MixKind::instrument) {
        mode.setSelectedId(1, dontSendNotification);
        if (owner.selectTrack)
            owner.selectTrack(selected.track);
    } else if (selected.kind == MixKind::section) {
        mode.setSelectedId(2, dontSendNotification);
    }
    refresh();
}

std::vector<MixTarget> StageLayout::Controls::targets() const
{
    std::vector<MixTarget> result{{MixKind::section, 0, "Strings"}, {MixKind::section, 0, "Woodwinds"},
        {MixKind::section, 0, "Brass"}, {MixKind::section, 0, "Percussion"}, {MixKind::section, 0, "Keyboards / Harp"}};
    for (const auto& track : cue.tracks) {
        MixTarget target{MixKind::section, 0, track.section};
        if (std::ranges::find(result, target) == result.end())
            result.push_back(std::move(target));
    }
    result.push_back({MixKind::room});
    result.push_back({MixKind::master});
    for (const auto& track : cue.tracks)
        result.push_back({MixKind::instrument, track.id});
    return result;
}

void StageLayout::Controls::rebuildBuses(const std::vector<MixTarget>& paths)
{
    buses.clear();
    for (const auto& target : paths) {
        if (target.kind == MixKind::instrument)
            continue;
        const auto full = targetName(cue, target);
        auto caption = full;
        if (target.section == "Woodwinds") caption = "Winds";
        if (target.section == "Percussion") caption = "Perc";
        if (target.section == "Keyboards / Harp") caption = "Keys";
        if (target.kind == MixKind::room) caption = "Room";
        auto bus = std::make_unique<Bus>(target, caption, target.kind == MixKind::section ? ui::familyColour(target.section) : ui::accent);
        bus->select.setTooltip(full + " mixer path");
        bus->level.setTitle(full + " level");
        bus->level.setTooltip(full + " level in dB");
        bus->select.onClick = [this, target] { setTarget(target); };
        bus->level.commit = [this, target](double level) {
            owner.edit("Set bus level", [target, level](Session& cue) {
                if (auto* channel = cue.editChannel(target))
                    channel->level = level;
            });
        };
        busBody.addAndMakeVisible(*bus);
        buses.push_back(std::move(bus));
    }
}

void StageLayout::Controls::rebuildRack(const MixChannel& path)
{
    if (rackTarget == selected && sameSlotList(slotIds, path))
        return;
    rows.clear();
    slotIds.clear();
    if (rackTarget != selected)
        rackViewport.setViewPosition(0, 0);
    rackTarget = selected;
    for (const auto& effect : path.effects) {
        slotIds.push_back(effect.id);
        auto row = std::make_unique<FxRow>(effect.id, static_cast<int>(slotIds.size()));
        row->name.onClick = [this, target = selected, id = effect.id] {
            if (owner.effectEditor)
                owner.effectEditor(target, id);
        };
        row->bypass.onClick = [this, id = effect.id] {
            changeChannel("Toggle VST3 bypass", [id](MixChannel& channel) {
                if (const auto found = std::ranges::find(channel.effects, id, &EffectSlot::id); found != channel.effects.end())
                    found->bypass = !found->bypass;
            });
        };
        row->menu.onClick = [this, row = row.get()] {
            if (owner.effectMenu)
                owner.effectMenu(selected, row->id, row->menu);
        };
        rackBody.addAndMakeVisible(*row);
        rows.push_back(std::move(row));
    }
}

void StageLayout::Controls::refresh()
{
    const auto paths = targets();
    const auto track = cue.selectedTrack();
    if (track != observedTrack) {
        observedTrack = track;
        if (track)
            selected = {MixKind::instrument, track};
    }
    if (std::ranges::find(paths, selected) == paths.end())
        selected = {MixKind::master};
    bool namesChanged = paths != options;
    for (std::size_t i = 0; !namesChanged && i < paths.size(); ++i)
        namesChanged = targetMenu.getItemText(static_cast<int>(i)) != targetName(cue, paths[i]);
    if (namesChanged) {
        options = paths;
        targetMenu.clear(dontSendNotification);
        for (std::size_t i = 0; i < options.size(); ++i)
            targetMenu.addItem(targetName(cue, options[i]), static_cast<int>(i) + 1);
        rebuildBuses(paths);
    }
    targetMenu.setSelectedItemIndex(static_cast<int>(std::ranges::find(paths, selected) - paths.begin()), dontSendNotification);
    const auto& room = cue.mix.acoustics;
    roomModel.setSelectedId(static_cast<int>(room.model) + 1, dontSendNotification);
    stageOn.setToggleState(cue.mix.stageEnabled, dontSendNotification);
    toneMute.setToggleState(room.toneMuted, dontSendNotification);
    toneMute.setButtonText(room.toneMuted ? "Unmute Room Sound" : "Mute Room Sound");
    continuous.setToggleState(room.continuous, dontSendNotification);
    clearTone.setEnabled(!room.tonePath.empty());
    size.setEnabled(room.model != RoomModel::external);
    decay.setEnabled(room.model != RoomModel::external);
    early.setEnabled(room.model != RoomModel::external);
    size.show(room.size);
    decay.show(room.decay);
    early.show(room.reflections * 100);
    wet.show(room.wet * 100);
    tone.show(room.toneLevel);
    air.show(room.airLevel);
    player.show(room.playerLevel);

    const auto* channel = cue.channel(selected);
    jassert(channel != nullptr);
    if (!channel)
        return;
    rebuildRack(*channel);
    mute.setToggleState(channel->mute, dontSendNotification);
    solo.setToggleState(channel->solo, dontSendNotification);
    solo.setEnabled(selected.kind == MixKind::section || selected.kind == MixKind::instrument);
    balance.show(channel->balance * 100);
    instrumentLevel.show(channel->level);
    if (const auto* selectedTrack = cue.track(selected.track))
        send.show(selectedTrack->roomSend * 100);
    const bool emptySection = selected.kind == MixKind::section
        && std::ranges::none_of(cue.tracks, [&](const Track& track) { return track.section == selected.section; });
    mute.setEnabled(!emptySection);
    solo.setEnabled(solo.isEnabled() && !emptySection);
    balance.setEnabled(!emptySection);
    insert.setEnabled(!emptySection && channel->effects.size() < 16);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& effect = channel->effects[i];
        rows[i]->name.setButtonText(asText(effect.name));
        rows[i]->name.setTooltip(asText(effect.name));
        rows[i]->bypass.setButtonText(effect.bypass ? "Bypass" : "On");
        rows[i]->bypass.setToggleState(!effect.bypass, dontSendNotification);
    }
    for (auto& bus : buses) {
        if (const auto* path = cue.channel(bus->target))
            bus->level.show(path->level);
        bus->select.setToggleState(bus->target == selected, dontSendNotification);
        bus->level.setEnabled(bus->target.kind != MixKind::section
            || std::ranges::any_of(cue.tracks, [&](const Track& track) { return track.section == bus->target.section; }));
        bus->repaint();
    }
    resized();
    owner.updateAudioReadouts();
    owner.repaint();
}

void StageLayout::Controls::layoutRoom()
{
    const auto width = std::max(10, roomViewport.getWidth() - 8);
    roomBody.setSize(width, 510);
    auto area = roomBody.getLocalBounds().reduced(7, 0);
    roomModel.setBounds(area.removeFromTop(23));
    area.removeFromTop(4);
    stageOn.setBounds(area.removeFromTop(22));
    std::array<Fader*, 7> sliders{&size, &decay, &early, &wet, &player, &air, &tone};
    for (std::size_t i = 0; i < sliders.size(); ++i) {
        if (i == 4) {
            area.removeFromTop(8);
            roomHeading.setBounds(area.removeFromTop(20));
        }
        roomLabels[i].setBounds(area.removeFromTop(15));
        sliders[i]->setBounds(area.removeFromTop(23));
    }
    area.removeFromTop(5);
    auto files = area.removeFromTop(24);
    clearTone.setBounds(files.removeFromRight(45));
    files.removeFromRight(3);
    importTone.setBounds(files);
    roomFile.setBounds(area.removeFromTop(22));
    toneMute.setBounds(area.removeFromTop(24));
    continuous.setBounds(area.removeFromTop(24));
    roomBody.setSize(width, continuous.getBottom() + 4);
}

void StageLayout::Controls::layoutRack()
{
    const auto width = std::max(10, rackViewport.getWidth() - 8);
    rackBody.setSize(width, std::max(25, static_cast<int>(rows.size()) * 40));
    rackEmpty.setBounds(0, 0, width, 23);
    rackEmpty.setVisible(rows.empty());
    for (std::size_t i = 0; i < rows.size(); ++i)
        rows[i]->setBounds(0, static_cast<int>(i) * 40, width, 36);
}

void StageLayout::Controls::resized()
{
    auto area = owner.getLocalBounds().reduced(6);
    roomViewport.setVisible(!expanded);
    rackViewport.setVisible(!expanded);
    busViewport.setVisible(!expanded);
    const bool compact = area.getHeight() < 365;
    const bool trims = !expanded && (!compact || showTrims);
    const bool individual = selected.kind == MixKind::instrument;
    for (auto* component : std::array<Component*, 5>{&targetMenu, &insert, &mute, &solo, &latency})
        component->setVisible(!expanded);
    trimView.setVisible(!expanded && compact);
    balance.setVisible(trims);
    balanceLabel.setVisible(trims);
    for (auto* component : std::array<Component*, 4>{&send, &sendLabel, &instrumentLevel, &levelLabel})
        component->setVisible(trims && individual);
    if (expanded) {
        leftArea = rightArea = {};
    } else {
        auto leftWidth = std::clamp(area.getWidth() / 5, 160, 235);
        auto rightWidth = std::clamp(area.getWidth() / 4, 219, 298);
        if (area.getWidth() < 775)
            leftWidth = 157;
        leftArea = area.removeFromLeft(leftWidth);
        area.removeFromLeft(6);
        rightArea = area.removeFromRight(rightWidth);
        area.removeFromRight(6);

        roomViewport.setBounds(leftArea.withTrimmedTop(32).reduced(2, 4));
        layoutRoom();

        auto rack = rightArea.reduced(9, 0);
        rack.removeFromTop(31);
        targetMenu.setBounds(rack.removeFromTop(24));
        rack.removeFromTop(4);
        auto switches = rack.removeFromTop(23);
        mute.setBounds(switches.removeFromLeft(47));
        switches.removeFromLeft(4);
        solo.setBounds(switches.removeFromLeft(46));
        if (compact)
            trimView.setBounds(switches.removeFromRight(57));
        latency.setBounds(switches.reduced(4, 0));
        if (trims) {
            auto trim = rack.removeFromTop(22);
            balanceLabel.setBounds(trim.removeFromLeft(53));
            balance.setBounds(trim);
            if (individual) {
                trim = rack.removeFromTop(22);
                levelLabel.setBounds(trim.removeFromLeft(53));
                instrumentLevel.setBounds(trim);
                trim = rack.removeFromTop(22);
                sendLabel.setBounds(trim.removeFromLeft(64));
                send.setBounds(trim);
            }
        }
        auto mixer = rack.removeFromBottom(std::clamp(rightArea.getHeight() / 3, 98, 145));
        mixer.removeFromTop(19);
        busViewport.setBounds(mixer.withTrimmedBottom(6));
        const int tile = std::max(31, busViewport.getWidth() / std::max(1, static_cast<int>(buses.size())));
        const auto busWidth = tile * static_cast<int>(buses.size());
        busBody.setSize(busWidth, std::max(50, busViewport.getHeight() - (busWidth > busViewport.getWidth() ? 8 : 0)));
        for (std::size_t i = 0; i < buses.size(); ++i)
            buses[i]->setBounds(static_cast<int>(i) * tile, 0, tile, busBody.getHeight());
        rack.removeFromBottom(6);
        insert.setBounds(rack.removeFromBottom(23));
        rackViewport.setBounds(rack.withTrimmedTop(4).withTrimmedBottom(4));
        layoutRack();
    }
    centreArea = area;
    auto toolbar = centreArea.withHeight(30).reduced(8, 4);
    expand.setBounds(toolbar.removeFromRight(57));
    toolbar.removeFromRight(4);
    mode.setBounds(toolbar.removeFromRight(std::min(112, toolbar.getWidth() / 2)));
    floor = centreArea.withTrimmedTop(37).withTrimmedBottom(22).reduced(15, 0);
}

Point<float> StageLayout::Controls::point(StagePoint position) const
{
    const auto width = floor.getWidth() * (0.44f - 0.09f * static_cast<float>(position.depth));
    return {floor.getCentreX() + static_cast<float>(position.x) * width,
            floor.getBottom() - static_cast<float>(position.depth) * (floor.getHeight() - 16) - 14};
}

StagePoint StageLayout::Controls::fromPoint(Point<float> position) const
{
    const auto depth = std::clamp((floor.getBottom() - 14.0 - position.y) / std::max(1, floor.getHeight() - 16), 0.0, 1.0);
    const auto width = floor.getWidth() * (0.44 - 0.09 * depth);
    return {std::clamp((position.x - floor.getCentreX()) / std::max(1.0, width), -1.0, 1.0), depth};
}

void StageLayout::Controls::paintFloor(Graphics& g)
{
    if (floor.isEmpty())
        return;
    Graphics::ScopedSaveState clipping(g);
    g.reduceClipRegion(centreArea.withTrimmedTop(32).reduced(1));
    const auto origin = point({0, 0});
    Path floorBack;
    floorBack.startNewSubPath(point({-1, 0}));
    floorBack.lineTo(point({-1, 1}));
    floorBack.lineTo(point({1, 1}));
    floorBack.lineTo(point({1, 0}));
    floorBack.closeSubPath();
    g.setColour(ui::panel);
    g.fillPath(floorBack);
    g.setColour(ui::strongLine);
    g.strokePath(floorBack, PathStrokeType(1));
    for (const float radius : {0.26f, 0.49f, 0.72f, 0.95f}) {
        Path arc;
        for (int step = 0; step <= 48; ++step) {
            const auto angle = MathConstants<double>::pi * step / 48;
            const auto node = point({-radius * std::cos(angle), radius * std::sin(angle)});
            if (step == 0) arc.startNewSubPath(node); else arc.lineTo(node);
        }
        g.strokePath(arc, PathStrokeType(1.0f));
    }
    for (const double x : {-1.0, -0.66, -0.32, 0.0, 0.32, 0.66, 1.0})
        g.drawLine(Line<float>(origin, point({x, 1})), x == 0 ? 1.3f : 0.7f);
    g.setFont(ui::readoutFont(10));
    for (const double x : {-1.0, 0.0, 1.0}) {
        const auto p = point({x, 0});
        g.setColour(ui::muted);
        const auto label = x < 0 ? "-90" : x > 0 ? "+90" : "0";
        g.drawText(String(label) + String::fromUTF8("°"), roundToInt(p.x) - 20, floor.getBottom() + 2, 40, 15, Justification::centred);
    }

    const bool sections = mode.getSelectedId() == 2;
    const bool mics = mode.getSelectedId() == 3;
    const auto delta = drag ? StagePoint{drag->current.x - drag->start.x, drag->current.depth - drag->start.depth} : StagePoint{};
    auto position = [&](const Track& track) {
        const auto at = cue.stagePosition(track.id);
        if (drag && ((drag->target.kind == MixKind::instrument && drag->target.track == track.id)
            || (drag->target.kind == MixKind::section && drag->target.section == track.section)))
            return offset(at, delta);
        return at;
    };
    for (const auto& target : options) {
        if (target.kind != MixKind::section)
            continue;
        const bool active = selected == target;
        float left = 1e6f, right = -1e6f, top = 1e6f, bottom = -1e6f;
        for (const auto& track : cue.tracks)
            if (track.section == target.section) {
                const auto p = point(position(track));
                left = std::min(left, p.x);
                right = std::max(right, p.x);
                top = std::min(top, p.y);
                bottom = std::max(bottom, p.y);
            }
        if (left > right)
            continue;
        Path wedge;
        wedge.startNewSubPath(left - 13, top - 12);
        wedge.lineTo(right + 13, top - 12);
        wedge.lineTo(right + 18, bottom + 15);
        wedge.quadraticTo((left + right) * 0.5f, bottom + 26, left - 18, bottom + 15);
        wedge.closeSubPath();
        const auto colour = ui::familyColour(target.section);
        g.setColour(colour.withAlpha(active ? 0.34f : 0.17f));
        g.fillPath(wedge);
        g.setColour(colour.withAlpha(active ? 0.95f : 0.55f));
        g.strokePath(wedge, PathStrokeType(active ? 1.6f : 1.0f));
        if (sections) {
            const auto at = drag && drag->target == target ? drag->current : cue.sectionPosition(target.section);
            const auto centre = point(at);
            g.setColour(colour);
            g.fillEllipse(centre.x - 4, centre.y - 4, 8, 8);
            g.setColour(ui::ink);
            g.setFont(ui::font(11, true));
            g.drawFittedText(asText(target.section), Rectangle<float>(110, 17).withCentre(centre - Point<float>{0, 14}).toNearestInt(),
                             Justification::centred, 1);
        }
    }

    std::vector<Rectangle<int>> labels;
    if (const auto* track = cue.track(selected.track); track && selected.kind == MixKind::instrument) {
        const auto centre = point(position(*track));
        labels.push_back(Rectangle<float>(52, 12).withCentre(centre + Point<float>{0, 12}).toNearestInt());
    }
    for (const auto& track : cue.tracks) {
        const auto centre = point(position(track));
        auto colour = ui::familyColour(track.section);
        if (track.name.starts_with("Cello")) colour = ui::cellos;
        if (track.name.starts_with("Double Bass")) colour = ui::basses;
        const bool active = selected.kind == MixKind::instrument && selected.track == track.id;
        if (active) {
            g.setColour(colour.withAlpha(0.6f));
            g.fillEllipse(centre.x - 9, centre.y - 9, 18, 18);
        }
        instrumentIcon(g, centre, colour.withAlpha(sections || mics ? 0.48f : 0.95f), track.section);
        if (centreArea.getWidth() > 360 && !sections && !mics) {
            g.setFont(ui::font(9.5f, active));
            g.setColour(active ? ui::ink : ui::muted);
            const auto name = track.shortName.empty() ? track.name : track.shortName;
            const auto text = asText(name);
            const auto box = Rectangle<float>(std::clamp(5.0f * text.length(), 17.0f, 52.0f), 12)
                .withCentre(centre + Point<float>{0, 12}).toNearestInt();
            if (active || std::ranges::none_of(labels, [&](Rectangle<int> label) { return label.intersects(box); })) {
                g.drawFittedText(text, box, Justification::centred, 1);
                labels.push_back(box);
            }
        }
    }

    for (int index = 0; index < static_cast<int>(microphoneNames.size()); ++index) {
        const auto at = drag && drag->mic == index ? drag->current : cue.mix.microphones[static_cast<std::size_t>(index)];
        const auto centre = point(at);
        g.setColour(selectedMic == index ? ui::focus : ui::muted.withAlpha(mics ? 1.0f : 0.65f));
        g.drawRoundedRectangle(centre.x - 2.7f, centre.y - 7, 5.4f, 8, 2.4f, 1.3f);
        g.drawLine(centre.x, centre.y + 1, centre.x, centre.y + 6, 1.2f);
        g.drawHorizontalLine(roundToInt(centre.y + 6), centre.x - 3, centre.x + 3);
        if (mics || index == 1 || index > 2) {
            g.setFont(ui::font(9, selectedMic == index));
            g.drawText(asText(std::string(microphoneNames[static_cast<std::size_t>(index)])),
                       Rectangle<float>(56, 12).withCentre(centre + Point<float>{0, 13}).toNearestInt(), Justification::centred);
        }
    }

    std::optional<StagePoint> focus;
    String name;
    Colour tint = ui::accent;
    if (selectedMic >= 0 && mics) {
        focus = cue.mix.microphones[static_cast<std::size_t>(selectedMic)];
        name = asText(std::string(microphoneNames[static_cast<std::size_t>(selectedMic)]));
    } else if (const auto* track = cue.track(selected.track); selected.kind == MixKind::instrument && track && !mics) {
        focus = position(*track);
        name = asText(track->name);
        tint = ui::familyColour(track->section);
    } else if (sections && selected.kind == MixKind::section
               && std::ranges::any_of(cue.tracks, [&](const Track& item) { return item.section == selected.section; })) {
        focus = cue.sectionPosition(selected.section);
        name = asText(selected.section);
        tint = ui::familyColour(selected.section);
    }
    if (!focus)
        return;
    if (drag)
        focus = drag->current;
    const auto mic = mics ? StagePoint{} : cue.mix.microphones[1];
    const auto x = (focus->x - mic.x) * 10;
    const auto z = 2 + std::abs(focus->depth - mic.depth) * 14;
    const auto distance = std::hypot(x, z);
    const auto degrees = std::atan2(x, z) * 180.0 / MathConstants<double>::pi;
    const auto callout = point(*focus);
    const int width = std::min(153, std::max(90, floor.getWidth() / 2));
    const auto xBadge = std::clamp(roundToInt(callout.x + 9), centreArea.getX() + 5, centreArea.getRight() - width - 5);
    const auto yBadge = std::clamp(roundToInt(callout.y + 14), centreArea.getY() + 33, centreArea.getBottom() - 45);
    const Rectangle<int> badge(xBadge, yBadge, width, 38);
    panel(g, badge, ui::raised);
    g.setColour(tint);
    g.fillRoundedRectangle(badge.toFloat().withHeight(3).reduced(3, 0), 1);
    title(g, name, badge.reduced(7, 0).withTrimmedTop(2).withHeight(18));
    g.setColour(ui::ink);
    g.setFont(ui::readoutFont(10));
    g.drawFittedText(String(distance, 1) + " m  /  " + (degrees > 0 ? "+" : "") + String(roundToInt(degrees))
                         + String::fromUTF8("° pan"),
                     badge.reduced(7, 0).withTrimmedTop(19), Justification::centredLeft, 1);
}

StageLayout::StageLayout(const Session& cue) : controls(std::make_unique<Controls>(*this, cue)), session(cue)
{
    setTitle("Space and Mix");
}

StageLayout::~StageLayout() = default;

void StageLayout::reset()
{
    controls->observedTrack = 0;
    controls->selected = {MixKind::master};
    controls->selectedMic = -1;
    controls->drag.reset();
}

void StageLayout::refresh() { controls->refresh(); }

void StageLayout::updateAudioReadouts()
{
    auto& c = *controls;
    const auto& room = session.mix.acoustics;
    if (room.tonePath.empty()) {
        label(c.roomFile, "No room-tone file");
        c.roomFile.setTooltip({});
    } else {
        const auto filename = asText(room.tonePath).replaceCharacter('\\', '/').fromLastOccurrenceOf("/", false, false);
        const auto problem = toneStatus ? toneStatus() : String{};
        label(c.roomFile, problem.isEmpty() ? filename : "Unavailable: " + filename);
        c.roomFile.setTooltip(problem.isEmpty() ? asText(room.tonePath) : problem);
    }
    if (latencyMs)
        label(c.latency, String(latencyMs(), 1) + " ms PDC");
    for (auto& row : c.rows) {
        const auto detail = effectStatus ? effectStatus(row->id) : String{};
        label(row->info, detail);
        row->info.setTooltip(detail);
    }
    for (auto& bus : c.buses)
        if (meter) {
            bus->peak = meter(bus->target);
            bus->repaint();
        }
}

void StageLayout::paint(Graphics& g)
{
    auto& c = *controls;
    g.fillAll(ui::background);
    if (!c.expanded) {
        panel(g, c.leftArea);
        panel(g, c.rightArea);
        title(g, "Room Sound & Acoustics", c.leftArea.reduced(9, 0).withHeight(31));
        title(g, "VST FX Slots", c.rightArea.reduced(9, 0).withHeight(31));
        const int y = c.busViewport.getY() - 19;
        g.setColour(ui::line);
        g.drawHorizontalLine(y, c.rightArea.getX() + 6.0f, c.rightArea.getRight() - 6.0f);
        title(g, "Mix Bus", Rectangle<int>(c.rightArea.getX() + 9, y + 1, c.rightArea.getWidth() - 18, 18));
    }
    panel(g, c.centreArea, ui::background);
    title(g, "Orchestral Spatial Stage", c.centreArea.reduced(9, 0).withHeight(30).withRight(c.mode.getX() - 4));
    c.paintFloor(g);
}

void StageLayout::resized() { controls->resized(); }

#if SESSION_DAW_TESTS
Point<float> StageLayout::placementPoint(StagePoint position) const { return controls->point(position); }
void StageLayout::placementMode(int mode) { controls->mode.setSelectedId(mode, dontSendNotification); }
void StageLayout::reviewAcoustics() { controls->roomViewport.setViewPosition(0, 0); }
void StageLayout::reviewRoom()
{
    controls->setTarget({MixKind::room});
    controls->roomViewport.setViewPosition(0, controls->roomHeading.getY());
}
#endif

void StageLayout::mouseMove(const MouseEvent& event)
{
    auto& c = *controls;
    float best = 16.0f;
    String name;
    auto consider = [&](StagePoint position, String label) {
        const auto distance = c.point(position).getDistanceFrom(event.position);
        if (distance < best) {
            best = distance;
            name = std::move(label);
        }
    };
    if (c.mode.getSelectedId() == 3) {
        for (std::size_t i = 0; i < microphoneNames.size(); ++i)
            consider(session.mix.microphones[i], asText(std::string(microphoneNames[i])));
    } else if (c.mode.getSelectedId() == 2) {
        for (const auto& target : c.options)
            if (target.kind == MixKind::section
                && std::ranges::any_of(session.tracks, [&](const Track& track) { return track.section == target.section; }))
                consider(session.sectionPosition(target.section), asText(target.section));
    } else {
        for (const auto& track : session.tracks)
            consider(session.stagePosition(track.id), asText(track.name));
    }
    setTooltip(name);
}

void StageLayout::mouseDown(const MouseEvent& event)
{
    auto& c = *controls;
    if (!c.floor.expanded(0, 5).contains(event.getPosition()))
        return;
    const auto mode = c.mode.getSelectedId();
    if (mode == 3) {
        float best = 18.0f;
        for (std::size_t mic = 0; mic < session.mix.microphones.size(); ++mic) {
            const auto at = session.mix.microphones[mic];
            const auto distance = c.point(at).getDistanceFrom(event.position);
            if (distance < best) {
                best = distance;
                c.selectedMic = static_cast<int>(mic);
                c.drag = Controls::Drag{{MixKind::master}, c.selectedMic, at, at, event.position};
            }
        }
    } else {
        float best = mode == 2 ? 43.0f : 20.0f;
        std::optional<MixTarget> found;
        StagePoint at;
        auto consider = [&](MixTarget target, StagePoint position) {
            const auto distance = c.point(position).getDistanceFrom(event.position);
            if (distance < best || (distance == best && target == c.selected)) {
                best = distance;
                found = std::move(target);
                at = position;
            }
        };
        if (mode == 2) {
            for (const auto& target : c.options)
                if (target.kind == MixKind::section
                    && std::ranges::any_of(session.tracks, [&](const Track& track) { return track.section == target.section; }))
                    consider(target, session.sectionPosition(target.section));
        } else {
            for (const auto& track : session.tracks)
                consider({MixKind::instrument, track.id}, session.stagePosition(track.id));
        }
        if (found) {
            c.setTarget(*found);
            c.drag = Controls::Drag{*found, -1, at, at, event.position};
        }
    }
    repaint();
}

void StageLayout::mouseDrag(const MouseEvent& event)
{
    auto& c = *controls;
    if (!c.drag || !event.mouseWasDraggedSinceMouseDown())
        return;
    const auto initial = c.fromPoint(c.drag->grabbed);
    const auto now = c.fromPoint(event.position);
    const StagePoint delta{now.x - initial.x, now.depth - initial.depth};
    const auto wanted = offset(c.drag->start, delta);
    c.drag->current = c.drag->target.kind == MixKind::section
        ? session.sectionDestination(c.drag->target.section, wanted) : wanted;
    repaint();
}

void StageLayout::mouseUp(const MouseEvent&)
{
    auto drag = std::exchange(controls->drag, {});
    if (!drag || drag->current == drag->start || !edit)
        return;
    edit(drag->mic >= 0 ? "Move microphone" : drag->target.kind == MixKind::section ? "Move section" : "Move instrument",
         [movement = *drag](Session& cue) {
        if (movement.mic >= 0) {
            cue.mix.microphones[static_cast<std::size_t>(movement.mic)] = movement.current;
        } else if (movement.target.kind == MixKind::section) {
            cue.moveSection(movement.target.section, movement.current);
        } else if (const auto found = std::ranges::find(cue.tracks, movement.target.track, &Track::id); found != cue.tracks.end()) {
            found->stage = movement.current;
        }
        cue.mix.stageEnabled = true;
    });
}

} // namespace daw
