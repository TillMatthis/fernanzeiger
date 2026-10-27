# ESP32 board: Waveshare ESP32-P4-WIFI6-Touch-LCD-7B

Status: reference. Facts about the first ESP32 board, taken from the vendor's documents and code (October 2026), plus what is decided and what comes next. A fact marked *(docs)* is from a document and still has to be confirmed on the board. The design of the client is `docs/esp32-client.md`, the plan `docs/esp32-plan.md`, the board checks and their results `docs/esp32-bringup.md`.

## Vendor documents

| What | Where |
| --- | --- |
| Product page (layout photos, dimension images) | https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-7b.htm |
| Wiki | https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-7B |
| Wiki: resources | https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-7B/Resources-And-Documents |
| Schematic (PDF, 2 pages) | https://files.waveshare.com/wiki/ESP32-P4-WIFI6-Touch-LCD-7B/ESP32-P4-WIFI6-Touch-LCD-7B.pdf |
| 3D model and drawing (ZIP, 11 MB: STEP 38 MB, DWG, PDF, dated 2025-11-08) | https://files.waveshare.com/wiki/ESP32-P4-WIFI6-Touch-LCD-7B/ESP32-P4-WIFI6-Touch-LCD-7B-3D.zip |
| Demo repository (ESP-IDF and Arduino examples) | https://github.com/waveshareteam/ESP32-P4-WIFI6-Touch-LCD-7B |
| Demo: getting started, chip revisions | `docs/GETTING_STARTED.md`, `docs/ESP32P4_REVISION_CONFIG.md` in the demo repository |
| Board support package (IDF component) | `waveshare/esp32_p4_wifi6_touch_lcd_7b`, used at `==3.0.1` by the demos |
| LVGL adapter used by the BSP (rotation, tearing, PPA) | https://github.com/espressif/esp-iot-solution/tree/master/components/display/tools/esp_lvgl_adapter |
| ESP32-P4 datasheet | https://documentation.espressif.com/esp32-p4_datasheet_en.pdf |
| ESP32-P4 technical reference manual | https://documentation.espressif.com/esp32-p4_technical_reference_manual_en.pdf |
| Community enclosure for this board (reference only) | https://github.com/shafiq9018/WaveShare-ESP32-P4-WIFI6-Touch-LCD-7B-Enclosure |

The STEP file is the source for the wall case. It is not stored in this repository because of its size; download the ZIP.

## Mechanics

From the dimension drawing. "Back view" is the board seen from behind, as the drawing shows it; from the front, left and right swap.

