# Milestone 3 verification

Session DAW 0.4.0 adds the Arrange video track, source-frame markers, a transport-linked preview, and the sync-point calculator. Version 3 projects store picture timing, anchors, loop endpoints, and the precise playhead position. Version 1 and 2 projects open with musical markers and no picture. Orchestra templates carry the original roster and instrument setup into a fresh cue.

## Desktop walkthrough

1. In Arrange, double-click the Video row or select it and choose **Import Picture** in the inspector. Import a local constant-frame-rate H.264 MOV or MP4. Supported rates are 24, 25, 24000/1001, and 30000/1001. Desktop installers include FFmpeg. Unpackaged builds look for FFmpeg 7.1 or later through `SESSION_DAW_FFMPEG`, a standard Homebrew path, or `PATH`. Fixture generation also requires `libx264`. [Desktop installers](desktop-installers.md)
2. Verify the detected frame rate and source start timecode. A clip without a timecode tag starts at `00:00:00:00`. Enter a source timecode override or a signed placement in source-rate frames and apply the changes. Positive placement puts source frame zero after the start of the cue.
3. Scrub the ruler, the Video row, or the preview slider. Use **<** and **>** next to the preview or Alt/Option with the arrow keys to step one frame while paused. Click the source timecode to locate a frame directly. Set the loop in and exclusive loop out in source frame indices in the Video inspector, select **On**, and play through the loop.
4. Choose **Add Frame Marker** from the Video inspector or the frame-locked marker command in **+ Event**. In the marker inspector, switch between **Musical beat** and **Picture frame** and enter the corresponding position. Edit tempo and confirm that musical markers move against the picture while frame markers retain their source timecode. A frame marker's displayed bar and beat follow the conductor map.
5. Open **Sync Points**. Select frame markers and set their priorities and tolerances. The target is optional and accepts a bar or bar and beat such as `4.2`. Specify minimum, desired and maximum tempos. Enter allowed meter edits such as `3/4, 4/4`, or leave that field blank to keep the existing meter map. Enter locks one per line, for example `both 1.1 3.1`. A lock uses the current score's musical positions with an exclusive end, and its lane can be `tempo`, `meter` or `both`.
6. Click **Preview Fit** to compare target timecodes with proposed beats, predicted frames and signed errors. Positive error means the proposed beat is late. The conductor edit list includes added, changed and removed events. Failed constraints appear beside their hits. Apply a feasible proposal and undo once to restore the original tempo and meter together.
7. Reopen the cue and check the displayed source frame. If the file moved, select the Video row and choose **Relink Picture**. Relinking requires the same frame rate and frame count and preserves placement and labels. Replacement reads the new file's timing and retains source frame indices for existing markers. Removing the clip converts its markers to musical positions.

