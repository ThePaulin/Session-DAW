# Product specification

## Audience and workflow

Session DAW serves film and orchestral composers and orchestrators working from a MIDI controller, a score, or both. The main workflow runs from orchestra setup through writing to picture, note-level articulation and expression, spatial mixing, and delivery of readable session parts. macOS and Windows are both release targets.

## Orchestra templates and VST instruments

- A new project opens with a standard orchestra roster grouped into woodwinds, brass, percussion, keyboards / harp, and strings. The factory roster includes piccolo, flutes, oboes, English horn, clarinets, bass clarinet, bassoons, contrabassoon, horns, trumpets, trombones, bass trombone, tuba, timpani, other percussion, harp, celesta, violin I, violin II, violas, cellos, and double basses. The roster and instrument quantities are editable.
- Users can add, remove, duplicate, rename, reorder, and regroup tracks. Each track carries instrument metadata such as written-to-sounding transposition, playable range, staff and clef, and display names. Pitched, unpitched, and staff-only instrument configurations need appropriate defaults.
- Show every entry in the full supported articulation catalog for each instrument, with inapplicable entries identifiable and unconfigured entries available for assignment. Define the catalog with orchestrators using core articulations such as sustain, legato, staccato, and accents, plus instrument-specific techniques such as pizzicato, spiccato, tremolo, and flutter tongue. A slot holds its own plug-in selection and instance state, plus any routing or controller settings needed to recall the intended patch. A single track can use separate Kontakt instances or other supported VST instruments for different articulations.
- Sustain is the initial articulation and the only enabled slot in a fresh setup. An assigned Sustain instance loads for normal use. The other assigned slots start disabled and unloaded. Selecting an articulation for a note requests activation of the slot and restores its saved state, so playback uses the configured patch. Surface loading, unavailable plug-ins or libraries, and unassigned slots clearly. Provide a way to deactivate a slot and reclaim its resources.
- Articulation is stored per note. Selecting several notes and assigning an articulation applies it to each note. Overlapping notes on the same track can use distinct articulations and sound together through their respective slots. The MIDI and notation editors show and edit the same assignment.
- Save a modified orchestra to a templates folder and make it the default for new projects from a template picker. Templates retain the roster, configured plug-in slots and their state, and the routing needed to restore the setup. The factory orchestra template with empty VST slots remains available and can be restored as the default.

## The four views

| View | Primary work |
| --- | --- |
| **Arrange** | See the full composition, its track list and timeline events. Create, move, trim, duplicate, and organize MIDI regions. Inspect picture and navigate between cue markers. |
| **Edit** | See the selected region as notation above a time-aligned piano roll. Edit pitches, positions, lengths, velocity, selection, quantization, MIDI CC curves, and per-note articulations. Keep selection and edits synchronized across both panes. |
| **Score** | Read and edit the multi-staff score and individual parts. Enter and revise notes, written rests, articulations, and annotations. See transposition, voice, and layout changes in the relevant views and print previews. |
| **Space** | Place instruments and sections on a stage, listen to their position in the mix, adjust room tone, and place custom reverb or other VST effects in mixer slots. |

All four views open with **markers, tempo, time signature, key signature, and video** pinned in a shared global tracks drawer. The drawer shows the events around the current position and offers navigation and editing. Transport, current position, and selection carry across view changes, and the picture preview follows the shared transport.

## Writing to picture

- The video track supports importing and replacing a picture reference, setting a placement offset, and displaying its frame rate and start timecode. Allow exact frame navigation and marker placement, along with play, pause, seek, and scrub. A cue can start at a picture timecode other than zero.
- Markers may follow a musical beat or remain pinned to a specific picture frame. A musical marker moves in elapsed time when the tempo changes. A picture marker stays on its frame and its bar and beat are recalculated. Marker edits are visible on the conductor tracks and in the sync calculator.
- The sync-point calculator takes selected picture markers from the marker track and proposes a tempo and, when useful, edits to the time signature track. Let users specify hit priorities, acceptable timing tolerance, tempo limits, allowed meters, and where tempo or meter is locked. An optional target bar or beat makes a musical placement explicit.
- Prefer a map that hits the required frames within tolerance, stays near the desired tempo, and uses manageable meter changes. Preview the resulting tempos, meter edits, target beats, and per-hit error in frames. When the constraints conflict, identify the conflicting hits and show the nearest candidate with its misses. Applying a proposal updates conductor tracks atomically and supports undo.

