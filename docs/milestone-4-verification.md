# Milestone 4 verification

## Desktop walkthrough

1. In Arrange, select a pitched instrument and open **MIDI Inputs → Track Input**. Choose a connected keyboard. Select a second instrument and assign the second device. Use **Input Channel** and **Input Message Filter** to check that a message on a rejected channel or of a rejected type does not enter that track. An assigned instrument slot provides audible monitoring.
2. Arm each destination with its **R** button. Click the red transport button or press Shift+R to record. Send notes and CCs from each device. Press **Stop** to commit the take and return to cue start, or click Record again to finish the take and keep playback running. The selected take opens in **Edit**, where its notation, piano-roll notes, velocities, and CC data are editable. Undo and redo the take as one command.
3. Open **MIDI Inputs → Device Groups → New Device Group**. Include the keyboard with **Notes only** and the expression pedal with **CC only**. Select their channels. Assign the group as the input on Flutes, Tuba, and Violin I. Their factory sounding ranges are 60–96, 26–65, and 55–103. Keep all three armed and select CC11 in Edit. Play from the keyboard and move the pedal. Each armed track that accepts the pedal receives expression, including a track without a note in a particular chord.
4. Choose **Per voice** and use the default 20 ms chord window. Try MIDI pitches 62, then 48 and 84, then 48, 62, 72, and 84 together. Expect one, two, and three assignments. Play pitches 0 and 2 together to check the range conflicts. Review **MIDI Inputs → Last Allocation** for the receiving instrument, played pitch, sounding pitch, and unassigned pitches.
5. Choose **Full** and repeat with one note, a two-note chord, and a four-note chord. All three tracks receive playable chord tones. A single MIDI pitch 54 can be played at octave 66 by Flutes and Violin I, and at 54 by Tuba. To force a Full-mode conflict, change Tuba's sounding range to 48–48 and play MIDI pitch 61. Restore Tuba's range after the check. Unpitched tracks participate through an explicit **Map Percussion Note** input and destination pair.
6. Hold a note and sustain, then change the track input or live articulation while the note is held. Release the key and then the pedal. The original instrument and slot receive the releases. Repeat while disconnecting each device. The remaining device stays available for its configured messages. Use **Monitor While Armed** to turn off live instrument playback while preserving recording on that track.
7. Reopen the project and check the recorded notes, CCs, ranges, input assignments, filters, and chord window. Save and reopen an orchestra template to check that it carries the routing into an unarmed cue. For picture loops, start a take just before the loop end and hold a key through the boundary. The take creates a region per pass with the note divided at the boundary.

Direct sends playable input to matching armed tracks without a capture window. Pitched tracks in Direct accept all MIDI note numbers. Per voice matches the exact sounding pitches and maximizes the number of assigned voices. Full may reuse chord tones at playable octaves. A version 4 project stores MIDI configuration and each assigned note and CC point in the receiving region. Versions 1–3 open with MIDI inputs unset.

## Verification coverage

| Exit check | Evidence |
| --- | --- |
| Separate devices and a keyboard-plus-expression group | The fixture records independent sources into two tracks, filters by device, channel and message type, then records the merged input into three tracks and checks velocity, duration, CC11, and sustain. |
| Chords and ranges | The fixture checks single pitches, fewer and more notes than instruments, maximum matching, out-of-range inputs, octave doubling, and explicit percussion mapping. |
| Held notes and disconnects | The fixture renders the VST3 instrument while stopped and while recording. It checks the original track and slot release after input and articulation changes, independent same-pitch sources, sustain release after pedal disconnect, and keyboard disconnect while held. |
| Edits and recall | The fixture checks a single undo and redo for the multi-track take, project reopen, template routing and loop-boundary note and CC behavior. |
| Monitoring latency | The portable test measures the app's MIDI inbox through its instrument render on a scheduled callback at 48 kHz and 256 samples. The native test opens two MIDI sources, exercises disconnect, and measures through the audio device callback. |

Run the native checks with `cmake --workflow --preset macos` or `cmake --workflow --preset windows`. The picture regression also needs the FFmpeg fixture generator described in the [Milestone 3 record](milestone-3-verification.md).

To reproduce the UI review on macOS after building the Debug preset, run the following from the repository root.

```sh
build/macos/session_daw_artefacts/Debug/"Session DAW.app"/Contents/MacOS/"Session DAW" \
  --verify-milestone-4 \
  "build/macos/prototypes/vst3/session_daw_fixture_instrument_artefacts/Debug/VST3/Session Test Instrument.vst3" \
  --artifacts build/milestone-4-artifacts --live-midi
```

Omit `--live-midi` to run the portable callback benchmark. On Windows 11 x64, the live fixture uses two independently removable MIDI loopbacks and a working WASAPI output. Connect each output to its corresponding input. Set the four selectors to the names or identifiers of the actual ports. Build the Windows Debug preset, then run from the repository root in PowerShell.

