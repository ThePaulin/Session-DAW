# Milestone 5 verification

## Cue and walkthrough

The test cue is **Tidal Study**, cue **3M12**, with 22 factory instruments, grand staffs for Harp and Celesta, and a synthetic 24 fps H.264 plate named **Tidal approach.mov**. Source timecode begins at **01:12:30:00**. Bar 7 is the frame-locked **Bridge reveal** hit at **01:12:42:00**. The cue changes from 4/4 to 3/4 at bar 8. Proof v2 uses two portrait US Tabloid conductor pages and one 9 × 12 inch sheet per part. Clarinet 1 starts its second system at bar 7. The cue preserves the silent bars 9–11 and ends at **01:12:50:00**.

1. Open `Tidal Study.sessiondaw` and switch to **Score**. Choose **Clarinet 1 in B♭** in the toolbar. Select the note at bar 1 beat 2. In the regression this starts as written D4, sounding C4. Move it up a semitone with **Up** and assign **Accent** from the palette. Confirm written D♯4 and sounding MIDI 61. Open **Edit** and check the same selected MIDI event at bar 1 beat 2. Undo and redo the articulation from Edit.
2. Choose **Note** or **Rest** and set an entry duration before clicking a staff position. For an existing note use the floating **Duration** or **Articulation** menu, or edit written pitch, position, duration, and voice in the inspector. Select a written rest to move it, change its duration or voice, or remove it. Use **Select** to select or locate without entering notation.
3. Use the palette to add a dynamic, technique, rehearsal mark, or text annotation. Hairpins have start and end positions. Select a marking to change its text, scope, or position. The existing conductor inspector edits the tempo, meter, key, and film markers shown above the staves.
4. Open **Page Layout** and set paper, staff spacing, bars per system, measure-number interval, and film visibility. For the clarinet part, enable **Group** and enter `7` under system breaks. Entering `7` under page turns also starts a new sheet. Set the conductor pitch display, credit, edition and cue ending independently for Full Score. Save and reopen the cue.
5. Use **Print** for the conductor score, the selected part, or all individual parts. Each mode offers **Preview** and **Print**. In preview, use the page arrows, **Actual Size**, and **Go to Score** to locate the first bar on the displayed page. **Save PDF** preserves the engraved page sizes. Native printing fits the engraved page to the printer stock selected for the job.

## Reproduce the captures and print review

Run `cmake --workflow --preset macos` or `cmake --workflow --preset windows` with the existing FFmpeg test prerequisites. For macOS captures, build the Debug preset, point `SESSION_DAW_FFMPEG` to FFmpeg with `libx264`, and run the following from the repository root.

```sh
mkdir -p build/milestone-5-v2-artifacts
"$SESSION_DAW_FFMPEG" -hide_banner -loglevel error -y \
  -f lavfi -i 'gradients=s=320x180:r=24:c0=0x162942:c1=0x4d827f:c2=0x9a7771:n=3:speed=0.02' \
  -t 50 -an -c:v libx264 -pix_fmt yuv420p -timecode 01:12:30:00 \
  'build/milestone-5-v2-artifacts/Tidal approach.mov'
build/macos/session_daw_artefacts/Debug/"Session DAW.app"/Contents/MacOS/"Session DAW" \
  --verify-milestone-5 --native-print --artifacts build/milestone-5-v2-artifacts
```

On Windows, run `Session DAW.exe --verify-milestone-5 --native-print --artifacts build/milestone-5-v2-artifacts` from the Debug build with Microsoft Print to PDF available. Omit `--native-print` to run the portable check on either platform. With the flag, the Windows test spools to Microsoft Print to PDF's selected stock, and the macOS test uses AppKit's Save as PDF destination.

## Design comparison

Reviewed `score-normal.png`, `score-minimum.png`, `score-layout-normal.png`, `score-layout-minimum.png`, and both `part-edit` captures on macOS and Windows against the [Score reference](score.png). The workspace captures are 1280 × 800 and 960 × 650. The palette accordions, cream paper, instrument names, family accents, engraved marks, and floating note actions remain distinguishable at both sizes. The compact layout scrolls the palette, inspector, and staff list independently. The instrument picker and Print actions stay visible in the toolbar.

The interactive score scrolls through the shared timeline. Its visible barlines and playhead use exactly the same horizontal positions as Global Tracks. Engraved systems, consolidated multimeasure rests, and page turns are shown in preview, where spacing can follow the chosen paper. The timeline view displays individual rest measures so its bar positions still match picture and the ruler. The minimum width shows fewer staves and bars at once. The pinned Video lane retains picture thumbnails. Selecting the Video lane opens the larger picture preview in the dock.

