# V's World

Plugin for VCV Rack 2.

# Manual

## X-Limit JI Autotuner

**X-Limit JI Autotuner** is a 60 HP flagship **Adaptive Just-Intonation & Harmonic Intelligence Engine** that snaps monophonic or 16-voice polyphonic 1V/Oct pitches to an arbitrary X-Limit Monzo lattice — with common-tone adaptive comma memory, choral retune glide, vibrato pass-through, dynamic Tenney complexity filtering, interactive circle click-masking, dual `A/B` tunings, Scala `.scl` export, and 6 harmonic outputs.

![X-Limit JI Autotuner (Dark Panel)](docs/panel_dark.png)

<details>
<summary>Light Panel</summary>

![X-Limit JI Autotuner (Light Panel)](docs/panel_light.png)

</details>

### Mathematics

The tuning system is generated from up to 8 rational intervals $\frac{a_n}{b_n}$ (with $a_n, b_n \in [1, 1024]$) raised to integer exponents $x_n \in [x_{\min,n}, x_{\max,n}]$.

- **Frequency space:**

$$f_{\text{in}} \approx f_{\text{out}} = f_R \cdot \prod_{n=0}^{7} \left(\frac{a_n}{b_n}\right)^{x_n}$$

- **Pitch space (1V/Oct):**

$$V_{\text{in}} \approx V_{\text{out}} = V_R + \sum_{n=0}^{7} x_n \cdot \log_2\left(\frac{a_n}{b_n}\right)$$

Where $V_R$ is the voltage at the **Root** input (defaults to `0 V` / C4 when disconnected), $V_{\text{in}}$ is each polyphonic channel of the **V/Oct** input, and the exponent vector $\vec{x} = (x_0, x_1, \dots, x_7)$ is called a *monzo*.

### Inputs & Outputs

- **In — V/Oct**: Monophonic or polyphonic 1V/Oct pitch input to be quantized.
- **In — Gate** *(optional)*: Polyphonic gate input (`>= 0.5 V`). When connected, only currently held voices participate in pairwise Tenney chord optimization (`Chord + Root` / `Chord Free`) and glow in the Tuning Circle, while released voices hold their last quantized pitch for clean ADSR release tails. Leave disconnected to treat all polyphonic channels as active.
- **In — Root**: 1V/Oct reference root voltage ($V_R$). Leave disconnected (`0 V` / C4) or feed a fixed pitch for **static just intonation**, or modulate it with a bassline / chord root for **dynamic just intonation**.
- **Out — V/Oct** *(Poly)*: Tuned X-Limit JI 1V/Oct output (with Pull, Adaptive Comma Memory, Vibrato pass-through, and Retune glide).
- **Out — Trig** *(Poly)*: Fires a crisp 10 V / 10 ms trigger whenever a voice snaps to a new Monzo ratio.
- **Out — V-Root** *(Mono V/Oct)*: Automatic **Virtual Chord Fundamental** — computes the true acoustic root of any held chord (even inversions!) folded cleanly into the bass register.
- **Out — HD** *(Mono CV, 0–10 V)*: Live **Tenney Harmonic Distance / Tension CV** of the active chord (consonant `5/4` triads = low voltage, exotic `11/7` or `13/8` chords = high voltage — patch directly into Monzo VCO `Fold CV`, `Formant CV`, or filters!).
- **Out — Δ¢** *(Poly CV, ±5 V)*: Exact cent correction (`V_out - V_in`, `1 V` per `10 cents`) per voice. With `Transpose` active, `V_in` counts as already transposed.
- **Out — Drift** *(Mono CV, ±5 V)*: Live accumulated comma drift in Adaptive JI mode (`1 V` per `10 cents`).
- **In — A/B Trig & 6 Bipolar CV Inputs (`Pul`, `Mem`, `Grv` | `Rtn`, `Vib`, `Lim`):** Live `A ↔ B` tuning switching plus full `±5 V` CV modulation with bipolar attenuverters on all 6 flagship faders.

### Adaptive Intonation & Performance Deck (Right Column)

