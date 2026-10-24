# Animated avatar: motion spec and rebuild brief

Extracted from the code at `30e7f56` (motion JSON v5). The code stays the source of truth. This document explains how it works and what has to stay the same when the avatar gets a different design.

Give an agent this file plus the files in "Files to hand over" at the end.

## 1. Goal and scope

Build a new avatar with a different design that behaves and feels the same: same states and state names, same timing, same idle life, same data format. The current look (two flat shaped eyes, section 3) is the starting point and gets replaced.

| Keep (this is the behaviour) | Change (this is the look) |
|---|---|
| Channel model (4), motion primitives (5), transition table (6) | Silhouettes (3.2), palette, number and kind of parts |
| State names: presets (7) and sequences (8) | The numbers inside a preset that only make sense for eyes |
| Idle layer (9), timing rules (12), control surface (11) | Companion glyphs, tile colours |

Two ways to get a new design. Pick one before building:

- **A. Same rig, new skin.** Still a symmetric pair of parts. Redraw silhouettes and palette only. The JSON keeps working with small number changes.
- **B. New rig.** Different parts (for example one body and a mouth). Keep runtime and primitives, define a new channel list by the rules in section 4, re-author presets and sequences under the same names and principles (section 13).

## 2. Architecture

```
assistant-motion.json  ->  RigRuntime (pure simulation)  ->  Renderer (draws channel values)
poses, timings, curves     springs, tweens, idle,            paths, fonts, background
                           sequences, clock logic
```

1. **Data.** One JSON file: `rig`, `presets`, `transitions`, `idle`, `sequences`, `easing`, `springs`, `runtime`, `sleep`. The loader is forgiving: a missing or invalid field keeps its default, a file that is not JSON gives the full default rig. The `messaging` section is the message-queue contract, not part of the rig.
2. **Runtime.** No Android types. `step(nowMs)` takes a millisecond clock from the caller. Deterministic for a given seed. Owns all state; the renderer only reads it. Tests drive it with `advanceTo(ms)`.
3. **Renderer.** Reads channel values once per frame, draws with cached paths, allocates nothing in `onDraw`. Only this layer is look-specific.

| Layer | File (under `frame-app/app/src/main/`) |
|---|---|
| Data | `assets/assistant-motion.json` |
| Data model + defaults | `kotlin/.../assistant/MotionDoc.kt` |
| Loader | `kotlin/.../assistant/MotionLoader.kt` |
| Channels, shape swap, blink curve, wander math, RNG | `kotlin/.../assistant/Channels.kt` |
| Easing (cubic-bezier) | `kotlin/.../assistant/Ease.kt` |
| Runtime (presets, sequences, idle players) | `kotlin/.../assistant/RigRuntime.kt` |
| Clock choreography | `kotlin/.../assistant/HabitatClock.kt` |
| Sleep z glyph math | `kotlin/.../assistant/SleepZzMath.kt` |
| Silhouette sampling, fill-edge clipping | `kotlin/.../assistant/EyeGeometry.kt` |
| Renderer + frame loop | `kotlin/.../assistant/AssistantView.kt` |
| Tap reactions | `kotlin/.../assistant/AssistantTaps.kt` |
| Bench (buttons, one slider per channel, fps) | `kotlin/.../assistant/AssistantDebugActivity.kt` |
| Conformance tests | `src/test/kotlin/.../assistant/MotionTests.kt` |

## 3. The current look (starting point)

### 3.1 Layout and palette

- Reference tile is 2x2 = 368 x 368 dp, corner radius 16 dp. Standard host is the 4x2 habitat tile, 760 x 368 dp. Every length in the JSON is dp at the reference size; the renderer scales by tile size.
- Ink `#12151c`, always flat. No gradients, shadows or blur.
- Base eye: `pill`, 34 x 95 dp (height:width 2.8). Two eyes, gap 0.5 x eye width, both centred on one pair point.
- Neutral is deliberately uneven: the right eye is 89.2 high (6 % shorter). Several presets keep tiny left/right differences. Keep this kind of asymmetry; a perfectly symmetric pair looks dead.
- Eye size per tile bucket: `2x2` 34 x 95, `2x1` 19 x 53, `fullscreen` 82 x 230, `4x2` and `6x2` 44 x 123. The renderer scales everything by `sizes[bucket].w / 34`.
- Pair position uses fractions of the tile minus a 16 dp inset on each side.

Tile states (background by state, day / night; eye ink is `#12151c` except `offline`):

| State | Day bg | Night bg | Used for |
|---|---|---|---|
| default | `#f6efd3` | `#4a4538` | normal |
| sleep | `#a99e84` | `#2b2f38` | asleep |
| notice | `#ffb249` | `#7a5520` | message waiting |
| calendar | `#3f9c95` | `#2a6b66` | reminders |
| critical | `#b8322a` | `#b8322a` | alarm |
| offline | `#2b2f38` (eyes `#a99e84`) | `#1c2029` (eyes `#4a4538`) | error |

A background change cross-fades over 200 ms. Eye colour changes are a hard step.

### 3.2 Silhouettes

Eye-local coordinates: origin at the eye centre, y down, bounding box `w x h`.

