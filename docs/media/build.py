#!/usr/bin/env python3
"""Builds the pictures of the README and the teaser cards from the panel's own renders.

    build/esp32-host/fz_shots /tmp/shots
    build/esp32-host/fz_reel /tmp/reel
    python3 -I docs/media/build.py /tmp/shots /tmp/reel docs/media

Needs Pillow and ffmpeg. Colours and fonts come from design/, nothing else is drawn in.
"""
import json
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

REPO = Path(__file__).resolve().parents[2]
TOKENS = json.loads((REPO / "design/tokens.json").read_text())["color"]["day"]
GOLDEN = REPO / "clients/esp32/host/ui/golden"
FONTS = REPO / "design/fonts"


def hexrgb(name):
    h = TOKENS[name].lstrip("#")
    return tuple(int(h[i : i + 2], 16) for i in (0, 2, 4))


INK, SURFACE, SURFACE2, CREAM, MUTED = (hexrgb(n) for n in ("bg", "surface", "surface2", "cream", "muted"))
AMBER, INDIGO, LIME, MAGENTA, TEAL, KHAKI = (hexrgb(n) for n in ("accent", "indigo", "lime", "magenta", "teal", "khaki"))
TINT = {  # background and text of a tile tint, as in tokens.json "tint"
    "amber": (AMBER, INK),
    "indigo": (INDIGO, CREAM),
    "lime": (LIME, INK),
    "magenta": (MAGENTA, CREAM),
    "surface": (SURFACE, CREAM),
}


def font(name, size):
    files = {
        "display": "gravitas-one/GravitasOne-Regular.ttf",
        "regular": "libre-franklin/LibreFranklin-Regular.ttf",
        "semi": "libre-franklin/LibreFranklin-SemiBold.ttf",
        "bold": "libre-franklin/LibreFranklin-Bold.ttf",
        "mono": "source-code-pro/SourceCodePro-Bold.ttf",
    }
    return ImageFont.truetype(str(FONTS / files[name]), size)


def text_width(d, s, f, tracking=0):
    return sum(d.textlength(c, font=f) + tracking for c in s) - tracking if tracking else d.textlength(s, font=f)


def label(d, xy, s, f, fill, tracking=0):
    """Text with tracking, left aligned at xy."""
    x, y = xy
    if not tracking:
        d.text((x, y), s, font=f, fill=fill)
        return
    for c in s:
        d.text((x, y), c, font=f, fill=fill)
        x += d.textlength(c, font=f) + tracking


def centred(d, cx, y, s, f, fill):
    d.text((cx - d.textlength(s, font=f) / 2, y), s, font=f, fill=fill)


def wrap(d, s, f, width):
    lines = []
    for para in s.split("\n"):
        line = ""
        for word in para.split():
            trial = (line + " " + word).strip()
            if d.textlength(trial, font=f) <= width:
                line = trial
            else:
                lines.append(line)
                line = word
        lines.append(line)
    return lines


def paragraph(d, xy, s, f, fill, width, leading):
    x, y = xy
    for line in wrap(d, s, f, width):
        d.text((x, y), line, font=f, fill=fill)
        y += leading
    return y


def rounded(img, radius):
    img = img.convert("RGB")
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, img.width - 1, img.height - 1), radius, fill=255)
    out = Image.new("RGBA", img.size)
    out.paste(img, (0, 0), mask)
    return out


def scaled(img, width):
    return img.resize((width, round(img.height * width / img.width)), Image.LANCZOS)


def paste(img, tile, xy):
    img.paste(tile, xy, tile if tile.mode == "RGBA" else None)