FFmpeg indexes source timestamps on both platforms and handles Windows decoding. On macOS, AVFoundation can reuse an open clip to serve frame-accurate preview requests. FFmpeg decodes from a preceding keyframe when native decoding cannot provide the indexed frame. Input with irregular packet cadence needs to be conformed before import. [AVFoundation frame precision](https://developer.apple.com/documentation/avfoundation/creating-images-from-a-video-asset)

The preview uses video from the source file and Session DAW audio for the cue. The calculator searches a bounded set of beat, tempo and legal barline meter candidates and reports the closest candidate it found when a fit misses constraints.

## Automated checks

| Exit gate | Evidence |
| --- | --- |
| Source timecode and placement | Imports four numbered 1920×1080 H.264 fixtures across MOV and MP4 and reads their embedded start timecodes. Checks 29.97 drop-frame label skips, 24-hour rollover, long-GOP seek and VFR rejection. |
| Frame and beat anchors | Compares both anchor types before and after a tempo edit. Checks placement, source timecode, markers, playhead, and loops on reopen. Moves the underlying file and verifies picture relinking. |
| Multi-hit fit, infeasibility, and undo | Drives the desktop calculator with three constrained hits. Runs with and without an allowed meter edit, checks lock behavior and hit diagnostics, and verifies one-command undo and redo. |
| Playback and picture | Checks exact decoded frame pixels for 20 uncached seeks at each supported rate, plus ruler and slider scrubbing, frame steps, and loop playback. Measures VST3 audio onsets against the preview's frame errors and verifies the loop wraps within an audio callback. |

Run `cmake --workflow --preset macos` or `cmake --workflow --preset windows`. The model check runs without FFmpeg. The picture check uses Python 3 and FFmpeg with `libx264`. The native GitHub Actions workflow provisions the same fixture dependency on both runners. Debug checks frame accuracy and transport behavior. Release also enforces the 100 ms p95 seek budget at each supported rate.

```sh
cmake --build build/macos --config Release
ctest --test-dir build/macos -C Release -R session_daw.milestone_3 --no-tests=error -V
```

On Windows, substitute `build/windows`. Run `prototypes/picture_acceptance.py` with the built app, the compiled instrument fixture, and `--artifacts` followed by an output directory to capture Arrange and the proposal preview.

## Release results

Commit `9e42785` passed all four tests on the local Apple M1 MacBook Air with 16 GiB RAM, macOS 26.6.1, Xcode 26.3 and FFmpeg 7.1. The Windows Server 2022 x64 runner passed all four Debug tests and both Milestone 3 Release tests. [Windows verification](https://github.com/ThePaulin/Session-DAW/actions/runs/52967793638/job/163996066547)

Each seek was measured from the desktop transport command to preview delivery with its frame cache cleared. Each platform passed 20 uncached seeks per rate with zero frame error. AVFoundation delivered all 80 measured frames on the local Mac.

| Rate | Local macOS p95 | Hosted Windows p95 |
| --- | ---: | ---: |
| 24 | 24.9 ms | 58.0 ms |
| 25 | 25.1 ms | 55.1 ms |
| 24000/1001 | 25.3 ms | 57.0 ms |
| 30000/1001 drop-frame | 25.1 ms | 55.0 ms |

## Design refresh verification

The macOS Debug build passed all four native acceptance tests. The desktop checks verified that switching views preserves selection and position, all five global tracks are pinned, the drawer and inspector can collapse and reopen, and the picture preview and source timecode stay above the timeline. The picture fixture verified that the transport can switch the saved loop range off and back on and that relinking generates filmstrip thumbnails. Windows validation of this design refresh is pending.

The fixture captures in `build/design-review` were reviewed against the four reference views at 1280 × 800 and 960 × 650. The **Gate Cue** fixture shows the shared shell, conductor edits, the linked Edit panes, the staff layout preview, and the Space roster. The **Articulations** fixture shows selected notes, routing, and controller data in Edit. The **Sync Cue** fixture shows the sampled filmstrip, source timecode, picture preview, and calculator. Use `--verify-milestone-1 --artifacts <directory>` for the four shared views and the fixture commands described above for the detailed captures.

The current score and stage reflect the live track roster. The notation palette, engraving and printing follow Milestone 5. Room sound, editable stage placement and mixing follow Milestone 6. Other visual and interaction differences are listed in the [design baseline](milestones.md#design-baseline-after-milestone-3).

The Score layout gives the cream page more room with a narrower roster and inspector, a shorter toolbar, and denser pinned global tracks. The [Score reference](score.png) guides the three-column layout. The current side panels show the live roster and selection inspector. The updated **Gate Cue** captures in `build/score-layout-review` show 39% more visible paper area at 960 × 650 and 29% more at 1280 × 800. The macOS Debug acceptance suite passed all four checks, including selecting a tempo event in the shorter Score drawer.

The Score and Global Tracks use the same horizontal positions for each measure and the playhead. The **Gate Cue** desktop check compares rendered columns at measure 1 and across the 4/4 to 3/4 change, then repeats the alignment check after zooming in and advancing playback far enough to scroll the view. The `--verify-milestone-1 --artifacts <directory>` run includes `score-playback-follow.png`.