The palette combines glyphs and labeled controls. The inspector shows the selected note, rest, or marking, with a separate Page Layout form. The note popup uses text buttons for duration and articulation. Staff spacing applies in the live score and the printed layout. Staff spacing, page stock, measure numbering, and turns can differ between the conductor score and a part. The engraving font is [Bravura 1.482](../assets/score/Bravura.otf), distributed under the [SIL Open Font License](../assets/score/OFL.txt).

## Copyist review and Proof v2

The 1 January 2027 copyist review inspected the v1 conductor score, complete packet, and standalone clarinet part. The marked-up photo identified visible gaps between hollow and filled noteheads and their stems. Proof v2 incorporates the following changes.

| Review | Proof v2 response |
| --- | --- |
| Stem attachment photo | Half, filled, and percussion heads use the published Bravura stem attachment coordinates. Flags attach at the font's stem anchors. The regression checks ink continuity on a half note, a cross-register beamed pair, and a flagged note. |
| C01, C02, C03 | The synthetic flute entrance at bar 7 belongs to Flute 1. The automatic rest now shows only the active voice and exposes the offbeat before the half rest. The synthetic Violin I staff is undivided, so its sample division label was removed. Single active wind and brass lines have numbered source tracks and corresponding part names. |
| C04, C05 | The synthetic clarinet fermata carries an in-time instruction. It stays on the fixed 120 BPM click. Explicit entry dynamics were added to the fixture's sounding lines. |
| C06, C07 | The clarinet's two systems fit on one sheet. The conductor retains every staff and all eleven bars over two pages. Bar 7 begins the second clarinet system, and the conductor's last system fits bars 5–11. |
| C08, C12 | The packet and standalone parts share 9 × 12 inch paper, a 7.5 mm staff and a 20 mm side margin. Parts lead with the instrument name. The cue identifier, proof edition, date and fixture credit appear on every sheet. There is a dated manifest and an individual PDF per track. |
| C09, C10, C11 | Final barlines and the calculated cue-out timecode appear in score and parts. The fixture timpani part lists its four written tuning pitches. Tacet parts retain their timed measure map and identify the cue as tacet. |
| C13 and detail notes | Printed timecodes distinguish the start of a system from a hit. Unchanged tempos show as reminders, and the meter signature reappears at its change. Consecutive same-beat eighths share beams, simultaneous harp rests occupy separate lanes, and multirests include their inclusive measure ranges. Dynamics and hairpins are separated from the articulation lane. |

The player labels, dynamics, notation instructions and timpani pitches describe the repository's synthetic test cue. A source comparison found all 151 sounding pitches, onsets, durations, velocities, articulations and ornaments unchanged. The bar-7 flute note is the single voice-number change. The MIDI, picture and conductor timing agree with v1. The clarinet legato is the original articulation on the tied event and the hairpin ends at the last sounding release. Production-specific player counts, tuning, voicing, slurs and click treatment depend on the actual session score. The proof review used generated PDFs at their native scale, so physical stand and printer checks are separate production checks.

## Results

The local macOS and hosted Windows Proof v2 builds passed all six CTest checks on `69db1cf`. Each platform produced all three native print jobs. The acceptance suite checks the original transposition and shared selection, staff and ruler alignment through zoom and playback, the explicit page turn, the through-bar-11 ending, and the one-page clarinet layout. Renders of all 22 individual exports matched their packet pages on both platforms. The macOS PDF raster measured a 7.50 mm part staff and a 5.56 mm conductor staff. [Windows CI job](https://github.com/ThePaulin/Session-DAW/actions/runs/53152134518/job/164593492919)

| Output | Engraved PDF stock | Pages |
| --- | --- | --- |
| Conductor | 11 × 17 in (792 × 1224 pt) | 2 |
| Clarinet 1 in B♭ | 9 × 12 in (648 × 864 pt) | 1 |
| All parts | 9 × 12 in (648 × 864 pt) | 22 |

The Proof v2 artifact folder contains the cue, plate, workspace captures, three export PDFs, native print job PDFs, individual part PDFs and the part manifest. macOS native printing retained the authored stock. The Windows CI printer used its default Letter stock, and the Windows exports retained the authored Tabloid and 9 × 12 inch sizes. [Windows Proof v2 artifacts](https://github.com/ThePaulin/Session-DAW/actions/runs/53152134518/artifacts/18407700571)

The earlier six-check native CI and eight-check feasibility CI runs passed on macOS and Windows at the v1 baseline, `f167436`. [V1 native CI](https://github.com/ThePaulin/Session-DAW/actions/runs/53080409429) · [V1 feasibility CI](https://github.com/ThePaulin/Session-DAW/actions/runs/53080409473)

## Follow-up design work

The engraving supports two voices, conventional durations, basic beaming and triplets, and common marks. Dense independent voices and markings, manual enharmonic respelling, custom noteheads, and lyric syllable layout need further tooling. Technique assignment uses the existing instrument slots. The custom and combined articulation mapping in the functional design remains release work.
