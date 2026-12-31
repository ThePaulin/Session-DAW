# Session DAW — Visual Design Bible

**Version:** 1.0  
**Aesthetic:** Modern Dark Studio Console × Classical Engraved Score  
**Purpose:** Visual Token & Art Direction Guide for AI Agents  

---

## 1. Visual Philosophy

Session DAW feels **calm, surgical, and studio-grade**. Composers spend hours staring at this interface in dimly lit scoring suites, so surfaces rely on deep neutral slates with hairline borders rather than heavy shadows or distracting gradients. Color is strictly functional: **teal signals active state and control**, while **family colors identify orchestral sections** across Arrange, Space, and Mixer views. The sole bright surface in the app is the **engraved cream paper canvas** in the Score view.

---

## 2. Color System & Design Tokens

### 2.1 Core Surfaces (Dark Mode)
| Token | Hex | Usage |
|---|---|---|
| `--bg-app` | `#16181D` | Deepest canvas background (timeline void, score surround) |
| `--bg-panel` | `#1E2127` | Sidebars, inspector panels, global tracks background |
| `--bg-surface` | `#262A32` | Elevated cards, track headers, VST slots, floating modals |
| `--bg-control` | `#2F343E` | Inactive buttons, dropdowns, slider tracks, inputs |
| `--border-subtle` | `#323741` | 1px structural dividers, grid lines, panel borders |
| `--border-strong` | `#434A57` | Focused inputs, active modal borders |

### 2.2 Text & Iconography
| Token | Hex | Usage |
|---|---|---|
| `--text-primary` | `#E6E8EC` | Main labels, active readouts, headings |
| `--text-secondary` | `#9CA3AF` | Metadata, sublabels, inactive menu items |
| `--text-muted` | `#6B7280` | Disabled states, secondary timecode ticks, empty slots |

### 2.3 Primary Accent
| Token | Hex | Usage |
|---|---|---|
| `--accent-primary` | `#20B2AA` | Active view tab pill, toggle ON state, slider fill, playhead accent |
| `--accent-bright` | `#2DD4BF` | Active selection borders, hover states, focus rings |
| `--accent-soft` | `rgba(32, 178, 170, 0.16)` | Active tab/row subtle background tint |

### 2.4 Semantic & Transport Colors
| Token | Hex | Usage |
|---|---|---|
| `--transport-play` | `#22C55E` | Play indicator / active playback button |
| `--transport-record` | `#EF4444` | Record arm button / clipping meter peak |
| `--meter-warn` | `#F59E0B` | Meter upper range (-6 dB to 0 dB) |
| `--score-paper` | `#F6F3EC` | Warm cream engraved score page background |
| `--score-ink` | `#1A1A1A` | Score notation glyphs, staves, barlines, titles |

### 2.5 Orchestral Family Colors
Used identically across **Arrange track groups**, **MIDI/Articulation lanes**, **Space stage zones**, and **Mix Bus fader headers**:

| Family | Primary Hex | Soft Fill (`18–22%` opacity) |
|---|---|---|
| **Woodwinds** | `#34A874` | `rgba(52, 168, 116, 0.22)` |
| **Brass** | `#D4A13B` | `rgba(212, 161, 59, 0.22)` |
| **Percussion** | `#8B63C9` | `rgba(139, 99, 201, 0.22)` |
| **Keyboards / Harp** | `#2BA6A4` | `rgba(43, 166, 164, 0.22)` |
| **Strings** | `#4A8AD4` | `rgba(74, 138, 212, 0.22)` |
| **Cellos / Secondary Strings** | `#D47A4A` | `rgba(212, 122, 74, 0.22)` (Space View visual separation) |
| **Double Basses** | `#C85252` | `rgba(200, 82, 82, 0.22)` (Space View visual separation) |

---

## 3. Typography

- **UI Font Family:** Clean geometric/humanist sans-serif (`Inter`, `SF Pro Text`, or system sans-serif stack).
- **Readouts & Timecode:** Tabular monospace (`JetBrains Mono`, `SF Mono`, or `tabular-nums`) for `BPM`, `SMPTE Time`, `Bar`, `dB`, and `m / °` distance/pan badges so numbers never jitter during playback.
- **Score Engraving Font:** Classical serif (`Times New Roman`, `Bravura`/`SMuFL` for musical symbols).