```powershell
$env:SESSION_DAW_TEST_KEYBOARD_INPUT = 'Keyboard loopback input'
$env:SESSION_DAW_TEST_KEYBOARD_OUTPUT = 'Keyboard loopback output'
$env:SESSION_DAW_TEST_EXPRESSION_INPUT = 'Expression loopback input'
$env:SESSION_DAW_TEST_EXPRESSION_OUTPUT = 'Expression loopback output'
$daw = 'build/windows/session_daw_artefacts/Debug/Session DAW.exe'
$instrument = 'build/windows/prototypes/vst3/session_daw_fixture_instrument_artefacts/Debug/VST3/Session Test Instrument.vst3'
$run = Start-Process $daw -NoNewWindow -Wait -PassThru -ArgumentList `
  "--verify-milestone-4 `"$instrument`" --artifacts build/milestone-4-windows-artifacts --live-midi"
$run.ExitCode
```

When prompted, remove the expression endpoint first and the keyboard endpoint second. Remove each USB interface or virtual port so it disappears from device discovery. Unplugging a DIN cable while its interface remains connected leaves the endpoint available. The fixture reports native callback latency and exits with code 0 when both disconnect checks and the recording checks pass.

## Design review

Reviewed **Orchestral Input Cue** in Arrange and Edit at **960 × 650** and **1280 × 800**. The fixture records the two separate devices, then a keyboard and expression group feeding Flutes, Tuba, and Violin I. It records a two-pitch chord with Full allocation and varies CC11 during the held notes. It reopens the project, selects the grouped Flutes take and its MIDI note in Edit, and repeats the view and record-state checks at both sizes.

The macOS captures are in `build/milestone-4-artifacts`, and the hosted Windows captures are in `build/milestone-4-windows-final-review`. Each size includes Arrange armed, Arrange recording, Edit armed with the selected take, and Edit while the transport is recording. The device-group capture shows the two member filters. The reference images show a film cue with a larger roster and picture. This fixture uses three live roster entries, a cue marker, the default conductor values, and an empty Video lane. [Arrange reference](arranger.png) [Edit reference](editor.png)

- Arrange uses a red outlined **R** for an armed track and a filled red **R** during a take. The track family colors and MIDI previews remain visible beside those indicators. The compact plug-in label truncates to fit the track header.
- The shared transport uses one red button for recording and displays **Pause** while the take is rolling. The stop control remains available. The check switches between Edit, Arrange, Score, and Space and compares the selected region, note selection, and musical position. Marker, Tempo, Time Signature, Key, and Video remain pinned in every view.
- Edit displays the input and record state beneath the instrument output and MIDI channel. Finalized MIDI appears in the existing linked notation and piano roll, with expression points in the CC11 lane. Device filters, allocation mode, and the last assignment list sit in **MIDI Inputs**, outside the score and piano-roll canvas.
- Mute and Solo remain part of the Milestone 6 mixer work. The stepped controller lane, separate slot map, and the later articulation-lane work follow the [design baseline](milestones.md#design-baseline-after-milestone-3).

## Platform results

The local macOS Debug and Release suites each passed all five acceptance checks. The MacBook Air M1 ran at 48 kHz with a 512-sample buffer. The native fixture measured 24 events in each mode from sending the CoreMIDI message to the first nonzero output in the Core Audio callback. Speaker and interface delay are outside this measurement. The built-in output reported 1,620 additional latency samples.

| Mode | Native median | Native p95 | Native maximum |
| --- | ---: | ---: | ---: |
| Direct | 3.83 ms | 6.55 ms | 10.87 ms |
| Per voice, 20 ms window | 25.59 ms | 27.79 ms | 29.11 ms |
| Full, 20 ms window | 26.23 ms | 28.51 ms | 29.20 ms |

The external-loopback path also passed on macOS with two independently published CoreMIDI loopbacks. It recorded the inputs separately and as a group, then removed each endpoint while recording. The Core Audio callback p95 was 7.02 ms in Direct, 28.61 ms in Per voice, and 29.85 ms in Full at 48 kHz and 512 samples.

A native macOS rerun with Bluetooth output at 48 kHz and 512 samples measured p95 of 7.03 ms in Direct, 29.39 ms in Per voice, and 28.88 ms in Full. One Direct callback sample took 371.68 ms.

Hosted macOS arm64 and Windows Server 2022 x64 each passed all five Debug checks on commit `6a8a824`. Both runners also generated the Arrange and Edit captures and ran 24 events in each mode through the portable fixture at 48 kHz and 256 samples. The figures below measure from the MIDI inbox to the instrument render on a scheduled callback. [GitHub Actions run](https://github.com/ThePaulin/Session-DAW/actions/runs/53069019336)

| Mode | Windows p95 | macOS p95 |
| --- | ---: | ---: |
| Direct | 5.09 ms | 24.18 ms |
| Per voice, 20 ms window | 27.77 ms | 45.14 ms |
| Full, 20 ms window | 28.10 ms | 50.07 ms |

The native Windows MIDI and WASAPI device test was skipped with approval. A Windows test host was unavailable, and the hosted runner lacks the required endpoints. The native fixture remains available for a device test. [Hosted runner audio limitation](https://github.com/actions/runner-images/issues/6983)
