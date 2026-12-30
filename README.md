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

## Status

Project definition and implementation planning are in place. Application development starts with the cross-platform feasibility milestone.
