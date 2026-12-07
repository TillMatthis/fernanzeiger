# Motion conformance

Every client that draws the assistant runs these files. A client passes when every expectation holds. The expected values come from the Android runtime (`RigRuntime`, `Channels.kt`, `Ease.kt`); where Android's unit tests had a tolerance, the file keeps it.

The Android runner is `MotionConformanceTest.kt`. The ESP32 runtime runs the same files in a host test (`docs/esp32-plan.md`, step E4).

| File | Content |
| --- | --- |
| `primitives.json` | Easing curves, springs, tweens, the shape swap, the blink curve, the random source. |
| `rig.json` | Scenarios on the whole rig, run against `../assistant-motion.json`. |
| `holds.json` | How long the state of a cue from the hub lasts (`returnMs`), by preset and sequence. |

A change to the feel of the assistant is a change to these files in the same pull request as the change to `assistant-motion.json` or to a runtime. Add a case when you fix a bug or add behaviour.

Not covered yet: the loader's handling of missing and invalid fields, the tap counter, the idle gestures beyond the seeded random source, and the pixels (a renderer is checked by image tests in its own client).

## Time and numbers

- Time is in milliseconds, integers. `t` is the time of an operation.
- Springs integrate in fixed substeps of 1/120 s (`integrate` with `substeps`). Tweens are sampled by time (`sync`). Both use 32-bit floats; the tolerances allow for that.
- `tol` is an absolute tolerance. A value that is a number is a JSON number; booleans and strings compare exactly.

## `primitives.json`

Each case has a `kind`.

**`easing`.** `spec` is `linear`, `step`, or `cubic-bezier(x1,y1,x2,y2)`. Any other string behaves as `linear`. `samples` is a list of `{t, v}` with `t` in 0..1: `ease(t)` must be within `tol` of `v`. `step` is 0 until `t` reaches 1.

**`channel`.** One number with a spring or a tween. It starts at `initial`. `ops`, in order:

| `op` | Fields | Does |
| --- | --- | --- |
| `retarget` | `to`, `transition`, `t` | Set a new target at time `t`. A tween restarts from the current value. A spring keeps its velocity. `transition` is `{type: "spring", stiffness, damping}` or `{type: "tween", durationMs, easing}`. A tween with `durationMs` 0, or easing `step`, snaps. |
| `sync` | `t` | Advance tweens to time `t`. |
| `integrate` | `substeps` | Advance springs by that many 1/120 s steps. A spring is settled (value equals target, velocity 0) once both are within 0.0015 of rest. |

An op may carry `expect` with any of `value`, `velocity`, `target`, `tweenActive`, `settled`, checked after the op, numbers within `expect.tol`.

**`swap`.** The shape swap: the eye squashes to `viaSquashY`, changes silhouette at the bottom, and opens. Ops `request` (`shape`, `t`, `viaSquashY`, `halfMs`) and `step` (`t`). `expect` has `shape`, `active`, and `scale` as `{approx, tol}` or `{lt}`.

**`blink`.** `BlinkCurve.sample(elapsedMs, closeMs, holdMs, openMs, closed)`: 1 before the start and after the end, a linear close to `closed`, a hold, a linear open. `samples` is `{elapsedMs, v}`.

**`rng`.** The seeded random source for idle timing: a 64-bit LCG, `state = state * 6364136223846793005 + 1`, unit value `((state >>> 33) & 0x7fffffff) / 2^31`. `unit` lists the first values for `seed`; `between` lists `between(min, max)` results, `min + floor(unit * (max - min))`.

## `rig.json`

`motion` is the path to the motion file. Each case has a `name`, a `seed` for the rig's random source, and `steps`. A step is an operation, or an `expect`, or both.

Operations:

| `op` | Fields |
| --- | --- |
| `start` | `t` |
| `advanceTo` | `t`: step in at most 100 ms slices up to `t` |
| `step` | `t` |
| `applyPreset` | `name`, `t` |
| `playSequence` | `name`, `t` |
| `lookAt` | `x`, `y`, `t` |
| `setRigParam` | `name`, `value`, `t` |
| `setShape` | `shape`, `t` |
| `set` | `night` (boolean) |

`expect` is a list of `{probe, ...}` with one comparison: `equals`, `approx` with `tol`, `gt`, `lt`, or `between` `[low, high]`. Probes that depend on the time use the time of the last operation, or the step's own `t`.

Probes:

| Probe | Value |
| --- | --- |
| `activePreset`, `tileState`, `clockLayout` | strings |
| `left.<channel>.value`, `.target` and the same for `right` | `<channel>` is `w`, `h`, `radius`, `rotation`, `offsetX`, `offsetY`, `fill`, `fillCut`, `outline`, `squashX`, `squashY` |
| `left.shape`, `.shapePending`, `.swapScale`, `.swapActive` and the same for `right` | the eye's shape swap |
| `pair.x`, `pair.y`, `pair.scale`, `pair.spacing` with `.value` or `.target` | the pair channels |
| `clock.scale.value`, `clock.scale.target` | the habitat clock scale |
| `zzOn` | the sleep `z` is running |
| `pairLocked` | the pair is held where it was put |
| `breathScale`, `needsFrames`, `gesture`, `frameIntervalMs` | at the current time |
| `zz.<index>.<field>@<elapsedMs>` | `field` is `present`, `dx`, `dy`, `opacity` or `size`; `elapsedMs` counts from the start of the `z`. Without a frame, `present` is false. |