| Shape | Silhouette | Used by |
|---|---|---|
| `pill` | Stadium. Corner radius = `min(w,h)/2 * radius` (`radius` 1.0 = full capsule) | default, sleep slits, wink, suspicious |
| `oval`, `circle` | Ellipse in the box. `circle` is an oval authored with `w = h` (same code) | curious, worried, listening |
| `half` | Dome: upper half-ellipse (`rx = w/2`, `ry = h - rr`) closed by a flat base with small rounded corners, `rr = 0.18 * min(w,h)` | laughing |
| `bowl` | Lower half-ellipse with a flat top, depth `h`. Available, no preset uses it | none |
| `crescent` | Not a fill. A stroked upper arc, round caps, stroke width `0.34 * min(w,h)`, arc radii `rx = w/2 - t/2`, `ry = h - t` | happy |
| `tri` | Rounded triangle, apex at top centre, base at `+h/2`, corners are quadratic curves | embarrassed / error |

### 3.3 Fill, cut and outline

A part is not just a shape; it can be partly filled. This is how sad, angry, thinking and waiting eyes are made.

- `fill` 0..1: filled fraction of the inner height. `fillFrom` `bottom` or `top`: the edge it grows from. `fillCut` in degrees: angle of the free edge (0 = level). The edge line is `y = y0 + tan(cut) * x` in eye-local coordinates, y down.
- `outline` > 0 (dp): draws a ring of that width (even-odd fill of the silhouette and the silhouette shrunk by the width) and the fill sits inside the inner silhouette. `outline` 0: no ring.
- The cut edge has rounded corners (Minkowski rounding): `r = min(base, 0.45 * fillHeight)` with `base = 0.3 * innerW` when `outline > 0.5`, else `0.22 * w`. Method: sample the silhouette shrunk by `r`, clip it with the half-plane shifted by `r * sqrt(1 + tan^2(cut))`, fill the polygon with a stroke of width `2r` and round joins. Any rounded cut that looks the same is fine.
- Solid shortcut: `fill >= 0.999` and `|cut| < 0.01` draws the silhouette path directly.
- `fill` 0 draws nothing. The blink relies on this.
- `crescent` ignores fill, cut and outline.

### 3.4 Draw contract (what a renderer must do each frame)

Order: background, left part, right part, clock, z glyphs, then (separate pass) message bubble or badge, optional fps readout.

Per eye:

```
pairPx   = inset + pair * (tileSize - 2*inset)               # pairX, pairY in 0..1
eyeW     = eye.w * eyePx * pairScale                         # eyePx = dp->px * size bucket scale
gap      = spacing * leftEyeW                                # spacing is a fraction of eye width
centreX  = pairPx.x -/+ (gap/2 + eyeW/2)                     # left eye minus, right eye plus
centreY  = pairPx.y
translate(centre + (offset + saccade) * eyePx)
rotate(rotation + saccadeR)                                  # degrees, clockwise-positive on screen
scale(squashX, squashY_eff)                                  # both floored at 0.02
draw silhouette(shape, w, h) with fill/cut/outline           # skip if w or h < 1 px
```

Derived values:

```
squashY_eff = squashY * swap.scale * blink.scale * breath
fill_eff    = fill * blink.fill
fillFrom    = "top" while a blink is active, else eye.fillFrom
```

## 4. Channel model

Every animated number is a `FloatChannel` (section 5). A new rig needs this same split: per-part channels, group channels, additive idle channels.

| Channel | Scope | Unit | Meaning |
|---|---|---|---|
| `w`, `h` | part | dp, > 0 | silhouette box |
| `radius` | part | 0.05..1 | pill corner factor |
| `rotation` | part | deg | clockwise-positive |
| `offsetX`, `offsetY` | part | dp | shift inside the pair |
| `fill`, `fillCut`, `outline` | part | 0..1, deg, dp | section 3.3 |
| `squashX`, `squashY` | part | scale, > 0 | squash and stretch around the part centre |
| `shape` | part | name | changes through a swap, not a tween (5.3) |
| `fillFrom`, `color` | part | enum, hex | set immediately, never tweened |
| `pairX`, `pairY` | group | 0..1 | pair centre inside the tile |
| `pairScale` | group | multiplier | scales eye sizes and gap |
| `spacing` | group | fraction of eye width | gap between the two parts |
| `saccadeX`, `saccadeY`, `saccadeR` | idle, both parts | dp, dp, deg | added to offset and rotation |
| `clockScale`, `clockOpacity` | host | scale, 0..1 | section 10 |

**Mirroring.** Presets author left and right separately, so mirrored values are explicit in the data (rotation left `+7`, right `-7`; fillCut left `+22`, right `-22`).

- Sequence `params` (shared by both eyes): `rotation` is negated for the right eye, so `7` gives left `+7` and right `-7`. Exception: the sequences `look_around` and `peek_right` (set `SAME_TURN`) give both eyes the same rotation, because a gaze turn tilts both eyes the same way. `offsetX`, `offsetY`, squash and everything else get the same value on both eyes.
- Bench sliders mirror `rotation`, `fillCut` and `offsetX` for the right eye (set `MIRRORED`). That differs from sequences for `offsetX`; do not generalise from the sliders.
- `left` / `right` blocks inside a sequence key address one eye with no mirroring.

## 5. Motion primitives

### 5.1 Channel: spring or tween

`retarget(to, spec, now)` is the only way a value moves. Two kinds:

