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

## Portrait or landscape

Not decided. The cost of portrait is the rotation from the logical 600 × 1024 into the native 1024 × 600 framebuffer, because the panel scans out landscape and LVGL lays out text and layout along the panel's x axis.

What the vendor stack offers:

- `esp_lvgl_adapter` rotates by 90° and 270° on MIPI-DSI in the tear-free mode `ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL`. It uses the P4's 2D unit (PPA) when it can, otherwise a block-wise CPU copy. It needs three framebuffers (about 3.6 MB of PSRAM at RGB565).
- Only changed areas are rotated. A static page with a ticking clock costs almost nothing; swipes, slider drags and the eyes cost every frame.
- The adapter's README lists a freeze on the P4 with `TRIPLE_PARTIAL` plus rotation on ESP-IDF v6.0, with a patch shipped in the adapter. Whether v5.5.5 is affected is not known.

The test, in `examples/esp-idf/09_lvgl_demo_v9/main/main.c`:

1. Replace `lv_demo_widgets()` with `lv_demo_benchmark()`.
2. Flash and run three times: `.rotation = ESP_LV_ADAPTER_ROTATE_180` (baseline), `ESP_LV_ADAPTER_ROTATE_90`, `ESP_LV_ADAPTER_ROTATE_270`. For the two portrait runs set touch `swap_xy = 1` and adjust the mirror flags until touch matches.
3. Write down for each run: the benchmark's frame rate and render time, CPU load, tearing, and whether it froze.

Portrait passes if the 90° or 270° run holds at least 20 fps in the full-screen scenes and stays within about 10 % of the baseline. Then portrait needs a profile `wall-600x1024` in `protocol/profiles/` (rail at the bottom), templates for it, and the case turned so the USB edge points down.

## Wall case

Planned, not designed yet. Settled so far:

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

- Orientation (above).
- Size of the ZQ-P3020C and whether it fits a German flush box (60 mm inside, 40–47 mm deep). If not: a deep electronics box.
- Free depth behind the PCB next to the USB edge, for the speaker and the cable.
- Microphone sound port direction.

## Next steps

Now, with the board (you):

1. Bring-up from `docs/esp32-bringup.md`, starting with the chip revision, because it picks the build profile. Use ESP-IDF v5.5.5. Several answers are already in this document; confirm them rather than search for them.
2. The rotation test above. It is bring-up section 7 run three times.
3. Measure the ZQ-P3020C and check it against the box at each location.
4. Measure the free depth behind the PCB next to the USB edge and look at the microphones' sound ports.

Without the board (me), once those answers are in:

1. Pick the speaker and the USB-C FPC extension from the measured space.
2. Model the case and the plate: one parametric model, a first test print of the plate and of a corner of the shell to check fit and tolerances, then the full shell.
3. If portrait passes: the `wall-600x1024` profile, the portrait template, and the rail at the bottom in the host renderer.
4. E1 from `docs/esp32-plan.md` on BSP 3.0.1 and the ESP-IDF version and revision profile from the bring-up.
