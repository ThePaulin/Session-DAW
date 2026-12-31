# Milestone 0 verification

## Compatibility matrix

| Check | macOS arm64 | Windows x64 |
| --- | --- | --- |
| Native Debug executable and CTest | Pass on macOS 15 in CI and macOS 26.6.1 locally | Pass on Windows Server 2022 with Visual Studio 2022 |
| Release VST3 instrument and effect fixtures | Pass on Apple M1 locally and macOS 15 arm64 in CI | Pass on Windows Server 2022 x64 |
| Installed test app and packaged VST3 fixtures | Pass from the mounted arm64 disk image | MSI install, installed-app self-test, and uninstall passed |
| 1080p H.264/MOV seek and timecode | 52 of 52 seeks matched locally and in CI | 52 of 52 seeks matched |
| Conductor score and B-flat clarinet part | Verovio SVG and LilyPond PDF generated locally; Verovio SVG verified in CI | Verovio SVG verified |
| Licensed Kontakt recall, playback, and effect routing | Deferred and open. Kontakt could not be installed on the test Mac. | Manual pass. Patch save and recall worked, MIDI triggered Kontakt, and the processed result was audible. |

The native build results are for `018c656`. [GitHub Actions run](https://github.com/ThePaulin/Session-DAW/actions/runs/52863405884)

Both installer jobs passed for `8b5f15d`. Sign in with write access to the repository to download the CI-built `Darwin-arm64.dmg` or `Windows-AMD64.msi` from the draft. [Installer build run](https://github.com/ThePaulin/Session-DAW/actions/runs/52868022643) · [Draft installer release](https://github.com/ThePaulin/Session-DAW/releases/tag/untagged-c8d2bf3106bd609fc011)

## Initial platform decisions

| Area | Prototype decision |
| --- | --- |
| OS and CPU | Target macOS 15+ on Apple silicon and Windows 11 on x64 for the initial desktop build. Windows Server 2022 CI verifies the MSVC build. Windows 11 hardware acceptance is pending. |
| Plug-ins | Implement VST3 first using JUCE 8.0.12. Keep states per instance. Use the instrument and gain fixtures as dependency-free inputs to automated tests. The licensed check uses a locally authorized Kontakt VST3 installation. |
| Audio and MIDI | Use Core Audio and CoreMIDI on macOS. Start with shared-mode WASAPI and legacy Windows MIDI on Windows. Verify devices and buffer sizes on desktop hardware. ASIO and Windows MIDI Services are follow-up evaluations. |
| Picture | Start with constant-frame-rate H.264 in MOV or MP4. Use an integer frame index, rational rate, source timecode, and independent session placement. Use a PTS-based seek and decode from an earlier keyframe. The CLI prototype validates H.264 in MOV. Test MP4 import, variable frame rate handling, and long-GOP media as transport work begins. |
| Notation | Adopt Verovio for the interactive engraving prototype. Keep the shared cue model authoritative and use MusicXML for interchange. LilyPond converted the same two MusicXML files and produced one-page PDFs. Its CLI remains a useful print comparison. |
| Fault isolation | Run discovery and validation in a worker process with a host-enforced timeout. Use in-process processing for the initial audio path. Measure worker IPC and added latency before deciding on audio-process isolation. |

Use the MIT terms for JUCE’s bundled VST3 SDK. Choose the JUCE license appropriate for the eventual distribution model and check Verovio’s LGPL terms for the integration selected. Review the exact multimedia build and H.264 distribution terms before shipping. The FFmpeg distribution with `libx264` is used locally by the fixture generator. [VST3 license](https://steinbergmedia.github.io/vst3_dev_portal/pages/VST%2B3%2BLicensing/VST3%2BLicense.html) · [JUCE terms](https://juce.com/legal/juce-8-licence/) · [Verovio license](https://github.com/rism-digital/verovio#license) · [FFmpeg licensing](https://www.ffmpeg.org/legal.html)

## Repeatable baselines and budgets

Release measurements below were taken on a MacBook Air with an Apple M1, 16 GiB RAM, and macOS 26.6.1. The audio benchmark routes one note through a VST3 instrument and effect per active stereo chain, mixes the chains, and processes 375 offline blocks at 48 kHz with 256 samples per block. Peak memory is the process high-water mark. Startup measures instance creation and preparation after discovery.

| Fixture | Active chains | Setup | Peak RSS | Block p95 | Longest block | Blocks over 5.33 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Single route | 1 | 3.5 ms | 22 MiB | 0.003 ms | 0.022 ms | 0 |
| Cue-sized route count | 16 | 44.8 ms | 119 MiB | 0.041 ms | 0.086 ms | 0 |
| Large routing graph | 48 | 127.0 ms | 326 MiB | 0.124 ms | 0.260 ms | 0 |

The picture test used 120-frame, 1920×1080 H.264 clips with B-frames, nonzero source timecode, and a frame ID in the pixels. The 29.97 drop-frame clip verified that `01:01:00;02` resolves to frame 60 after a start at `01:00:58;00`. Timings include FFmpeg process startup and decoding.

| Frame rate | Frame checks | Worst frame error | Seek p95 |
| --- | ---: | ---: | ---: |
| 24 | 13 | 0 frames | 39.2 ms |
| 25 | 13 | 0 frames | 30.4 ms |
| 24000/1001 | 13 | 0 frames | 37.1 ms |
| 30000/1001 drop-frame | 13 | 0 frames | 39.1 ms |

The score fixture has a rehearsal mark, timecode, articulations, two staves in concert pitch, and a written clarinet part. Verovio produced one SVG page per document and verified the timecode, staff count, and written D4 that sounds as concert C4. Initial render measurements were 39 ms for the conductor score and 10 ms for the part. LilyPond 2.26.0 produced both one-page PDFs from the same MusicXML.

| Metric | Initial prototype budget |
| --- | --- |
| Responsiveness | Up to 500 ms to prepare 48 fixture chains and up to 100 ms to render either score document |
| Memory | Up to 512 MiB peak process memory for 48 fixture chains |
| Audio | Offline block p95 below 2.67 ms and zero blocks above the 5.33 ms deadline for each fixture profile |
| Picture | Zero decoded-frame error and p95 seek latency at or below 100 ms across the 1080p fixture rates |

In CI, both platforms decoded all 52 requested frames with zero frame error and had zero audio block overruns. The Windows Server 2022 runner used an Intel Xeon Platinum 8573C with 16 GiB RAM. The macOS 15.8.3 runner used a virtual Apple M1 with 7 GiB RAM.

| CI runner | 48-chain setup | Peak memory | 48-chain block p95 | Slowest seek p95 across fixture rates | Conductor render |
| --- | ---: | ---: | ---: | ---: | ---: |
| macOS arm64 | 532 ms | 311 MiB | 0.632 ms | 143 ms | 61 ms |
| Windows x64 | 434 ms | 330 MiB | 0.266 ms | 96 ms | 63 ms |

The macOS CI runner exceeded the fixture setup and seek budgets; the physical M1 met both. Measure callback underruns, input-to-output latency, disk streaming, sample preload, and seek timing on desktop hardware. Use the blank orchestra, a typical cue with picture, and a larger template with dormant articulations when session files become available. Set release budgets using those sessions and the authorized Kontakt library.

## Reproduce the checks

Configure the opt-in prototype with the same platform generator used by the native smoke build. JUCE is fetched from a pinned source archive.

```sh
# macOS arm64
cmake -S . -B build/prototype -G Xcode -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DSESSION_DAW_BUILD_VST3_PROTOTYPE=ON
```

```powershell
# Windows x64
cmake -S . -B build/prototype -G "Visual Studio 17 2022" -A x64 -DSESSION_DAW_BUILD_VST3_PROTOTYPE=ON
```

```sh
cmake --build build/prototype --config Release
ctest --test-dir build/prototype -C Release --no-tests=error -V
cpack --config build/prototype/CPackConfig.cmake -C Release -B build/packages
```

CPack creates a macOS disk image or an MSI with WiX Toolset 3 on Windows. The package contains the feasibility app and two private fixture VST3 bundles. The Windows workflow installs the MSI, runs the installed app’s fixture test, then uninstalls it and checks that the executable was removed. The installer branch attaches verified packages to a draft GitHub release that repository maintainers can download while signed in. Development packages use ad hoc signing on macOS and are unsigned on Windows.

For picture and notation, use Python 3.9+, a local FFmpeg with `libx264`, and Node.js with Verovio. Pass the full FFmpeg path with `--ffmpeg` when it is outside `PATH`.

```sh
python3 prototypes/picture_seek.py build/evidence/picture
npm --prefix build/notation-deps install --no-audit --no-fund --ignore-scripts --no-package-lock verovio@5.7.0
python3 prototypes/notation_fixture.py build/evidence/notation
node prototypes/notation_render.cjs build/evidence/notation build/notation-deps
```

For the print comparison, use LilyPond 2.26.0. Convert `clarinet.musicxml` with the same commands to produce the transposed part PDF.

```sh
musicxml2ly --output=build/evidence/notation/conductor.ly build/evidence/notation/conductor.musicxml
lilypond --output=build/evidence/notation build/evidence/notation/conductor.ly
```

## Manual Kontakt acceptance

On Windows x64, the tester installed and ran `0.1.0`, loaded a Kontakt patch, saved it, recalled it, and heard the processed MIDI test result. Windows reported the app as unresponsive during patch save and recall. Running the MIDI test immediately after recall could fail before the same test succeeded after a wait. The test established Kontakt compatibility on the Windows machine and exposed a save, recall, and readiness issue for the host.

In `0.1.1`, a Kontakt helper process handles patch state on its VST3 UI thread. The main window can display progress while the helper saves or recalls the patch. The MIDI test retries silent output for up to 45 seconds on the same prepared instance. The packaged fixture test verifies saving, recalling, retrying after a silent attempt, and returning audio from the helper. Retest the responsiveness and early MIDI test with the licensed Windows patch. [VST3 UI-thread requirements](https://steinbergmedia.github.io/vst3_doc/vstinterfaces/classSteinberg_1_1Vst_1_1IComponent.html)

The `0.1.1` Windows installer passed the MSI installation, installed-app regression test, and uninstall checks in CI. GitHub cancelled the queued macOS job when it could not assign a hosted runner. The locally built macOS disk image passed the packaged fixture test from a read-only mount. Both verified installers are available on the same draft release. [Windows 0.1.1 build and package checks](https://github.com/ThePaulin/Session-DAW/actions/runs/52885444371/job/163724488319) · [macOS runner result](https://github.com/ThePaulin/Session-DAW/actions/runs/52885444371/job/163724487947) · [0.1.1 draft installer release](https://github.com/ThePaulin/Session-DAW/releases/tag/untagged-5ed1b81a50140e2d22e2)

An upgrade test installed the exact `0.1.0` MSI from the draft and applied the `0.1.1` MSI over it. Windows Installer registered only `0.1.1` after the update, and both installed apps passed their fixture tests. The upgrade and uninstall preserved a synthetic `.kontakt-state` file byte for byte. [Windows MSI upgrade test](https://github.com/ThePaulin/Session-DAW/actions/runs/52889714143)

The licensed macOS Kontakt test is deferred because Kontakt could not be installed on the test Mac. Development may proceed while that check remains open. Repeat the licensed patch test when Kontakt is available on macOS. The macOS native build, fixture suite, and installer verification remain passed.

1. Install **Session DAW Feasibility** and open it. Choose **Browse Kontakt** and select the installed VST3 bundle. Common locations are `/Library/Audio/Plug-Ins/VST3` on macOS and `C:\Program Files\Common Files\VST3` on Windows. Use an authorized library with the same patch on both platforms.
2. Choose **Load Patch**. Load the patch in Kontakt and close its editor. Confirm that the main window remains responsive and shows save progress until the state is saved locally.
3. Choose **Recall Patch**. Confirm that the main window shows recall progress and that the fresh Kontakt instance displays the same patch. Close the editor.
4. Choose **Run MIDI Test** as soon as it becomes available. The app sends MIDI note 60 and retries if Kontakt is still silent. A pass requires activity from Kontakt and an effect output equal to 25% of its input within the fixture tolerance. **Play Result** plays the processed signal on the default device.
5. Repeat on the other OS. Record the OS and CPU, Kontakt version, library and patch names, patch recall result, and the displayed test result.

The prototype checks passed on both CI environments. The Windows licensed Kontakt test passed with the responsiveness issue above. The macOS licensed Kontakt test remains open as a deferred acceptance item. Longer picture imports, physical audio/MIDI hardware behavior, signing and notarization, and distribution licensing remain open risks.
