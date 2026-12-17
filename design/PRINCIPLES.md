# Design principles

The rules every client follows, whatever its hardware. `docs/clients.md` explains how the repository is organised around them; this file is the rules themselves.

A client decides how to draw. It does not decide what to draw. Anything two clients would otherwise decide separately belongs here or in a file next to this one.

## What lives here

| Path | Content |
| --- | --- |
| `tokens.json` | Colours (day, night, calendar, tints), the font roles, the type scale per `type_scale`, shape (radii, paddings). |
| `motion/assistant-motion.json` | The assistant: rig, presets, transitions, sequences, idle layer, messaging rules. |
| `motion/conformance/` | Cases every runtime of the assistant has to pass. |
| `fonts/<family>/` | The font files and their licences. |
| `widgets/` | One spec per widget kind: spans, anatomy in px relative to the tile, tap, long press, optimistic state. |
| `icons/lucide/icons.json` | The icons: Lucide path data, the stroke, and the default icon per widget kind. `IconsContractTest` pins `Icons.kt` against it. |

Geometry is not here: screen profiles are in `protocol/profiles/`, templates in `protocol/templates/`.

## Rules

**Lattice.** The unit is 8 px. Every length in a profile, a tile and a widget (rail, margin, cell, gutter, padding, radius, icon box) is a whole number of units. Text sizes are not on the lattice; their line boxes are.

**Templates are written, not computed.** A template is for one profile and one frame. A smaller screen gets its own template. No client reflows, scales or hides a widget to make a template fit (`docs/layout-system.md`).

**Widgets draw into cells.** A widget is drawn into a box measured in cells and units, never in screen px. It has one anatomy per span (1×1, 2×1, 2×2 and so on). A client implements the anatomy; it does not redesign the tile. Widget specs go in `widgets/`, one file per kind, when a second client implements the kind.

**Colour.** Only colours from `tokens.json`. A tile tint is a triple of background, foreground and secondary text. No gradients, no blur, no shadows. The backdrop is solid.

**Type.**

- Gravitas One for titles and the clock only.
- Libre Franklin 400 for body and secondary text, 600 for names and units, 700 for labels, buttons and the rail (labels, buttons and the rail in capitals).
- Source Code Pro for climate figures and calendar times.
- Sizes and tracking come from the profile's `type_scale`. A 1×1 tile uses the compact label.

**Motion.**

- The assistant is data. A client implements the runtime in `assistant-motion.json`; it does not author motion.
- Springs and tweens are sampled by wall time, never by frame count. The step is fixed at 1/120 s, with the frame time capped at 100 ms.
- Every pose a viewer must see is held at least 60 ms. No motion under 2 px or under one frame carries meaning.
- The target is 20 to 30 fps. 20 fps is the floor every client has to hold. A client that cannot may not change the file; it lowers the frame rate or the drawn area.
- Loops are 600 ms or longer; secondary motion (breath, `z`) is 2 s or longer.

**The hub owns state.** A client shows state and sends intent. It changes nothing on its own beyond the optimistic step: show the change at once, roll it back on an error `ack`, replace it when `entity_delta` arrives.

**Offline.** With the hub gone, a client draws the last template, profile and entities, and the local clock, and says so with the status dot.

**Same words.** Widget kinds, preset names, sequence names, icon names and labels are the same strings on every client.

## Changing the contract

1. A change that every client has to follow goes into `design/` or `protocol/` first, in its own pull request or in the same one as the first client that needs it.
2. A value a client needs that the contract does not have is added to the contract. It is not defined in the client.
3. A check in each client pins the contract file against the client's own code, as `DesignTokensTest` does for `tokens.json` on Android. A client whose check fails is wrong, or the contract file is, and that is decided in review.
4. `assistant-motion.json` changes with the conformance files in `motion/conformance/`. A change to the feel is a change to those files, and every client runs them.
  