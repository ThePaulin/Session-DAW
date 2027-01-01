#include "Workspace.h"

#include <algorithm>
#include <array>

namespace daw {
using namespace juce;

namespace {
constexpr std::array<std::string_view, 6> markingNames{
    "Annotation", "Rehearsal Mark", "Dynamic", "Playing Technique", "Crescendo", "Diminuendo"};
const StringArray dynamics{"ppp", "pp", "p", "mp", "mf", "f", "ff", "fff", "sfz"};
const StringArray techniques{"arco", "pizz.", "legato", "con sordino", "senza sordino", "sul ponticello",
                             "sul tasto", "div.", "non div."};

bool overlaps(Tick start, Tick end, Tick otherStart, Tick otherEnd)
{
    return start < otherEnd && otherStart < end;
}
}

void Workspace::chooseScorePart(Id part, bool selectTrack)
{
    timeline.setScorePart(part);
    if (part && selectTrack && session().selectedTrack() != part)
        chooseSelection({SelectionKind::track, part});
    else
        refresh();
}

void Workspace::scoreEditSelected(const std::string& label, const std::function<void(Note&)>& change)
{
    if (session().selection.kind != SelectionKind::region || session().noteSelection.empty())
        return;
    const auto regionId = session().selection.id;
    edit(label, [regionId, &change](Session& cue) {
        const auto region = std::ranges::find(cue.regions, regionId, &Region::id);
        if (region == cue.regions.end())
            return;
        for (auto& note : region->notes)
            if (std::ranges::find(cue.noteSelection, note.id) != cue.noteSelection.end()) {
                change(note);
                note.length = std::clamp<Tick>(note.length, 1, endOfTimeline - region->start - note.start);
                region->length = std::max(region->length, note.start + note.length);
            }
    });
}

void Workspace::enterScoreNote(Id track, Tick tick, int pitch, Tick length, int voice)
{
    if (!session().track(track) || tick >= endOfTimeline)
        return;
    length = std::min(length, endOfTimeline - tick);
    const auto first = timing.barStart(tick);
    const auto last = std::min(endOfTimeline, timing.nextBar(tick));
    if (edit("Enter score note", [=](Session& cue) {
        const auto selected = cue.selection.kind == SelectionKind::region ? cue.selection.id : 0;
        auto contains = [&](const Region& region) {
            return region.track == track && tick >= region.start && tick < region.start + region.length;
        };
        auto region = std::ranges::find_if(cue.regions, [&](const Region& item) { return item.id == selected && contains(item); });
        if (region == cue.regions.end())
            region = std::ranges::find_if(cue.regions, contains);
        if (region == cue.regions.end()) {
            const auto id = cue.allocateId();
            cue.regions.push_back({id, track, "Score", first, std::max(last, tick + length) - first});
            region = std::prev(cue.regions.end());
        }
        const auto existing = std::ranges::find_if(region->notes, [&](const Note& note) {
            return note.start == tick - region->start && note.pitch == pitch && note.voice == voice;
        });
        auto noteId = existing != region->notes.end() ? existing->id : cue.allocateId();
        if (existing != region->notes.end())
            existing->length = length;
        else
            region->notes.push_back({noteId, tick - region->start, length, pitch, 90, Articulation::sustain, voice});
        region->length = std::max(region->length, tick - region->start + length);
        // Replace explicit silence only where the new event occupies the same voice.
        std::vector<WrittenRest> tails;
        for (auto& rest : cue.score.rests) {
            if (rest.track != track || rest.voice != voice || !overlaps(tick, tick + length, rest.tick, rest.tick + rest.length))
                continue;
            const auto restEnd = rest.tick + rest.length;
            if (restEnd > tick + length) {
                const auto id = rest.tick < tick ? cue.allocateId() : rest.id;
                tails.push_back({id, rest.track, tick + length, restEnd - tick - length, voice});
            }
            rest.length = std::max<Tick>(0, tick - rest.tick);
        }
        std::erase_if(cue.score.rests, [](const WrittenRest& rest) { return rest.length == 0; });
        cue.score.rests.insert(cue.score.rests.end(), tails.begin(), tails.end());
        cue.selection = {SelectionKind::region, region->id};
        cue.noteSelection = {noteId};
    })) {
        selectedScoreItem.reset();
        timeline.scorePage.focusItem(0);
        buildInspector();
        seek(tick);
    }
}

void Workspace::enterScoreRest(Id track, Tick tick, Tick length, int voice)
{
    if (!session().track(track) || tick >= endOfTimeline)
        return;
    length = std::min(length, endOfTimeline - tick);
    for (const auto& region : session().regions)
        if (region.track == track && std::ranges::any_of(region.notes, [&](const Note& note) {
                const auto start = region.start + note.start;
                return note.voice == voice && overlaps(tick, tick + length, start, start + note.length);
            })) {
            status("Choose an empty span or another voice for the rest.", true);
            return;
        }
    const auto existing = std::ranges::find_if(session().score.rests, [&](const WrittenRest& rest) {
        return rest.track == track && rest.voice == voice && rest.tick == tick;
    });
    const auto id = existing == session().score.rests.end() ? session().nextId : existing->id;
    if (std::ranges::any_of(session().score.rests, [&](const WrittenRest& rest) {
        return rest.id != id && rest.track == track && rest.voice == voice
            && overlaps(tick, tick + length, rest.tick, rest.tick + rest.length);
    })) {
        status("This span overlaps another written rest in the same voice.", true);
        return;
    }
    Id applied{};
    if (edit("Enter written rest", [&](Session& cue) {
        const auto rest = std::ranges::find(cue.score.rests, id, &WrittenRest::id);
        if (rest == cue.score.rests.end()) {
            applied = cue.allocateId();
            cue.score.rests.push_back({applied, track, tick, length, voice});
        } else {
            rest->length = length;
            applied = rest->id;
        }
        cue.selection = {SelectionKind::track, track};
    })) {
        selectScoreItem({ScoreHit::Kind::rest, applied, 0, track, tick, {}}, false);
    }
}

void Workspace::selectScoreItem(const ScoreHit& item, bool additive)
{
    if (item.kind == ScoreHit::Kind::note) {
        const Selection region{SelectionKind::region, item.region};
        auto notes = additive && session().selection == region ? session().noteSelection : std::vector<Id>{};
        if (std::ranges::find(notes, item.id) != notes.end())
            std::erase(notes, item.id);
        else
            notes.push_back(item.id);
        chooseSelection(region);
        chooseNotes(std::move(notes));
    } else {
        chooseSelection(item.track ? Selection{SelectionKind::track, item.track} : Selection{});
        selectedScoreItem = item;
        timeline.scorePage.focusItem(item.id);
        buildInspector();
    }
    seek(item.tick);
}

void Workspace::removeScoreItem()
{
    if (selectedScoreItem) {
        const auto picked = *selectedScoreItem;
        selectedScoreItem.reset();
        timeline.scorePage.focusItem(0);
        if (picked.kind == ScoreHit::Kind::rest) {
            edit("Delete written rest", [picked](Session& cue) {
                std::erase_if(cue.score.rests, [picked](const WrittenRest& rest) { return rest.id == picked.id; });
            });
        } else {
            edit("Delete score marking", [picked](Session& cue) {
                std::erase_if(cue.score.text, [picked](const ScoreText& mark) { return mark.id == picked.id; });
            });
        }
    } else if (session().selection.kind == SelectionKind::region && !session().noteSelection.empty()) {
        const auto regionId = session().selection.id;
        edit("Delete score notes", [regionId](Session& cue) {
            auto& region = *std::ranges::find(cue.regions, regionId, &Region::id);
            std::erase_if(region.notes, [&](const Note& note) {
                return std::ranges::find(cue.noteSelection, note.id) != cue.noteSelection.end();
            });
        });
    }
    timeline.scorePage.hideActions();
}

void Workspace::scoreAction(int tool, Component& anchor)
{
    auto& score = timeline.scorePage;
    if (tool >= scoreDurationBase && tool < scoreDurationBase + static_cast<int>(scoreDurations.size())) {
        score.duration = scoreDurations[static_cast<std::size_t>(tool - scoreDurationBase)];
        status("Entry duration " + asText(std::string(scoreDurationNames[static_cast<std::size_t>(tool - scoreDurationBase)])));
        return;
    }
    if (tool >= scoreArticulationBase && tool < scoreArticulationBase + static_cast<int>(Articulation::count)) {
        if (session().noteSelection.empty())
            status("Select one or more notes to assign an articulation.", true);
        else
            assignArticulation(static_cast<Articulation>(tool - scoreArticulationBase));
        return;
    }

    PopupMenu menuItems;
    switch (tool) {
        case scoreSelect:
        case scoreNote:
        case scoreRest:
            score.tool = static_cast<ScoreLayout::Tool>(tool - scoreSelect);
            score.hideActions();
            return;
        case scoreAccidental:
            for (const auto& [name, alter] : std::array<std::pair<const char*, int>, 3>{
                    {{"Lower a semitone", -1}, {"Use key signature", 0}, {"Raise a semitone", 1}}})
                menuItems.addItem(name, true, score.accidental == alter, [this, alter] { timeline.scorePage.accidental = alter; });
            break;
        case scoreVoice:
            for (int voice : {1, 2})
                menuItems.addItem("Voice " + String(voice), true, score.voice == voice, [this, voice] {
                    timeline.scorePage.voice = voice;
                    scoreEditSelected("Edit notation voice", [voice](Note& note) { note.voice = voice; });
                });
            break;
        case scorePart:
            menuItems.addItem("Full Score", true, score.part() == 0, [this] { chooseScorePart(0, false); });
            for (const auto& track : session().tracks)
                menuItems.addItem(asText(track.name), true, score.part() == track.id,
                                  [this, id = track.id] { chooseScorePart(id, true); });
            break;
        case scoreDuration:
            for (std::size_t i = 0; i < scoreDurations.size(); ++i)
                menuItems.addItem(asText(std::string(scoreDurationNames[i])), [this, ticks = scoreDurations[i]] {
                    scoreEditSelected("Edit score note duration", [ticks](Note& note) { note.length = ticks; });
                });
            break;
        case scoreArticulation:
            if (session().noteSelection.empty())
                status("Select one or more notes to assign an articulation.", true);
            else
                showArticulations(&anchor);
            return;
        case scoreOrnament: {
            if (session().noteSelection.empty()) {
                status("Select one or more notes to add an ornament.", true);
                return;
            }
            const StringArray names{"None", "Fermata", "Trill", "Turn"};
            for (int index = 0; index < names.size(); ++index)
                menuItems.addItem(names[index], [this, ornament = static_cast<Note::Ornament>(index)] {
                    scoreEditSelected("Edit notation ornament", [ornament](Note& note) { note.ornament = ornament; });
                });
            break;
        }
        case scoreDynamics:
        case scoreTechnique: {
            const auto kind = tool == scoreDynamics ? ScoreTextKind::dynamic : ScoreTextKind::technique;
            for (const auto& name : tool == scoreDynamics ? dynamics : techniques)
                menuItems.addItem(name, [this, kind, name] { editScoreText(kind, {}, name); });
            break;
        }
        case scoreHairpin:
            menuItems.addItem("Crescendo...", [this] { editScoreText(ScoreTextKind::crescendo); });
            menuItems.addItem("Diminuendo...", [this] { editScoreText(ScoreTextKind::diminuendo); });
            break;
        case scoreText: editScoreText(ScoreTextKind::text); return;
        case scoreRehearsal: editScoreText(ScoreTextKind::rehearsal); return;
        case scoreClef: {
            const auto* track = session().track(session().selectedTrack());
            if (!track) {
                status("Select an instrument to change the clef.", true);
                return;
            }
            for (const auto* clef : {"Treble", "Bass", "Alto", "Tenor", "Percussion", "Grand Staff"})
                menuItems.addItem(clef, true, track->clef == clef, [this, id = track->id, clef] {
                    edit("Change staff clef", [id, clef](Session& cue) {
                        const auto item = std::ranges::find(cue.tracks, id, &Track::id);
                        if (item != cue.tracks.end())
                            item->clef = clef;
                    });
                });
            break;
        }
        case scoreKey: addEvent(Lane::key, timing.barStart(currentTick())); return;
        case scoreMeter: addEvent(Lane::meter, timing.barStart(currentTick())); return;
        default: return;
    }
    menu(std::move(menuItems), anchor);
}

void Workspace::editScoreText(ScoreTextKind kind, std::optional<ScoreText> previous, String preset)
{
    ScoreText marking = previous.value_or(ScoreText{0, session().selectedTrack(), currentTick(), 0, kind});
    if (kind == ScoreTextKind::rehearsal)
        marking.track = 0;
    if (!previous)
        marking.text = preset.toStdString();
    const bool hairpin = isHairpin(kind);
    const auto title = String(previous ? "Edit " : "Add ") + asText(std::string(markingNames[static_cast<int>(kind)]));
    auto* prompt = new AlertWindow(title, {}, MessageBoxIconType::NoIcon, this);
    prompt->setLookAndFeel(&getLookAndFeel());
    if (!hairpin)
        prompt->addTextEditor("text", asText(marking.text), "Text");
    prompt->addTextEditor("start", ui::positionLabel(timing, marking.tick), "Position (bar.beat+ticks)");
    if (hairpin)
        prompt->addTextEditor("end", ui::positionLabel(timing, std::min(endOfTimeline,
            marking.tick + (marking.length > 0 ? marking.length : quarter))), "End position");
    std::vector<Id> scope{0};
    StringArray names{"All staves"};
    for (const auto& track : session().tracks) {
        scope.push_back(track.id);
        names.add(asText(track.name));
    }
    if (kind != ScoreTextKind::rehearsal)
        prompt->addComboBox("staff", names, "Applies to");
    if (auto* box = prompt->getComboBoxComponent("staff"))
        box->setSelectedItemIndex(static_cast<int>(std::ranges::find(scope, marking.track) - scope.begin()), dontSendNotification);
    prompt->addButton(previous ? "Apply" : "Add", 1, KeyPress(KeyPress::returnKey));
    prompt->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
    const SafePointer<Workspace> safe(this);
    prompt->enterModalState(true, ModalCallbackFunction::create([safe, prompt, scope, marking, hairpin, title](int result) mutable {
        if (!safe || result != 1)
            return;
        const auto at = ui::parsePosition(safe->timing, prompt->getTextEditorContents("start"));
        const auto to = hairpin ? ui::parsePosition(safe->timing, prompt->getTextEditorContents("end")) : at;
        const auto text = prompt->getTextEditorContents("text").trim();
        if (!at || !to || *at >= endOfTimeline || (hairpin ? *to <= *at : text.isEmpty())) {
            safe->status("Enter a valid position and " + String(hairpin ? "a later end position." : "marking text."), true);
            return;
        }
        marking.tick = *at;
        marking.length = *to - *at;
        marking.text = text.toStdString();
        if (const auto* box = prompt->getComboBoxComponent("staff"))
            if (box->getSelectedItemIndex() >= 0)
                marking.track = scope[static_cast<std::size_t>(box->getSelectedItemIndex())];
        if (safe->edit(title.toStdString(), [&](Session& cue) {
            const auto item = std::ranges::find(cue.score.text, marking.id, &ScoreText::id);
            if (item != cue.score.text.end())
                *item = marking;
            else {
                marking.id = cue.allocateId();
                cue.score.text.push_back(marking);
            }
        }))
            safe->selectScoreItem({ScoreHit::Kind::text, marking.id, 0, marking.track, marking.tick, {}}, false);
    }), true);
}

std::shared_ptr<const ScoreDocument> Workspace::scoreDocument(ScoreOutput mode, Id part) const
{
    return std::make_shared<ScoreDocument>(session(), cueName, mode, part);
}

void Workspace::printScore(const ScoreDocument& document, Component& anchor)
{
    const auto result = document.print(anchor);
    if (result.failed())
        AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon, "Print Score", result.getErrorMessage(), {}, &anchor);
}

