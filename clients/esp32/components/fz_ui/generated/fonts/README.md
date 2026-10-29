# Generated LVGL bitmap fonts (ESP32)

Produced by `clients/esp32/tools/gen_lv_fonts.py` from `design/fonts/`.

Regenerate after changing source TTFs, the type scale, or the size ladder:

```bash
python3 clients/esp32/tools/gen_lv_fonts.py
```

Fonts are generated with `--no-compress` so they draw without `LV_USE_FONT_COMPRESSED`
(that Kconfig defaults off; compressed bitmaps then render as blank text).

Linked only on `ESP_PLATFORM`. The host keeps runtime `tiny_ttf` for look tests.
