#include "Workspace.h"

#include <algorithm>

namespace daw {
using namespace juce;

namespace {
const EffectSlot* effectOn(const Session& cue, const MixTarget& target, Id id)
{
    if (const auto* channel = cue.channel(target)) {
        const auto item = std::ranges::find(channel->effects, id, &EffectSlot::id);
        if (item != channel->effects.end())
            return &*item;
    }
    return nullptr;
}

bool samePlugin(const PluginDescription& description, const EffectSlot& effect)
{
    PluginDescription saved;
    const auto xml = parseXML(asText(effect.descriptor));
    return xml && saved.loadFromXml(*xml) && saved.uniqueId == description.uniqueId
        && saved.name == description.name && saved.manufacturerName == description.manufacturerName;
}
} // namespace

class Workspace::EffectEditorWindow final : public DocumentWindow {
public:
    EffectEditorWindow(MixTarget path, Id slot, std::shared_ptr<EffectVoice> instance,
                       AudioProcessorEditor* editor, std::function<void()> close)
        : DocumentWindow(instance->plugin->getName(), ui::background, closeButton),
          target(std::move(path)), id(slot), voice(std::move(instance)), onClose(std::move(close))
    {
        setUsingNativeTitleBar(true);
        setContentOwned(editor, true);
        setResizable(editor->isResizable(), false);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
    }

    ~EffectEditorWindow() override
    {
        const ScopedLock lock(voice->plugin->getCallbackLock());
        clearContentComponent();
    }

    void closeButtonPressed() override
    {
        const auto close = onClose;
        close();
    }

