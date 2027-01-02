# Technical architecture

This is a proposed design. Validate the host, playback, and engraving choices before committing to their dependencies or project-file contracts.

## Desktop foundation

Start the feasibility work with a native C++ desktop host and evaluate JUCE for the app shell, audio and MIDI I/O, and VST3 hosting. VST3 is the proposed initial plug-in target. Verify the intended Kontakt versions, architectures, host and SDK licensing, and plug-in state recall on macOS and Windows. Evaluate platform video facilities behind a common interface. Compare engraving options using the same conductor-score and part fixtures before selecting an engine. Record supported OS versions, CPU architectures, media formats, and plug-in formats after the spikes.

Keep the project, editing commands, conductor maps, and chord allocator testable outside the desktop shell. The app shell coordinates four views against a single session. Platform adapters own audio devices, MIDI discovery, video decoding, and printing. A host service owns plug-in discovery, instantiation, state recall, GUI windows, and processing configuration.

## Session and template data

| Model | Contents and ownership |
| --- | --- |
| Session | Versioned document, tracks, regions, conductor maps, picture reference, stage, routing, and annotations. Store external resources as relinkable references and use stable IDs for cross-references. |
| Instrument track | Roster metadata, stable articulation slot IDs, input assignment, stage position, mixer routing, and score staff mapping. Store transposition and pitched or unpitched range information with the track. |
| MIDI region | Musical-time position and duration, note events, and controller events. Notes carry stable identity, sounding pitch or percussion map entry, onset, duration, velocity, and articulation ID. |
| Score | Shared musical notes, score voices and notation overrides, written rests, score or part annotations, and page layout. Score and part layout can differ while both reference common notes. |
| Conductor | Tempo segments, meter changes, key changes, and markers. A marker carries either a musical position or a picture-frame reference as its authoritative anchor. |
| Media and mixer | Picture timing metadata, room-tone reference, placement and bus routing, and ordered effect slots. Plug-in slots store descriptors and opaque state blobs associated with the plug-in identity. |
| Template | Track roster, articulation bindings, plug-in state, routing, and editable setup defaults. A template produces an independent new session. Register the factory blank template separately and persist the chosen default in preferences. |

Apply changes through undoable commands. A note changed in either editor updates its common event. Score spelling, voice, rest layout, and notation quantization have separate representation so engraving can preserve expressive playback offsets. Adopt file versioning and atomic saves early. Retain opaque plug-in state and media links when a dependency is missing, leave the rest of the document editable, and support relinking or rescanning. Preserve unknown legacy data during migration where practical.

## One transport, three time domains

| Domain | Purpose |
| --- | --- |
| Musical time | Quarter-note position for MIDI, tempo, and meter. Use a precision and representation that can round-trip imported timings and represent scored tuplets. Convert to bar, beat, and subdivision through the meter map. |
| Audio time | Elapsed time and integer sample positions for playback and recording. The audio transport is the playback clock when the audio device is active. |
| Picture time | Integer source frame index plus frame-rate and timecode metadata. Keep source start timecode and its placement in the session as separate values. |

Integrate elapsed time over the tempo map and provide inverse conversion for locating a musical position from audio time. Meter controls bar and beat labels and the legal positions for meter changes. Tempo controls elapsed time for a given musical position. Start with constant tempo per segment and test conversions at tempo and meter boundaries. Recompute derived positions when conductor maps change.

Represent frame rates as rationals. Timecode is a label for a frame index, including drop-frame numbering where supported. Use the session placement offset to translate frame positions into elapsed time. Use source presentation timestamps for decoding and cadence checks. Establish a validated policy for variable-frame-rate picture, such as conforming to a declared editing frame rate before enabling frame-locked work. Exercise frame rates such as 24, 25, and 30000/1001 with nonzero source timecode and session offsets.

Keep the playback clock continuous when presenting video. Schedule decoded frames against transport time and render the selected frame for seek and scrub. On seek or loop, flush stale decoder output and rebuild active notes, controller values, and loaded-instrument readiness at the new position. Validate plug-in delay compensation and picture presentation together so predicted and heard hits agree.

### Sync-point search

Start with a bounded search over candidate cue tempos and legal hit positions, including explicit bar or beat targets. For each transition between hits, consider the elapsed picture time, the available musical distance, admissible tempo changes, and candidate bar lengths. Meter changes must land on permitted boundaries, with pickups or partial bars represented explicitly if supported. Limit the search with the user's allowed tempo and meter ranges and locked regions.

Rank feasible maps by user preferences for intended tempo, size and number of tempo changes, meter complexity, and residual hit error. Evaluate all hit errors after the proposed map is built using the same musical-to-picture conversion as playback. Keep locked events fixed. Report missed constraints on candidates that cannot meet tolerance and show the times and frame errors before any edits are applied. Store a confirmed tempo and meter proposal as one undoable command.