- **Spring.** Mass 1. `accel = -k * (x - target) - c * v`, semi-implicit Euler: `v += accel * dt; x += v * dt`. Fixed `dt = 1/120 s`. When `|x - target| < 0.0015` and `|v| < 0.0015` the value snaps to the target and stops. A retarget keeps the velocity, so a spring that is still moving carries its momentum into the next move.
- **Tween.** Duration plus a cubic-bezier, sampled by wall time (`value = from + (target - from) * ease(t/duration)`). A retarget starts a new tween from the current value, so nothing jumps. Duration 0 or easing `step` sets the value at once.

No queue. The newest retarget wins.

Cubic-bezier is CSS semantics (endpoints fixed at 0,0 and 1,1, Newton with bisection fallback). **The result is clamped to 0..1**, so a curve with y > 1 (the `overshoot` token) does not overshoot here. All overshoot in this system comes from springs. Do not "fix" this when porting; the clamped behaviour is what the current look shows.

Spring numbers are stiffness `k` and damping `c`. For porting to another spring model: `omega = sqrt(k)`, `zeta = c / (2 * sqrt(k))`, step-response overshoot = `exp(-pi * zeta / sqrt(1 - zeta^2))`.

### 5.2 Runtime step

```
step(now):
  if not started: start(now); return      # applies wach_neutral and snaps, arms idle timers
  from = lastNow; lastNow = now
  blink.step(now, enabled = blinkOn and not night)
  saccade.step(now, enabled = saccadeOn and not night)
  if canWander: wander.launch(now)         # canWander: wanderOn, not night, not lockPair,
                                           #   clock layout not "large", no sequence playing
  clock.pump(now) -> delayed pair moves
  sequence.pump(now)                       # fires every key whose time has come
  every channel.sync(now); shapeSwap.step(now)     # advance tweens by wall time
  budget = clamp(now - from, 0, 100 ms) + residual
  while budget >= 1000/120 ms:             # 8.33 ms
      integrate all springs by 1/120 s
      budget -= 1000/120
  residual = budget
```

`dt` is capped at 100 ms so a slow frame does not run the animation in slow motion. Nothing integrates until 8.33 ms have passed (`step(8)` leaves a fresh spring where it was, `step(9)` moves it).

### 5.3 Shape swap

Changing shape never morphs. The part squashes to `viaSquashY = 0.2` over `halfMs = 80`, the silhouette is exchanged at the bottom, then it returns to 1 over another 80 ms (160 ms total). `swap.scale` multiplies `squashY_eff`. A new shape requested while closing replaces the shape that will open. Asking for the current shape does nothing.

### 5.4 Random source

`Rng`: `state = state * 6364136223846793005 + 1`; `bits = (state >>> 33) & 0x7fffffff`; unit value = `bits / 2^31`. Seed 1 in tests. Idle timing must come from one injected source so tests can be exact.

## 6. Transition table (the feel)

Defaults per channel. Anything not listed uses the default spring 220 / 22.

| Channel | Type | Numbers | zeta | Overshoot |
|---|---|---|---|---|
| default | spring | k 220, c 22 | 0.74 | 3 % |
| `offsetX`, `offsetY` | spring | 200 / 16 | 0.57 | 12 % |
| `rotation` | spring | 160 / 14 | 0.55 | 12 % |
| `pairX`, `pairY` | spring | 70 / 12 | 0.72 | 4 % |
| `w`, `h` | spring | 300 / 16 | 0.46 | 20 % |
| `squashX`, `squashY` | spring | 420 / 12 | 0.29 | 38 % |
| `pairScale` | spring | 180 / 16 | 0.60 | 10 % |
| `spacing` | spring | 180 / 18 | 0.67 | 6 % |
| `fill` | tween | 240 ms, `cubic-bezier(0.45,0,0.55,1)` | | |
| `fillCut` | tween | 200 ms, `cubic-bezier(0.2,0,0,1)` | | |
| `outline` | tween | 150 ms, linear | | |
| `color` | tween | 0 ms, step | | |
| `shape` | swap | via 0.2, 80 ms per half | | |

Squash is the bouncy channel on purpose (38 % overshoot, roughly 3 Hz wobble). Position drifts slowly (pair period about 1 s). Sizes sit between.

Per-state overrides (`transitions.presets.<name>`). The name can be a preset or a sequence, because params applied by a sequence key look up transitions under the sequence name:

| Name | Override |
|---|---|
| `schlaeft` | `fill` tween 1200 ms slow-in-out; `pairY` tween 1400 ms slow-in-out |
| `aufwachen` | `fill` tween 900 ms linear |
| `ueberrascht`, `aufgeregt` | `h` spring 500 / 14 (zeta 0.31, snappy stretch) |
| `sleep_close` | `squashX`, `squashY`, `rotation` tween 300 ms ease-in `cubic-bezier(0.55,0,1,0.45)`; `pairX`, `pairY` spring 90 / 14 |
| `wake` | `squashX`, `squashY` tween 220 ms with the `overshoot` token (clamped, so effectively a monotone ease-out) |

Named curves (`easing`): `standard (0.2,0,0,1)`, `slowInOut (0.45,0,0.55,1)`, `anticipate (0.36,0,0.66,-0.56)`, `overshoot (0.34,1.56,0.64,1)`, `exit (0.4,0,1,1)`. Both `anticipate` and `overshoot` are clamped (above).

## 7. Presets (poses)