    MixTarget target;
    Id id;
    std::shared_ptr<EffectVoice> voice;

private:
    std::function<void()> onClose;
};

void Workspace::wireMix()
{
    auto& stage = timeline.stage;
    stage.edit = [this](const auto& label, const auto& update) { return edit(label, update); };
    stage.selectTrack = [this](Id id) {
        if (session().selectedTrack() != id)
            chooseSelection({SelectionKind::track, id});
    };
    stage.loadTone = [this] { chooseRoomTone(); };
    stage.toneStatus = [this] { return roomToneError; };
    stage.addEffect = [this](const auto& target, auto& anchor) { chooseEffect(target, anchor); };
    stage.effectMenu = [this](const auto& target, Id id, auto& anchor) { effectMenu(target, id, anchor); };
    stage.effectEditor = [this](const auto& target, Id id) { openEffectEditor(target, id); };
    stage.effectStatus = [this](Id id) { return effects.status(id); };
    stage.meter = [this](const auto& target) { return playback.peak(target); };
    stage.latencyMs = [this] { return 1000.0 * playback.latency() / audioSetup.rate; };
    timeline.toggleMix = [this](Id track, bool solo) {
        changeChannel({MixKind::instrument, track}, solo ? "Toggle track solo" : "Toggle track mute",
            [solo](MixChannel& channel) {
                auto& enabled = solo ? channel.solo : channel.mute;
                enabled = !enabled;
            });
    };
}

void Workspace::preparePlayback()
{
    if (effectEditor && effects.voice(effectEditor->id) != effectEditor->voice)
        closeEffectEditor(false);
    playback.prepare(session(), timing, instruments.voices(), audioSetup, &effects, roomTone);
}

void Workspace::refreshRoomTone()
{
    const auto& path = session().mix.acoustics.tonePath;
    if (path == roomTonePath)
        return;
    roomTonePath = path;
    roomToneError.clear();
    roomTone.reset();
    if (!path.empty())
        roomTone = readRoomTone(localResourceFile({0, 0, ResourceKind::media, {}, {}, path}), roomToneError);
}

void Workspace::chooseRoomTone()
{
    const auto generation = cueGeneration;
    const auto& current = session().mix.acoustics.tonePath;
    const auto start = current.empty() ? File::getSpecialLocation(File::userMusicDirectory)
        : localResourceFile({0, 0, ResourceKind::media, {}, {}, current});
    chooseFile("Choose Occupied Room Tone", start, "*.wav;*.aif;*.aiff;*.flac",
               FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
        [this, generation](const File& file) {
            if (generation != cueGeneration)
                return;
            String error;
            auto decoded = readRoomTone(file, error);
            if (!decoded) {
                status(error, true);
                return;
            }
            const auto path = file.getFullPathName().toStdString();
            roomTone = std::move(decoded);
            roomTonePath = path;
            roomToneError.clear();
            edit("Set room-tone source", [path](Session& cue) { cue.mix.acoustics.tonePath = path; });
        });
}

void Workspace::changeChannel(const MixTarget& target, const std::string& title,
                              const std::function<void(MixChannel&)>& change)
{
    edit(title, [=](Session& cue) {
        if (auto* path = cue.editChannel(target))
            change(*path);
    });
}

void Workspace::chooseEffect(const MixTarget& target, Component& anchor, Id replacement)
{
    const auto generation = cueGeneration;
    const auto locate = [this, generation, target, replacement] {
        if (generation != cueGeneration)
            return;
        chooseFile(replacement ? "Locate VST3 Effect" : "Choose VST3 Effect",
                   File::getSpecialLocation(File::userHomeDirectory), "*.vst3",
                   FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
#if JUCE_WINDOWS
                       | FileBrowserComponent::canSelectDirectories
#endif
                   , [this, generation, target, replacement](const File& path) {
                       if (generation == cueGeneration)
                           scanEffect(target, path, replacement);
                   });
    };
    if (replacement) {
        locate();
        return;
    }
    PopupMenu popup;
    popup.addItem("Browse for VST3...", locate);
    const auto installed = instruments.installedBundles();
    if (!installed.isEmpty())
        popup.addSectionHeader("Installed VST3 bundles");
    for (const auto& bundle : installed) {
        const File path(bundle);
        popup.addItem(path.getFileNameWithoutExtension(), [this, generation, target, path] {
            if (generation == cueGeneration)
                scanEffect(target, path, 0);
        });
    }
    menu(std::move(popup), anchor);
}

void Workspace::scanEffect(MixTarget target, const File& bundle, Id replacement)
{
    if (!bundle.hasFileExtension(".vst3") || !bundle.exists()) {
        status("Choose an installed VST3 bundle.", true);
        return;
    }
    const auto generation = cueGeneration;
    const SafePointer<Workspace> safe(this);
    if (!instruments.scan(bundle, [safe, target, generation, replacement](std::vector<PluginDescription> list, String error) {
        if (!safe || safe->cueGeneration != generation)
            return;
        if (error.isNotEmpty()) {
            safe->status(error, true);
            return;
        }
        if (replacement) {
            const auto* previous = effectOn(safe->session(), target, replacement);
            if (!previous)
                return;
            const auto matching = std::ranges::find_if(list, [&](const auto& description) { return samePlugin(description, *previous); });
            if (matching == list.end()) {
                safe->status("Choose the original VST3 effect to restore its saved settings.", true);
                return;
            }
            safe->assignEffect(target, *matching, replacement);
        } else if (list.size() == 1) {
            safe->assignEffect(target, list.front(), 0);
        } else {
            PopupMenu choices;
            for (const auto& description : list)
                choices.addItem(description.name, [safe, target, generation, description] {
                    if (safe && safe->cueGeneration == generation)
                        safe->assignEffect(target, description, 0);
                });
            safe->menu(std::move(choices), safe->timeline.stage);
        }
    }, false)) {
        status("A VST3 scan is already running.", true);
    } else {
        status("Scanning " + bundle.getFileNameWithoutExtension() + "...");
    }
}

void Workspace::assignEffect(const MixTarget& target, const PluginDescription& description, Id replacement)
{
    if (description.pluginFormatName != "VST3" || description.isInstrument)
        return;
    if (replacement && effectEditor && effectEditor->id == replacement)
        closeEffectEditor(true);
    edit(replacement ? "Relink VST3 effect" : "Add VST3 effect", [=](Session& cue) {
        auto* channel = cue.editChannel(target);
        if (!channel || (!replacement && channel->effects.size() >= 16))
            return;
        auto effect = EffectSlot{cue.nextId, description.createXml()->toString().toStdString(),
            description.name.toStdString(), description.fileOrIdentifier.toStdString()};
        if (replacement) {
            if (const auto found = std::ranges::find(channel->effects, replacement, &EffectSlot::id); found != channel->effects.end()) {
                found->descriptor = std::move(effect.descriptor);
                found->path = std::move(effect.path);
                found->name = std::move(effect.name);
            }
        } else {
            effect.id = cue.allocateId();
            channel->effects.push_back(std::move(effect));
        }
    });
    if (replacement && !effects.voice(replacement))
        effects.retry(replacement);
}

void Workspace::effectMenu(MixTarget target, Id id, Component& anchor)
{
    const auto* path = session().channel(target);
    const auto* slot = effectOn(session(), target, id);
    if (!path || !slot)
        return;
    const auto index = static_cast<std::size_t>(slot - path->effects.data());
    const auto generation = cueGeneration;
    const auto move = [this, target, id, generation](int direction) {
        if (cueGeneration != generation)
            return;
        changeChannel(target, "Reorder VST3 effect", [id, direction](MixChannel& channel) {
            const auto item = std::ranges::find(channel.effects, id, &EffectSlot::id);
            if (item == channel.effects.end() || (direction < 0 && item == channel.effects.begin())
                || (direction > 0 && std::next(item) == channel.effects.end()))
                return;
            std::iter_swap(item, std::next(item, direction));
        });
    };
    PopupMenu menuItems;
    menuItems.addItem("Open Editor", effects.voice(id) != nullptr, false, [this, target, id, generation] {
        if (cueGeneration == generation)
            openEffectEditor(target, id);
    });
    menuItems.addItem("Move Up", index > 0, false, [move] { move(-1); });
    menuItems.addItem("Move Down", index + 1 < path->effects.size(), false, [move] { move(1); });
    menuItems.addItem("Locate VST3...", [this, target, id, generation] {
        if (cueGeneration == generation)
            chooseEffect(target, timeline.stage, id);
    });
    menuItems.addItem("Remove", [this, target, id, generation] {
        if (cueGeneration != generation)
            return;
        if (effectEditor && effectEditor->id == id)
            closeEffectEditor(true);
        changeChannel(target, "Remove VST3 effect", [id](MixChannel& channel) {
            std::erase_if(channel.effects, [id](const EffectSlot& item) { return item.id == id; });
        });
    });
    menu(std::move(menuItems), anchor);
}

void Workspace::openEffectEditor(MixTarget target, Id id)
{
    if (effectEditor && effectEditor->id == id) {
        effectEditor->toFront(true);
        return;
    }
    if (!effectOn(session(), target, id))
        return;
    if (auto voice = effects.voice(id)) {
        closeEffectEditor(true);
        AudioProcessorEditor* editor;
        {
            const ScopedLock lock(voice->plugin->getCallbackLock());
            editor = voice->plugin->createEditorIfNeeded();
            if (!editor)
                editor = new GenericAudioProcessorEditor(*voice->plugin);
        }
        const SafePointer<Workspace> safe(this);
        effectEditor = std::make_shared<EffectEditorWindow>(std::move(target), id, std::move(voice), editor,
            [safe] { if (safe) safe->closeEffectEditor(true); });
    } else {
        status(effects.status(id), true);
    }
}

void Workspace::closeEffectEditor(bool saveState)
{
    auto editor = std::move(effectEditor);
    if (!editor || !saveState)
        return;
    const auto target = editor->target;
    const auto id = editor->id;
    const auto* effect = effectOn(session(), target, id);
    if (!effect)
        return;
    auto voice = editor->voice;
    editor.reset();
    MemoryBlock blob;
    {
        const ScopedLock lock(voice->plugin->getCallbackLock());
        voice->plugin->getStateInformation(blob);
    }
    const auto state = blob.getSize() ? blob.toBase64Encoding().toStdString() : std::string{};
    if (effect->state.text() == state)
        return;
    effects.updateSavedState(id, state);
    changeChannel(target, "Save VST3 effect settings", [id, state](MixChannel& channel) {
        if (const auto item = std::ranges::find(channel.effects, id, &EffectSlot::id); item != channel.effects.end())
            item->state = state;
    });
}

} // namespace daw
