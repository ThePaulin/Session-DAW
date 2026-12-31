# Milestone 1 verification

Session DAW 0.2.0 provides the Arrange workspace, shared transport and conductor, and the first project and orchestra template formats. Edit, Score, and Space show the active session context and use the same conductor controls.

## Results

The macOS preset passed with Xcode 26.3 and CMake 3.31.6 on macOS 26.6.1 arm64. The same application passed the live Core Audio output clock check and rendered all four workspace views. Both opt-in Milestone 0 VST3 fixture tests also passed after the build changes.

The Windows x64 preset configured, built, and passed `session_daw.milestone_1` with Visual Studio 2022 and MSVC 19.44. The job tested commit `556ce10`, which matches the locally verified app sources. [Windows acceptance job](https://github.com/ThePaulin/Session-DAW/actions/runs/52898670730/job/163767839193)

## Acceptance coverage

| Exit gate | Evidence from `session_daw.milestone_1` |
| --- | --- |
| Start a factory cue and revise the roster | Starts with 20 instruments across four sections and no external assignments. Adds a harp, edits its name, abbreviation, section and range, and duplicates, reorders, and removes a track. |
| Edit a region and conductor events | Double-clicks to create a region, drags it between tracks, trims it, and undoes the trim. Edits another region to an exact fractional duration. Edits tempo, meter, key and marker events and checks conductor undo and redo. |
| Reopen with the same timing and selection | Saves, creates a fresh cue, and reopens the saved cue. Compares all persisted data, the selected region, and playhead. Rechecks the elapsed time and bar count at the marker. |
| Save two user templates and switch the default | Saves different rosters, loads both independently, and checks that the default survives a fresh preferences read. Restores the built-in factory default and opens a user template again. |
| Keep conductor tracks visible | Renders Arrange, Edit, Score and Space. Checks that all four conductor rows draw in each view and that view switches preserve the selected region and playhead. |
| Provide the session and timing foundation | Checks piecewise tempo integration, inverse conversion to musical ticks and audio samples, compound meter labels, rejection of off-bar meter changes, sample clock handoff, pause, and seek. |
| Preserve unavailable resources | Reopens a cue with missing, unassigned, and foreign-platform paths. Relinks a reference while preserving its identity and opaque state, then undoes and redoes the relink. Checks atomic replacement and rejection of a future file version. |

Run `cmake --workflow --preset macos` on macOS or `cmake --workflow --preset windows` on Windows. The test runs through the native app using an isolated temporary templates folder. To render PNGs, run the built executable with `--verify-milestone-1 --artifacts build/milestone-1-artifacts`. Add `--verify-live-audio` to test callback delivery from the machine’s default output device.

## Desktop walkthrough

1. Open **Templates → New Cue from Template → Factory Orchestra**. Select a roster track and use the inspector to edit its metadata. **+ Instrument** inserts an instrument in the selected section. The inspector also duplicates, reorders within a section, and removes tracks.
2. Double-click a timeline cell to create a MIDI region. Drag the region body to move it and drag an edge to trim it. Hold Alt or Option for unsnapped edits. Use the inspector for an exact start and length. The position format is `bar.beat` with optional `+ticks`. A length accepts quarter notes as a whole number, decimal, or fraction such as `5/7`.
3. Click or drag the ruler to locate the playhead. Double-click a conductor lane or use **+ Event** to add an event. A time signature starts on a bar line. Edit the selected event in the inspector. **Navigate** lists conductor events and regions, and the transport buttons jump between markers.
4. Select a region, set the playhead, and save a `.sessiondaw` cue. Open the cue again. The region, playhead, and conductor timing return to their saved state. Switch through all four view tabs and verify the conductor stays visible.
5. Choose **Templates → Save Orchestra as Template** twice with different rosters. Use **Default for New Cues** to choose a template and click **New**. The **Restore Factory Default** action sets the permanent factory orchestra as the default again.
6. An external reference shows as **Missing**, **Unassigned**, or **Located** in **Resources**. Use **Relink** to choose a replacement file or folder. **Rescan References** checks the paths again after reconnecting a drive or restoring a file.

## File and timing decisions

- Projects and templates use separate version 1 JSON document kinds. A save writes a sibling temporary file and atomically replaces its destination. Opening a project restores the playhead and selection and begins a fresh undo history.
- Templates retain the roster and instrument or library references. New cues from a template start with empty regions, a fresh conductor, and the playhead at the start. Templates live in `~/Library/Application Support/Session DAW/Templates` on macOS and `%APPDATA%\Session DAW\Templates` on Windows.
- Musical positions use 15,375,360 integer ticks per quarter note. Tempo integrates constant-BPM segments into elapsed seconds, while meter defines bar and beat boundaries. The transport reads the default audio output’s callback sample count and uses monotonic wall time when the device is unavailable. The blank workspace produces silence.
- External paths remain relinkable across platforms. Opaque state strings move through project and template saves with their original resource identity. **Located** reports filesystem existence. Plug-in instantiation and library recognition are part of Milestone 2.