A preset is an absolute pose, stored as differences from the base eye. Applying one retargets every channel of both eyes to `preset value ?? base value`, so a field a preset does not mention returns to base. `fillFrom` and `color` change at once, `shape` goes through the swap, the rest through the transition table. Applying a preset outside a sequence stops any running sequence.

Other effects of `applyPreset`:

- `tile`: the preset's own tile if it names one. Otherwise `calendar` stays, names starting `schlaef` give `sleep`, everything else gives `default`.
- `pair` (`pairX` / `pairY` / `spacing`): moves the pair and locks it, which switches wander off. A preset without `pair` unlocks.
- `clockMode`: picks the clock layout (section 10) and clears any runtime clock override.
- `companion` is a label for a small extra glyph. Only `z` is drawn (section 10). The rest are hooks, not implemented.

Base eye: `pill 34 x 95, radius 1, rotation 0, offset 0, fill 1 from bottom, cut 0, outline 0, squash 1 / 1`. Values are dp and degrees. "R" marks a right-eye difference. Rotation and cut are listed as left / right.

| Preset | Meaning | Delta from base | Clock |
|---|---|---|---|
| `wach_neutral` | awake, calm | R `h 89.2` | small |
| `neugierig_verspielt` | curious, playful | oval; L 32.3 x 90.1, R 30.6 x 85.0, R `offsetY 3.4`; rotation +18 / +18 (head tilt) | small |
| `aufwachen` | waking | squashY 1.12, squashX 0.9 | small |
| `doest` | dozing | squashY 0.3, squashX 1.25, rotation +3 / -3; pair (0.88, 0.2) | large |
| `schlaefrig` | drowsy | squashY 0.2, squashX 1.3, `offsetY 6`, rotation +6 / -6; pair (0.88, 0.2) | large |
| `schlaeft` | asleep | squashY 0.12, squashX 1.35, `offsetY 10`, rotation +7 / -7; pair (0.88, 0.2); tile `sleep`; companion `z` | large |
| `freut_sich` | happy | `crescent` 51.0 x 37.4 | small |
| `lacht` | laughing | `half` 52.7 x 37.4 | small |
| `traurig` | sad (see section 14) | fill 0.82, cut +22 / -22 | small |
| `wuetend` | angry (see section 14) | fill 0.82, cut -22 / +22 | small |
| `ueberrascht` | surprised | 32.3 x 103.7 (ratio 3.2) | hidden |
| `aufgeregt` | excited | 30.6 x 97.8, rotation -8 / +8, `offsetY -5.1` | hidden |
| `misstrauisch` | suspicious | 57.8 x 17.0 (wide slit) | small |
| `denkt_laedt` | thinking, loading | L fill 0.55, 27.2 x 74.8, `offsetY 10.2`, outline 6; R 34 x 100.3, `offsetY -6.8`, rotation -6; companion `cloud` | small |
| `zwinkern` | wink | L 51.0 x 13.6, `offsetY 8.5`; R base | small |
| `zuhoeren` | listening | `circle` 56.1 x 56.1; companion `listen` | small |
| `spricht` | speaking | squashX 1.08, squashY 0.86; companion `speak` | hidden |
| `wartet_auf_antwort` | waiting for an answer | fill 0.5 from `top`, outline 7.5; companion `dots` | hidden |
| `besorgt_warnung` | worried, warning | oval 34 x 91.8, fill 0.85, cut +14 / -14; companion `warn` | hidden |
| `alarm` | alarm | 30.6 x 97.8, colour `#ffb249`; tile `critical` | hidden |
| `verlegen_fehler` | embarrassed, error | `tri` 45.9 x 42.5, rotation -10 / +10, `offsetY 5.1` | small |
| `blick_links` | look left | `offsetX -13.6`, rotation -8 / -8; R `h 89.2` | small |
| `blick_rechts` | look right | `offsetX 13.6`, rotation +8 / +8; R `h 89.2` | small |
| `hat_nachricht` | has a message | rotation +6 / +6, `offsetX 5.1`; R `h 89.2`; companion `badge`; tile `notice` | hidden |

Exaggeration is a rule, not an accident: height:width is 2.8 normally and 3.2 for `ueberrascht`, `aufgeregt`, `alarm`.

## 8. Sequences (timelines)

### 8.1 Engine rules

- A sequence is a list of keys sorted by `t_ms` (stable; keys with equal time apply in file order). A key is **not** a sample to interpolate between. It is a set of retargets fired at its time; the transition table (section 6) makes the in-betweens. This is the single most important thing to keep.
- `play(name)`: if the sequence has `clockMode`, apply it; if it has `preset`, apply it (without stopping the sequence); then pump from `t = 0`.
- `pump(now)`: `elapsed = now - startedAt`; apply every key with `t_ms <= elapsed` once, in order.
- Non-looping: when the last key has fired the sequence ends and the pose simply stays. There is no automatic return to neutral. Authors end with a `preset` key (`wach_neutral`) when a return is wanted.
- Looping (`loop: true`, `periodMs`): `local = elapsed % periodMs`; on each new cycle the key cursor resets, so keys from `t = 0` fire again. `maxMs` ends a loop (`alarm`: 10 s) and the pose then stays.
- While a sequence plays, wander is off; blink and saccade keep running (they are additive).
- Anything that sets the pose directly stops a running sequence: a preset from outside, `lookAt`, a slider, `setShape`, `setFillFrom`.
- Order inside one key: `tile`, `zz`, `clockMode`, `preset`, `params`, `left`, `right`.