| Element | Size | Weight | Notes |
|---|---|---|---|
| Top Menu Bar | `12px` | Regular (400) | High legibility, generous spacing |
| Panel Headings | `13px` | SemiBold (600) | e.g., `Room Sound & Acoustics`, `VST FX Slots & Mixer Bus` |
| LCD Readouts | `12px` | Medium (500) | `tabular-nums` |
| Track / Slot Labels | `11.5px` | Medium (500) | Tight truncation with ellipsis |
| Micro Badges / Sublabels | `10px` | Regular (400) | `M` `S` `R`, `Kontakt`, `24fps`, dB ticks |
| Score Title | `20px` | Bold (700) | Centered on paper canvas |

---

## 4. Layout Grid, Spacing & Elevation

- **Spacing Scale:** Base unit of `4px` (`4`, `8`, `12`, `16`, `20`, `24px`).
- **Corner Radius:**
  - Buttons, track badges, dropdowns: `4px`
  - Panels, VST slots, floating popups, MIDI clips: `6px`
  - Toggle switches & view-switcher active pill: `9999px` (pill)
  - Spatial stage callout bubbles: `6px`
- **Borders:** `1px solid var(--border-subtle)` separates every major pane. Avoid drop shadows inside docked panels; reserve subtle dark shadows (`0 12px 32px rgba(0,0,0,0.45)`) solely for floating overlays (Sync Point Calculator modal, Score floating note menu, Space tooltip callouts).
- **Sidebar Widths:**
  - Track headers / Left tool palettes: `220px – 260px`
  - Right Inspector / VST Rack: `240px – 280px`

---

## 5. Component Visual Rules

- **View Switcher (`Arrange` | `Edit` | `Score` | `Space`):** Segmented pill control in the top header; active tab fills with `--accent-primary` and crisp dark/white label.
- **Toggle Switches:** Pill shape (`32px × 18px`), teal fill when ON, muted slate when OFF, pure white circular thumb.
- **Horizontal Sliders:** Thin `3px` track with `--accent-primary` active fill and `12px` round silver/white thumb. Right-aligned tabular value readout above the track.
- **Track Clips (Arrange):** `1px` colored border matching family hex, `22%` family fill, top-left crisp track label, subtle horizontal MIDI/waveform bars inside.
- **Articulation Blocks (Edit):** Contiguous rectangular strips directly beneath the piano roll, color-coded (Blue = `Legato`, Teal = `Spiccato`, Cyan = `Marcato`, Amber = `Pizzicato`, Green = `Tremolo`) with small eighth-note icon prefix.
- **MIDI CC Curves:** Smooth anti-aliased Bezier lines (`#E6E8EC` / `#9CA3AF`) with small circular handle nodes over subtle horizontal `0`–`100` guide lines.
- **Spatial Stage Canvas (Space):** Dark moody scoring stage floor with radial semi-circular distance lines, `-90°` / `0°` / `+90°` labels, glowing wedge outlines for each orchestral section, and subtle top-down/isometric instrument illustrations. Active selected section displays a crisp floating badge with family-colored header bar, distance in meters, and pan degree.
- **Score Page (Score):** Centered cream sheet (`#F6F3EC`) floating on a deep charcoal backdrop (`#16181D`) to mimic real studio manuscript lighting.
- **Mix Bus Meters:** Thin dual-bar stereo meters transitioning smoothly from green (`#22C55E`) → amber (`#F59E0B`) → red (`#EF4444`) above vertical fader tracks.

---

## 6. Iconography

- Use **1.5px stroke outline icons** for toolbars, panels, menus, and track actions.
- Keep icons minimal, monochrome (`--text-secondary` default, `--text-primary` hover, `--accent-primary` active).
- Musical notation symbols (clefs, notes, rests, dynamics, articulations) must follow standard engraving typography rules.