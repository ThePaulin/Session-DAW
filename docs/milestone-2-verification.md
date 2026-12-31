# Milestone 2 verification

Session DAW 0.3.0 adds the linked region editor and one independently configured VST3 instrument slot per articulation. Projects and orchestra templates use version 2. The application also opens version 1 documents and initializes their note, controller and slot data to empty.

## Desktop walkthrough

1. Create or open a cue, then double-click an existing MIDI region in Arrange to open Edit. You can also select a region from **Navigate** in Edit. The staff, piano roll, controller lane and conductor share horizontal position and zoom.
2. Double-click in the staff or piano roll to enter a note. Drag notes to move them, drag the right edge of a piano-roll note to change its length, or use the inspector to enter exact values. Shift-click or drag a rectangle to select several notes. The staff displays written pitches. The piano roll and the inspector use sounding MIDI pitch. Scroll over the roll to change the pitch range, or use **Notes → Fit all pitches**.
3. **Snap** controls entry and dragging. Hold Alt or Option for unsnapped dragging. **Notes** contains quantize, copy, paste, duplicate, delete, split at the playhead, and join adjacent notes with matching pitch and articulation. Use Command or Control with X, C and V for cut, copy and paste. Use **N** to enter at the playhead, **Q** to quantize starts, **S** to split, and **J** to join. Undo and redo work across both panes.
4. Use the lane selector to show velocity or any of CC 0–127. Drag a velocity stem to change velocity. In a CC lane, click or drag to draw points, drag a point to move it, and right-click to delete it.
5. Open **Slots** for an instrument. Sustain is enabled when first assigned. Choose an installed VST3 bundle, activate and edit each additional patch, then close its editor to capture its state. **Deactivate** leaves the saved patch available for later recall. The catalog includes techniques outside the usual choices for that roster instrument.
6. Select a note or a group and use **Articulation** to assign a slot. Playback looks ahead for unused patches. If an imminent patch is still loading, Play gives it a brief head start. Amber notes indicate an unavailable patch. **Slots** gives the dependency error and offers VST3 and library relinking.
7. Save the cue and save its orchestra through **Templates → Save Orchestra as Template**. Reopen both. Sustain loads by default. The other configured slots are recalled when requested. Templates retain patch state, channels and initial MIDI controls, and start with an empty timeline.

## Acceptance coverage

| Requirement | Evidence from `session_daw.milestone_2` |
| --- | --- |
| Linked notation and MIDI editing | Enters notes via staff and piano-roll gestures, selects the same note in the other pane, quantizes an off-grid start, edits velocity, and checks single-note and multi-note articulation commands plus undo and redo. |
| Controller editing | Draws expression and sustain points, moves a modulation point, deletes it, and compares the four retained points on reopen. |
| VST3 host lifecycle | Starts a separate process to discover the compiled instrument, opens its real editor and captures three different parameter states. Observes disabled, loading, ready and unavailable states. |
| Project and orchestra recall | Opens a cue and a template with three saved patches. Checks all state bytes, one active slot on reopen, and the dormant slot parameter values after lookahead. The cue also restores notes, controller points, playhead and multi-note selection. |
| Overlaps, seek and release | Analyzes the actual stereo VST3 output for simultaneous patches. Checks expression on a newly activated slot, note and sustain-pedal chase, forward playback across a tempo change, release of voices on the original slots, silence from a missing library and silence after pause. |
| Compatibility | `session_daw.milestone_1` covers the original Arrange workflows, version 1 reading, future-version rejection and audio clock handoff. |

The application hosts VST3 processing in process. Scans run in a separate native helper with a timeout. State capture and recall follow the plug-in’s UI-thread requirements. Third-party sample streaming can extend readiness beyond instantiation. The optional library link checks the location on disk. A plug-in can also report missing internal samples in its own editor.

The Edit staff uses the same note identity and horizontal scale as the piano roll. It displays basic rhythmic shapes, accidentals, clefs and articulations suited to editing. The Verovio prototype remains the basis for the separate Score and print work.

## Release test targets

Measure the Release app at 48 kHz with 256-sample buffers. The reproducible instrument fixture uses generated test tones and requires no commercial library.

| Check | Target |
| --- | --- |
| Edit staff and piano-roll snapshot | At most 100 ms for the acceptance cue |
| Patch preparation and render-plan publication | At most 500 ms for the 48-active-slot fixture |
| Process peak resident memory | At most 512 MiB with 48 active fixture slots |
| Audio processing | 375 consecutive blocks per profile, p95 under 2.67 ms and zero blocks above the 5.33 ms deadline |
| Dormant session | 16 live instances for 16 tracks with 48 configured slots |
| Picture | Carry forward zero-frame error and 100 ms p95 at the Milestone 0 rates for Milestone 3 verification |

The three profiles cover the factory blank, a 16-track cue with 32 configured slots dormant, and all 48 slots active. Record representative hardware, device, buffer size and commercial patch readiness for release testing. The fixture measures processing time and peak resident memory. The live device clock check is available separately through `--verify-milestone-1 --verify-live-audio`.

The local Release build passed both acceptance tests and the live Core Audio clock check on an Apple M1 MacBook Air with 16 GiB RAM, macOS 26.6.1 and Xcode 26.3. The Edit snapshot rendered in 6.04 ms.

| Session profile | Active slots | Prepare time | Peak memory | Block p95 | Slowest block | Deadline misses |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Factory blank | 0 | <0.01 ms | 82.9 MiB | <0.001 ms | <0.001 ms | 0 |
| Cue with dormant slots | 16 | 39.41 ms | 177.3 MiB | 0.037 ms | 0.157 ms | 0 |
| 48 active slots | 48 | 115.19 ms | 362.8 MiB | 0.112 ms | 0.494 ms | 0 |

Both hosted runners passed the two Debug acceptance tests and met the Release fixture targets on `324c4c0`. Each loaded 16 instances for the cue with 48 configured slots. [Native build and benchmark run](https://github.com/ThePaulin/Session-DAW/actions/runs/52904252868)

| Hosted runner | Edit snapshot | 48-slot prepare time | Peak memory | Block p95 | Slowest block | Deadline misses |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| macOS 15 arm64, Xcode 16.4 | 11.54 ms | 193.44 ms | 333.3 MiB | 0.489 ms | 4.463 ms | 0 |
| Windows Server 2022 x64, MSVC 19.44 | 10.56 ms | 291.77 ms | 361.3 MiB | 0.180 ms | 0.770 ms | 0 |

Run `cmake --workflow --preset macos` or `cmake --workflow --preset windows` to build and run the acceptance tests. For a Release benchmark, build the same directory with `cmake --build build/macos --config Release` or `cmake --build build/windows --config Release`. Run the Release app executable with `--verify-milestone-2` followed by the built `Session Test Instrument.vst3` path, then add `--benchmark`. Add `--artifacts build/milestone-2-artifacts` to capture the Edit and Articulation Slots views.

On macOS, the fixture is under `build/macos/prototypes/vst3/session_daw_fixture_instrument_artefacts/Release/VST3`. On Windows, use `build/windows/prototypes/vst3/session_daw_fixture_instrument_artefacts/Release/VST3`. CTest resolves the platform path automatically.