Key vocabulary the runtime understands:

| Key field | Effect |
|---|---|
| `preset` | `applyPreset` (counts as "from a sequence") |
| `params` | shared numbers: any eye channel, plus `pairX`, `pairY`, `spacing`, `pairScale`; rotation mirrored unless `SAME_TURN` |
| `left`, `right` | partial eye override: any eye field including `shape`, `color`, `fillFrom` |
| `clockMode` | `small`, `large` or `hidden` |
| `tile` | switch tile state |
| `zz` | start the sleep z glyphs |

Everything else in the file (`bubble`, `breath`, `note`, `principles`, `overlapMs`, `label`) is ignored by the runtime (section 14).

### 8.2 The sequences

`Y` = squashY, `X` = squashX. Times in ms. "Same turn" = both eyes get the same rotation.

| Sequence | Length | Keys |
|---|---|---|
| `blink` | 270 | Reference only. The idle blink player (section 9) plays the real blink. The runtime reads this entry just for the closed squash: the lowest `squashY` in the keys (0.1) |
| `wake` | 900 | 0: preset `schlaeft`, tile `sleep`. 250: Y 0.07, X 1.42 (anticipation, slit presses shut). 450: Y 1.18, X 0.88, rotation 0, `offsetY -4` (stretch); tile `default`, clock `small`. 700: Y 0.95, X 1.04, `offsetY 0`. 750: pair to (0.55, 0.45), scale 1 (after the clock shrank, never across the digits). 880: Y 1, X 1. 900: preset `wach_neutral` |
| `look_around` | 2300 | Same turn. 0: `offsetX 3` (anticipation). 80: `offsetX -8`, `offsetY 4`, rotation -4. 260: `offsetX -16`, `offsetY 0`, rotation -8. 1100: `offsetX -13`. 1220: `offsetX 0`, `offsetY 5`, rotation 0. 1400: `offsetX 16`, `offsetY 0`, rotation 8. 2300: all 0 |
| `surprise` | 1600 | 0: Y 0.8, X 1.15 (anticipation). 120: preset `ueberrascht`; Y 1.12, X 0.9. 260: Y 0.97, X 1.03. 400: Y 1, X 1. 1600: preset `wach_neutral` |
| `bounce_happy` | 720 | 0: preset `lacht`; Y 0.8, X 1.15. 120: pair (0.47, 0.38); Y 1.15, X 0.9 (up, stretched). 300: pair (0.5, 0.6); Y 0.82, X 1.18 (land). 420: pair (0.53, 0.4); Y 1.1, X 0.92. 600: pair (0.5, 0.6); Y 0.88, X 1.1. 720: Y 1, X 1. Ends still in `lacht` |
| `think_loop` | loop 1200 | 0: L fill 0.55, R `offsetY -8`. 600: L fill 0.7, R `offsetY 0`. 1200 wraps. Meant to run on top of `denkt_laedt` |
| `alarm` | loop 400, max 10 000 | Sequence preset `alarm`. 0: Y 1, X 1. 100: X 1.12, Y 0.88. 200: X 0.94, Y 1.1. 400: Y 1, X 1 |
| `peek_right` | 2100 | Same turn. 0: `pairX 0.45`, X 0.94 (anticipation). 140: `pairX 1.0`, rotation 10, X 1. 2100: `pairX 0.5`, rotation 0 |
| `message` | 5400 | Sequence `clockMode hidden`. 0: preset `hat_nachricht`; Y 0.9, X 1.06. 200: pair (0.08, 0.62), scale 0.7; Y 1, X 1 (step aside left). 300: bubble grows (drawn by the view, section 10). 700: preset `spricht`. 5200: bubble leaves. 5300: pair (0.5, 0.56), scale 1. 5400: preset `wach_neutral` |
| `sleep_close` | 3600+ | Chosen sleep sequence. 0: preset `wach_neutral`, clock `large`, pair (0.88, 0.2), scale 0.7. 700: Y 0.4, X 1.05 (heavy blink 1). 1000: Y 1, X 1. 1400: Y 0.35, X 1.06 (heavy blink 2). 1700: Y 0.9, X 1. 2100: Y 0.12, X 1.35, rotation 7, `offsetY 10` (decisive close). 2400: Y 0.09, X 1.4 (squash on landing). 2700: Y 0.12, X 1.35 (settle); tile `sleep`. 3600: `zz` on |
| `sleep_droop` | 3500+ | Variant B, rejected on 2026-10-16. Do not rebuild. Kept in the file for reference |

Note how each motion is built: anticipation first (a small opposite move or a squash), then the main move, then follow-through (a small overshoot back), then settle. Section 13 turns that into rules.

## 9. Idle layer (why it looks alive)

Four players run on their own when nothing else is going on. All of them stop in night mode except breath.