## MIDI composition and live routing

- Support mouse and keyboard note entry as well as recording and monitoring from connected MIDI devices. Record notes, velocity, and controller data. Provide the expected piano-roll operations, including move, trim, copy, delete, split or join where appropriate, quantize, and undo. CC lanes support drawing, editing, and deleting expression and other controller points.
- Choose individual devices or a named group as a track input. For example, a keyboard and an expression pedal in one group can supply notes and expression to the same tracks. Preserve source identity and MIDI channel for per-device routing, filtering, disconnect handling, and correct pairing of notes and releases.
- For a selected instrument group, detect chord notes within a configurable capture window, consider each track's sounding range, and route or record the results into individual tracks. Show which instruments received notes and identify pitches that could not be assigned.
- **Per voice** assigns at most one instrument per played voice and one voice per instrument for a chord. It maximizes playable assignments within the chord size and instrument count. With a single played pitch, at most one instrument receives it. Prefer consistent voice leading where several assignments are playable.
- **Full** gives every selected instrument a part, including when a single note is played. Assign playable chord tones and use octave doublings where necessary to fit a track's range. If an instrument cannot play any of the pitch classes in its configured range, report the conflict so the user can revise the selection, range, or voicing. Unpitched tracks use an explicit mapping if they participate.
- Recorded notes are editable on each receiving track. Gestures such as sustain pedal and expression follow the intended routing. Changes to selection, articulation, or routing during held notes preserve correct note releases.

## Score preparation and printing

- Maintain a coherent score and part set with linked pitch, rhythm, articulation, and content edits. Support staff groups, instrument labels and abbreviations, transposing instruments, voices, explicit rests, and repositionable annotations. Retain performance timing during engraving edits unless the edit changes the underlying musical position or duration.
- Prioritize readable conductor scores and parts for film sessions. Plan for cue title and identifier, rehearsal marks, hit or timecode indications, measure numbers, tempo and meter changes, multimeasure rests, and page turns. Allow concert or transposed conductor display, transposed parts, and configurable placement and visibility for film-specific annotations.
- Offer print preview and separate commands to print the **conductor score**, **one selected individual part**, and **all individual parts**. Verify spacing, collisions, page breaks, and consistency across the conductor score and generated parts with realistic cue examples.

## Stage and mix

- The stage shows the positions of individual instruments and sections. Dragging one instrument changes its position. Moving a section carries its member instruments with it. The mix follows positioning via pan and room send, with depth or level behavior exposed clearly.
- Provide a dedicated room-tone layer for the occupied room at rest. Users can choose an authorized audio source and control its level and mute state independently from instrument ambience and reverb. Save the source reference and settings with the session.
- Provide VST effect slots for custom reverb and other effects. Start with an ordered insert chain on instrument and section channels, a shared room return, and a master bus. Save effect state, routing, and bypass settings so that reopening a session restores its mix.
- The stage uses stereo panning, distance attenuation, sends, and virtual microphone positions. The room provides adjustable built-in reflections and decay, or an external return for wet-only VST3 reverb. Room-tone sources are short WAV, AIFF, or FLAC loops. The family buses and master report stereo peaks. Track mute and solo are available in Arrange and Space.

## Responsiveness and resource use

Keep navigation, editing, and transport responsive in orchestral sessions. Load instruments on demand and defer background work that competes with playback. Use available CPU cores for independent work and an available GPU for rendering and video acceleration where it helps, with a usable fallback. Measure editor responsiveness, audio stability, memory, and startup on representative lower-resource and multicore machines on both platforms. Set initial budgets during platform feasibility and confirm them with working orchestral sessions before release testing.
