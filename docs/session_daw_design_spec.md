# Session DAW — Functional & UI Design Specification

**Version:** 1.2

**Target:** Film & Orchestral Music Composers and Orchestrators

**Purpose:** AI-Agent Implementation Blueprint

## 1. Product Overview

Session DAW is a fast, lightweight digital audio workstation purpose-built for film scoring and orchestral composition. It opens with a customizable standard orchestra template, hosts VST/instrument plugins (e.g., Kontakt 7), and keeps tempo, time signature, key, marker, and video tracks permanently visible across all workflows.

### Core Architectural Pillars

* **Always-On Global Context:** `Marker`, `Tempo`, `Time Signature`, `Key`, and `Video` tracks remain pinned at the top of the workspace across all four views.

* **Four Synchronized Views:** `Arrange`, `Edit`, `Score`, and `Space` operate on the exact same underlying composition, timeline, and bar/timecode playhead.

* **Frame-Accurate Video Sync:** Video playback, filmstrip thumbnails, timecode (`HH:MM:SS:FF`), frame rate (`24 fps`, etc.), tempo, and time signatures stay tightly locked.

* **Built-in Sync Point Calculator:** Analyzes marker hits and calculates the optimal cue tempo and time signature adjustments to hit every sync point accurately.

* **Per-Note Articulation Support:** Every individual MIDI note can hold its own direct articulation assignment (independent of or overriding the track-level articulation lane), enabling polyphonic, mixed-articulation writing within a single track.

* **Flexible Articulation Map Engine:** Default keyswitch mapping starting at `C-2` (user-remappable), dual execution modes (**Pass-Through** keyswitch remapping vs. **Custom VST Slot** per articulation), instrument-group–filtered articulations & playing techniques, and custom/combined articulations (up to 3 combined options).

## 2. Global App Shell

Every view shares a consistent top application frame:

1. **Menu Bar:** `Session DAW` (App), `File`, `Edit`, `Track`, `View`, `Window`, `Help`.

2. **Primary Transport & Readout Bar:**

   * **Left:** Workspace/View switcher or quick tool toggles (`Arrange` | `Edit` | `Score` | `Space`).

   * **Center Transport:** Rewind / Jump to Start, Play, Pause, Stop, Record, Loop toggle.

   * **Center LCD Readout Strip:**

     * `BPM` (e.g., `112.00`)

     * `Time` / SMPTE Timecode (e.g., `01:24:18:12`)

     * `Bar` (e.g., `45.1.1`)

     * `Time Signature` (e.g., `4/4`)

     * `Key` (e.g., `D minor`)

     * `Frame rate` (e.g., `24 fps`)

   * **Right Utilities:** `Sync Point Calculator` trigger button, Left/Bottom/Right panel visibility toggles.

3. **Pinned Global Tracks Drawer (Collapsible, Always Visible by Default):**

   * **Marker Track:** Named flags and sync points (e.g., `Cue Start`, `M01: Title Card`, `M02: Car Chase`, `M03: Impact [SYNC]`, `M04: Reveal [SYNC]`, `M05: Transition`).

   * **Tempo Track:** Editable BPM line with linear/curved ramp nodes.

   * **Time Signature Track:** Inline meter changes (`4/4`, `3/4`, etc.) snapped to bar boundaries.

   * **Key Track:** Key center changes (`D min → G min`, etc.).

   * **Video Track:** Filmstrip thumbnail strip displaying clip filename (`chase_scene_v3.mp4`), frame rate badge (`24fps`), and start/end timecode overlays.

## 3. View Specifications

### 3.1 Arrange View

**Purpose:** Macro-level overview of the entire orchestral cue, track organization, routing, and video alignment.

* **Layout:** Global Tracks (top) + Track List Sidebar (left) + Timeline Event Canvas (center) + Optional Floating Modals (e.g., Sync Point Calculator).

* **Toolbar:** Cursor, Pencil, Eraser, Zoom, Marker/Locator add, Sync Point Calculator shortcut.