| Player | Behaviour |
|---|---|
| **Blink** | Every 3000..7000 ms (random). 15 % chance of a second blink starting 120 ms after the first ends. One blink: close 70 ms, hold 60 ms, open 140 ms, 270 ms total, linear. During it `squashY` multiplies down to 0.1 and `fill` goes to 0 with `fillFrom` forced to `top`. At full close the part has no fill, so it is not drawn during the hold. The hold is never shorter than 60 ms |
| **Saccade** | Every 1500..4000 ms. Picks `x` in +/-10 dp and `y` in +/-5 dp (uniform), rotation `= x / 10 * 6` degrees. Both eyes get the same values (additive channels, not mirrored). Moves with the `offsetX` spring |
| **Wander** | Pair drifts to a random point inside the layout's wander box at 12 dp/s along a `cubic-bezier(0.42,0,0.58,1)` tween. Move time `= distance / 12`. Next target after `max(move + pause, retarget)` with pause 2000..5000 ms and retarget 4000..8000 ms. Box for layout `small`: pairX 0.32..0.86, pairY 0.30..0.55. Default box 0.3..0.7 x 0.4..0.65. Off while locked (a preset with `pair`, `lookAt`, layout `large`) or while a sequence plays |
| **Breath** (night only) | `squashY` multiplier from 1 down to 0.97 and back, cosine, period 4000 ms. Replaces blink, saccade and wander. Springs have settled, so 30 fps is enough |

Night mode is set by the panel's rest state (`design/widgets/assistant.md`, "Rest and night"): on when the panel falls asleep in quiet hours or the hub says `night_mode` on, off when it wakes.

Look-at: `lookAt(x, y)` sets `pairX` and `pairY` (clamped 0..1), locks the pair and holds frames for 600 ms. It is a position, not an offset from centre.

## 10. Habitat choreography (host-coupled)

The avatar currently lives inside a tile that also shows a clock. The clock and the eyes are choreographed together. Keep this layer if the new avatar sits in the same tile; drop it only if the host changes.

**Layouts** (clock mode names are part of the preset data):

| Layout | clockScale | clockOpacity | Pair | pairScale | Wander |
|---|---|---|---|---|---|
| `small` | 1 | 1 | (0.55, 0.45) | 1 | box 0.32..0.86 x 0.30..0.55 |
| `large` | 4 | 0.9 | (0.88, 0.20) | 0.7 | off (locks pair) |
| `hidden` | 0 | 1 | (0.5, 0.5) | 1 | default box |

The clock is Gravitas One, base 40 px, anchored at 24 / 344 dp (baseline-left) of the 760 x 368 reference. It scales about that anchor and the digits never translate. In `small` a date label sits top-left. Mode choice order: runtime override, then template option, then the preset's `clockMode`, then `clockModeByState[tile]`, then `small`. Applying a preset clears the runtime override.

**Moves between layouts** (clock scale; the pair starts moving at once unless noted):

| Move | Clock scale |
|---|---|
| small -> hidden | tween 180 ms ease-in `(0.55,0,1,0.45)`. Done before a message bubble starts |
| hidden -> small | after 200 ms delay, tween 360 ms `overshoot` (clamped) |
| small -> large | tween 700 ms slow-in-out |
| large -> small | tween 360 ms slow-in-out |
| large -> hidden | tween 160 ms ease-in |
| hidden -> large | after 200 ms delay, tween 600 ms slow-in-out |

**Sleep z glyphs.** Three "z" characters in the display font, ink colour. Anchor: left edge of the left eye plus (-40, +36) dp. Glyph `i` starts `i * 800` ms after `zzSince` and loops with period 2400 ms. With `unit = (elapsed mod 2400) / 2400` and `e = cubic-bezier(0.2,0,0.4,1)(unit)`: offset `(96 * e, -64 * e)` dp, size `18 + 10 * e` dp, opacity ramps 0 to 1 over the first 15 %, holds to 60 %, then falls to 0. Opacity, position and size only, no blur. Starts when a preset has companion `z` or tile `sleep`, or a key sets `zz`.

**Message bubble** (drawn by the view from `MessageLayout`, not by the rig): clock hidden by 180 ms, eyes step aside from 200 ms, bubble left edge at 30 % of tile width, bubble starts at 300 ms and grows from 30 % to 100 % of its height over 420 ms, exits in 220 ms. A badge is a circle of radius 14 dp, 28 dp from the top-right corner, with the unread count. Details: `docs/system-api-plan.md`.

## 11. Control surface (the names are the API)

Other code addresses the avatar only by name. A new avatar is a drop-in replacement if it answers to the same names.

