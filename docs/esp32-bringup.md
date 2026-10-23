# ESP32 board bring-up

Run this once on the real board, before any firmware is written. It answers the checks that `docs/esp32-client.md` lists as not verified. Use the vendor's demo and board support package; do not write code for it. Write each result into the table at the end. A check that fails is a finding, not a mistake: note what you saw and keep going.

Each section says what its result decides.

## 0. Before you start

- [ ] Write down the exact board name from the box or the PCB. Save the vendor's links: wiki, schematic, pinout, demo repository.
- [ ] Find out which USB-C port flashes and logs (a UART bridge or the chip's own USB), and which one only powers the board.
- [ ] Install ESP-IDF on your computer at the version the vendor's demo asks for.

## 1. Identify the chip

Decides: the oldest ESP-IDF version we can use.

- [ ] Read the chip and its revision: `esptool.py --port <port> chip_id` (`esptool --port <port> chip-id` in esptool 5). Expect ESP32-P4 and a revision such as `v1.0` or later. Write the revision down.
- [ ] Read the flash: `esptool.py --port <port> flash_id`. Expect 32 MB.
- [ ] In the boot log of the demo, find the PSRAM size. Expect about 32 MB.
- [ ] Look up the revision in the release notes of the ESP-IDF version you use. P4 revisions differ in what ESP-IDF supports. If your revision is not covered, stop and note it.

## 2. Run the vendor demo as shipped

Decides: what works before we touch anything.

- [ ] Power the board and note what it shows.
- [ ] Touch: put five fingers down at once and check that all five points are reported. Check the corners.
- [ ] Display: show full-screen red, green, blue, white, and black. Look for dead pixels. Confirm 1024×600.
- [ ] Backlight: can software set the brightness, and over what range?
- [ ] Note the ESP-IDF version and the LVGL version in the demo (boot log, `idf_component.yml`, its README).

## 3. Build and flash the demo yourself

Decides: the toolchain we pin in CI.

- [ ] Build the demo with the ESP-IDF version it asks for, and flash it.
- [ ] Write down the exact ESP-IDF version, and anything that needed a patch or a workaround.

## 4. Wi-Fi through the C6

Decides: the network layer, and whether audio over Wi-Fi is safe.

- [ ] Run the vendor's Wi-Fi example. It should join your 2.4 GHz network. The P4 has no radio; the C6 is the radio and talks to the P4 over SDIO.
- [ ] Find out which firmware runs on the C6 (esp-hosted slave). Was it flashed at the factory? Which version? How do you update it, and how do you recover if it is wrong? The host side and the C6 firmware usually have to match.
- [ ] From the board, fetch `http://<hub>:8787/health` with any HTTP example. Expect `{"ok":true,...}`. Note the signal strength (RSSI).
- [ ] Leave it connected for 30 minutes. Then power-cycle the router: does the board rejoin by itself?
- [ ] Upload speed: the voice path needs about 256 kbit/s continuously. If an iperf example works with the remote Wi-Fi, measure upstream TCP. It should stay well above 1 Mbit/s. If it does not, the audio format becomes Opus.

If the vendor's Wi-Fi example does not work, stop here. Everything else depends on it.

## 5. Audio hardware

Decides: whether echo cancellation can work, and the audio format.

- [ ] Find the names of the codec chips (ADC, DAC) and the amplifier, from the schematic or the PCB. Note them.
- [ ] Is the speaker signal fed back to the ADC as its own channel (a hardware echo reference)? The listing says the two microphones support echo cancellation; the schematic says how.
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

- [ ] Run the LVGL benchmark demo and a full-screen animation at 1024×600. Write down the frame rate and the CPU load, and whether you see tearing. The Android assistant moves on every frame, so a steady rate matters more than a high peak.
- [ ] Note the colour depth (RGB565 or RGB888), where the LVGL draw buffers live (internal RAM or PSRAM), how tearing is avoided, and whether the demo uses any hardware 2D acceleration.

## 8. Other parts

- [ ] Is there an ambient light sensor? The template's night mode uses lux (`night.lux_on`, `night.lux_off`), and the listing mentions none. Without one, night mode needs another source, such as the clock or a Home Assistant sensor.
- [ ] Power: what feeds the board, and what does it draw at full backlight with the speaker playing? Decides the power supply for a wall mount.

## Results

Fill this in and send it back with the first 100 lines of a boot log and the vendor repository URL.

| Item | Result |
| --- | --- |
| Board name |  |
| Chip and revision |  |
| Flash and PSRAM |  |
| Vendor demo: repository, ESP-IDF version, LVGL version |  |
| Wi-Fi example works; C6 firmware version; how to update it |  |
| Wi-Fi: rejoin after router restart; upload speed |  |
| Audio chips; hardware echo reference (yes or no) |  |
| Speaker: connector and volume range |  |
| Wake word or front end in the vendor package; ESP-SR version |  |
| LVGL benchmark: frame rate, CPU load, tearing |  |
| Ambient light sensor (yes or no) |  |
| Power draw at full brightness |  |
| Patches or workarounds needed |  |

With those answers the firmware project (`frame-esp32/`) can be created pinned to the ESP-IDF version that works on your board.
