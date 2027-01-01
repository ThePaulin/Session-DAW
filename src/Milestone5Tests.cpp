#include "Workspace.h"

#include <algorithm>
#include <iostream>
#include <ranges>

#include <stdexcept>

namespace daw {
using namespace juce;

namespace {
void require(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}

void writeImage(const File& folder, const String& name, const Image& image)
{
    const auto file = folder.getChildFile(name + ".png");
    require(!file.exists() || file.deleteFile(), "replace the previous score capture");
    FileOutputStream stream(file);
    require(stream.openedOk() && PNGImageFormat().writeImageToStream(image, stream), "write score capture");
}

MouseEvent click(Component& component, Point<float> point)
{
    const auto now = Time::getCurrentTime();
    return {Desktop::getInstance().getMainMouseSource(), point, ModifierKeys(ModifierKeys::leftButtonModifier),
            1, 0, 0, 0, 0, &component, &component, now, point, now, 1, false};
}
}

void Workspace::verifyMilestone5(const File& artifacts, [[maybe_unused]] bool nativePrint)
{
    const bool capture = artifacts != File{};
    if (capture)
        require(artifacts.createDirectory().wasOk(), "create score verification artifacts folder");
    auto cue = factoryOrchestra();
    const Id clarinet = cue.tracks[4].id, flute = cue.tracks[1].id;
    cue.score.cueId = "3M12";
    const auto pictureFile = (capture ? artifacts : File::getCurrentWorkingDirectory()).getChildFile("Tidal approach.mov");
    cue.picture = Picture{pictureFile.getFullPathName().toStdString(), {24, 1}, 1200, "01:12:30:00", 0, {}};
    cue.events.push_back({cue.allocateId(), Lane::marker, 0, 120, 4, 4, "Cue In", Frame{0}});
    cue.events.push_back({cue.allocateId(), Lane::marker, 24 * quarter, 120, 4, 4, "Bridge reveal", Frame{288}});
    cue.events.push_back({cue.allocateId(), Lane::meter, 28 * quarter, 120, 3, 4});
    cue.score.text.push_back({cue.allocateId(), 0, 8 * quarter, 0, ScoreTextKind::rehearsal, "A"});
    cue.score.text.push_back({cue.allocateId(), 0, 24 * quarter, 0, ScoreTextKind::rehearsal, "B"});
    cue.score.text.push_back({cue.allocateId(), clarinet, quarter, 0, ScoreTextKind::dynamic, "p"});
    cue.score.text.push_back({cue.allocateId(), clarinet, 4 * quarter, 3 * quarter, ScoreTextKind::crescendo, {}});
    cue.score.text.push_back({cue.allocateId(), cue.tracks[17].id, 4 * quarter, 0, ScoreTextKind::technique, "div."});
    cue.score.rests.push_back({cue.allocateId(), clarinet, 7 * quarter, quarter, 1});
    auto& partFormat = cue.score.editFormat(clarinet);
    partFormat.pageTurns = {24 * quarter};
    partFormat.paper = ScorePaper::a4;
    const auto regionId = cue.allocateId(), firstNote = cue.allocateId();
    Region part{regionId, clarinet, "Clarinet entrance", 0, 40 * quarter};
    part.notes = {{firstNote, quarter, quarter, 60, 88}, {cue.allocateId(), 2 * quarter, quarter, 62, 81, Articulation::staccato},
                  {cue.allocateId(), 3 * quarter, 2 * quarter, 67, 82, Articulation::legato},
                  {cue.allocateId(), 5 * quarter, quarter / 2, 65, 90, Articulation::accent},
                  {cue.allocateId(), 5 * quarter + quarter / 2, quarter / 2, 64, 88},
                  {cue.allocateId(), 6 * quarter, quarter, 62, 89, Articulation::tenuto},
                  {cue.allocateId(), 24 * quarter, 2 * quarter, 64, 91, Articulation::accent, 1, Note::Ornament::fermata},
                  {cue.allocateId(), 27 * quarter, 3 * quarter, 60, 77}};
    cue.regions.push_back(part);
    for (const auto [trackIndex, pitch] : std::array<std::pair<int, int>, 10>{
            {{1, 77}, {2, 70}, {6, 50}, {8, 53}, {9, 60}, {13, 45}, {15, 57}, {17, 72}, {19, 60}, {20, 47}}}) {
        Region region{cue.allocateId(), cue.tracks[static_cast<std::size_t>(trackIndex)].id, "Tidal Study", 0, 40 * quarter};
        for (int bar = 0; bar < 6; ++bar) {
            if ((trackIndex + bar) % 4 == 0)
                continue;
            const auto start = bar * 4 * quarter;
            const auto offset = (trackIndex + bar) % 3;
            region.notes.push_back({cue.allocateId(), start + quarter, quarter * 2, pitch + offset, 78});
            region.notes.push_back({cue.allocateId(), start + 3 * quarter, quarter / 2, pitch + 5, 73, Articulation::staccato});
            region.notes.push_back({cue.allocateId(), start + 3 * quarter + quarter / 2, quarter / 2, pitch + offset, 72});
            if (trackIndex == 15)
                region.notes.push_back({cue.allocateId(), start + quarter, 3 * quarter, pitch - 12, 85, Articulation::sustain, 2});
        }
        cue.regions.push_back(std::move(region));
    }
    cue.selection = {SelectionKind::region, regionId};
    cue.noteSelection = {firstNote};
    cue.sortEvents();
    require(cue.validate().empty(), "valid score fixture");
    replace(std::move(cue), {}, "Tidal Study");
    changeView(Timeline::View::score);
    chooseScorePart(clarinet, true);
    auto& editor = timeline.scorePage;
    require(editor.engraving.displayedPitch(*session().track(clarinet), part.notes.front(), clarinet) == 62,
            "written clarinet D4 represents sounding C4");
    const auto rows = editor.engraving.stavesFor(clarinet, 125);
    require(editor.engraving.pitchAt(rows.front(), editor.engraving.noteY(rows.front(), 60, quarter, clarinet),
                                     quarter, clarinet, 0) == 60, "written pitch entry maps back to sounding pitch");
    createComponentSnapshot(getLocalBounds());
    const auto drawn = editor.hit(ScoreHit::Kind::note, firstNote);
    require(drawn.has_value(), "written clarinet note is painted and selectable");
    editor.mouseDown(click(editor, drawn->bounds.getCentre()));
    require(session().noteSelection == std::vector<Id>{firstNote} && currentTick() == quarter,
            "hitting score notation selects the MIDI event and locates the shared transport");
    keyPressed(KeyPress(KeyPress::upKey, ModifierKeys{}, 0));
    assignArticulation(Articulation::accent);
    require(session().region(regionId)->notes.front().pitch == 61, "score edit updates sounding session pitch");
    require(editor.engraving.displayedPitch(*session().track(clarinet), session().region(regionId)->notes.front(), clarinet) == 63,
            "written part updates after pitch edit");
    changeView(Timeline::View::edit);
    require(session().noteSelection == std::vector<Id>{firstNote} && currentTick() == quarter,
            "Edit retains selected note and playhead");
    require(timeline.notes.region()->notes.front().pitch == 61, "piano roll reads edited sounding pitch");
    undo(false);
    require(timeline.notes.region()->notes.front().articulation == Articulation::sustain, "undo score articulation in Edit");
    undo(true);
    require(timeline.notes.region()->notes.front().articulation == Articulation::accent, "redo articulation in Edit");

    changeView(Timeline::View::score);
    enterScoreNote(flute, 25 * quarter, 74, quarter / 2, 2);
    require(session().selectedTrack() == flute && session().noteSelection.size() == 1,
            "score entry selects the new common note on a different track");
    enterScoreRest(flute, 26 * quarter, quarter, 2);
    require(selectedScoreItem && session().score.rests.size() == 2, "insert and select a written rest");
    removeScoreItem();
    require(session().score.rests.size() == 1, "delete a written rest without deleting the track");
    require(editor.engraving.filmCode(24 * quarter) == "01:12:42:00", "frame-locked score cue has source timecode");
    const auto file = capture ? artifacts.getChildFile("Tidal Study.sessiondaw") : File::createTempFile(".sessiondaw");
    require(saveProject(file), "save the engraved cue");
    const auto savedCue = session();
    require(openProject(file) && session().sameContent(savedCue), "reopen score content, page turns, rests and annotations");
    if (!capture)
        file.deleteFile();

    const auto conductor = scoreDocument(ScoreOutput::conductor, 0);
    const auto clarinetPart = scoreDocument(ScoreOutput::part, clarinet);
    const auto allParts = scoreDocument(ScoreOutput::allParts, 0);
    require(!conductor->pages().empty() && conductor->pages().front().paper == Point<int>(792, 1224)
             && conductor->pages().front().systems.front().staves.size() == session().tracks.size() + 2,
             "portrait tabloid conductor score includes complete roster and grand staffs");
    require(clarinetPart->pages().size() == 2 && clarinetPart->pages().front().paper == Point<int>(595, 842)
             && clarinetPart->pages()[1].systems.front().bars.front().start == 24 * quarter,
             "A4 part respects a forced turn at the picture cue");
    bool grouped = false;
    for (const auto& page : clarinetPart->pages())
        for (const auto& system : page.systems)
            for (const auto& bar : system.bars)
                grouped |= bar.count >= 3;
    require(grouped, "empty part bars collapse into a multimeasure rest before a rehearsal mark");
    std::vector<Id> roster;
    for (const auto& page : allParts->pages())
        if (page.number == 1)
            roster.push_back(page.part);
    require(std::ranges::equal(roster, session().tracks | std::views::transform(&Track::id)),
            "all-parts output follows the exact session roster order");

    const std::array outputs{conductor, clarinetPart, allParts};
    const std::array names{"conductor", "clarinet-part", "all-parts"};
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const auto pdf = capture ? artifacts.getChildFile(String(names[i]) + ".pdf") : File::createTempFile(".pdf");
        const auto result = outputs[i]->writePDF(pdf);
        if (result.failed())
            throw std::runtime_error(result.getErrorMessage().toStdString());
        require(pdf.getSize() > 1024 && pdf.loadFileAsString().startsWith("%PDF-"), "render a readable PDF container in each print mode");
        if (!capture)
            pdf.deleteFile();
       #if JUCE_MAC || JUCE_WINDOWS
        if (nativePrint) {
            const auto printed = capture ? artifacts.getChildFile(String(names[i]) + "-native-print.pdf") : File::createTempFile(".pdf");
            require(!printed.exists() || printed.deleteFile(), "replace the previous print job output");
           #if JUCE_MAC
            const auto result = outputs[i]->verifyMacPrint(printed);
           #else
            const auto result = outputs[i]->verifyWindowsPrint(printed);
           #endif
            if (result.failed())
                throw std::runtime_error(result.getErrorMessage().toStdString());
            // The Windows print spooler can finish writing after EndDoc returns.
            for (int attempt = 0; !printed.existsAsFile() && attempt < 60; ++attempt)
                Thread::sleep(100);
            require(printed.getSize() > 1024 && printed.loadFileAsString().startsWith("%PDF-"), "native printer produced a PDF");
            if (!capture)
                printed.deleteFile();
        }
       #endif
    }