- Hub message `assistant`: optional `preset`, `sequence`, `look {x, y}` (0..1), `clock` (`auto|small|large|hidden`). Unknown names are ignored. Same route in HTTP `/api/v1/assistant` and the MCP tool `set_assistant`.
- Tap on the tile: sequence `bounce_happy`. Fifth tap within 10 s: preset `wuetend` for 4 s, then `wach_neutral`. Taps during the annoyed hold are ignored.
- Message states (in the frame code): bubble plays sequence `message`; badge uses preset `hat_nachricht`, or `doest` when the message says `eyes: doest`; critical takeover uses preset `alarm` with clock `hidden`; clearing a message goes back to `wach_neutral`. Planned in `docs/system-api-plan.md`, not in the frame code: `wartet_auf_antwort` for an unanswered question, `freut_sich` for 600 ms after an action tap.
- Voice states planned for the ESP32 client (`docs/esp32-client.md`): `zuhoeren`, `denkt_laedt`, `spricht`.
- A preset or a looping sequence a cue from the hub sets may carry `returnMs`: after that long the assistant is neutral again (`wach_neutral`, or the badge's look while a message waits). Without it the state lasts until the next cue. A cue also counts as activity for the rest rules (`design/widgets/assistant.md`). Pinned by `design/motion/conformance/holds.json`.
- A cue that arrives before the first frame is queued and applied on the first frame.
- Long-press opens the bench.

## 12. Timing and performance rules

From `runtime.rules` and the view code:

- Every pose a viewer must see is held for at least 60 ms (one frame at 20 fps). Nothing shorter carries meaning.
- Tweens and springs are sampled by wall time, never by frame count.
- No motion under 2 px amplitude carries meaning.
- Loops have a period of at least 600 ms. Secondary motion (breath, z) at least 2 s.
- Target panel: old Android tablet (API 23), measured about 21 fps in the worst case, so design for 20 to 30 fps.
- Frame loop: while anything moves, request the next vsync. When settled, sleep until the next deadline (next blink, saccade, wander, delayed clock move, or the minute rollover for the clock), at most 10 s. `idle.fps` (loops 30, gestures 60) only paces the night-breath-only case (30 fps); otherwise every vsync is used while something moves.
- A cue starts a 200 ms "presenting" window in which frames keep coming even if nothing moves yet.
- Draw cost: no allocation in `onDraw`, reuse paths and arrays, cache the silhouette per quantised size (width and height x4, radius x100), at most 96 sample points per silhouette, no layer type and no `clipPath` (measured slower), the view's own outline clips the corners.
- The sim has no Android types on purpose: the same runtime is planned as a C port for an ESP32 with LVGL (`docs/esp32-client.md`). Keep new code portable.

## 13. Authoring principles (the recipe)

These are what the data was written to. A new design needs the same behaviour from its own parts.

1. **Anticipation.** A small opposite move before the main one: `look_around` goes +3 before -16, `surprise` squashes to Y 0.8 before it stretches, `wake` presses the slit to Y 0.07 before the stretch, `peek_right` pulls back to 0.45 before 1.0.
2. **Squash and stretch, volume kept.** `squashX * squashY` stays near 1: (1.15, 0.8), (0.9, 1.15), (1.18, 0.82), (1.12, 0.88). Short and wide on landing, tall and thin in the air.
3. **Follow-through.** Overshoot the target, then settle: `wake` 0.07 -> 1.18 -> 0.95 -> 1, `surprise` 0.8 -> 1.12 -> 0.97 -> 1. Most of this overshoot is carried by the 38 % squash spring, plus explicit settle keys.
4. **Arcs.** Moves that bob use a curved path: `bounce_happy` alternates pairY 0.38 / 0.6 while pairX shifts 0.47 / 0.5 / 0.53.
5. **Slow in, slow out.** Tweens are ease-in-out. The sleep close is ease-in (300 ms) so it ends decisively.
6. **Exaggeration** only where the state asks for it (ratio 3.2 for surprised, excited, alarm).
7. **Secondary action.** Something small moves while the main pose holds: the thinking eyes pulse fill 0.55 / 0.7 and one eye bobs, night breath, the z glyphs.
8. **Staging.** The eyes step out of the way for content (message: pair to 0.08 / 0.62 at scale 0.7) and never cross the clock digits.
9. **Asymmetry and noise.** Uneven neutral eyes, random blink and saccade timing, double blinks, slow wander. Everything periodic gets jitter.
10. **Hold poses.** 60 ms minimum, so a 20 fps panel can show them.

## 14. Authored but not implemented, and open questions

Do not build on these without checking. They are in the JSON or code comments but the runtime ignores them, or I could not confirm them without seeing the screen.

Ignored by the runtime:

- `bubble` keys in `message` (the view animates the bubble from `MessageLayout` constants instead).
- `breath` key in `sleep_close` and the `sleep.breath` text ("pairScale sin +/-2 %, 4.4 s"). The real breath is the night squashY multiplier (4000 ms, 1 -> 0.97).
- Right-eye lag: `overlapMs` (in `rig.pair` and in most sequences; "right eye starts 40..80 ms after left"). Both eyes retarget in the same frame.
- Blink details in the `blink` sequence: `squashX 1.08` on close and the 1.04 overshoot on open. Only the closed `squashY` is read.
- Saccade `anticipationDx`, `arcDy`, `overlapMs`.
- `fillCorner` (`round` / `sharp`) and `outlineAuto` on the eye and in presets. The cut is always rounded and `outline` is only what a preset sets.
- `ratio` and `exaggeratedFor` (parsed, not used; the sizes are baked into the presets), `peekOverflow`, `scaleFromPresets`, `clock.keepOut` rectangles (the wander box does that job), `sleep.variants`, spring `token` names.
- Companion glyphs other than `z` (`cloud`, `listen`, `speak`, `dots`, `warn`, `badge`).
- A `sound` field on keyframes is only planned (`docs/system-api-plan.md`).

Possible defects, read from the code and not observed on a device:

- **Cut direction vs. names.** From the clip math, `traurig` (cut +22 left, -22 right) removes the inner top corners, which usually reads as angry, and `wuetend` removes the outer top corners, which usually reads as sad or worried. `besorgt_warnung` uses the same sign as `traurig`. Either the names or the signs are swapped. Check the bench before copying the sign convention.
- **Sleep tilt.** The JSON note says the slits tilt "outward-down (droop)". With left `+7` and right `-7` and clockwise-positive rotation, the inner ends are lower. Check visually.
- **z glyphs after waking** (fixed, October 2026). The glyphs were cleared only by a preset applied outside a sequence, and `wake` ends with a preset key inside the sequence, so the z's kept drifting after waking. Now any preset that is not a sleeping one clears them; `rig.json` has the case.
- **`bounce_happy`** ended in preset `lacht` and nothing returned to neutral (fixed, October 2026): its last key, at 1500 ms, is `wach_neutral`; `rig.json` has the case.
- Cubic-bezier clamping (5.1) removes the intended overshoot on the clock's `hidden -> small` move and in the `wake` squash.

## 15. Brief for the build agent

Ask the owner first: variant A or B (section 1), target platform (this one is Android Canvas; the ESP32 client needs C and LVGL), and whether the clock and message choreography stays (section 10).

Work in this order:

1. **Port the runtime unchanged.** `Channels.kt`, `Ease.kt`, `RigRuntime.kt`, `HabitatClock.kt`, `SleepZzMath.kt`, the data classes from `MotionDoc.kt`, and `MotionLoader.kt` if the JSON stays. Copy the tests that match the checklist below and make them pass before drawing anything. Do not re-derive the timing.
2. **Define the contract** between runtime and renderer: the channel list from section 4 with values read per frame. A renderer is a function from channel values to pixels.
3. **Design the new look** inside these limits: flat colour, one or two inks on the tile background, readable at 44 x 123 dp inside a 760 x 368 dp tile, still readable at squash 0.07..1.42, rotation +/-18 degrees and scale 0.7, cheap to draw (no blur, shadow, gradient or per-frame allocation, at most 96 outline points).
4. **Write the renderer** to the draw contract in 3.4. Silhouettes must support scale on both axes, rotation, partial fill with a slanted rounded edge, an outline ring, and a swap through squash.
5. **Re-author the states.** Keep every preset and sequence name from sections 7 and 8, since the hub, taps and messages call them. Change only shape, size and position numbers that depend on the design; keep every timing, spring and anticipation / follow-through key. Where a new design has no equivalent for a fill or cut (for example no sad-eye lid), invent the equivalent and keep the reading of the state.
6. **Build a bench** like `AssistantDebugActivity`: one button per preset, sequence and tile, a slider per numeric channel, toggles for blink / saccade / wander / night, an fps readout.
7. **Review artefacts.** A steady-state sheet with every preset, and a frame strip (every 16 ms) for `wake`, `surprise`, `bounce_happy`, `sleep_close` and `message`. Compare against the old avatar side by side.

Conformance checklist (all of these hold today and are covered in `MotionTests.kt`):

1. Start: `wach_neutral` is applied and snapped, right eye height 89.2, shape `pill`, tile `default`, clock layout `small`.
2. `lacht` from neutral: at 79 ms the shape is still `pill` and squash is below 0.35; at 80 ms the shape is `half` and squash is about 0.2; at 160 ms squash is 1 and the swap is inactive.
3. A spring keeps its velocity on retarget; a tween restarts from the current value; a 0 ms tween snaps.
4. No spring integration before 8.33 ms have elapsed.
5. `message`: layout is `hidden` at once, clock scale is still above 0.02 at 179 ms and about 0 at 180 ms; at 200 ms `pairX` target is 0.08 and `pairScale` target is 0.7.
6. `look_around` at 300 ms: both eyes `offsetX` target -16 and rotation target -8.
7. Shared rotation 10 in an ordinary sequence gives left `+10`, right `-10`.
8. `think_loop`: left fill target 0.55 at 0 ms, 0.7 at 600 ms.
9. `sleep_close`: layout `large` at 0 ms, `zzSince` unset until 3600 ms; z index 0 starts at opacity 0 and dx 0, index 1 is absent for the first 800 ms, at 1200 ms dx is positive, dy negative and size 18..28, at 2200 ms opacity is below 0.5.
10. Blink: one blink is 270 ms, closed squash is the lowest `squashY` in `sequences.blink`, `fillFrom` reads `top` while active, and it is a 60 fps gesture. In night mode the blink, saccade and wander are off and breath runs 1 -> 0.97 -> 1 over 4000 ms with a 33 ms frame interval.
11. Fifth tap within 10 s gives `wuetend`, then `wach_neutral` after 4 s; taps spaced further apart than 10 s never reach five.
12. `lookAt` clamps to 0..1 and locks the pair; an unknown preset name is ignored.
13. A shape set from outside changes only after the 80 ms half-swap.

Pitfalls that cost time:

- Do not interpolate between keys. Keys retarget; the springs and tweens move.
- Do not animate by frame count or fixed per-frame deltas.
- Presets are absolute. Applying one resets every field it does not list.
- Do not add curve overshoot. It is clamped here; spring overshoot is the look.
- Right-eye mirroring differs between presets (explicit), shared sequence params (rotation mirrored except `SAME_TURN`) and bench sliders (three channels mirrored).
- The clock digits must never move; only their scale changes.

## Files to hand over

- This file.
- `frame-app/app/src/main/assets/assistant-motion.json`
- `frame-app/app/src/main/kotlin/de/tillmaessen/fernanzeiger/assistant/` (all files)
- `frame-app/app/src/test/kotlin/de/tillmaessen/fernanzeiger/assistant/MotionTests.kt`
- Context if needed: `docs/system-api-plan.md` (messages and habitat clock), `docs/esp32-client.md` (voice states, C port), `protocol/README.md` (`assistant` message).