* **Orchestral Template Track Groups (Default):**

  * **Woodwinds (Green):** `Flute 1-2`, `Oboe 1-2`, `Clarinet in Bb`, `Bassoon`

  * **Brass (Amber):** `Horns 1-4`, `Trumpets 1-2`, `Trombones`, `Tuba`

  * **Percussion (Purple):** `Timpani`, `Bass Drum`, `Cymbals`, `Orchestral Perc`

  * **Keyboards / Harp (Teal):** `Harp`, `Celesta`

  * **Strings (Blue):** `Violin I (divisi)`, `Violin II`, `Viola`, `Cello`, `Contrabass`

* **Track Header Controls:**

  * Track label

  * `M` (Mute), `S` (Solo), `R` (Record Arm)

  * Plugin/Routing badge (e.g., `Kontakt` link icon)

* **Timeline Events:**

  * Colored MIDI/audio clip regions matching their parent orchestral family.

  * Mini MIDI note previews or waveform silhouettes rendered inside clips.

* **Built-in Sync Point Calculator (Floating Modal):**

  * **Header:** Title + Close (`×`) button.

  * **Table:** `Marker` | `Time` (SMPTE) | `Points` (Hit type: e.g., `Action`, `Impact`, `Reveal`).

  * **Output Readout:** `Suggested Tempo: 112.45 BPM` with match accuracy note (e.g., `100% match on beats 1, 3, 27`).

  * **Primary Action:** `Apply Tempo to Cue` button (updates Tempo Track and adjusts Time Signature Track where needed).

### 3.2 Edit View

**Purpose:** Precision single-track editing combining live musical notation with a full MIDI piano roll, articulation keyswitches, per-note articulations, and CC lanes.

* **Layout:** Global Tracks (top) + Split Main Workspace:

  * **Upper Pane (Notation View):** Synchronized to the timeline below.

  * **Lower Pane (MIDI Editor):** Synchronized bar-for-bar with the Notation View.

* **Upper Pane — Notation View:**

  * Left header shows track name (`Violin I (divisi)`), plugin routing (`Output: Kontakt 7`), and MIDI channel (`Channel 1`).

  * Horizontal grand/single staff display aligned to bar numbers (`48`, `49`, `50`, `51`, `52`).

  * Displays dynamics hairpins (`<`, `>`), technique text (`legato`, `spiccato`), and individual per-note articulation symbols directly on noteheads.

* **Lower Pane — MIDI Editor:**

  * **Toolbar:** Select/Draw/Brush/Eraser/Mute tools, `Quantize: 1/16` dropdown, `Grid Snap` toggle, `Velocity` toggle, `Articulation tool` button, horizontal zoom slider.

  * **Left Sidebar:**

    * Track routing repeat (`Output`, `Channel`).

    * **Articulation Map / Keyswitches:**
      * **Default Keyswitch Range:** Starts at `C-2` by default and increments chromatically (`C-2`, `C#-2`, `D-2`, etc.). Users can remap the starting note or assign any custom MIDI note/range via the Articulation Map editor.
      * **Instrument-Group Filtering:** Each instrument group (Strings, Woodwinds, Brass, Percussion, Keyboards/Harp) provides a curated preset library of playable articulations and playing techniques (e.g., Strings: `Legato`, `Long`, `Staccato`, `Spiccato`, `Pizzicato`, `Tremolo`, `Con Sordino`, `Sul Ponticello`, `Sul Tasto`, `Col Legno`, `Harmonics`). Only articulations appropriate to the track's instrument group are displayed.
      * **Dual Execution Modes (per articulation):**
        1. **Pass-Through Mode:** Maps Session DAW's keyswitch (`C-2+`) directly to the loaded virtual instrument's native keyswitch, acting like a standard articulation map.
        2. **Custom Mode:** Exposes a dedicated **VST Instrument Slot** directly on that articulation row, allowing the user to load and route a separate virtual instrument specifically for that articulation.
      * **Custom & Combined Articulations (`+ Custom Articulation`):** Users can create custom articulations for any instrument to:
        * Assign a custom preferred name (e.g., *"Aggro Spicc"* or *"Floating Flautando"*).
        * Combine up to **3 individual articulations / playing techniques** from the instrument group's list (e.g., `Tremolo` + `Con Sordino`). Combined articulations behave as a single selectable entry with their own keyswitch assignment and mode (`Pass-Through` or `Custom VST Slot`).
      * **Direct Assignment:** Clicking an articulation row with MIDI notes selected assigns it directly to those notes.

    * **Quick Tools:** `Humanize`, `Quantize`, `CC Scale`, `Velocity Curve`.

  * **Piano Roll Canvas & Per-Note Articulation:**

    * Vertical piano keyboard on left; horizontal MIDI note bars color-coded by their assigned articulation (or inherited lane articulation if unassigned).

    * **Direct Assignment:** Users can assign an articulation to one or multiple selected notes via the **Articulation tool**, right-click context menu, or clicking an item in the **Articulation Map**.

    * **Inline Visual Indicators:** Each MIDI note bar displays a tiny micro-glyph/badge or color accent denoting its assigned articulation (e.g., dot for staccato, wedge for marcato) and optional tooltip on hover showing exact articulation name and mapped keyswitch/MIDI channel.

    * **Priority & Override:** Per-note articulation assignments take precedence over the horizontal Articulations Lane for that specific note's duration, allowing simultaneous mixed articulations (e.g., a *legato* upper voice with a *pizzicato* lower voice in divisi strings).

  * **Articulations Lane:** Horizontal ribbon directly under the piano roll showing contiguous colored articulation blocks (`Legato`, `Spiccato`, `Marcato`, `Pizzicato`, `Tremolo`) that serve as the default articulation for any notes without an explicit per-note override.

  * **MIDI CC Lanes:** Dedicated editable curve lanes (default: `CC 1 - Modulation`, `CC 11 - Expression`) with smooth Bezier nodes.

