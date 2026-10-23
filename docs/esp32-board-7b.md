# ESP32 board: Waveshare ESP32-P4-WIFI6-Touch-LCD-7B

Status: reference. Facts about the first ESP32 board, taken from the vendor's documents and code (October 2026), plus what is decided and what comes next. A fact marked *(docs)* is from a document and still has to be confirmed on the board. The design of the client is `docs/esp32-client.md`, the plan `docs/esp32-plan.md`, the board checks `docs/esp32-bringup.md` (PR #13).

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
| Depth | 15.3 mm in total: LCD module 5.7 mm, PCB 1.6 mm, parts up to about 8 mm above the PCB |
| Mounting | 4 × M2.5 threaded holes, 156 × 89 mm apart |
| USB-A (OTG), USB-C "USB", USB-C "USB TO UART", ON/OFF switch | All on one short edge (right in back view, left from the front). The drawing places the USB-C ports at 13.6 mm and 28.9 mm from the bottom edge |
| RESET and BOOT buttons | Other short edge, top corner (back view) |
| MIC1, MIC2 | The two ends of the bottom long edge (back view), about 150 mm apart. Whether the sound port faces the back or goes through the PCB: check on the board |
| Speaker header `SPK` | PH2.0, top left (back view) |
| Free area | 60 × 42 mm next to the USB edge, meant for a battery. Planned place for the speaker |
| TF slot | Bottom long edge, middle |

## Electrical

| Item | Value |
| --- | --- |
| SoC | ESP32-P4 module, 32 MB PSRAM in package, 32 MB NOR flash |
| Radio | ESP32-C6-MINI-1 over SDIO (esp-hosted) |
| Display | 7 inch IPS, 1024 × 600, MIPI-DSI 2 lanes at 1000 Mbit/s, 52 MHz DPI clock, controller EK79007. The controller has only horizontal and vertical flip pins, no 90° rotation |
| Touch | GT911, 5 points |
| Power in | Either USB-C. Each one reaches `VCC_5V` through its own ideal diode (AO3401 with MMDT3906), and each has 5.1 kΩ on CC, so a USB-C PD supply gives 5 V. Both ports can be plugged in at once |
| Regulators | MP1658 buck for 3.3 V (3 A); RT9193 LDO for analogue 3.3 V |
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

What follows from it: a profile `wall-600x1024` in `protocol/profiles/` with the rail at the bottom, templates for it, the host renderer in that profile, and the case with the USB edge down.

## Wall case

Planned, not designed yet. Settled so far:

- Portrait, USB edge at the bottom (above). Cable, speaker slots and vents point down; the microphones end up on one side edge.
- Two parts: a mounting plate screwed to the flush box (60 mm screw spacing), and a front shell that hooks onto it and can be lifted off for service. The board screws into the shell through its four M2.5 holes.
- Clean and reduced: glass almost flush, a thin even rim, large edge radii, no visible screws, a small shadow gap to the wall.
- Power: a 230 V to USB-C PD supply in the box (ZQ-P3020C, 30 W). It feeds the "USB TO UART" port. The native "USB" port stays free for flashing and logs. The mains side is connected by an electrician.
- The cable leaves the board edge through a flat USB-C FPC extension with a 90° bend, folded behind the PCB, so the case does not grow by the length of a plug.
- Speaker: the supplied one is 21 mm tall and does not fit. Replace it with a slim enclosed speaker, 4 Ω, 2–3 W, at most 60 × 42 mm, height set by the free depth behind the PCB. Sound leaves through slots in the bottom edge; the same slots vent the case.
- Microphones: one pinhole each, with a sealed channel and gasket from the microphone to the hole, kept apart from the speaker chamber.
- Wall: solid Poroton. Single box: two box screws plus two wall plugs for Poroton (drill without hammer). Double box (vertical): four box screws. The plate is parametric, so the panel can sit off-centre over the boxes; at the door, the panel's left edge lines up with the left edge of the box.
- Print: PETG on the Anycubic Kobra S1, front face down on the textured sheet.
- CAD: parametric (CadQuery or OpenSCAD) in the repository, STEP of the board as the reference, STL/3MF exported.

Open for the case:

- Size of the ZQ-P3020C and whether it fits a German flush box (60 mm inside, 40–47 mm deep). If not: a deep electronics box.
- Free depth behind the PCB next to the USB edge, for the speaker and the cable.
- Microphone sound port direction.

## Bring-up results so far

On Till's board, 2026-10-23, with ESP-IDF v5.5.5 on macOS. The table in `docs/esp32-bringup.md` (PR #13) is filled in once Wi-Fi and audio are tested too.

| Item | Result |
| --- | --- |
| Chip | ESP32-P4, revision v3.2, 40 MHz crystal, ROM `esp32p4-eco7-20260109`, CPU 400 MHz. Build profile `rev3_x` (the demo default) |
| Flash | 32 MB, GigaDevice (ID `c8`/`4019`), quad I/O |
| PSRAM | 32 MB, AP Memory, hex mode at 200 MHz. 31.9 MiB free after boot; 444 KB internal RAM free |
| Toolchain | `00_board_check` and `09_lvgl_demo_v9` build, flash and run unchanged |
| Serial | The USB TO UART port shows up as `/dev/cu.usbmodem…` on macOS. Exit the monitor with `Ctrl+T`, `Ctrl+X` (`Ctrl+]` does not work on a German keyboard) |
| Display and touch | EK79007 (driver 2.0.2) and GT911 at `0x5D` come up |
| Display speed | See the orientation section |
| Warnings in the demo log | `ledc: GPIO 32 is not usable` (check whether backlight dimming works); `LV_USE_GESTURE_RECOGNITION` is off, so the demo reports one touch point (the five-finger test needs it on) |

## Next steps

Now, with the board (you):

1. The rest of `docs/esp32-bringup.md`: touch with five fingers, backlight dimming, Wi-Fi through the C6, audio, power draw.
2. Measure the ZQ-P3020C and check it against the box at each location.
3. Measure the free depth behind the PCB next to the USB edge and look at the microphones' sound ports.

Without the board (me):

1. The `wall-600x1024` profile, the portrait template, and the rail at the bottom in the host renderer.
2. Once the measurements are in: pick the speaker and the USB-C FPC extension, then model the case and the plate (one parametric model, a test print of the plate and of a shell corner for fit, then the full shell).
3. E1 from `docs/esp32-plan.md` on BSP 3.0.1, ESP-IDF v5.5.5 and the `rev3_x` profile, rotated to 270°.