- **Quick Tuning `Preset` Dropdown & Microtonal `Transpose`:** Load 10 built-in X-Limit tuning systems (`5-Limit Chromatic`, `7-Limit`, `11-Limit`, `13-Limit`, `19-Limit`, `Pythagorean`, `Bohlen-Pierce 3:1`, `Septimal Blues`, `31-EDO`, `Harmonic Series 1–16`) directly from the panel, transpose the tuned output by exact ratios or commas (`±Oct`, `±3/2`, `±4/3`, `±5/4`, `±81/80`, `±64/63`), latch notes with **`Hold`**, reset comma drift with **`Rst`**, or clear muted circle degrees with **`Clr`**.
- **`ADAPTIVE JI` Bank (`Pull`, `Memory`, `Gravity`):**
  - **`Pull` (0–100 %):** Morph smoothly from raw input (e.g. 12-TET) into 100 % pure Just Intonation.
  - **`Memory` (0–100 %):** Dynamic common-tone comma memory — locks shared pitches across chord changes (`C → Am → Dm → G → C`) so chords stay beat-free without comma jumps.
  - **`Gravity` (0–100 %):** Gently pulls accumulated comma drift back toward your reference `Root` over time (at `50 %`, about a quarter of the drift every 2 seconds).
- **`EXPRESSION` Bank (`Retune`, `Vibrato`, `Limit`):**
  - **`Retune` (0–500 ms):** Exponential choral/string-quartet JI lock-in glide.
  - **`Vibrato` (0–100 %):** Expressive pitch-bend & vibrato pass-through around the pure JI target without stair-stepping.
  - **`Limit` (0–100 %):** Dynamic Tenney complexity ceiling sweeping smoothly from pure 3/5-limit consonance to full exotic X-Limit ratios. If no allowed (or unmuted) pitch lies inside the *Guess* window, the nearest allowed pitch outside it is used.
- **`Tuning A / B` Snapshots & Scala Export:** Store and recall two complete tuning systems (click to switch, `Shift+Click` to overwrite, or toggle via `A/B` trigger), and export any custom tuning directly to **Scala (`.scl`)** from the right-click menu.

### Parameters & Modes

- **Harmonics (`a_n`, `b_n`)**: Numerator (*Harmonic*) and denominator (*Subharmonic*) for each of the 8 generators (`1..1024`), with an inline OLED `a/b` readout per row. Default generators are the first 8 primes (`2, 3, 5, 7, 11, 13, 17, 19`).
- **Monzo Range (`x_min`, `x_max`)**: Lower and upper exponent bounds (`-30..30`) for each generator, with an inline OLED `min..max` readout per row (inactive `0..0` rows dim automatically).
  - Row LEDs light up red if `x_min > x_max`.
  - The top **Monzo** LED (and all row LEDs) light up red if the total number of generated monzos exceeds the configured table limit (default `1,000,000`; configurable up to `100,000,000` in the right-click menu).
- **Default mode** (*Guess* and *Remap* both off): Quantizes each input pitch to the closest available pitch in the generated tuning list.
- **Guess**: Searches within the configured `±cents` window (`1..150 cents`, shown in the inline OLED) around each input pitch and picks the monzo with the smallest **Tenney harmonic distance** to the root.
  - **Chord Harmony Dropdown** *(inline OLED dropdown on the Guess row)*:
    - **Root only (`ROOT ONLY`)**: Standard single-voice Guess relative to `Root`.
    - **Chord + Root (`CHORD + ROOT`, default)**: Jointly optimizes all active polyphonic voices **plus the root** to minimize total pairwise Tenney harmonic distance (e.g., retuning `9/8` to `10/9` in a D-minor chord over C to eliminate the `40/27` wolf fifth).
    - **Chord Free (`CHORD FREE`)**: Optimizes pairwise Tenney distance **purely between the played voices** without pulling toward the root (with closest-pitch tie-breaking) — ideal for free modulations into distant keys.
  - **Tenney Metric Dropdown** *(inline OLED dropdown directly below Chord Harmony)*:
    - **Octave 2:1 (`OCTAVE 2:1`, default)**: Octave-equivalent ($\sum_{p \neq 2} |e_p|\log_2 p$) — ignores prime `2` so chords produce the exact same ratios in every octave.
    - **Tritave 3:1 (`TRITAVE 3:1`)**: Tritave-equivalent ($\sum_{p \neq 3} |e_p|\log_2 p$) — ignores prime `3` for Bohlen-Pierce and other tritave-repeating non-octave scales.
    - **Prime-Equivalents `5:1` – `19:1` (`EQUIV 5:1` … `EQUIV 19:1`)**: Ignores the chosen prime (`5, 7, 11, 13, 17, 19`) as the equave for exotic non-octave lattices.
    - **Full Primes (`FULL PRIMES`)**: Full Tenney height ($\sum_{p} |e_p|\log_2 p$) — includes all primes.