### 3.3 Score View

**Purpose:** Engraving, full-score reading, articulation editing, rests, dynamics, and orchestrator annotations.

* **Layout:** Global Tracks (top) + 3-Column Workspace:

  * **Left Sidebar:** Notation Palette.

  * **Center Canvas:** Dark surround framing a bright, paper-like engraved full score page.

  * **Right Sidebar:** Score Inspector.

* **Left Sidebar — Notation Palette (Collapsible Accordions):**

  * `Note & Rest Input`: Whole through sixteenth notes, rests, tuplets.

  * `Articulations & Ornaments`: Staccato, staccatissimo, accent, tenuto, marcato, fermata, trill, turn.

  * `Dynamics`: `ppp`, `pp`, `p`, `mp`, `mf`, `f`, `ff`, `fff`, `cresc.`, `dim.` hairpins.

  * `Playing Techniques & Text`: `arco`, `pizz.`, `legato`, `con sordino`, `sul ponticello`, `div.`, `non div.`, `annotations`, rehearsal mark box (`B`).

  * `Clefs`, `Key Signatures`, `Time Signatures`.

* **Center Canvas — Engraved Paper Score:**

  * Displays title, subtitle (`Full Score, Bar 48–52`), tempo marking (`Allegro agitato ♩=112`), rehearsal marks (`M02`), and complete orchestral staves.

  * **Contextual Floating Popup:** Clicking a note opens a compact floating action bubble for rapid duration and per-note articulation switching.