def pill(d, xy, s, tint, size=20, pad=(22, 13), tracking=1.5):
    bg, fg = TINT[tint]
    f = font("bold", size)
    w = text_width(d, s, f, tracking) + 2 * pad[0]
    h = size + 2 * pad[1]
    d.rounded_rectangle((xy[0], xy[1], xy[0] + w, xy[1] + h), h // 2, fill=bg)
    label(d, (xy[0] + pad[0], xy[1] + pad[1] - 1), s, f, fg, tracking)
    return w, h


def canvas(w, h):
    img = Image.new("RGB", (w, h), INK)
    return img, ImageDraw.Draw(img)


def cream_tile(frame):
    """The assistant tile of a frame: the rows and columns that are mostly the cream of the tile."""
    rgb = frame.convert("RGB")
    px, (w, h) = rgb.load(), rgb.size

    def cream(p):
        return all(abs(a - b) < 3 for a, b in zip(p, CREAM))

    rows = [y for y in range(h) if sum(cream(px[x, y]) for x in range(w)) > w * 0.4]
    y0, y1 = rows[0], rows[-1]
    cols = [x for x in range(w) if sum(cream(px[x, y]) for y in range(y0, y1 + 1)) > (y1 - y0) * 0.4]
    return rgb.crop((cols[0], y0, cols[-1] + 1, y1 + 1))


def lit(frame):
    """What is not black: the tile of the night face."""
    rgb = frame.convert("RGB")
    return rgb.crop(rgb.convert("L").point(lambda v: 255 if v > 12 else 0).getbbox())


# --- the README pictures -------------------------------------------------------------------------


def banner(shots):
    img, d = canvas(1280, 640)
    for i, name in enumerate(("7in-hoch-01-home", "7in-hoch-02-licht")):
        paste(img, rounded(scaled(Image.open(shots / (name + ".png")), 360), 20), (680 + i * 384, 208))
    label(d, (72, 74), "SOURCE AVAILABLE  ·  NON-COMMERCIAL", font("bold", 20), AMBER, 3)
    d.text((72, 112), "Fernanzeiger", font=font("display", 72), fill=CREAM)
    d.text((72, 222), "The wall panel with eyes.", font=font("semi", 40), fill=CREAM)
    paragraph(d, (72, 292), "Wall panels for Home Assistant, driven by a small hub on your own network. "
              "Your agents can talk to it.", font("regular", 26), MUTED, 520, 38)
    pill(d, (72, 440), "HOME ASSISTANT", "amber")
    pill(d, (72, 500), "ESP32-P4  +  ANDROID", "indigo")
    pill(d, (72, 560), "MCP FOR YOUR AGENTS", "lime")
    return img


def screens(shots):
    names = ("7in-hoch-01-home", "7in-hoch-02-licht", "7in-hoch-04-klima", "7in-hoch-06-alles")
    pad, gap, w = 40, 24, 372
    img, _ = canvas(pad * 2 + w * 4 + gap * 3, pad * 2 + round(1024 * w / 600))
    for i, name in enumerate(names):
        paste(img, rounded(scaled(Image.open(shots / (name + ".png")), w), 20), (pad + i * (w + gap), pad))
    return img


def hero(reel, out):
    """The panel's film: an animation for the README and a video for X."""
    base = ["ffmpeg", "-v", "error", "-y", "-framerate", "30", "-i", str(reel / "%04d.png")]
    gif = "fps=15,scale=420:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=64:stats_mode=diff[p];[b][p]paletteuse=dither=none"
    subprocess.run(base + ["-vf", gif, "-loop", "0", str(out / "hero.gif")], check=True)
    subprocess.run(base + ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "20", "-movflags", "+faststart",
                           str(out / "reel.mp4")], check=True)


# --- the teaser cards, 1600 x 900 ----------------------------------------------------------------


def card(kicker, title, body, tag=None):
    img, d = canvas(1600, 900)
    kf = font("bold", 24)
    label(d, (96, 112), kicker, kf, AMBER, 3)
    if tag:
        pill(d, (96 + text_width(d, kicker, kf, 3) + 24, 105), tag, "magenta", size=16, pad=(14, 7), tracking=1.5)
    y = 160
    for line in wrap(d, title, font("display", 60), 660):
        d.text((96, y), line, font=font("display", 60), fill=CREAM)
        y += 84
    paragraph(d, (96, y + 24), body, font("regular", 32), MUTED, 640, 46)
    label(d, (96, 800), "FERNANZEIGER", font("bold", 20), KHAKI, 3)
    d.text((300, 798), "github.com/TillMatthis/fernanzeiger", font=font("semi", 22), fill=KHAKI)
    return img, d


def caption(d, xy, s, color=MUTED):
    label(d, xy, s, font("bold", 18), color, 2)


