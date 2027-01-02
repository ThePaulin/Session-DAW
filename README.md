# Session DAW

Session DAW is a desktop digital audio workstation for film composers and orchestrators on macOS and Windows. It is designed to keep writing to picture, editing MIDI, preparing a score, and mixing an orchestra in one lightweight session.

## Current build

Session DAW opens a blank factory orchestra in Arrange. Edit the roster, MIDI regions and conductor events, and save the cue as a `.sessiondaw` project. Open a region in Edit to work in the linked staff and piano roll. Use **Articulation** to assign a technique to selected notes and **Slots** to configure its VST3 instrument. **Templates** saves reusable orchestra setups, including patch state.

In **Space**, drag instruments, sections, and microphones to change the stereo perspective and room sends. The mixer saves levels and ordered VST3 inserts on instruments, family buses, the room return, and the master. Choose a room-tone recording and control its level, mute, and stopped playback independently. Arrange track headers share mute and solo with Space. [Milestone 6 verification record](docs/milestone-6-verification.md)

In **Score**, choose Full Score or an individual part, enter notes and written rests, and add rehearsal marks, dynamics, techniques, and annotations. The score inspector controls paper size, spacing, and page turns. The **Print** menu opens previews and print commands for the conductor score, the selected part, and all parts. Preview also saves the current output as a PDF. [Milestone 5 verification record](docs/milestone-5-verification.md)

The shared **Video** track imports H.264 MOV and MP4 picture, shows a transport-linked preview, and supports frame-locked markers and picture loops. **Sync Points** previews tempo and meter edits against selected picture hits. The desktop installers bundle FFmpeg for picture import. Unpackaged builds use a separate FFmpeg 7.1 or later. Set `SESSION_DAW_FFMPEG` to the executable path to override the default. [Desktop installers](docs/desktop-installers.md)

See the [Milestone 3 verification record](docs/milestone-3-verification.md) for the picture walkthrough and the [Milestone 2 verification record](docs/milestone-2-verification.md) for the editing and plug-in walkthrough.

## Planned workflow

1. Start with a standard orchestra template. Customize the roster and assign VST instruments such as Kontakt to the articulation slots you need. Save the setup as a reusable template and optionally make it your default.
2. Import picture, confirm its frame rate and start timecode, and mark dialogue, cuts, or other cue hits. Use the sync-point calculator to propose a tempo and meter map.
3. Compose in the MIDI editor or from connected controllers. Assign an input to one track or distribute live chords across an orchestral selection.
4. Work between **Arrange** for the whole cue, **Edit** for linked notation and MIDI, **Score** for the conductor score and parts, and **Space** for placement, room sound, and the effects mix.
5. Print the conductor score, one selected part, or the complete set of individual parts.

## Project docs

- [Product specification](docs/product-spec.md) covers workflows, feature behavior, and edge cases.
- [Technical architecture](docs/architecture.md) records proposed data models, timing rules, and decisions to validate on both platforms.
- [Implementation milestones](docs/milestones.md) sequences the work and defines how to verify each release gate.
- [Functional design specification](docs/session_daw_design_spec.md), [visual design bible](docs/session_daw_visual_design_bible.md), and [milestone design review](docs/milestones.md#design-review-for-each-milestone) guide interface work and link to each reference view.

## Build and test

Session DAW is a C++20 desktop app. CMake fetches JUCE 8.0.12 from a pinned source archive. An existing JUCE 8.0.12 checkout can be passed as `FETCHCONTENT_SOURCE_DIR_JUCE` for offline builds.

Use CMake 3.25 or newer and run the workflow for your platform from the repository root. [CMake workflow presets](https://cmake.org/cmake/help/v3.25/manual/cmake-presets.7.html#workflow-preset)

| Platform | Toolchain | Command |
| --- | --- | --- |
| macOS | Xcode with its macOS SDK selected | `cmake --workflow --preset macos` |
| Windows x64 | Visual Studio 2022 or Build Tools with the Desktop development with C++ workload and a Windows SDK | `cmake --workflow --preset windows` |

Each workflow configures a project under `build/`, builds the Debug app and its VST3 test fixture, and runs the Milestone 1–5 acceptance tests with CTest. The picture fixture also needs Python 3 and FFmpeg with `libx264`. GitHub Actions uses the same presets and provisions the fixture tools.

| Platform | Launch after building |
| --- | --- |
| macOS | `open "build/macos/session_daw_artefacts/Debug/Session DAW.app"` |
| Windows x64 | `& "build/windows/session_daw_artefacts/Debug/Session DAW.exe"` in PowerShell |

### Milestone 0 build verification

GitHub Actions built commit `018c656` and passed `session_daw.smoke` on both platforms on December 30, 2026.

| Platform | Toolchain | Result |
| --- | --- | --- |
| macOS 15 arm64 | Xcode 16.4 | [1 of 1 tests passed](https://github.com/ThePaulin/Session-DAW/actions/runs/52863405884/job/163650396982) |
| Windows Server 2022 x64 | Visual Studio 2022, MSVC 19.44 | [1 of 1 tests passed](https://github.com/ThePaulin/Session-DAW/actions/runs/52863405884/job/163650396536) |

A clean local build on macOS 26.6.1 arm64 with Xcode 26.3 and CMake 3.31.6 also passed. The executable printed `Session DAW 0.1.0`.

## Status

The [Milestone 0 verification record](docs/milestone-0-verification.md) covers the prototypes, benchmarks, initial platform decisions, and the manual Kontakt check.
