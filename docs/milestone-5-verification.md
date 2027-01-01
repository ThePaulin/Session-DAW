# Milestone 5 verification

## Cue and walkthrough

The test cue is **Tidal Study**, cue **3M12**, with 22 factory instruments, grand staffs for Harp and Celesta, and a synthetic 24 fps H.264 plate named **Tidal approach.mov**. Source timecode begins at **01:12:30:00**. Bar 7 is the frame-locked **Bridge reveal** hit at **01:12:42:00**. The cue changes from 4/4 to 3/4 at bar 8. The clarinet part is A4 with a page turn at bar 7, and the conductor score is portrait US Tabloid.

1. Open `Tidal Study.sessiondaw` and switch to **Score**. Choose **Clarinets in B♭** in the toolbar. Select the note at bar 1 beat 2. In the regression this starts as written D4, sounding C4. Move it up a semitone with **Up** and assign **Accent** from the palette. Confirm written D♯4 and sounding MIDI 61. Open **Edit** and check the same selected MIDI event at bar 1 beat 2. Undo and redo the articulation from Edit.
2. Choose **Note** or **Rest** and set an entry duration before clicking a staff position. For an existing note use the floating **Duration** or **Articulation** menu, or edit written pitch, position, duration, and voice in the inspector. Select a written rest to move it, change its duration or voice, or remove it. Use **Select** to select or locate without entering notation.
3. Use the palette to add a dynamic, technique, rehearsal mark, or text annotation. Hairpins have start and end positions. Select a marking to change its text, scope, or position. The existing conductor inspector edits the tempo, meter, key, and film markers shown above the staves.
4. Open **Page Layout** and set paper, staff spacing, bars per system, measure-number interval, and film visibility. For a part, enable **Group** under multimeasure rests and enter `7` under page turns. Set the conductor pitch display independently for Full Score. Save and reopen the cue.
5. Use **Print** for the conductor score, the selected part, or all individual parts. Each mode offers **Preview** and **Print**. In preview, use the page arrows, **Actual Size**, and **Go to Score** to locate the first bar on the displayed page. **Save PDF** preserves the document's page sizes, including mixed stock in the all-parts set.

## Reproduce the captures and print review

Run `cmake --workflow --preset macos` or `cmake --workflow --preset windows` with the existing FFmpeg test prerequisites. For macOS captures, build the Debug preset, point `SESSION_DAW_FFMPEG` to FFmpeg with `libx264`, and run the following from the repository root.

```sh
mkdir -p build/milestone-5-artifacts
"$SESSION_DAW_FFMPEG" -hide_banner -loglevel error -y \
  -f lavfi -i 'gradients=s=320x180:r=24:c0=0x162942:c1=0x4d827f:c2=0x9a7771:n=3:speed=0.02' \
  -t 50 -an -c:v libx264 -pix_fmt yuv420p -timecode 01:12:30:00 \
  'build/milestone-5-artifacts/Tidal approach.mov'
build/macos/session_daw_artefacts/Debug/"Session DAW.app"/Contents/MacOS/"Session DAW" \
  --verify-milestone-5 --native-print --artifacts build/milestone-5-artifacts
```

On Windows, run `Session DAW.exe --verify-milestone-5 --native-print --artifacts build/milestone-5-artifacts` from the Debug build with Microsoft Print to PDF available. Omit `--native-print` to run the portable check on either platform. With the flag, the Windows test spools to Microsoft Print to PDF's selected stock, and the macOS test uses AppKit's Save as PDF destination.

## Design comparison

Reviewed `score-normal.png`, `score-minimum.png`, `score-layout-normal.png`, `score-layout-minimum.png`, and both `part-edit` captures on macOS and Windows against the [Score reference](score.png). The workspace captures are 1280 × 800 and 960 × 650. The palette accordions, cream paper, instrument names, family accents, engraved marks, and floating note actions remain distinguishable at both sizes. The compact layout scrolls the palette, inspector, and staff list independently. The instrument picker and Print actions stay visible in the toolbar.

The interactive score scrolls through the shared timeline. Its visible barlines and playhead use exactly the same horizontal positions as Global Tracks. Engraved systems, consolidated multimeasure rests, and page turns are shown in preview, where spacing can follow the chosen paper. The timeline view displays individual rest measures so its bar positions still match picture and the ruler. The minimum width shows fewer staves and bars at once. The pinned Video lane retains picture thumbnails. Selecting the Video lane opens the larger picture preview in the dock.

The palette combines glyphs and labeled controls. The inspector shows the selected note, rest, or marking, with a separate Page Layout form. The note popup uses text buttons for duration and articulation. Staff spacing applies in the live score and the printed layout. Staff spacing, page stock, measure numbering, and turns can differ between the conductor score and a part. The engraving font is [Bravura 1.482](../assets/score/Bravura.otf), distributed under the [SIL Open Font License](../assets/score/OFL.txt).

## Results

The local macOS arm64 Xcode Debug build and the hosted macOS arm64 and Windows Server 2022 x64 builds passed all six CTest checks on `f167436`. Milestone 1 checks Score and ruler alignment through zoom, horizontal following during playback, and switching between all four views. The Score regression exercised the clarinet pitch edit, articulation undo and redo, score note entry, written rest entry and removal, reopen, part ordering, source timecode, consolidated rests, and the forced page turn. [Native CI run](https://github.com/ThePaulin/Session-DAW/actions/runs/53080409429)

The same commit passed all eight tests in the VST3 feasibility build on both hosted platforms. CI also generated the feasibility DMG and MSI. [Feasibility CI run](https://github.com/ThePaulin/Session-DAW/actions/runs/53080409473)

Reviewed the native print PDFs alongside the preview renders. The conductor page contains all 22 tracks with family brackets and grand-staff braces. The clarinet output shows the written key and edited pitch, accent, dynamic, hairpin, rehearsal marks, the bar-8 meter change, and a three-bar multimeasure rest. The forced turn begins on rehearsal B with the frame-locked hit label and source timecode. The complete set starts with Piccolo and ends with Double Basses.

| Output | macOS native print | Windows native print | Preview PDF stock on both systems |
| --- | --- | --- | --- |
| Conductor | 3 Tabloid pages | 3 Letter pages | 792 × 1224 pt |
| Clarinets in B♭ | 2 A4 pages | 2 Letter pages | 595 × 842 pt |
| All individual parts | 23 Letter pages for 22 parts | 23 Letter pages for 22 parts | Letter except the two A4 clarinet pages |

The artifact directory includes the cue, film plate, workspace captures, `conductor.pdf`, `clarinet-part.pdf`, `all-parts.pdf`, and corresponding `-native-print.pdf` files. The native print job uses the selected printer stock. Windows CI used Microsoft Print to PDF's default Letter stock and fit each page to it. Select Tabloid stock for full-size conductor printing. Direct export from preview retains mixed stock. [macOS captures and print PDFs](https://github.com/ThePaulin/Session-DAW/actions/runs/53080409429/artifacts/18378695897) · [Windows captures and print PDFs](https://github.com/ThePaulin/Session-DAW/actions/runs/53080409429/artifacts/18378177097)

## Open acceptance and design work

- A copyist or orchestrator still needs to review the printed conductor score and part set. Review the printed page turns, labeling around hits and meter changes, transposition, and parts with frequent rests before accepting the layout defaults.
- The engraving supports two voices, conventional durations, basic beaming and triplets, and common marks. Dense independent voices and markings, manual enharmonic respelling, custom noteheads, and lyric syllable layout need further tooling. Technique assignment uses the existing instrument slots. The custom and combined articulation mapping in the functional design remains release work.
