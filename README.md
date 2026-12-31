# Session DAW

Session DAW is a desktop digital audio workstation for film composers and orchestrators on macOS and Windows. It is designed to keep writing to picture, editing MIDI, preparing a score, and mixing an orchestra in one lightweight session.

## Workflow

1. Start with a standard orchestra template. Customize the roster and assign VST instruments such as Kontakt to the articulation slots you need. Save the setup as a reusable template and optionally make it your default.
2. Import picture, set its frame rate and start timecode, and mark dialogue, cuts, or other cue hits. Use the sync-point calculator to propose a tempo and meter map.
3. Compose in the MIDI editor or from connected controllers. Assign an input to one track or distribute live chords across an orchestral selection.
4. Work between **Arrange** for the whole cue, **Edit** for linked notation and MIDI, **Score** for the conductor score and parts, and **Space** for placement, room sound, and the effects mix.
5. Print the conductor score, one selected part, or the complete set of individual parts.

## Project docs

- [Product specification](docs/product-spec.md) covers workflows, feature behavior, and edge cases.
- [Technical architecture](docs/architecture.md) records proposed data models, timing rules, and decisions to validate on both platforms.
- [Implementation milestones](docs/milestones.md) sequences the work and defines how to verify each release gate.

## Build and test

The Milestone 0 executable is a C++20 smoke target. It prints the project version and builds without third-party C++ libraries.

Use CMake 3.25 or newer and run the workflow for your platform from the repository root. [CMake workflow presets](https://cmake.org/cmake/help/v3.25/manual/cmake-presets.7.html#workflow-preset)

| Platform | Toolchain | Command |
| --- | --- | --- |
| macOS | Xcode with its macOS SDK selected | `cmake --workflow --preset macos` |
| Windows x64 | Visual Studio 2022 or Build Tools with the Desktop development with C++ workload and a Windows SDK | `cmake --workflow --preset windows` |

Each workflow configures a project under `build/`, compiles the Debug executable, and runs the CTest smoke test. The GitHub Actions workflow uses the same presets.

### Build verification

GitHub Actions built commit `018c656` and passed `session_daw.smoke` on both platforms on December 30, 2026.

| Platform | Toolchain | Result |
| --- | --- | --- |
| macOS 15 arm64 | Xcode 16.4 | [1 of 1 tests passed](https://github.com/ThePaulin/Session-DAW/actions/runs/52863405884/job/163650396982) |
| Windows Server 2022 x64 | Visual Studio 2022, MSVC 19.44 | [1 of 1 tests passed](https://github.com/ThePaulin/Session-DAW/actions/runs/52863405884/job/163650396536) |

A clean local build on macOS 26.6.1 arm64 with Xcode 26.3 and CMake 3.31.6 also passed. The executable printed `Session DAW 0.1.0`.

## Status

The native build is verified on both platforms. The [Milestone 0 verification record](docs/milestone-0-verification.md) covers the prototypes, benchmarks, initial platform decisions, and the manual Kontakt check.