- **Remap**: Maps incoming keyboard steps (`1..100 keys/octave`, shown in the inline OLED) sequentially onto the sorted scale steps around `0 V`, making non-12-tone scales directly playable from a standard MIDI keyboard. *(Mutually exclusive with Guess.)*

### Tuning Circle Display

The OLED display visualizes the generated tuning system and currently active voices:

- **Outer ring (Interactive Click-Mask):** Allowed pitches in the scale. The circle spans one equave of the Tenney metric (`2:1`, or e.g. `3:1` for Bohlen-Pierce). **Left-click any spoke** in circle mode to mute/unmute that pitch class (muted notes dim with a coral marker); right-click the circle or press `Clr` to clear all mutes.
- **Inner ring:** Active quantized voices.
- **Live Corner & Ratio HUD:** Displays `PITCH`/`FREQ`, live **Tenney `HD` & Comma Drift**, `1 OCT`/`3 OCT`, live exact **Monzo ratios (`1/1 5/4 3/2 15/8`)**, and visible/active note count.

### Factory Presets

Presets are organized into 8 categories under *Preset → Factory presets*:

- **3-Limit** — Pythagorean scales & modes (`12 Notes`, `Major/Minor Pentatonic`, `Lydian` through `Locrian`, `Pythagorean Tuning`)
- **5-Limit** — Classic 5-limit just intonation modes, hexatonic scales & chromatic lattice
- **7-Limit** — Septimal scales (`7-Limit Lattice`, `Septimal Blues`, `Septimal Major/Minor`, `Archytas 2-3-7`)
- **Higher Limits** — 11-limit & 13-limit lattices, `Otonality`/`Utonality`, and `Maqam Neutral (11-Limit)`
- **Non-Octave** — `Bohlen-Pierce` tritave systems, `Tritave Pentatonic`, and the Pythagorean comma spirals
- **Chords** — Pure just chords (`Just Major 7th`, `Just Minor 7th`, `Septimal Minor 7th`, `Harmonic Overtone`, `Open Sus`, `Subharmonic Undertone`)
- **EDO** — Equal temperament approximations via rational generators (`12-EDO` via `873/824`, `31-EDO` via `995/973`)
- **Experimental** — `Angular Scale` (45°/360° ratios) and `Angular Scale (Dense)`

### Context Menu Options

Right-click the module to configure:

