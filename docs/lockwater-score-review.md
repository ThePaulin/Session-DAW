# Lockwater score review

**Lockwater, 7M04** is an original 64-second film-scoring test for Session DAW. The native session contains 32 bars, 551 sounding MIDI events, and 14 active player books. The orchestra covers winds, brass, two percussionists, grand-staff harp, and five string sections. Clarinet and trumpet in B♭, horn in F, and double bass have written parts. The conductor score is in concert pitch.

The four sections test overlapping register and rhythmic demands. The opening passes a figure between winds above pizzicato strings and includes a flute triplet. The 3/4 passage adds a timed suspended-cymbal roll. The 5/4 passage combines a 3+2 accent pattern, harp eighths over a separate bass hand, and Violin I divisi with independent durations. The final passage carries a tied clarinet note and crescendo across a system break into a mid-bar picture hit. The strings release together at the beginning of the last, silent measure.

| Score location | Conductor instruction | Source timecode at 24 fps NDF | Source frame |
| --- | --- | --- | --- |
| 1.1 | Cue in, D minor, 4/4, quarter = 120 | 01:38:12:00 | 0 |
| 9.1, A | Gate opens, F major, 3/4, quarter = 90 | 01:38:28:00 | 384 |
| 17.1, B | Lift clears, G minor, 5/4 in 3+2, quarter = 150 | 01:38:44:00 | 768 |
| 25.1, C | Beacon on, D minor, 4/4, quarter = 120 | 01:39:00:00 | 1152 |
| 29.3, D | Lock seats | 01:39:09:00 | 1368 |
| 32.1 | String release | 01:39:14:00 | 1488 |
| End of bar 32 | Cue out | 01:39:16:00 | 1536 |

The plate is synthetic and silent. Its slate changes at the five picture anchors and cue-out. The score's quarter-note click instruction describes the intended pulse. The verification injects an independent MIDI beat reference in a test copy and observes engine callbacks. The editable session has empty instrument slots.

## Review and revisions

| Proof | Findings and disposition |
| --- | --- |
| 1 | All three roles returned **Revise**. Rehearsal B and the 5/4 instruction overlapped. The page allocator split the dense conductor passage and produced unsafe turns in Harp, Violin I, and Cellos. Accidentals crowded adjacent ink. Divisi articulations intruded into the other voice. Inferred harp hand assignment yielded ambiguous rhythms in the lower staff. The cymbal dotted half needed a distinguishable head, and the last hairpins overshot the release. |
| 2 | Global directions sit beside rehearsal boxes and repeat over the strings. Continuation pages restate the active meter. The offbeat hit aligns to its note column. Optical accidental space and placement of outer-voice articulations separate the ink. Harp pitches clearly separate the hands and pedal changes precede entrances. The cymbal roll ties into bar 14 before the damp instruction, and the hairpins stop at the release line. Copyist and conductor returned **Pass**. The player identified short-note flags and beam endpoints touching following rests in Clarinet, Violin II, Violas, and Cellos. |
| 3 | The engraver centers rest glyphs and reserves space between short notes and their following rests. The player returned **Pass** for the extracted parts. Those additional optical gaps exposed a conductor fit regression that left bar 20 alone on a page. |
| 4 | The conductor fits eight four-bar pages with the new optical gaps in place. The score and all parts use the revised rest spacing. |

The three reviewers independently passed the exact Proof 4 exports.

| Reviewer | Verdict | Evidence reviewed |
| --- | --- | --- |
| Copyist | **Pass** | All eight conductor pages, 30 part sheets, standalone clarinet, and all three native print modes. Rest spacing, accidentals, divisi, ties, stock, page turns and completeness. |
| Conductor | **Pass** | All eight conductor pages and their native prints. Independent timing integration of the five picture anchors, navigation through B and its continuation, the beat-three hit and the release. |
| Player | **Pass** | All 14 books, including the four previously affected pages at 144 dpi. Note/rest clearance, written parts, harp setup and turns, percussion, entrances, and cutoff. The PDF glyph check found zero short-rest overlaps against neighboring heads or flags. |

## Reproduce and inspect

Build the native Debug target with testing enabled. Use a full FFmpeg executable with H.264 encoding to create a timing-equivalent silent plate in the artifact folder. The reviewed plate is already included with the local proofs.

```sh
mkdir -p build/lockwater/proof-4
ffmpeg -hide_banner -loglevel error -y \
  -f lavfi -i 'gradients=s=480x270:r=24:c0=0x112438:c1=0x38545b:c2=0x927a5b:n=3:speed=0.012' \
  -t 66 -an -c:v libx264 -pix_fmt yuv420p -timecode 01:38:12:00 \
  'build/lockwater/proof-4/Lockwater picture.mov'
build/macos/session_daw_artefacts/Debug/"Session DAW.app"/Contents/MacOS/"Session DAW" \
  --verify-scoring-cue --native-print --artifacts build/lockwater/proof-4
```

Use `Session DAW.exe` on Windows. The optional `--native-print` flag uses the local PDF print destination. Set `SESSION_DAW_FFMPEG` to a compatible executable if the app cannot find one. Keep the cue beside the supplied picture or relink the Video track if moving the folder.

1. Open `Lockwater.sessiondaw` and switch to Score. Use **Next Marker** to locate A and B. At B, Global Tracks and the score barline share the playhead at 17.1. The transport shows 150 BPM, 5/4, G minor, and 01:38:44:00.
2. In **Full Score**, select the opening clarinet F4. Select **Clarinet in B♭** from the toolbar to see written G4. Switch to **Edit**, **Arrange**, and **Space** to check the same project selection and playhead.
3. Open Print previews for the conductor, clarinet, and all parts. Locate B, the beat-three hit in bar 29, and the cut at bar 32. Use the part manifest to find each separately exported book. Harp pages begin at bars 1, 9, 17, and 25. All other books have one turn before 17. Each turn follows at least two full silent bars.

The UI check uses the [Score reference](score.png) and the proof captures `score-1280.png`, `score-960.png`, and the same sizes for the written clarinet view. It checks the cream page, palette, inspector, pinned ruler, and part switcher at 1280 × 800 and 960 × 650. The reference depicts a short excerpt. Lockwater scrolls horizontally with Global Tracks and shows an explicit meter and key label at the same change. Engraved bar spacing, rest grouping, and page turns are visible in the print layout. The live workspace keeps its timeline positions through all view switches.

## Verification on macOS

The Debug Xcode build and all six existing desktop regression checks passed. The Lockwater command saved and reopened the native session, decoded all five hit frames and cue-out, and walked the same selection and playhead through all four workspaces. An independent 48 kHz calculation matched every playback attack, velocity and release by track and articulation, including the click reference. The conductor and packet each preserve 551 source events and 554 written heads. The three extra heads are tied continuations.

| Output | Stock | Number of sheets |
| --- | --- | --- |
| Conductor score | US Tabloid (11 × 17 in) | 8 |
| Standalone clarinet | 9 × 12 in | 2 |
| All 14 parts | 9 × 12 in | 30 |

All three macOS native print jobs preserve the stock and sheet counts. The native conductor job fits the music to its printable area at about 95.5% scale. The exported PDF preserves the authored conductor scale. The standalone clarinet and each individual part match the corresponding packet pages pixel for pixel at 90 dpi. The macOS native prints of the clarinet and packet also match those exports. Proof 4 preserves the Proof 2 musical source, score annotations and picture.

The proof covers the digital workflow and role-based score review. Physical stand reading, booth monitoring, and a Windows run for Lockwater remain unverified.
