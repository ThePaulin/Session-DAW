# Implementation milestones

The milestones build from platform feasibility to an end-to-end film cue. Each exit gate applies on macOS and Windows unless it names a platform-specific case. The [product specification](product-spec.md) defines the workflow, and the [technical architecture](architecture.md) records the provisional implementation.

## Design review for each milestone

Read the [functional design specification](session_daw_design_spec.md) for interactions and cross-view state. Use the [visual design bible](session_daw_visual_design_bible.md) for tokens, typography, layout, and control states. Open the reference image for each affected view and identify the visible states and interactions the milestone will deliver.

| View | Reference | Milestone focus |
| --- | --- | --- |
| Arrange | [Arranger](arranger.png) | 1 and 3 cover grouped tracks, clips, conductor and picture lanes, and the calculator. 4 adds record-arm controls. 6 adds mixer-backed track controls. |
| Edit | [Editor](editor.png) | 2 covers linked notation, piano roll, velocity, CC, and articulation slots. 4 covers recording and input states. 7 reviews the articulation map and lane against the end-to-end cue. |
| Score | [Score](score.png) | 5 replaces the staff layout preview with notation tools, engraved score and parts, and the score inspector. |
| Space | [Space](space.png) | 6 replaces the stage roster preview with placement, room sound, effects and family buses. |

Use the milestone scope for delivery and the product specification and architecture for compatibility and engine constraints. Treat the cue, patches, and meter values in the images as examples. Use the live session for workspace content. Document any differences between implemented behavior and the references in the verification record. When a difference changes product behavior, update the relevant spec and exit gate alongside the code.

For each UI milestone, capture the affected views at the minimum and normal window sizes. Check pinned global tracks, transport and selection across view changes, family colors, and the states used by the milestone. Record the capture location, cue and reproduction steps, comparison results, and remaining work in `docs/milestone-N-verification.md`. The `--verify-milestone-1 --artifacts <directory>` desktop check captures all four view shells. Milestones 2, 3, and 4 also accept `--artifacts` with their fixture arguments for editing and picture-specific captures.

### Design baseline after Milestone 3

- **Shared shell and Arrange.** The compact transport shows cue position, tempo, meter, key, and source timecode and frame rate when picture is available. All views share the collapsible Marker, Tempo, Time Signature, Key, and Video drawer. Arrange uses family-colored roster rows and MIDI previews. Harp and Celesta join the factory roster in Keyboards / Harp. The video lane shows source timecodes and a sampled filmstrip. The tempo lane displays the session's stepped tempo map. Editable graphical ramps still need timing work.
- **Edit.** The split notation and piano roll, grid, controller lane, and current slot workflow use the shared palette. The articulation lane, pass-through keyswitch mapping, combined techniques, and multi-lane CC layout require their own model and dispatch work. Carry those requirements into release planning and verify them against existing per-note slot playback.
- **Score and Space.** The roster provides the staff layout preview and schematic stage. The Score workspace shares its measure positions, horizontal zoom and scrolling, and playhead with Global Tracks. Notation editing, page controls, acoustics, spatial placement, and the mixer follow the Milestone 5 and 6 gates below.

## 0. Platform feasibility and benchmarks

- Create a reproducible native build and test setup for both operating systems. Decide the supported OS versions, architectures, plug-in formats, audio and MIDI backends, and picture formats.
- Prototype MIDI input to a VST instrument and pass that audio into a VST effect. Verify discovery, a plug-in editor, independent instances, and state save and restore. Run the same test with a representative licensed Kontakt library where authorized.
- Prototype exact picture seeks, including fractional frame rates and nonzero timecode. Compare notation options by generating a sample film cue and transposed part. Decide the approach to video, notation, plug-in fault isolation, and distribution licensing.
- Define repeatable sample sessions and set responsiveness, memory, audio, and video budgets based on representative machines.

**Exit gate** — Both systems can build and run the prototypes. A Kontakt instance can recall a patch and play from MIDI, an effect can process the result, the picture prototype identifies the requested frame, and a chosen notation approach can produce a basic conductor score and part. Record the decisions, measured baselines, compatibility matrix, and open risks.

See the [Milestone 0 verification record](milestone-0-verification.md) for results and the manual test procedure.

The licensed macOS Kontakt check is deferred because Kontakt could not be installed on the test Mac. It stays open and does not gate Milestone 1. The licensed Windows check passed, with a save and recall responsiveness issue recorded for follow-up.

## 1. Session foundation and Arrange

Depends on Milestone 0.

- Implement the versioned project model, file save and reopen, undo and redo, transport, and shared selection. Establish the audio clock and musical time conversion.
- Deliver Arrange with an editable orchestra roster, timeline regions, and persistent tempo, meter, key, and marker tracks. Add the shared conductor area and navigation to all four view shells.
- Ship the blank factory orchestra. Support templates-folder save and open, default selection, and restoring the factory default. Establish the placeholder and recovery behavior for unavailable external resources.

**Exit gate** — Create a cue from the factory template, revise its roster, edit a region and a conductor event, and reopen it with the same timing and selection behavior. Save two independent user templates, change the default, and switch back to the permanently available factory blank. Verify conductor track visibility in all four views.

See the [Milestone 1 verification record](milestone-1-verification.md) for results and the desktop walkthrough.

## 2. Edit, VST instrument slots, and note articulation

Depends on Milestone 1.