- **Panel theme (global)** *(applies to all V's World modules and persists in `VsWorld.json`)*:
  - **Dark (default)**
  - **Light**
  - **Follow Rack** — follows VCV Rack's *View → Use dark panels if available* setting
- **Monzo table limit** *(shows live table size & RAM usage)*:
  - **1,000,000 (`1e6`, max ~24 MB RAM, default)**
  - **10,000,000 (`1e7`, max ~240 MB RAM)**
  - **100,000,000 (`1e8`, max ~2.4 GB RAM)**

---

### How to build a tuning system

Think of each of the 8 rows as **one musical interval** (`a/b`) and **how many steps up (`x_max`) or down (`x_min`)** you allow from the root note:

- **Row 0 (`2/1` = Octaves):** Keep this wide (e.g. `-30..30`) for normal **octave-repeating** scales so every note is available in every octave.
- **Row 1 (`3/1` = Pure Fifths):** Each `+1` stacks a pure fifth up (`C → G → D → A…`); each `-1` goes a fifth down (`C → F → Bb…`).
- **Row 2 (`5/1` = Pure Thirds):** Adds sweet, beat-free major/minor thirds (`5/4`, `6/5`) — classic **5-Limit Just Intonation**.
- **Row 3 (`7/1` = Harmonic Sevenths):** Adds bluesy, resonant **7-Limit** intervals (`7/4`, `7/6`, `8/7`).
- **Rows 4–7 (`11/1`, `13/1`, `17/1`, `19/1`):** Leave at `0..0` until you want higher prime limits (neutral thirds `11/9`, tridecimal sixths `13/8`, etc.).

> **Why `3/1` and `5/1` instead of `3/2` and `5/4`?**  
> Because Row 0 (`2/1` with `-30..30`) automatically shifts every generated note up and down by octaves (`×2` / `÷2`). So `3/1` automatically gives you `3/2` (fifth), `4/3` (fourth), `9/8` (whole tone), and `5/1` gives you `5/4` (major third) and `6/5` (minor third).

#### Quick Recipes

| Tuning System | Active Rows (`a/b` → `x_min .. x_max`) | What You Get |
| --- | --- | --- |
| **Pythagorean Major** (7 notes) | `2/1: -30..30`, `3/1: -1..5` | Pure fifths (`F, C, G, D, A, E, B`) |
| **5-Limit Chromatic** *(default, 18 notes)* | `2/1: -30..30`, `3/1: -2..3`, `5/1: -1..1` | Pure fifths + pure thirds across all 12 keys |
| **7-Limit Lattice** | `2/1: -30..30`, `3/1: -2..2`, `5/1: -1..1`, `7/1: -1..1` | Adds pure `7/4` harmonic sevenths & `7/6` subminor thirds |
| **Bohlen-Pierce (3:1 Tritave)** | `2/1: 0..0`, `3/1: -15..15`, `5/1: -2..2`, `7/1: -1..1` | Non-octave scale repeating at `3:1` (set **Tenney** to `TRITAVE 3:1`) |

#### Going Deeper: Why Row 0 Matters (Comma Spirals & Subharmonics)

Every positive step of `3/1` multiplies the frequency by `3` — so 12 steps (`3^12 = 531,441`) shoots ~19 octaves up! That is why Row 0 (`2/1`) needs **negative** exponents (`÷2` up to 19 times) just to bring those notes back down into your playable octave.

This gives you three simple tricks:

1. **Non-repeating octaves (Spiral tuning):**  
   If you set `2/1` to **`-18..0`** and `3/1` to **`0..12`**, the module can fold the 12 fifths *down* into one octave (`-18`), **but cannot multiply the root up by `2`** (`x_max = 0`). So instead of a pure upper octave, the 12th fifth lands **23.5 cents sharp** (the *Pythagorean comma* — the tiny gap next to the top line). Raise `2/1` to **`-18..2`** and pure upper octaves (`×2`, `×4`) reappear:

   ![Pythagorean tuning circle](docs/pythagorean_1_basic.png)
   ![Octave-repeating Pythagorean tuning circle](docs/pythagorean_2_octave.png)

2. **Subharmonic mirror (flipping a scale upside down):**  
   Flip the signs of the bounds — `2/1: 0..20`, `3/1: -12..0` (or simply set `a/b = 1/3` with `0..12`) — to stack **downward** fifths instead of upward ones. Every interval mirrors upside down:

   ![Subharmonic Pythagorean tuning circle](docs/pythagorean_4_subharmonic.png)

3. **Symmetric lattice (both directions combined):**  
   Use matching negative and positive bounds (`2/1: -20..20`, `3/1: -12..12`) to combine upward and downward fifths into one balanced, octave-repeating tuning:

   ![Unified Pythagorean tuning circle](docs/pythagorean_5_unified.png)

### Further Reading

For more background on 5-limit and X-limit just intonation, check out this article by Felix Roos: https://loophole-letters.vercel.app/5limit-just-intonation — several of the included presets are inspired by the scales in that article.

---

## X-Limit Monzo VCO

![X-Limit Monzo VCO](docs/vco_monzo_dark.png)

A 66 HP flagship **16-Voice Polyphonic Additive & Physical-Modeling Monzo Synthesizer** that derives its partial spectrum directly from an arbitrary **X-Limit Monzo lattice**, sculpted by **Tenney harmonic height**, minimum cent spacing (`Spread`), spectral formants, wavefolding, inharmonic stretch, stereo partial panning, organic spectral breath, and a per-partial Attack/Decay/Damp physical envelope — with dedicated bipolar CV attenuverters and CV jacks on **all 13 sculpt faders**.

- **Automatic VCV Expander Link (`Link`):** Place **X-Limit Monzo VCO** directly to the **left or right** of **X-Limit JI Autotuner** or **X-Limit Chord Scales** and the OLED turns green, automatically inheriting all 8 active generators, bounds, Tenney metric (2:1–19:1), polyphonic `Gate` activity, **and the quantized polyphonic `V/Oct` output** (both `V/Oct` and `Gate` are normalled whenever unplugged — patching a local cable overrides each). When linked to **X-Limit Chord Scales**, pick **`Expander V/Oct source` (`Auto (Left=Melody, Right=Chord)` / `Chord` / `Melody`)** in the VCO's right-click menu.
- **Interactive Spectrum & Dissonance OLED:** Displays the colored Monzo partial spectrum + glowing cyan **Formant response overlay** + live **Sethares Dissonance Curve** (updating live with `Stretch` & `Formant`) and active polyphonic interval markers, plus **direct mouse-drag partial editing** (drag across the upper spectrum bars to boost or mute individual partials; right-click or press `Clr` to reset).
- **Standalone 8-Row Table & Lattice Mode Dropdown (`OVERTONE` / `SUBHARMONIC` / `FULL LATTICE`):** Full 8-row generator matrix (`a/b` up to `1024` + `Depth`), aligned 1-to-1 with X-Limit JI Autotuner, plus adaptive polyphonic Plomp-Levelt **`De-Rough`** (`+ CV`), **`Partials`** (`4..128`), **`Spread`** (`0..200c`), **`Tilt`**, and **`Tenney`** — each with its own paired bipolar `±` attenuverter and `CV` jack.
- **Spectral Sculpt & Space Flagship Deck (Right Column):**
  - **Dropdowns & Mode Switches:** **`Formant`** (`Off`, `Vocal u-o-a-e-i`, `Choir`, `Bowed String`, `Bell`, `Comb / Phaser`), **`Phase`** (`Zero`, `Warm` golden-angle low-crest bass, `Dispersed` Schroeder liquid phase, `Free` ensemble), **`KeyTrk`** (fixed acoustic body vs. pitch-tracked formant), and **`Clr`** (reset manual OLED partial edits).
  - **13 Color-Coded Vertical Cosmic Faders + 13 Paired Bipolar CV Attenuverters & CV Jacks in 3 Banks:**
    - **`SPECTRAL` (`Frm`, `Rso`, `Fld`, `Str`, `Prm`):** **`Formant`** (vowel/body center sweep), **`Reso`** (formant resonance/emphasis), **`Fold`** (smooth trigonometric wavefolder + warm drive on pure JI partials), **`Stretch`** (inharmonic warp from pure JI to piano/bells/gongs), and **`Prime`** (`-100%` pure 2/3 quint warmth ↔ `+100%` 5/7/11/13+ upper-prime sparkle).
    - **`ENVELOPE` (`Atk`, `Dcy`, `Dmp`):** **`Attack`** (instant pluck → slow swelling pad/choir attack), **`Decay`** (`0%` continuous drone VCO → per-partial physical-modeling pluck/bell triggered by `Gate` or pitch changes), and **`Damp`** (high-partial spectral damping from shimmering bell to warm nylon pluck).
    - **`SPACE & VOICE` (`Wid`, `Drf`, `Brt`, `Sub`, `Mrp`):** **`Width`** (constant-power spectral stereo partial panning with centered bass fundamental), **`Drift`** (organic upper-partial micro-detune while fundamental stays 100% pure JI), **`Breath`** (internal per-voice organic spectral animation), **`Sub`** (equave-aware sub-fundamental `-1 Oct` or `-1 Tritave 1/3` in Bohlen-Pierce), and **`Morph`** (continuous, jump-free **`A ↔ B`** spectral timbre morph with live panel offset).
- **Unified Bottom Row (`In`, `Pitch`/`Fine`, Inline `FM`, `Timbre A/B`, 5-Jack `Out`):** Polyphonic `V/Oct`, `Gate`, phase-reset `Sync`, inline multi-mode `FM` (`FM` → `FM ±` → `TZ-FM` / `PM` / `SELF`, automatically engaging stabilized Self-Feedback when `FM` is unplugged), **`Timbre A / B`** snapshot capture buttons (plus `Recall A / B` & `Unlock A` in the context menu), and 5-jack `Out` (**`Poly L`**, **`Poly R`**, **`Mix L`**, **`Mix R`**, plus dedicated clean polyphonic **`Sub`** output, ±5 V).

---

## X-Limit Chord Scales

![X-Limit Chord Scales](docs/chord_scales_dark.png)

A 60 HP flagship **Generative Chord-Scale Sequencer & Microtonal Quantizer** inspired by Felix Roos's [*Chord Scales*](https://web.archive.org/web/20260105154929/https://loophole-letters.vercel.app/chord-scales) graph pathfinding, with dedicated **Generative** and **Articulation & Performance** hardware control decks — generalized to arbitrary **X-Limit Just Intonation** using **Tenney Harmonic Distance** and global **Viterbi Shortest-Path** optimization.

- **Panoramic Tenney-Viterbi Graph (`Chord-Scale Graph` OLED):** Interactive node graph showing all candidate scales per step (`1..16`) directly labeled inside sleek OLED pills connected by smooth Bézier curves (plus a glowing circular wrap-around return path when loop mode is enabled). Evaluates all valid superset chord-scales and computes the globally smoothest scale path across the entire progression. Common tones cost `0.0` (matching classic jazz voice-leading like `Dm7 -> G7 -> CM7` and Barry Harris's `Cm7 -> Ab Major`), while changed tones are weighted by their exact **Tenney Harmonic Distance**. Live beat dots appear beneath each step header, wandered scales highlight in magenta/rose (`[W]` in the HUD), and every interactive OLED element shows native hover tooltips. Click any column header to select a step for editing (instantly auditions when `Clk` is unplugged; `Shift+Click` jumps playback when clocked), or **click any scale pill directly to pin/unpin it** as a manual constraint while Viterbi re-optimizes the rest of the path live!
- **Generative Deck (Middle Column):**
  - **Split `[SEED 042 | A B]` OLED, `Seed` Trimpot & `Freeze` Latch:** Click `SEED` to roll a fresh deterministic seed (or dial `0..999` / latch `Freeze`), and click `A` / `B` to switch scenes live (`Shift+Click` copies current state to that slot).
  - **4 Color-Coded Vertical Faders (`STEP` vs `GLOBAL`):**
    - **`STEP` — `Beats` (Gold, `1..8`) & `Prob` (Violet, `0..100%`):** Per-step stage duration and trigger probability.
    - **`GLOBAL` — `Wander` (Rose, `0..100%`) & `Motion` (Mint, `0..100%`):** Tenney-weighted harmonic scale/voicing wander and built-in seeded melody generator (active whenever `Mel In` is unplugged; patching `Mel In` switches seamlessly back to polyphonic chord-scale quantization).
  - **Open-Panel CV Inputs & Bipolar Attenuverters:** `Trsp` (1V/Oct transpose), `Prob`, `Wndr`, and `Seed` CV jacks each paired directly underneath their own bipolar `±100%` attenuverter trimpot.
- **Articulation & Performance Deck (Right Column & Bottom `Scenes` Bank):**
  - **Counterpoint & Polymeter Dropdowns:** On-panel `Voice 2` (`Off`, `Contrary`, `Harmony`, `Bass` — outputs as channel 2 of polyphonic `Mel` & `M-Gate`), `Polymeter` (`Sync` or decoupled `3..16`-step melody loop), and `Mel Clk` (`Auto`, `/4..x4`).
  - **3 Articulation Faders + Paired CV Attenuverters & 2×2 LED Mode Toggles:** Continuous vertical faders for **`Sleep`** (organic call-and-response breathing, `0..100%`), **`Slide`** (microtonal portamento, `0..250 ms`), and **`Ratchet`** (deterministic `2×–4×` burst probability, `0..100%`) — each with its own bipolar `±100%` attenuverter & CV input jack (`Slp`, `Sld`, `Rtc`) directly underneath — paired with tactile LED toggles for **`Lock`** (Tenney Harmonic Lock), **`C-Gld`** (Chord Glide), **`Ties`** (Legato melody ties), and **`Climb`** (Ratchet scale-climb arpeggios).
  - **Gate Lengths, Trigger Inputs & `Scenes` Bank:** Dedicated `C-Len` & `M-Len` gate-length trimpots (`10..98%`), modular **`Scn`** (scene A/B toggle) & **`Rot`** (rotate right) trigger inputs, and the bottom **`Scenes`** hardware bank (`A`, `B`, `Copy`, `<<`, `>>`, `Unpin`, `Rev`, `Mut`).
- **7 Tuning Systems, `Quantizer`, `Dir`, `Stage` & `Bias`:** `12-TET`, `5-Limit JI`, `7-Limit JI` (septimal otonal/utonal/subminor modes), `11-Limit JI` (neutral/undecimal modes), `13-Limit JI`, `Bohlen-Pierce (3:1)` (9-note tritave modes `Lambda/Alpha/Gamma/Delta`), and `Free X-Limit` (emergent Tenney-minimal scales) — automatically matching the Tenney metric (`2:1` vs `3:1`, with optional override in the context menu). Directly alongside: `Quantizer` (`Nearest`, `Degree`, `Chord Only`, `No Avoid`), playback `Dir` (`Forward`, `Reverse`, `Pendulum`, `Random`, `Drunk`, `Tide`, `Gravity`), per-step `Stage` mode (`Play`, `Repeat`, `Hold`, `Skip`), and the **`Bias`** knob (`0%` pure diatonic → `100%` colorful modal / melodic-minor / microtonal paths).
- **Editing & Factory Presets:** Edit each step via `Step`, `Len`, and the on-panel **`Root`** & **`Chord`** OLED dropdowns (16 classic + X-limit chord qualities), or click any column in the Graph OLED. Includes **26 organized native Factory presets** (`Right-click → Preset → Factory presets`) across **Jazz**, **Modal & Neo-Soul**, **7-Limit JI**, and **11-/13-Limit & Bohlen-Pierce / Free X-Limit**.
- **I/O & Context-Menu Options:** `In` (`Clk`, `Rst`, `Mel`) and 4-jack `Out` (`Chord` voice-led polyphonic chords, `C-Gate` stage-aware chord gate with legato hold & repeat, `Mel` chord-scale quantized or generated melody, `M-Gate` polyphonic melody & counterpoint gate). Right-click to configure **Smooth chord voice leading**, **Circular loop pathfinding**, **Tenney metric** override, **Scale families** (`Melodic Minor`, `Harmonic Minor`, `Symmetric`), and **Reset stage beats & prob**.
- **Native Monzo VCO Expander:** Dock one or more **X-Limit Monzo VCO** modules directly to the left or right — each VCO inherits the active X-limit generators & Tenney metric (`2:1` / `3:1`) and lets you choose in its context menu between **`Auto (Left=Melody, Right=Chord)`** (default), **`Chord`**, or **`Melody`** with zero pitch cables.

---

## Cosmic Blank

![Cosmic Blank](docs/blank_dark.png)

A zero-CPU, resizable (**2–60 HP**, default **10 HP**) cosmic dark-mode blank panel with the V's World procedural nebula, glowing stars, optical starlight bloom, and per-instance twinkle.

- **Live Edge Resize & Width Presets:** Drag the left or right edge directly in the rack (1-HP steps) or choose a preset width (`2–46 HP`) from the right-click menu.
- **Customizable Aesthetics:** Right-click to toggle the **V's World logo** (adapts automatically from full wordmark at `>= 8 HP` to wolf emblem at `4–7 HP`), enable optional **corner accent stripes**, or **Shift starfield** to pick a fresh slice of the seamless nebula.