    if (capture) {
        if (pictureFile.existsAsFile()) {
            // Let the same decoder used by the workspace populate the pinned filmstrip.
            for (int attempt = 0; attempt < 20; ++attempt)
                MessageManager::getInstance()->runDispatchLoopUntil(25);
        }
        chooseScorePart(0, false);
        chooseSelection({SelectionKind::region, regionId});
        chooseNotes({firstNote});
        seek(0, true);
        timeline.zoom(0.61);
        for (const auto width : {1280, 960}) {
            setSize(width, width == 960 ? 650 : 800);
            const auto suffix = width == 960 ? "minimum" : "normal";
            writeImage(artifacts, String("score-") + suffix, createComponentSnapshot(getLocalBounds()));
            editScoreLayout = true;
            buildInspector();
            writeImage(artifacts, String("score-layout-") + suffix, createComponentSnapshot(getLocalBounds()));
            editScoreLayout = false;
            chooseScorePart(clarinet, false);
            createComponentSnapshot(getLocalBounds());
            if (const auto written = editor.hit(ScoreHit::Kind::note, firstNote))
                editor.mouseDown(click(editor, written->bounds.getCentre()));
            writeImage(artifacts, String("part-edit-") + suffix, createComponentSnapshot(getLocalBounds()));
            chooseScorePart(0, false);
        }
        ScorePreview preview(clarinetPart, *this);
        writeImage(artifacts, "part-preview", preview.capturePage());
        for (std::size_t i = 0; i < outputs.size(); ++i)
            writeImage(artifacts, String(names[i]) + "-page-1", outputs[i]->render(0, 1.35f));
        writeImage(artifacts, "clarinet-page-2", clarinetPart->render(1, 1.35f));
        writeImage(artifacts, "all-parts-last-page", allParts->render(allParts->pages().size() - 1, 1.35f));
    }
    std::cout << "Milestone 5: " << conductor->pages().size() << " conductor pages, " << clarinetPart->pages().size()
              << " clarinet pages, " << allParts->pages().size() << " pages across " << roster.size() << " parts.\n";
}

} // namespace daw

int runMilestone5Tests(const juce::File& artifacts, bool nativePrint)
{
    try {
        const auto appData = juce::File::createTempFile("-score-data");
        daw::Workspace workspace(appData, false);
        workspace.verifyMilestone5(artifacts, nativePrint);
        if (appData.exists())
            appData.deleteRecursively();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
