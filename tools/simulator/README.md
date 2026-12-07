# Pocket Translator simulator

Draws the device screens on a PC and writes the images used in the main README. It compiles the
real `TranslatorUI.cpp` of the sketch, so what you see is what the device draws.

```bash
bash tools/simulator/make_images.sh        # builds and writes docs/images/
```

Or by hand:

```bash
cmake -S tools/simulator -B tools/simulator/build
cmake --build tools/simulator/build --config Release
tools/simulator/build/Release/translator_sim docs/images    # Windows (MSVC)
tools/simulator/build/translator_sim docs/images            # Linux / macOS
```

Needs CMake and a C++17 compiler. ImageMagick (`magick`), if present, shrinks the GIF and PNGs.

| File | Contents |
|---|---|
| `demo.gif` | M5StickC Plus: a Spanish question, the English answer, back and forth |
| `ready.png`, `recording.png`, `result.png`, `menu.png` | Single M5StickC Plus screens |
| `core2.png` | The same UI on a Core2, reading the translation aloud |

## How it works

- `fake/M5Unified.h` implements the few LovyanGFX calls the UI uses (rectangles, circles, triangles, text) on an RGB565 framebuffer.
- `fake/efont_latin.h` holds the Latin glyphs of the efont fonts the device uses (`efontJA_12/16/24`), extracted from M5GFX by `make_font.py`, so text widths, line breaks and accents match the device.
- `main.cpp` fills a `UiState` frame by frame (microphone levels, spinner time, translations) and records the screens inside a drawn device body.
- Nothing random is left unseeded: every run writes the same images.

To regenerate the font after an M5GFX update: `python tools/simulator/make_font.py [path to M5GFX]`.
