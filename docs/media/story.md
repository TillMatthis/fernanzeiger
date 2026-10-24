# Story and positioning

How to talk about Fernanzeiger on GitHub and on X. The pictures are built by `build.py` from the panel's own renders (`README.md` of the repository shows them in place).

## One line

A wall panel with eyes, for Home Assistant. Local, free for non-commercial use, and your agents can talk to it.

## Who it is for

- **Makers.** Home Assistant, ESP32, 3D printing, a spare Android tablet. They want something that looks good on a wall and that they can build and change.
- **AI and agent people.** They want their agent to have a place in the house. The hub is an MCP server, so a message, a mood and a tap are three tool calls.

Both groups are one story: a dashboard is a screen, this one is also a character, and the character is a surface any agent can drive.

## What is different

| Claim | Why it holds |
| --- | --- |
| It has a face | 24 moods and 11 sequences in `design/motion/assistant-motion.json`, drawn by a rig that two runtimes pass the same conformance files for. |
| Agents can use it | `/mcp` and `/api/v1` on the hub: `send_message`, `set_assistant`, `get_state`, `wait_for_events` and more. One function behind each route and each tool. |
| It rests | Doze after 300 s, night face in quiet hours at 10 % backlight, the first touch only wakes. A state machine tested against shared cases (`design/rest/conformance/`). |
| One design for every screen | `design/tokens.json`, fonts, icons and motion are the contract. Each client pins itself against it in a test. |
| It stays local | The panel dials the hub, the hub's only upstream is Home Assistant, no login and no account. |
| It is real hardware | A 7 inch ESP32-P4 board, a parametric wall case, and an Android client that runs on Android 6. |

## Cards

One card per angle, 1600 × 900, built to read at timeline size. The first post carries `reel.mp4`.

| File | Angle | For |
| --- | --- | --- |
| `reel.mp4`, `hero.gif` | The eyes move, then a message arrives | Everyone, first post |
| `teaser-face.png` | It has a face | Makers, design people |
| `teaser-agent.png` | Agents can ping the wall | AI and agent people |
| `teaser-sleep.png` | It goes to sleep | Makers |
| `teaser-design.png` | One design, every screen | Developers |
| `teaser-local.png` | It stays at home | Home Assistant crowd |
| `teaser-voice.png` | It will listen (planned) | Both. Post last and say it is a concept. |
| `banner.png` | GitHub social preview, 1280 × 640 | Settings, Social preview |

## Drafts for X

Plain, one idea per post. Edit the voice to yours.

1. **Launch** (`reel.mp4`): A wall panel with eyes for Home Assistant. It looks around, blinks, winks, and when my agent has something to say it shows up on the wall. Local, source-available and free for non-commercial use, runs on a 7 inch ESP32-P4 board or an Android tablet. github.com/TillMatthis/fernanzeiger
2. **Agents** (`teaser-agent.png`): The hub is an MCP server. One `claude mcp add` and an agent can put a message on the wall, change the mood of the eyes, or wait for a tap. Claude, Grok, curl: same API.
3. **Rest** (`teaser-sleep.png`): At 22:00 the panel falls asleep. Black face, dim backlight, a tiny z. The first touch only wakes it, so a wake-up tap never flips a light.
4. **Design** (`teaser-design.png`): The same colours, type and motion on Android and ESP32, because both are tested against one set of files. The eyes are a JSON file, not code.
5. **Local** (`teaser-local.png`): No login, no cloud account. The panel dials the hub, the hub talks to your Home Assistant. That is the whole network diagram.
6. **Voice** (`teaser-voice.png`): Next is voice. House commands stay on the LAN. Grok only when you say "Frag Grok", and the panel shows that audio is leaving. It is a concept doc in the repo, with a spike next.

Space them out: the launch, then one card every few days. Put the repo link in the launch post and in the pinned profile, not in every card.

## Before launch

Things that would weaken the story as it stands:

- **No footage of the real board.** Everything here is the panel rendered on a computer, which is honest but not the best post. A 10 second clip of the ESP32-P4 on a wall, the eyes moving and a finger on a tile, beats every card. Shoot that before the launch post.
- **The ESP32 panel is not on the network yet.** "The panel dials the hub" is true for the Android frame today. For the ESP32 panel say "next" until Wi-Fi and the hub link are in (`docs/esp32-plan.md`).
- **The demo screens are German.** Fine as character, but a line in the first post helps, or add English strings to the demo templates.
- **There is no release.** The changelog is all `Unreleased` and the APK is a CI artifact. A tagged release with the APK and the firmware image turns stars into people who try it.
- **The wall case is not printed.** Do not show it as done. Post the first print as its own moment.
- **The name.** Fernanzeiger is hard to spell for an English audience. The banner and the one-liner carry the meaning, so lead with "the wall panel with eyes" and let the name follow.

## Licence and how to say it

Code is PolyForm Noncommercial 1.0.0, pictures and the case are CC BY-NC-SA 4.0 (`NOTICE`). Commercial use is possible on request.

- Do not write "open source". The OSI definition forbids limits on commercial use, and the people who care about that word will say so. Write "source-available" or "free for non-commercial use".
- Say it in the launch post, in one clause. It costs a few replies from licence purists and saves the larger argument later.
- Some Home Assistant and maker projects only want fully open code. Expect that, and do not argue it in the thread.

## GitHub settings to change by hand

- Social preview: upload `docs/media/banner.png` (Settings, General, Social preview).
- Description: "A wall panel with eyes for Home Assistant. Local, source-available (non-commercial), MCP-ready."
- Topics: `home-assistant`, `esp32`, `esp32-p4`, `lvgl`, `rust`, `mcp`, `smart-home`, `wall-panel`, `android`, `self-hosted`.
