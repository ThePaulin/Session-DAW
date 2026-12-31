#include "Workspace.h"
#include "SyncEditor.h"

#include <algorithm>
#include <cmath>

namespace daw {
using namespace juce;

void Workspace::importPicture(bool relink)
{
    chooseFile(relink ? "Relink Picture" : "Import Picture", {}, "*.mov;*.mp4",
               FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
               [this, relink](const File& file) { inspectPicture(file, relink); });
}

void Workspace::inspectPicture(const File& file, bool relink)
{
    const auto request = ++importRequest;
    const SafePointer<Workspace> safe(this);
    status("Checking frame timestamps in " + file.getFileName() + "...");
    picturePreview.inspect(file, [safe, request, relink](Result result, std::shared_ptr<const PictureSource> source) {
        if (!safe || safe->importRequest != request)
            return;
        if (result.failed()) {
            safe->status(result.getErrorMessage(), true);
            if (!safe->pictureSource && safe->session().picture) {
                safe->requestedPicture.clear();
                safe->refreshPictureSource();
            }
            return;
        }
        auto picture = source->picture;
        const auto& old = safe->session().picture;
        if (old) {
            const auto greatest = std::ranges::max_element(safe->session().events, {}, [](const auto& event) {
                return event.frame.value_or(-1);
            });
            if (greatest != safe->session().events.end() && greatest->frame.value_or(-1) >= picture.frames) {
                safe->status("The new picture ends before a frame-locked marker. Move the marker before replacing picture.", true);
                return;
            }
            if (relink && (picture.rate != old->rate || picture.frames != old->frames)) {
                safe->status("Relink needs the original frame rate and frame count. Use Replace Picture for new timing.", true);
                return;
            }
            picture.offset = old->offset;
            if (old->loop && old->loop->out <= picture.frames)
                picture.loop = old->loop;
            if (relink)
                picture.startTimecode = old->startTimecode;
        }
        const auto previousSource = safe->pictureSource;
        const auto previousRequest = safe->requestedPicture;
        safe->pictureSource = source;
        safe->requestedPicture = picture.path;
        ++safe->pictureRequest;
        safe->picturePreview.setSource(source);
        if (safe->edit(relink ? "Relink picture" : old ? "Replace picture" : "Import picture", [&](Session& cue) {
                cue.picture = picture;
                cue.selection = {SelectionKind::picture, 0};
            })) {
            safe->displayPosition(safe->transport.update(safe->clock.read()), false, true);
            safe->status("Picture ready: " + File(asText(picture.path)).getFileName());
        } else {
            safe->pictureSource = previousSource;
            safe->requestedPicture = previousRequest;
            safe->picturePreview.setSource(previousSource);
            safe->displayPosition(safe->transport.update(safe->clock.read()), false, true);
        }
    });
}

void Workspace::refreshPictureSource()
{
    const auto& clip = session().picture;
    const auto path = clip ? clip->path : std::string{};
    if (path == requestedPicture)
        return;
    requestedPicture = path;
    const auto request = ++pictureRequest;
    pictureSource.reset();
    picturePreview.setSource({});
    picturePreview.showFrame({}, false, true);
    requestedFrame.reset();
    picturePreview.setMessage("Import a picture to start.");
    if (!clip)
        return;

    const Resource link{0, 0, ResourceKind::media, "Picture", {}, clip->path, {}};
    const auto file = localResourceFile(link);
    if (!file.existsAsFile()) {
        picturePreview.setMessage("Picture file is missing. Select the Video track to relink it.");
        return;
    }
    picturePreview.setMessage("Checking picture...");
    const SafePointer<Workspace> safe(this);
    picturePreview.inspect(file, [safe, request](Result result, std::shared_ptr<const PictureSource> source) {
        if (!safe || safe->pictureRequest != request || !safe->session().picture)
            return;
        if (result.failed()) {
            safe->picturePreview.setMessage(result.getErrorMessage());
        } else if (source->picture.rate != safe->session().picture->rate
                   || source->picture.frames != safe->session().picture->frames) {
            safe->picturePreview.setMessage("Picture timing changed on disk. Relink or replace the clip.");
        } else {
            safe->pictureSource = source;
            safe->picturePreview.setSource(source);
            safe->displayPosition(safe->transport.update(safe->clock.read()), false, true);
        }
    });
}

void Workspace::removePicture()
{
    if (!session().picture)
        return;
    edit("Remove picture", [this](Session& cue) {
        for (auto& event : cue.events)
            if (event.frame) {
                event.tick = std::min(endOfTimeline - 1, eventTick(event, session(), timing));
                event.frame.reset();
            }
        cue.picture.reset();
    });
    status("Removed picture. Frame markers now follow musical beats.");
}

void Workspace::seekFrame(Frame frame)
{
    if (!session().picture || frame < 0 || frame >= session().picture->frames)
        return;
    const auto seconds = session().picture->secondsAt(frame);
    if (seconds < 0 || seconds > timing.secondsAt(endOfTimeline)) {
        status("That source frame is outside the cue. Adjust picture placement to reveal it.", true);
        return;
    }
    seekSeconds(seconds, true);
}

void Workspace::stepPicture(int direction)
{
    if (transport.isPlaying() || startDeadline != 0.0)
        playPause();
    if (const auto& clip = session().picture) {
        const auto seconds = transport.update(clock.read());
        const auto first = std::max<Frame>(0, -clip->offset);
        const auto last = std::min(clip->frames - 1, static_cast<Frame>(std::floor(clip->frameAt(timing.secondsAt(endOfTimeline)))));
        if (last >= first) {
            const auto current = static_cast<Frame>(std::floor(clip->frameAt(seconds) + 1.0e-8));
            seekFrame(std::clamp(current + direction, first, last));
        }
    }
}

void Workspace::scrubPicture(Tick tick)
{
    const auto elapsed = timing.secondsAt(tick);
    if (session().picture)
        if (const auto frame = session().picture->displayedFrame(elapsed)) {
            seekSeconds(session().picture->secondsAt(*frame));
            return;
        }
    seekSeconds(elapsed);
}

void Workspace::locatePicture()
{
    if (!session().picture)
        return;
    auto* prompt = new AlertWindow("Locate Picture", "Enter a source timecode from the current clip.",
                                  MessageBoxIconType::NoIcon, this);
    prompt->setLookAndFeel(&getLookAndFeel());
    prompt->addTextEditor("timecode", requestedFrame ? asText(session().picture->timecodeAt(*requestedFrame))
                                                   : asText(session().picture->startTimecode), "Source timecode");
    prompt->addButton("Go", 1, KeyPress(KeyPress::returnKey));
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, prompt](int option) {
        if (!safe || option != 1 || !safe->session().picture)
            return;
        const auto frame = safe->session().picture->sourceFrame(prompt->getTextEditorContents("timecode").trim().toStdString());
        if (frame)
            safe->seekFrame(*frame);
        else
            safe->status("Enter a source timecode within the picture.", true);
    }), true);
}

