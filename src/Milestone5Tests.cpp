#include "Workspace.h"
#include "ScoreProofTests.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <ranges>
#include <tuple>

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

bool samePixels(const Image& first, const Image& second)
{
    if (first.getBounds() != second.getBounds() || first.getFormat() != second.getFormat())
        return false;
    const Image::BitmapData a(first, Image::BitmapData::readOnly), b(second, Image::BitmapData::readOnly);
    const auto rowBytes = static_cast<std::size_t>(a.width * a.pixelStride);
    for (int row = 0; row < a.height; ++row)
        if (std::memcmp(a.getLinePointer(row), b.getLinePointer(row), rowBytes) != 0)
            return false;
    return true;
}

void verifyStemInk()
{
    auto cue = factoryOrchestra();
    const auto track = cue.tracks[1].id;
    Region line{cue.allocateId(), track, "Stem proof", 0, 4 * quarter};
    line.notes = {{cue.allocateId(), 0, 2 * quarter, 62, 90},
                  {cue.allocateId(), 2 * quarter, quarter / 2, 62, 90},
                  {cue.allocateId(), 5 * quarter / 2, quarter / 2, 79, 90},
                  {cue.allocateId(), 3 * quarter, quarter / 2, 79, 90}};
    cue.regions.push_back(line);
    const TimeMap time(cue);
    const ScoreEngraving engraving(cue, time);
    constexpr float scale = 8;
    const auto position = [](Tick tick) { return 92.0f + 50.0f * static_cast<float>(tick) / quarter; };
    auto staves = engraving.stavesFor(track, 105);
    ScoreSystem system{engraving.barsBetween(0, 4 * quarter), staves, 92, 292, 4, 145, position, false, true,
                       [position](Tick tick) { return position(tick) + 8; }};
    Image ink(Image::RGB, 304 * scale, 148 * scale, true);
    {
        Graphics graphics(ink);
        graphics.fillAll(Colours::white);
        graphics.addTransform(AffineTransform::scale(scale));
        engraving.drawSystem(graphics, system, track);
    }
    const Image::BitmapData pixels(ink, Image::BitmapData::readOnly);
    const auto dark = [&](int x, int y) { return pixels.getPixelColour(x, y).getRed() < 160; };
    for (std::size_t i = 0; i < line.notes.size(); ++i) {
        const auto& note = line.notes[i];
        const auto x = system.notePosition(note.start);
        const auto y = engraving.noteY(staves.front(), note.pitch, note.start, track);
        const bool up = i < 3;
        const Rectangle<float> proofArea(x - 3, y - 1.75f, 6, 3.5f);
        const auto crop = proofArea * scale;
        const auto bounds = crop.getSmallestIntegerContainer();
        const Point<int> seed{roundToInt((x + (up ? 2.1f : -2.1f)) * scale),
                              roundToInt((y + (up ? -1.35f : 1.35f)) * scale)};
        require(dark(seed.x, seed.y), "a rendered stem reaches the notehead anchor");
        std::vector<Point<int>> path{seed};
        std::vector<bool> visited(static_cast<std::size_t>(bounds.getWidth() * bounds.getHeight()));
        bool reachedHead = false;
        while (!path.empty()) {
            const auto at = path.back();
            path.pop_back();
            if (!bounds.contains(at))
                continue;
            const auto index = static_cast<std::size_t>((at.y - bounds.getY()) * bounds.getWidth() + at.x - bounds.getX());
            if (visited[index] || !dark(at.x, at.y))
                continue;
            visited[index] = true;
            if (up ? at.x < x * scale - 5 : at.x > x * scale + 5) {
                reachedHead = true;
                break;
            }
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    path.push_back(at.translated(dx, dy));
        }
        require(reachedHead, "half, beamed, and flagged noteheads join their stems without a gap");
    }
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
    verifyStemInk();
    verifyDenseProof(artifacts);
    const bool capture = artifacts != File{};
    if (capture)
        require(artifacts.createDirectory().wasOk(), "create score verification artifacts folder");
    auto cue = factoryOrchestra();
    const Id clarinet = cue.tracks[4].id, flute = cue.tracks[1].id;
    cue.score.cueId = "3M12";
    cue.score.credit = "Session DAW / Synthetic verification cue";
    cue.score.edition = "Proof v4 / 01 Jan 2027";
    cue.score.conductor.barsPerSystem = 7;
    cue.score.conductor.pageTurns = {16 * quarter};
    for (const auto& [index, name, shortName] : std::array<std::tuple<std::size_t, const char*, const char*>, 7>{{
            {1, "Flute 1", "Fl. 1"}, {2, "Oboe 1", "Ob. 1"}, {4, "Clarinet 1 in B♭", "Cl. 1"},
            {6, "Bassoon 1", "Bsn. 1"}, {8, "Horn 1 in F", "Hn. 1"},
            {9, "Trumpet 1 in B♭", "Tpt. 1"}, {10, "Trombone 1", "Tbn. 1"}}}) {
        cue.tracks[index].name = name;
        cue.tracks[index].shortName = shortName;
    }
    for (const auto& track : cue.tracks)
        cue.score.editFormat(track.id).paper = ScorePaper::orchestraPart;
    const auto pictureFile = (capture ? artifacts : File::getCurrentWorkingDirectory()).getChildFile("Tidal approach.mov");
    cue.picture = Picture{pictureFile.getFullPathName().toStdString(), {24, 1}, 1200, "01:12:30:00", 0, {}};
    cue.events.push_back({cue.allocateId(), Lane::marker, 0, 120, 4, 4, "Cue In", Frame{0}});
    cue.events.push_back({cue.allocateId(), Lane::marker, 24 * quarter, 120, 4, 4, "Bridge reveal", Frame{288}});
    cue.events.push_back({cue.allocateId(), Lane::meter, 28 * quarter, 120, 3, 4});
    cue.score.text.push_back({cue.allocateId(), 0, 8 * quarter, 0, ScoreTextKind::rehearsal, "A"});
    cue.score.text.push_back({cue.allocateId(), 0, 24 * quarter, 0, ScoreTextKind::rehearsal, "B"});
    cue.score.text.push_back({cue.allocateId(), clarinet, quarter, 0, ScoreTextKind::dynamic, "p"});
    cue.score.text.push_back({cue.allocateId(), clarinet, 4 * quarter, 3 * quarter, ScoreTextKind::crescendo, {}});
    cue.score.text.push_back({cue.allocateId(), clarinet, 25 * quarter, 0, ScoreTextKind::text,
                              "Fermata in tempo (no extra time)"});
    cue.score.rests.push_back({cue.allocateId(), clarinet, 7 * quarter, quarter, 1});
    auto& partFormat = cue.score.editFormat(clarinet);
    partFormat.systemBreaks = {24 * quarter};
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
        cue.score.text.push_back({cue.allocateId(), region.track, region.notes.front().start, 0,
                                  ScoreTextKind::dynamic, "mp"});
        if (trackIndex == 13)
            cue.score.text.push_back({cue.allocateId(), region.track, 0, 0, ScoreTextKind::text,
                                      "Tuning: A2, B♭2, B2, D3"});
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

    seek(24 * quarter, true);
    timeline.zoom(1.2);
    for (const auto view : {Timeline::View::score, Timeline::View::space, Timeline::View::arrange, Timeline::View::edit}) {
        changeView(view);
        require(currentTick() == 24 * quarter && timeline.playheadX() == timeline.xFor(24 * quarter)
                 && session().noteSelection == std::vector<Id>{firstNote},
                "the moved playhead and selected note carry across all four views after zooming");
    }
    timeline.zoom(1.0 / 1.2);

    changeView(Timeline::View::score);
    enterScoreNote(flute, 25 * quarter, 74, quarter / 2, 2);
    require(session().selectedTrack() == flute && session().noteSelection.size() == 1,
            "score entry selects the new common note on a different track");
    const auto fluteRegion = session().selection.id, fluteEntrance = session().noteSelection.front();
    enterScoreRest(flute, 26 * quarter, quarter, 2);
    require(selectedScoreItem && session().score.rests.size() == 2, "insert and select a written rest");
    removeScoreItem();
    require(session().score.rests.size() == 1, "delete a written rest without deleting the track");
    require(edit("Assign the test flute entrance to Flute 1", [&](Session& source) {
        auto& line = *std::ranges::find(source.regions, fluteRegion, &Region::id);
        const auto entrance = std::ranges::find(line.notes, fluteEntrance, &Note::id);
        entrance->voice = 1;
    }), "prepare a single-player flute proof after testing voice-two entry");
    require(editor.engraving.filmCode(24 * quarter) == "01:12:42:00", "frame-locked score cue has source timecode");
    const auto file = capture ? artifacts.getChildFile("Tidal Study.sessiondaw") : File::createTempFile(".sessiondaw");
    require(saveProject(file), "save the engraved cue");
    const auto savedCue = session();
    require(openProject(file) && session().sameContent(savedCue), "reopen score content, page turns, rests and annotations");
    if (!capture)
        file.deleteFile();

    verifyProofPlayback(session());
    const auto conductor = scoreDocument(ScoreOutput::conductor, 0);
    const auto clarinetPart = scoreDocument(ScoreOutput::part, clarinet);
    const auto allParts = scoreDocument(ScoreOutput::allParts, 0);
    verifyScoreSource(session(), *conductor, *allParts, 151);
    require(conductor->pages().size() == 2 && conductor->pages().front().paper == Point<int>(792, 1224)
             && conductor->pages().front().systems.front().staves.size() == session().tracks.size() + 2,
             "two tabloid pages include the entire roster and silent tail");
    require(conductor->pages().back().systems.back().bars.back().end == 40 * quarter
             && conductor->pages().back().systems.back().finalSystem
             && editor.engraving.filmCode(40 * quarter) == "01:12:50:00", "the timed cue still ends after all eleven bars");
    const auto& tail = conductor->pages().back().systems.back();
    require(tail.bars.size() == 7 && tail.bars.front().number == 5
             && tail.position(37 * quarter) - tail.position(34 * quarter)
                < tail.position(20 * quarter) - tail.position(16 * quarter),
             "the printed conductor gives a silent tail bar less space than a sounding bar");
    const auto horn = session().tracks[8].id, trumpet = session().tracks[9].id, harp = session().tracks[15].id;
    const auto verifyDynamics = [&](const ScorePage& page, Id track, Id belowTrack, bool betweenHands) {
        const auto& system = page.systems.front();
        Image image(Image::RGB, page.paper.x, page.paper.y, true);
        Graphics graphics(image);
        std::vector<ScoreHit> hits;
        editor.engraving.drawSystem(graphics, system, page.part, &hits);
        const auto marking = std::ranges::find_if(session().score.text, [&](const ScoreText& item) {
            return item.track == track && item.kind == ScoreTextKind::dynamic;
        });
        require(marking != session().score.text.end(), "fixture contains a dynamic to check");
        const auto glyph = std::ranges::find(hits, marking->id, &ScoreHit::id);
        const auto staff = std::ranges::find(system.staves, track, &ScoreStaff::track);
        require(staff != system.staves.end(), "dynamic has an engraved staff");
        const auto below = betweenHands ? staff + 1 : std::ranges::find(system.staves, belowTrack, &ScoreStaff::track);
        require(glyph != hits.end() && below != system.staves.end()
                 && glyph->bounds.getY() > staff->y + 2 * scoreLineSpace
                 && glyph->bounds.getY() + 10 < below->y - 2 * scoreLineSpace,
                 "an entry dynamic belongs to its staff or sits between the hands of its grand staff");
    };
    verifyDynamics(conductor->pages().front(), horn, trumpet, false);
    verifyDynamics(conductor->pages().front(), harp, harp, true);
    const auto harpPage = std::ranges::find(allParts->pages(), harp, &ScorePage::part);
    require(harpPage != allParts->pages().end(), "harp has an individual packet page");
    verifyDynamics(*harpPage, harp, harp, true);
    require(clarinetPart->pages().size() == 1 && clarinetPart->pages().front().paper == Point<int>(648, 864)
             && clarinetPart->pages().front().systems.size() == 2
             && clarinetPart->pages().front().systems[1].bars.front().start == 24 * quarter,
             "both clarinet systems fit one 9 x 12 page with the second system beginning at rehearsal B");
    auto withTurn = session();
    withTurn.score.editFormat(clarinet).pageTurns = {24 * quarter};
    const ScoreDocument forcedTurn(std::move(withTurn), "Tidal Study", ScoreOutput::part, clarinet);
    require(forcedTurn.pages().size() == 2 && forcedTurn.pages().back().systems.front().bars.front().start == 24 * quarter,
            "an explicit page turn still starts a new sheet at the same cue");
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
    require(std::ranges::all_of(allParts->pages(), [](const ScorePage& page) { return page.paper == Point<int>(648, 864); }),
            "all parts use the same stock");
    const auto clarinetSheet = std::ranges::find(allParts->pages(), clarinet, &ScorePage::part) - allParts->pages().begin();
    require(clarinetSheet < static_cast<std::ptrdiff_t>(allParts->pages().size())
             && samePixels(clarinetPart->render(0, 1), allParts->render(static_cast<std::size_t>(clarinetSheet), 1)),
            "standalone clarinet and corresponding packet sheet render identically");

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
        const auto individual = artifacts.getChildFile("individual-parts");
        require(individual.createDirectory().wasOk(), "create the individual part proofs directory");
        String manifest = "# Tidal Study 3M12 / Proof v4 / 01 Jan 2027\n\n"
                          "The conductor score is US Tabloid. All individual parts and the packet use 9 x 12 inch stock. "
                          "Parts marked Tacet retain the timed measures for navigation.\n\n"
                          "| Packet page | Instrument | Part file | Cue assignment |\n| --- | --- | --- | --- |\n";
        int packetPage = 1;
        for (const auto& track : session().tracks) {
            const auto output = scoreDocument(ScoreOutput::part, track.id);
            const auto filename = scorePdfFilename(String(packetPage).paddedLeft('0', 2) + " - " + asText(track.name));
            const auto result = output->writePDF(individual.getChildFile(filename));
            if (result.failed())
                throw std::runtime_error(result.getErrorMessage().toStdString());
            const bool plays = std::ranges::any_of(session().regions, [&](const Region& region) {
                return region.track == track.id && !region.notes.empty();
            });
            manifest += "| " + String(packetPage) + " | " + asText(track.name) + " | " + filename + " | " + (plays ? "Plays" : "Tacet") + " |\n";
            packetPage += static_cast<int>(output->pages().size());
        }
        require(artifacts.getChildFile("part-manifest.md").replaceWithText(manifest), "write the dated part manifest");
        if (pictureFile.existsAsFile()) {
            for (const auto [tick, frame] : std::array<std::pair<Tick, Frame>, 3>{{
                    {24 * quarter, 288}, {28 * quarter, 336}, {40 * quarter, 480}}}) {
                seek(tick, true);
                for (int attempt = 0; attempt < 120 && picturePreview.shownFrame() != frame
                        && picturePreview.failure().isEmpty(); ++attempt)
                    MessageManager::getInstance()->runDispatchLoopUntil(25);
                require(requestedFrame == frame && picturePreview.shownFrame() == frame && picturePreview.shownImage().isValid(),
                        "local picture decodes the bridge, meter change and cue-out frames at the shared transport positions");
            }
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
        writeImage(artifacts, "conductor-page-2", conductor->render(1, 1.35f));
        writeImage(artifacts, "all-parts-last-page", allParts->render(allParts->pages().size() - 1, 1.35f));
    }
    std::cout << "Milestone 5: " << conductor->pages().size() << " conductor pages, " << clarinetPart->pages().size()
              << " clarinet page, " << allParts->pages().size() << " pages across " << roster.size() << " parts.\n";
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