void Workspace::showScorePrint(Component& anchor)
{
    const auto part = timeline.scorePage.part() ? timeline.scorePage.part() : session().selectedTrack();
    PopupMenu popup;
    auto add = [&](String label, ScoreOutput mode, Id track) {
        const auto enabled = mode == ScoreOutput::conductor || (mode == ScoreOutput::part ? session().track(track) != nullptr
                                                                                         : !session().tracks.empty());
        PopupMenu options;
        options.addItem("Preview...", [this, mode, track] { showScorePreview(mode, track); });
        options.addItem("Print...", [this, mode, track] { printScore(*scoreDocument(mode, track), *this); });
        popup.addSubMenu(std::move(label), options, enabled);
    };
    add("Conductor Score", ScoreOutput::conductor, 0);
    const auto* selected = session().track(part);
    add(selected ? asText(selected->name) + " Part" : String("Selected Part"), ScoreOutput::part, part);
    add("All Individual Parts", ScoreOutput::allParts, 0);
    menu(std::move(popup), anchor);
}

void Workspace::showScorePreview(ScoreOutput mode, Id part)
{
    const auto document = scoreDocument(mode, part);
    if (document->pages().empty()) {
        status("Select an instrument part to preview.", true);
        return;
    }
    scorePreview = std::make_unique<ScorePreview>(document, *this);
    scorePreview->locate = [this](Id staff, Tick tick) {
        scorePreview->setVisible(false);
        changeView(Timeline::View::score);
        chooseScorePart(staff, true);
        seek(tick, true);
        grabKeyboardFocus();
    };
    scorePreview->print = [this](const ScoreDocument& score) { printScore(score, *scorePreview); };
    scorePreview->savePDF = [this, document, part] {
        const auto name = document->title + (part && session().track(part) ? " - " + asText(session().track(part)->name) : String{});
        const auto folder = projectFile != File{} ? projectFile.getParentDirectory() : File::getSpecialLocation(File::userDocumentsDirectory);
        chooseSaveFile("Save Score PDF", folder.getChildFile(File::createLegalFileName(name) + ".pdf"), "pdf",
                       [this, document](const File& file) { report(document->writePDF(file), "Saved " + file.getFileName()); });
    };
    scorePreview->setVisible(true);
    scorePreview->toFront(true);
}

} // namespace daw