void Workspace::addPictureMarker()
{
    const auto& clip = session().picture;
    const auto frame = clip ? clip->displayedFrame(transport.update(clock.read())) : std::nullopt;
    if (!frame) {
        status("Locate a frame in the picture before adding a frame-locked marker.", true);
        return;
    }
    edit("Add frame-locked marker", [frame](Session& cue) {
        const auto id = cue.allocateId();
        cue.events.push_back({id, Lane::marker, 0, 120, 4, 4, "Picture Hit", frame});
        cue.selection = {SelectionKind::conductor, id};
    });
}

void Workspace::showSync()
{
    if (!session().picture)
        return;
    if (syncWindow) {
        syncWindow->toFront(true);
        return;
    }
    const SafePointer<Workspace> safe(this);
    DialogWindow::LaunchOptions window;
    window.dialogTitle = "Sync Point Calculator";
    window.dialogBackgroundColour = ui::panel;
    window.componentToCentreAround = this;
    window.useNativeTitleBar = true;
    window.resizable = false;
    auto editor = std::make_unique<SyncEditor>(snapshot(), [safe](const Session& original, const SyncProposal& proposal) {
        return safe && safe->session().picture == original.picture && safe->session().events == original.events
            && safe->session().nextId == original.nextId
            && safe->edit("Apply sync-point proposal", [&](Session& cue) { applySync(cue, proposal); });
    });
    editor->setLookAndFeel(&getLookAndFeel());
    window.content.setOwned(editor.release());
    syncWindow = window.launchAsync();
}

} // namespace daw