- Deliver linked notation above the piano roll with note entry and edit operations, selection, quantization, velocity, CC lanes, and articulation controls.
- Integrate VST instrument hosting. Add the full articulation catalog on each track, Sustain enabled by default, independent saved state per slot, on-demand activation and recall, and loading and missing-dependency feedback.
- Wire session and template recall for loaded and dormant slots. Verify playback and overlapping patch routing, including controller state and note releases across articulation switches. Validate Milestone 0 budgets on a working session and finalize targets for the release tests.

**Exit gate** — Configure Sustain and at least two disabled articulation slots with different patches on a track. Reopen the project and the saved template, observe only Sustain active, and assign one articulation to one note and another to a multiple-note selection. Exercise selection, playback and seek across the different articulations, including overlapping notes and an unavailable patch. Verify note and CC edits survive reopen and MIDI and notation agree.

See the [Milestone 2 verification record](milestone-2-verification.md) for the desktop walkthrough, acceptance coverage, and release performance targets.

## 3. Video and sync-point calculator

Depends on the Milestone 1 transport and conductor model.

- Implement the video track, transport-linked preview, frame stepping and scrubbing, source timecode, and placement offset. Add frame-locked markers alongside beat-locked markers.
- Deliver the sync-point calculator with tempo and meter proposals, locked regions, per-hit tolerances, preview, and undoable application. Include intelligible results for infeasible input.

**Exit gate** — Import picture with a nonzero starting timecode and pin markers to specific frames. Confirm that tempo edits move beat-locked markers relative to picture and preserve frame-locked markers. Fit a multi-hit cue whose allowed solution includes a meter edit and verify frame errors against playback. Test an infeasible set, undo the proposal, and repeat seek, loop, and frame-step tests at supported fractional and integer frame rates.

See the [Milestone 3 verification record](milestone-3-verification.md) for the picture and calculator walkthrough and acceptance coverage.

## 4. MIDI devices, groups, and orchestral input

Depends on Milestone 2. Can proceed alongside Milestone 3.

- Add device discovery, per-device input, named multi-device groups, filters, recording, and monitoring. Support a keyboard and expression pedal in one group.
- Implement chord capture with sounding-range checks and the Per voice and Full allocation modes. Expose allocation results and range conflicts. Record assignments to individual destination tracks and preserve releases, pedal and CC handling, and disconnect recovery.
- Follow the Arrange reference for track record-arm indicators and the transport record state. Keep input routing and recorded MIDI visible in the Edit view.

**Exit gate** — Record from separate devices and then a keyboard-plus-expression group. With a selection of instruments of different ranges, test single pitches, chords smaller and larger than the instrument count, and an out-of-range chord. Verify that Per voice caps assignments by played voices, Full supplies all playable tracks including from a single pitch, and release events reach the original tracks after routing changes and device disconnects. Measure live monitoring latency.

See the [Milestone 4 verification record](milestone-4-verification.md) for the MIDI walkthrough, design review, and platform results.

## 5. Score and print

Depends on the shared notation data from Milestone 2. Uses picture information from Milestone 3.

- Deliver score and part editing for notes, rests, articulations, and annotations. Add conductor grouping, transpositions, visible cue and timecode indications, rehearsal marks, measure numbering, and controls for spacing, page turns, and multimeasure rests.
- Deliver preview and print actions for the conductor score, one part, and all parts. Validate part names and ordering, page sizes, readable breaks, and film-session conventions with realistic sample cues.
- Use the Score reference for the notation palette, cream score page, selection popup and inspector. Route page and note navigation through the shared transport and selection. Keep barlines and the playhead in the interactive score aligned with Global Tracks through zoom, scrolling, and playback.

**Exit gate** — Edit a transposing instrument in Score and verify the session event, MIDI view, and written part reflect the edit. Verify film annotations, rest grouping, and articulations in preview. Print all three output modes and review the conductor score and parts for legibility and consistency with a copyist or orchestrator.

See the [Milestone 5 verification record](milestone-5-verification.md) for the score and printing walkthrough, design comparison, and open acceptance checks.

## 6. Space and mix

Depends on the channel and plug-in host established in Milestone 2.

- Deliver the stage view with individual and section placement, audible position and room sends, and bus controls. Add occupied-room tone as an independently controllable layer.
- Host ordered VST effect slots with state recall and bypass on channel paths, room return, and master. Validate routing, effect latency, and interaction with transport and picture.
- Use the Space reference for the room/acoustics panel, radial stage, microphone and section callouts, effects rack, and family-colored buses. Show live mixer and placement data in those controls.

**Exit gate** — Move an instrument and a section and verify their audible placement. Add and mute room tone, insert a third-party reverb and another VST effect, and verify saved placement, levels, bypass, and plug-in state after reopen. Confirm timing stays within the cue's agreed tolerance with the effects enabled.

See the [Milestone 6 verification record](milestone-6-verification.md) for the Space and Arrange walkthrough, signal measurements, and platform results.

## 7. End-to-end beta and release

Depends on Milestones 1–6.

- Walk through orchestra setup with real plug-ins, a video cue with sync constraints, live and edited MIDI, notation and scoring, stage mixing, and all print modes.
- Test supported OS and hardware configurations. Exercise multicore processing, GPU-assisted rendering and video when available, and fallbacks on lower-resource devices. Tune the startup, loading, editing, and playback paths against the benchmark sessions.
- Validate install and updates, project recovery, missing plug-ins and media, reopening older project versions, and audio or MIDI device changes.
- Review all four reference views with the same cue. Revisit the design baseline above and track remaining behavior or visual gaps against the release scope.

**Exit gate** — The complete cue workflow runs on both operating systems. The compatibility matrix and benchmark results meet the platform and performance targets established earlier. Release packages install successfully, example sessions reopen with usable recovery for missing resources, and score and part outputs pass the engraving review.