## MIDI input and articulation routing

Timestamp device events on receipt, normalize their time to the transport, and keep source and channel identity in the live router. A named input group merges filtered event streams. Disconnect a source by releasing its outstanding note routes while leaving the other sources active.

The chord allocator takes a capture window, selected tracks, ranges in sounding pitch, and recent voice assignments. A matching step can maximize playable assignments in Per voice mode, then select by continuity and deterministic instrument order. Full mode may reuse chord tones and transpose by octave to include every playable instrument. Pitch and range conversions happen once per candidate. Make the capture latency adjustable and measure it during input testing.

Keep a route ledger for active notes so the release returns to each destination track and articulation instance used at note-on time. Use per-source, per-channel event identity for repeated pitches. Keep controller state per route, initialize newly active slots with relevant values, and send note-offs and pedal releases before unloading a slot. Persist assigned notes on their destination tracks when recording.

## Audio and plug-in lifecycle

Maintain explicit unassigned, disabled, loading, ready, and unavailable slot states. Enable Sustain by default. Restore a requested articulation's saved state on a host-approved thread. Look ahead before playback at a known start or seek position so required patches have time to load. When a patch is pending or unavailable, surface the affected slot and its notes while keeping the transport and other tracks usable. Cache activated instances within a resource budget and release idle or explicitly disabled slots when voices and tails permit.

Scan plug-ins outside the main UI process where feasible and retain scan results. Diagnose and recover from failed scans, missing plug-ins, missing libraries, and incompatible state. Evaluate fault isolation for plug-in processing and its latency cost in the host spike.

Hand immutable processing plans or bounded commands to the audio thread. Keep disk I/O, allocation, plug-in loading, and blocking waits off the callback. Reconfigure routing and switch active plans at safe boundaries. Schedule independent processing branches across available cores only when it fits the audio deadline. Instrument and section channels feed the stage-adjusted mix, room return, and master. Effect inserts retain ordering, latency, bypass, and state. The room-tone layer has independent level and mute controls.

Project version 6 stores instrument placement, family channels, room settings, microphones, and ordered VST3 slots. Earlier versions keep their neutral output until spatial placement is enabled. Mono and stereo inserts use the main audio buses. Post-instrument sends follow the family fader and branch before family inserts. The master receives the family buses, stereo room return, and occupied-room layer.

Playback aligns instrument routes, family paths, the parallel room return, and the independent room-tone input using reported processing latency. Bypassed inserts retain an equally delayed dry signal. On start, locate, and a change in total processing latency, the device clock holds the cue through the compensation pre-roll. Picture continues to follow that clock. Loop note chase happens on the render timeline so the compensated output crosses the loop boundary in sync. Plug-in tails may carry through a loop or seek.

## Notation and printing

Feed the same engraving model to Score, print preview, and the three print modes. Evaluate engines against transposed instruments, voices, beams and tuplets, explicit and multimeasure rests, articulations, annotations, rehearsal marks, timecode labels, and system and page breaks. Give Score and Edit incremental layout so an edit can regenerate the affected systems while the transport runs. Run sample conductor scores and parts past a film-music copyist or orchestrator before locking defaults.

The desktop renderer draws SMuFL symbols from Bravura 1.482 with JUCE. This uses the existing timeline's exact horizontal coordinates for interactive barlines, and the same score content in a separate layout for print. Verovio provided the Milestone 0 interoperability and engraving prototype. Project version 5 adds score layout, written rests, markings, and per-note voice and ornament. MIDI notes retain sounding pitch and performance timing. Each selected staff's written pitch is derived from the instrument metadata. Earlier projects load with the default score settings.

The conductor score has its own layout, and each part can override its own paper, spacing, and page turns. Print preview opens a cue snapshot. Page navigation can locate the corresponding bar in the shared transport. macOS produces a Quartz PDF and prints through PDFKit and AppKit. Windows renders the same page descriptions through the native GDI print job and saves 216 dpi PDF pages from preview. [Bravura license](../assets/score/OFL.txt)

## Performance and diagnostics

Measure callback deadlines and underruns, transport and seek latency, plug-in readiness, UI frame time, project open time, resident memory, and video frame selection error. Profile a factory blank session, a typical cue, and a larger template with most articulation slots dormant. Record the track and plug-in counts, media format, buffer size, machine, and CPU/GPU capabilities with each result. Use CPU and software-rendering fallbacks when acceleration or spare cores are unavailable. Keep benchmark fixtures independent of commercial library content, and run separate compatibility checks with authorized Kontakt installations.