def grid(img, d, cells):
    """Four tiles in two columns, each in a cell of 340 x 238 with a caption below."""
    w, h, gap, x0, y0 = 340, 238, 24, 840, 172
    for i, (tile, cap) in enumerate(cells):
        x, y = x0 + (i % 2) * (w + gap), y0 + (i // 2) * (h + 64)
        d.rounded_rectangle((x, y, x + w, y + h), 18, outline=SURFACE2, width=2)
        tile = rounded(scaled(tile, w - 8 if tile.height * (w - 8) / tile.width <= h - 8 else round((h - 8) * tile.width / tile.height)), 14)
        paste(img, tile, (x + (w - tile.width) // 2, y + (h - tile.height) // 2))
        caption(d, (x + 4, y + h + 16), cap)


def marks(reel):
    return {k: int(v) for k, v in (line.split() for line in (reel / "marks.txt").read_text().splitlines())}


def teaser_face(reel):
    img, d = card("THE FACE", "It has a face.",
                  "24 moods and 11 sequences. The eyes are one JSON file that every client plays, "
                  "and a test suite checks that they all play it the same way.")
    m = marks(reel)
    grid(img, d, [(cream_tile(Image.open(reel / ("%04d.png" % m[k]))), cap)
                  for k, cap in (("happy", "HAPPY"), ("wink", "WINK"), ("thinking", "THINKING"), ("looking", "LOOKING AROUND"))])
    return img


def teaser_agent(shots):
    img, d = card("FOR AGENTS", "Agents can ping the wall.",
                  "The hub is an MCP server. Claude, Grok or a shell script can show a message, "
                  "change the mood of the eyes, or wait for a tap.")
    shot = rounded(scaled(Image.open(shots / "7in-09-nachricht.png"), 696), 20)
    paste(img, shot, (840, 150))
    y = 150 + shot.height + 28
    d.rounded_rectangle((840, y, 1536, y + 150), 18, fill=SURFACE)
    code = font("mono", 19)
    for i, line in enumerate(("claude mcp add --transport http fernanzeiger \\",
                              "  http://hub:8787/mcp \\",
                              "  --header \"Authorization: Bearer $TOKEN\"")):
        d.text((870, y + 24 + i * 34), line, font=code, fill=CREAM)
    x = 840
    for tool in ("send_message", "set_assistant", "wait_for_events"):
        w, _ = pill(d, (x, y + 176), tool, "lime", size=17, pad=(16, 9), tracking=0.5)
        x += w + 12
    return img


def teaser_sleep(shots):
    img, d = card("THE REST", "It goes to sleep.",
                  "The assistant dozes after five minutes. At night the panel shows a dark face and dims to 10 %. "
                  "The first touch only wakes it up.")
    shot = lambda name: Image.open(shots / (name + ".png"))
    grid(img, d, [(cream_tile(shot("7in-native-08-dozing")), "DOZES BY DAY"),
                  (lit(shot("7in-native-09-night")), "NIGHT FACE"),
                  (lit(shot("7in-native-10-night-badge")), "A MESSAGE WAITS"),
                  (cream_tile(shot("7in-native-11-woken-at-night")), "TOUCH WAKES IT")])
    return img


def teaser_design():
    img, d = card("THE DESIGN", "One design, every screen.",
                  "Colours, type, motion and icons live in design/. The Android frame and the ESP32 panel "
                  "are tested against the same files.")
    swatches = [INK, SURFACE, CREAM, AMBER, INDIGO, LIME, MAGENTA, TEAL, KHAKI]
    sw = (696 - 8 * 8) // 9
    for i, c in enumerate(swatches):
        x = 840 + i * (sw + 8)
        d.rounded_rectangle((x, 150, x + sw, 150 + sw), 10, fill=c, outline=SURFACE2 if c == INK else None, width=2)
    w = (696 - 2 * 24) // 3
    for i, name in enumerate(("7in-light-2x2-dimmed", "7in-climate-2x2", "7in-weather-2x2-climate")):
        paste(img, rounded(scaled(Image.open(GOLDEN / (name + ".png")), w), 14), (840 + i * (w + 24), 150 + sw + 28))
    y = 150 + sw + 28 + w + 24
    paste(img, rounded(scaled(Image.open(GOLDEN / "7in-scene_bar-5x1.png"), 696), 14), (840, y))
    y += round(168 * 696 / 904) + 24
    paste(img, rounded(scaled(Image.open(GOLDEN / "7in-cover-2x1-buttons.png"), 340), 14), (840, y))
    d.text((1204, y + 6), "Gravitas One", font=font("display", 34), fill=CREAM)
    d.text((1204, y + 52), "Libre Franklin", font=font("semi", 26), fill=MUTED)
    d.text((1204, y + 88), "Source Code Pro", font=font("mono", 20), fill=MUTED)
    return img


def box(d, rect, title, sub, tint):
    bg, fg = TINT[tint]
    d.rounded_rectangle(rect, 20, fill=bg)
    cx = (rect[0] + rect[2]) // 2
    centred(d, cx, rect[1] + 24, title, font("bold", 24), fg)
    centred(d, cx, rect[1] + 62, sub, font("regular", 19), fg)


def arrow(d, a, b, fill=MUTED):
    """A straight horizontal or vertical arrow from a to b."""
    d.line((a, b), fill=fill, width=4)
    (ax, ay), (bx, by) = a, b
    if ax == bx:
        s = 1 if by > ay else -1
        d.polygon([(bx, by), (bx - 10, by - 18 * s), (bx + 10, by - 18 * s)], fill=fill)
    else:
        s = 1 if bx > ax else -1
        d.polygon([(bx, by), (bx - 18 * s, by - 10), (bx - 18 * s, by + 10)], fill=fill)


def teaser_local():
    img, d = card("LOCAL FIRST", "It stays at home.",
                  "No login, no account. The panel dials the hub, and the hub's only upstream is your Home Assistant. "
                  "Run it on your LAN or a Tailscale tailnet.")
    box(d, (840, 150, 1136, 262), "AGENT", "Claude, Grok, curl", "lime")
    box(d, (1240, 150, 1536, 262), "HOME ASSISTANT", "lights, sensors, calendars", "indigo")
    d.rounded_rectangle((840, 390, 1536, 502), 20, fill=AMBER)
    centred(d, 1188, 414, "HUB", font("bold", 24), INK)
    centred(d, 1188, 452, "one Rust binary, one Docker image", font("regular", 19), INK)
    box(d, (840, 630, 1136, 742), "PANEL", "ESP32-P4 or Android", "surface")
    box(d, (1240, 630, 1536, 742), "PANEL", "one template per room", "surface")
    arrow(d, (988, 262), (988, 390))
    arrow(d, (1388, 390), (1388, 262))
    arrow(d, (988, 630), (988, 502))
    arrow(d, (1388, 630), (1388, 502))
    for x, y, text in ((1008, 314, "MCP OR REST"), (1408, 314, "DIALS HA"), (1008, 556, "DIALS HUB"), (1408, 556, "DIALS HUB")):
        caption(d, (x, y), text)
    return img


def teaser_voice():
    img, d = card("NEXT", "It will listen.",
                  "House commands stay on your LAN. Grok is reached only when you say so, and the panel shows it. "
                  "A concept so far, with a spike to prove it first.", tag="PLANNED")
    rows = [("HOUSE  ·  LOCAL", LIME, ["TAP OR WAKE WORD", "SPEECH-TO-\nPHRASE", "HOME ASSISTANT", "PIPER"], 200),
            ("\"FRAG GROK\"  ·  ON PURPOSE", AMBER, ["XAI SPEECH-TO-TEXT", "GROK", "PIPER"], 470)]
    gap = 40
    for title, color, steps, y in rows:
        caption(d, (840, y - 40), title, color)
        w = (696 - gap * (len(steps) - 1)) // len(steps)
        for i, s in enumerate(steps):
            x = 840 + i * (w + gap)
            d.rounded_rectangle((x, y, x + w, y + 140), 18, fill=SURFACE)
            lines = [l for part in s.split("\n") for l in wrap(d, part, font("bold", 18), w - 24)]
            for j, line in enumerate(lines):
                centred(d, x + w / 2, y + 70 - len(lines) * 14 + j * 28, line, font("bold", 18), CREAM)
            if i < len(steps) - 1:
                arrow(d, (x + w + 6, y + 70), (x + w + gap - 6, y + 70))
    paragraph(d, (840, 690), "One designed character voice, distilled into Piper. Wake word: tap first, then ESP-SR, "
              "then our own.", font("regular", 24), MUTED, 696, 34)
    return img


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    shots, reel, out = (Path(a) for a in sys.argv[1:])
    out.mkdir(parents=True, exist_ok=True)
    pictures = {
        "banner": banner(shots),
        "screens": screens(shots),
        "teaser-face": teaser_face(reel),
        "teaser-agent": teaser_agent(shots),
        "teaser-sleep": teaser_sleep(shots),
        "teaser-design": teaser_design(),
        "teaser-local": teaser_local(),
        "teaser-voice": teaser_voice(),
    }
    for name, img in pictures.items():
        img.convert("RGB").save(out / (name + ".png"), optimize=True)
        print(out / (name + ".png"))
    hero(reel, out)


if __name__ == "__main__":
    main()