* **Right Sidebar — Score Inspector (Collapsible Accordions):**

  * `Page Layout`, `Staff Spacing`, `Part` (`Full Score` / individual part dropdown e.g. `Violin I`), `Articulation` (displays and edits the selected note's direct articulation assignment, including custom/combined articulations), `Notehead`, `Transpose`, `Text & Lyrics`, `Annotation Notes`.

### 3.4 Space View

**Purpose:** Spatial placement of instruments in a scoring stage, realistic room acoustics/idle room sound, VST FX rack, and family bus mixing.

* **Layout:** Global Tracks (top) + 3-Column Workspace:

  * **Left Sidebar:** Room Sound & Acoustics.

  * **Center Canvas:** Orchestral Spatial Stage.

  * **Right Sidebar:** VST FX Slots & Mixer Bus.

* **Left Sidebar — Room Sound & Acoustics:**

  * **Room Model Dropdown:** e.g., `Scoring Stage A (Abbey-style Studio)`.

  * **Acoustics Parameters (Sliders):**

    * `Room Size` (e.g., `75,000 m³`)

    * `Reverb Decay Time` (e.g., `2.2s`)

    * `Early Reflections`

    * `Wet/Dry Mix`

  * **Room Sound (Acoustic Presence & Player Noise when idle):**

    * `Player Ambience / Rustle` (e.g., `-48 dB`)

    * `Air / Floor Noise`

    * `Ventilation / Room Tone`

    * Toggle: `Continuous Room Sound when not playing`

* **Center Canvas — Orchestral Spatial Stage:**

  * 2.5D perspective scoring stage with radial distance arcs and pan grid (`-90°`, `0°`, `+90°`).

  * Fullscreen/Expand button in top-right corner.

  * **Interactive Section Zones:** Color-coded stage wedges with illustrated instrument icons (`Violin I`, `Violin II`, `Violas`, `Cellos`, `Double Basses`, `Harp`, `Flutes`, `Oboes`, `Clarinets`, `Bassoons`, `Horns 1-2`, `Trumpets`, `Trombones`, `Tuba`, `Timpani`).

  * **Live Position Callout Badges:** Clicking/dragging a section displays distance & pan (e.g., `Violin I: 4.2m / Pan: -35°`, `Horns: 8.5m / Pan: -22°`, `Timpani: 12.1m / Pan: +15°`).

  * **Virtual Microphones:** Movable stage mic icons (`Decca Tree` L/C/R, `Spot`, `Surround`).

* **Right Sidebar — VST FX Slots & Mixer Bus:**

  * **VST Effects Slots Rack:** Numbered FX slots with plugin name, role subtitle, bypass toggle switch, and menu (`⋮`). Example stack:

    1. `[VST] Vienna MIR Pro 3D` — *Spatial Reverb*

    2. `[VST] FabFilter Pro-R 2` — *Room Acoustics*

    3. `[VST] Soundtoys MicroShift` — *Active*

    4. `[VST] iZotope Ozone Imager` — *Active*

    5. `[VST] Lexicon 480L Hall` — *Bypass*

    * Bottom button: `+ Add VST Effect`

  * **Mix Bus:** Compact vertical console with pan arcs, L/R peak meters, and vertical faders for:

    * `Strings` (Blue)

    * `Woodwinds` (Green)

    * `Brass` (Amber)

    * `Percussion` (Purple)

    * `Master` (Neutral/Teal)

## 4. State & Synchronization Rules for Implementation

1. **Single Timeline Source of Truth:** Scrubbing the playhead in any Global Track, Arrange clip, Notation measure, MIDI bar, or Score page updates all other views instantly.

2. **SMPTE ↔ Bar/Beat Mapping:** Whenever `Tempo` or `Time Signature` changes (manually or via the Sync Point Calculator), the timeline recalculates bar positions relative to locked video timecode without shifting `Video Track` frames.

3. **Bi-Directional MIDI ↔ Notation Sync:** Editing a note, articulation, or hairpin in the `Edit` view's MIDI Editor immediately updates its `Notation View` and `Score View` representation (and vice versa).

4. **Per-Note Articulation Resolution:** Each MIDI note object stores an optional `articulationId` property. During playback and dispatch, the engine checks the note's `articulationId` first and falls back to the active block in the **Articulations Lane** if unset. Changing a note's articulation in the MIDI Editor, Notation View, or Score View immediately updates the note across all three representations.

5. **Articulation Map Dispatch & Custom VST Routing:**
   * Each articulation entry stores: `id`, `name`, `instrumentGroup`, `sessionKeyswitch` (default starting at `C-2`, user-remappable), `mode` (`pass_through` | `custom_vst`), `targetKeyswitch` (for Pass-Through), `vstSlotId` (for Custom mode), and `combinedArticulationIds` (array of up to 3 base articulation/technique IDs).
   * In `pass_through` mode, the engine sends the mapped `targetKeyswitch` to the track's primary VST instrument.
   * In `custom_vst` mode, the engine routes the MIDI note directly to the VST instrument loaded in that articulation's dedicated slot.

6. **Template Flexibility:** Users can add, remove, reorder, or re-route orchestral tracks to any installed VST plugin while retaining family color grouping and spatial stage zones.