| Item | Value |
| --- | --- |
| Glass (lens outline) | 164.28 × 99.17 mm (±0.1) |
| Active area | 154.58 × 86.42 mm (±0.2). Black border to the glass edge, front view: 3.06 left, 6.64 right, 4.02 top, 8.73 bottom |
| PCB | 164 × 97 mm, 1.6 mm thick |
| Depth | 15.3 mm in total. From the STEP model: the glass front is 8.8 mm in front of the PCB's back surface, and parts stand at most 6.5 mm behind it (the PH2.0 and 4-pin headers, the `SPK` header). USB-A 6.3 mm, the four standoffs 6.0 mm |
| Mounting | 4 × SMT standoffs with M2.5 thread (`SMTSO-M2_5-6ET`), 6.0 mm tall, 156 × 89 mm apart. Their tops are the natural seat for the case back; the headers stand 0.5 mm above them |
| USB-A (OTG), USB-C "USB", USB-C "USB TO UART", ON/OFF switch | All on one short edge (right in back view, left from the front). The drawing places the USB-C ports at 13.6 mm and 28.9 mm from the bottom edge |
| RESET and BOOT buttons | Other short edge, top corner (back view) |
| MIC1, MIC2 | The two ends of the bottom long edge (back view), 2.6 mm in from the PCB edge, about 136 mm apart (centres 14 mm and 150 mm along the edge). Top-port MEMS: the sound hole is in the metal lid and faces the back, away from the screen (vendor photo; the STEP model shows a plain box). In portrait at 270° both sit on the right edge, MIC2 about 14 mm above the bottom, MIC1 about 14 mm below the top |
| Speaker header `SPK` | PH2.0, top left (back view) |
| Free area | Drawn as 60 × 42 mm next to the USB edge, meant for a battery. In the STEP model the PCB is bare from x 103 to 142 mm and y 14 to 71 mm (back view, origin at the bottom-left corner): about 39 × 57 mm with nothing on it. Planned place for the speaker. Its height is the gap between PCB and case back: 6 mm if the back sits on the standoffs, more if the case gets deeper |
| TF slot | Bottom long edge, middle |
| Parts outside the glass outline | Touch FPC tail: 8.9 to 27.2 mm from the RESET/BOOT end, 1.0 mm past the glass edge on the microphone side, 0.5 to 3.1 mm behind the glass front (5.7 to 8.3 mm in front of the PCB's back surface). ON/OFF lever: 1.9 mm past the USB edge. From the STEP model |
| 12-pin GPIO connectors `P1`, `P3` | Both on the microphone long edge: `P3` at x 29 to 43 mm, `P1` at x 106 to 120 mm. The STEP model names them `PITCH1MM-12PIN-SMT-HORIZONTAL`: 1.0 mm pitch, side entry, so not PH2.0 whatever the shop page says. Check before ordering cables. Pins: `P3` 3V3, GND, IO2, IO3, IO4, IO5, IO28, IO29, IO30, IO31, IO34, IO36; `P1` BAT, GND, 3V3, VO4, GND, IO46 to IO52. No 5 V pin |

## Electrical

| Item | Value |
| --- | --- |
| SoC | ESP32-P4 module, 32 MB PSRAM in package, 32 MB NOR flash |
| Radio | ESP32-C6-MINI-1 over SDIO (esp-hosted) |
| Display | 7 inch IPS, 1024 × 600, MIPI-DSI 2 lanes at 1000 Mbit/s, 52 MHz DPI clock, controller EK79007. The controller has only horizontal and vertical flip pins, no 90° rotation |
| Touch | GT911, 5 points |
| Power in | Either USB-C. Each one reaches `VCC_5V` through its own ideal diode (AO3401 with MMDT3906), and each has 5.1 kΩ on CC, so a USB-C PD supply gives 5 V. Both ports can be plugged in at once |
| Regulators | MP1658 buck for 3.3 V (3 A); RT9193 LDO for analogue 3.3 V |
| 5 V rails | Each USB-C goes through an ideal diode to `VCC_5V`; the battery boost joins through one more. `VCC_5V` reaches `Core_5V` through the ON/OFF switch (P-MOSFET `Q8`). `Core_5V` feeds the 3.3 V buck, the backlight, the amplifier and the USB-A port |
| 5 V on the headers | PH2.0 4-pin I2C, UART, CAN (`H11`) and RS485 (`H9`): pin 1 of CAN and RS485 is `Core_5V`, pin 2 GND (silkscreen "5V"). They are meant as outputs for bus devices. By the schematic, 5 V fed into one of them also powers the board (it reaches `VCC_5V` only through `Q8`'s body diode, and the ideal diodes block the USB side), but Waveshare does not document it, there is no TVS or fuse on that path, and the ON/OFF switch stops working. Not tested. `H3` ("5V 3V3 VCC") is a solder jumper, not a power input: it sets the `VCC` pin of the I2C and UART headers, 3.3 V from the factory |
| Battery | MX1.25 header, charger ETA6098; RTC cell holder 1220 (rechargeable 3 V only) |
| USB to UART | CH343P on the "USB TO UART" port. The "USB" port is the P4's own USB (1.1 full speed) |
| Audio out | ES8311 codec → NS4150B class D amplifier (about 3 W into 4 Ω). Amplifier enable `PA_CTRL` on GPIO53 *(docs)* |
| Audio in | ES7210, MIC1 and MIC2 on its channels 1 and 2 |
| Echo reference | In hardware: the codec output (`OUTP`/`OUTN`) is fed through a divider into ES7210 channel 3 (`ADC_MIC3`). Echo cancellation gets a real reference, no software loopback needed *(docs)* |
| I2S | MCLK GPIO13, SCLK GPIO12, LRCK GPIO10, DSDIN GPIO9, ASDOUT GPIO11 *(docs)* |
| Backlight | `BL_CTRL` *(docs)*. The dimming range is a bring-up check |

## Software baseline from the vendor

- ESP-IDF v5.5.5 is what the demo repository tells you to install. The example manifests accept `>=5.5,<7.0`.
- Two chip revision profiles, not interchangeable: `rev1_3` (pre-v3) and `rev3_x` (v3.0 and later, the default). Read the revision first (bring-up section 1) and build with the matching `config/esp32p4_rev*.defaults`.
- BSP `waveshare/esp32_p4_wifi6_touch_lcd_7b` 3.0.1, LVGL 9.5.0, `esp_lvgl_adapter` about 0.6. The demos run at `ESP_LV_ADAPTER_ROTATE_180` with touch `mirror_x` and `mirror_y`.
- `examples/esp-idf/09_lvgl_demo_v9` has `lv_demo_benchmark()` ready; it is commented out in favour of `lv_demo_widgets()`.

## Orientation: portrait at 270°

Decided (2026-10-23): the wall panel runs in portrait, `ESP_LV_ADAPTER_ROTATE_270`, with the USB edge at the bottom. At 270° the logical origin (top left) is the corner diagonally opposite the USB TO UART port; at 90° it is that corner, with the USB edge at the top.

Why portrait costs anything: the panel scans out landscape, and LVGL lays out text and layout along the panel's x axis. So the logical 600 × 1024 picture is rotated into the native 1024 × 600 framebuffer. `esp_lvgl_adapter` does that on MIPI-DSI in the tear-free mode `ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL`, with the P4's 2D unit (PPA) where it can and a block-wise CPU copy otherwise, and only for the areas that changed. It needs three framebuffers (about 3.6 MB of PSRAM at RGB565). The adapter's README lists a freeze on the P4 with this mode plus rotation on ESP-IDF v6.0, with a patch; on v5.5.5 none was seen.

Measured with `lv_demo_benchmark()` in the vendor's `examples/esp-idf/09_lvgl_demo_v9` (ESP-IDF v5.5.5, BSP 3.0.1, LVGL 9.5.0, RGB565, refresh period 15 ms, so at most about 66 fps), touch `swap_xy = 1` for the portrait runs. Average fps, and render + flush time:

| Scene | 180° (landscape) | 90° | 270° |
| --- | --- | --- | --- |
| All scenes | 50 (13 + 6 ms) | 48 (12 + 8 ms) | 48 (12 + 7 ms) |
| Empty screen | 57 | 56 | 56 |
| Moving wallpaper | 58 | 49 | 49 |
| Single rectangle | 60 | 60 | 60 |
| Multiple rectangles | 60 | 60 | 60 |
| Multiple RGB images | 60 | 60 | 60 |
| Multiple ARGB images | 60 | 60 | 60 |
| Rotated ARGB images | 53 | 28 | 28 |
| Multiple labels | 59 | 60 | 60 |
| Screen sized text | 16 | 14 | 14 |
| Multiple arcs | 41 | 38 | 38 |
| Containers | 66 | 65 | 65 |
| Containers with overlay | 34 | 28 | 28 |
| Containers with opa | 66 | 64 | 64 |
| Containers with opa_layer | 65 | 63 | 64 |
| Containers with scrolling | 32 | 34 | 34 |
| Widgets demo | not read | 40 | 39 |

The CPU column is 100 % in every scene because the benchmark draws flat out, so it is left out. No run froze or tore.

What it means:

- Portrait costs about 4 % on average. 90° and 270° cost the same.
- The losses are in LVGL's own image transforms and overlays. The eyes are drawn by our rasterizer into an ARGB buffer that LVGL only composites ("Multiple ARGB images", 60 fps), so they do not take that path.
- Full-screen text is slow in both orientations. That is the software renderer, not the rotation: no screen-sized text in the UI, and large figures such as the clock stay small areas.
- The demo warns that its draw buffer is under 1/10 of the screen and that `LV_DRAW_LAYER_SIMPLE_BUF_SIZE` is small (more than 60 kB suggested). Our firmware sets both, which can only make these numbers better.

What follows from it: the profile `wall-600x1024` in `protocol/profiles/`, 3×5 cells of 168 px with an 88 px rail along the bottom (done, with the host renderer and a portrait demo template); the real portrait template for the wall; and the case with the USB edge down.

## Wall case

First model in `hardware/wall-case-7b/` (parametric CadQuery, checked against the STEP model, not printed yet; see its README). Settled so far:

- Portrait, USB edge at the bottom (above). Cable, speaker slots and vents point down; the microphones end up on one side edge.
- Three parts. A bezel with a thin lip over the glass, printed face down. A back cover that screws onto the board's four standoffs and snaps into the bezel — either living-hinge **tongues** (first-print values: `tongue_w` 2.0, bump 0.7, ten sites) or wider hooked **housing clamps** (`clamp_span` 14, hook 1.2) — the cover hangs on the wall and carries board + glass + frame. Rabbet experiments did not work out. Print kits: `stl/print/` (tongues) and `stl/print_clamps/`. A wall plate screwed to the flush box, with four pegs that the unit hangs on through keyholes in the back cover (slide down 6 mm). Bezel, board and back cover lift off the plate as one unit. Three parts because of the parts that stand out of the glass outline (touch tail, ON/OFF lever): a flush glass in a two-part shell would need visible gaps.
- Clean and reduced: a thin rim, large edge radii, no shell screws on the cover↔bezel join, the unit's back edge stands 3.5 mm off the wall (plate 2.5 mm, gap 1.0 mm). The glass sits 0.2 mm behind the lip. The panel's black border is uneven (landscape glass in portrait: about 4.0 / 8.7 / 3.1 / 6.6 mm left / right / bottom / top). Default front is symmetric: equal white rim, board shifted so the pixels sit in the opening (reveal ~0.4 mm). An asymmetric-lip variant is kept for comparison. Wider at the bottom for the USB-C plug (placeholder 8 mm more).
- Power: a 230 V to USB-C PD supply in the box (ZQ-P3020C, 30 W); it fits the boxes. It feeds the "USB TO UART" port. The native "USB" port stays free for flashing and logs. The mains side is connected by an electrician.
- The cable leaves the board edge through a flat USB-C FPC extension with a 90° bend, folded behind the PCB, so the case does not grow by the length of a plug. Flat 90° USB-C cables with a 1.5 mm ribbon exist (USB 2.0, 5 V, 2 to 3 A); none of the listings gives the plug's length past the edge.
- Speaker: the supplied one is 21 mm tall and does not fit. Till picked a 3525 (35 × 25 mm) or 3020 (30 × 20 mm) rectangular speaker, at most 6 mm thick; the model takes either (`--speaker`). Four corner clips in the back cover hold it on the bare PCB area. It is a flat rectangular speaker with the membrane on the top face, which faces the back cover: the sound goes through a 3.0 mm air gap above the membrane to slots in the bottom edge, centred on the speaker, which also vent the case.
- Microphones: one pinhole each in the right edge. Still missing: a gasket on the microphone lid and a short sealed channel (about 3 mm) to the hole, kept apart from the speaker. MIC2 is about 12 mm from the speaker area, so that wall matters.
- Wall: solid Poroton. Single box: two box screws plus two wall plugs for Poroton (drill without hammer). Double box (vertical, replacing two vertical switches): four box screws, boxes 71 mm apart; `case.py --boxes double` checks it. With the ears above and below, both a left-aligned plate (`--box-align left`, door-side) and a centred plate (`--box-align center`) fit; keep both. With the ears left and right the left screws would sit outside the unit unless it moves at least 12 mm to the right.
- Print: PETG on the Anycubic Kobra S1; bezel face down on the textured sheet, back cover outer face down, plate wall side down. No supports.
- CAD: `hardware/wall-case-7b/case.py`, STEP of the board as the reference (`board_7b.json` has the numbers taken from it), STL exports.

Open for the case:

- The USB-C plug's length past the edge (the bottom rim). Measure a real flat 90° cable. The alternative, 5 V into the CAN header, is undocumented (see the electrical table) and needs a bench test first.
- Whether the 3 mm gap above the speaker, 2.7 mm over the USB-A socket, is a good enough way out for the sound (listen to it on the first print), and whether the speaker's back is sealed.
- Microphone ducts and gaskets.
- Access to the ON/OFF lever.
- The real flush box positions for each location.

## Bring-up results

In the results table of `docs/esp32-bringup.md`.

## Next steps

Now, with the board (you):

1. The rest of `docs/esp32-bringup.md`: touch with five fingers, backlight dimming, Wi-Fi through the C6, audio, power draw.

Without the board (me):

1. Done: the portrait template for the wall (`protocol/templates/wand-7zoll-hochkant.json`, the demo's pages and real entity ids until each frame gets its own content), and the portrait layouts of the week view's filter row and the overview (three columns).
2. Done: the parametric model of the bezel, the back cover and the plate (`hardware/wall-case-7b/`).
3. Pick the flat USB-C extension and measure its plug; then the test prints (the plate, and the top right corner of the bezel and the back cover), then the full parts.
4. E1 from `docs/esp32-plan.md` on BSP 3.0.1, ESP-IDF v5.5.5 and the `rev3_x` profile, rotated to 270°.
