# ESP32 board bring-up

> Internal documentation, not a setup guide for third parties.

Run this once on the real board, before any firmware is written. It answers the checks that `docs/esp32-client.md` lists as not verified. Use the vendor's demo and board support package; do not write code for it. Write each result into the table at the end. A check that fails is a finding, not a mistake: note what you saw and keep going.

Each section says what its result decides.

## 0. Before you start

- [x] Write down the exact board name from the box or the PCB. Save the vendor's links: wiki, schematic, pinout, demo repository.
- [x] Find out which USB-C port flashes and logs (a UART bridge or the chip's own USB), and which one only powers the board.
- [x] Install ESP-IDF on your computer at the version the vendor's demo asks for.

## 1. Identify the chip

Decides: the oldest ESP-IDF version we can use.

- [x] Read the chip and its revision: `esptool.py --port <port> chip_id` (`esptool --port <port> chip-id` in esptool 5). Expect ESP32-P4 and a revision such as `v1.0` or later. Write the revision down.
- [x] Read the flash: `esptool.py --port <port> flash_id`. Expect 32 MB.
- [x] In the boot log of the demo, find the PSRAM size. Expect about 32 MB.
- [x] Look up the revision in the release notes of the ESP-IDF version you use. P4 revisions differ in what ESP-IDF supports. If your revision is not covered, stop and note it.

## 2. Run the vendor demo as shipped

Decides: what works before we touch anything.

- [ ] Power the board and note what it shows.
- [ ] Touch: put five fingers down at once and check that all five points are reported. Check the corners.
- [ ] Display: show full-screen red, green, blue, white, and black. Look for dead pixels. Confirm 1024×600.
- [ ] Backlight: can software set the brightness, and over what range?
- [x] Note the ESP-IDF version and the LVGL version in the demo (boot log, `idf_component.yml`, its README).

## 3. Build and flash the demo yourself

Decides: the toolchain we pin in CI.

- [x] Build the demo with the ESP-IDF version it asks for, and flash it.
- [x] Write down the exact ESP-IDF version, and anything that needed a patch or a workaround.

## 4. Wi-Fi through the C6

Decides: the network layer, and whether audio over Wi-Fi is safe.

- [ ] Run the vendor's Wi-Fi example. It should join your 2.4 GHz network. The P4 has no radio; the C6 is the radio and talks to the P4 over SDIO.
- [ ] In our firmware, Wi-Fi (esp-hosted SDIO) must start **before** the MIPI display. Otherwise `sdmmc_allocate_aligned_buf` fails with `ESP_ERR_NO_MEM` and the board reboot-loops.
- [ ] Find out which firmware runs on the C6 (esp-hosted slave). Was it flashed at the factory? Which version? How do you update it, and how do you recover if it is wrong? The host side and the C6 firmware usually have to match.
- [ ] From the board, fetch `http://<hub>:8787/health` with any HTTP example. Expect `{"ok":true,...}`. Note the signal strength (RSSI).
- [ ] Leave it connected for 30 minutes. Then power-cycle the router: does the board rejoin by itself?
- [ ] Upload speed: the voice path needs about 256 kbit/s continuously. If an iperf example works with the remote Wi-Fi, measure upstream TCP. It should stay well above 1 Mbit/s. If it does not, the audio format becomes Opus.

If the vendor's Wi-Fi example does not work, stop here. Everything else depends on it.

## 5. Audio hardware

Decides: whether echo cancellation can work, and the audio format.

- [x] Find the names of the codec chips (ADC, DAC) and the amplifier, from the schematic or the PCB. Note them.
- [x] Is the speaker signal fed back to the ADC as its own channel (a hardware echo reference)? The listing says the two microphones support echo cancellation; the schematic says how.
- [ ] Connect a speaker. Play a tone with the vendor example. Note the connector, the volume range, any pop at start, and whether the amplifier has an enable or mute pin.
- [ ] Record about 5 seconds from the microphones. Both channels should carry signal. Speak at 1 m and listen to the result.
- [ ] Play audio and record at the same time. Does the recording contain the played sound? That is the case echo cancellation has to handle.
- [ ] Confirm capture at 16 kHz and playback at 16 kHz and 24 kHz work.

## 6. Speech front end (ESP-SR)

Decides: tap only, or a wake word, in the voice step.

- [ ] Does the vendor package include a wake word or a front end (echo cancellation, noise suppression, voice detection)? If yes, run it. Note the ESP-SR version, the wake word, and the CPU load.
- [ ] If not, check the ESP-SR release notes for ESP32-P4 support with your ESP-IDF version. The stock wake words are fixed; a custom one has to be trained.

## 7. Display speed

Decides: how the assistant animation can be drawn.

- [x] Run the LVGL benchmark demo and a full-screen animation at 1024×600. Write down the frame rate and the CPU load, and whether you see tearing. The Android assistant moves on every frame, so a steady rate matters more than a high peak.
- [ ] Note the colour depth (RGB565 or RGB888), where the LVGL draw buffers live (internal RAM or PSRAM), how tearing is avoided, and whether the demo uses any hardware 2D acceleration.

## 8. Other parts

- [x] Is there an ambient light sensor? The template's night mode uses lux (`night.lux_on`, `night.lux_off`), and the listing mentions none. Without one, night mode needs another source, such as the clock or a Home Assistant sensor.
- [ ] Power: what feeds the board, and what does it draw at full backlight with the speaker playing? Decides the power supply for a wall mount.

## Results

Run on Till's board on 2026-10-23 with ESP-IDF v5.5.5 on macOS. Sections 0, 1 and 3 and the benchmark in 7 are done; 5 and 8 partly, from the schematic; 2, 4 and 6 are still open.

Fill this in and send it back with the first 100 lines of a boot log and the vendor repository URL.

| Item | Result |
| --- | --- |
| Board name | Waveshare ESP32-P4-WIFI6-Touch-LCD-7B. Links and board facts in `docs/esp32-board-7b.md` |
| Chip and revision | ESP32-P4 revision v3.2, ROM `esp32p4-eco7-20260109`, 40 MHz crystal, 400 MHz CPU. Build profile `rev3_x` (the demo default) |
| Flash and PSRAM | Flash 32 MB, GigaDevice (`c8`/`4019`), quad I/O. PSRAM 32 MB, AP Memory, hex mode at 200 MHz; 31.9 MiB free after boot, 444 KB internal RAM free |
| Vendor demo: repository, ESP-IDF version, LVGL version | https://github.com/waveshareteam/ESP32-P4-WIFI6-Touch-LCD-7B (commit `9fcd49a`), ESP-IDF v5.5.5, BSP `waveshare/esp32_p4_wifi6_touch_lcd_7b` 3.0.1, LVGL 9.5.0, `esp_lvgl_adapter` 0.6 |
| Wi-Fi example works; C6 firmware version; how to update it | Not tested yet |
| Wi-Fi: rejoin after router restart; upload speed | Not tested yet |
| Audio chips; hardware echo reference (yes or no) | ES8311 codec, ES7210 ADC, NS4150B amplifier (enable `PA_CTRL` on GPIO53). Echo reference: yes, in hardware, the codec output goes to ES7210 channel 3 (from the schematic; not yet heard on the board) |
| Speaker: connector and volume range | PH2.0 2-pin header `SPK`. Volume range not tested yet. The supplied speaker is 21 mm tall and does not fit the case |
| Wake word or front end in the vendor package; ESP-SR version | Not checked yet |
| LVGL benchmark: frame rate, CPU load, tearing | `lv_demo_benchmark`, RGB565, tear mode `TRIPLE_PARTIAL`: 50 fps average in landscape (180°), 48 fps in portrait (90° and 270°). CPU 100 % in every scene because the benchmark draws flat out. No tearing, no freeze. Per scene in `docs/esp32-board-7b.md` |
| Ambient light sensor (yes or no) | No (none in the schematic). Night mode needs the clock or a Home Assistant sensor |
| Power draw at full brightness | Not measured yet |
| Patches or workarounds needed | None for the build. On macOS the port is `/dev/cu.usbmodem…` (full path); exit the monitor with `Ctrl+T`, `Ctrl+X`, because `Ctrl+]` does not work on a German keyboard. Log warnings to follow up: `ledc: GPIO 32 is not usable` (backlight dimming?) and `LV_USE_GESTURE_RECOGNITION` off (one touch point only) |

With those answers the firmware project (`frame-esp32/`) can be created pinned to the ESP-IDF version that works on your board.
