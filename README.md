# ESP32 Pocket Translator

A push-to-talk pocket translator for the M5StickC Plus and the M5Stack Core2: hold A, speak, release, and read the translation. Then hand it to the other person and let them answer in their language.

<p align="center">
  <img src="docs/images/demo.gif" width="560" alt="M5StickC Plus translating a Spanish question into English and the English answer back into Spanish">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/platform-ESP32-blue" alt="ESP32">
  <img src="https://img.shields.io/badge/device-M5StickC%20Plus%20%7C%20Core2-orange" alt="M5StickC Plus and Core2">
  <img src="https://img.shields.io/badge/framework-Arduino-00979D" alt="Arduino">
  <img src="https://img.shields.io/badge/bridge-.NET%2010-512BD4" alt=".NET 10">
  <img src="https://img.shields.io/badge/license-MIT-green" alt="MIT license">
</p>

The device only does what it is good at: it records, streams the audio over WiFi and draws the text. A small .NET service on your PC, the *bridge*, turns the audio into text, translates it and (on the Core2) turns the translation back into speech, using the OpenAI API. Your API key stays on the PC, and the device finds the bridge on its own: there is no IP address to configure.

## Features

- **Push to talk**: audio is streamed while A is held, up to 20 seconds, with a live level meter.
- **Conversation mode**: speak either of the two languages; the bridge detects which one it was and translates into the other. Pass the device back and forth without touching any setting.
- **One-way mode**: always from language 1 into language 2.
- **Six languages**: Spanish, English, French, German, Italian and Portuguese, any pair, with every accent (`¿ ¡ ñ é ç ß œ ã €`...) on screen.
- **Spoken translation** on the Core2, through its speaker.
- **History** of the last five translations, long texts split into pages.
- **Settings menu** on the device (hold B), saved in flash.
- **Zero configuration network**: the device finds the bridge with a UDP broadcast.
- **Demo mode**: try the device, the network and the screens without an API key.

## How it works

<p align="center">
  <img src="docs/images/how-it-works.svg" width="860" alt="The device streams audio to the bridge on the PC, which calls speech to text, translation and text to speech">
</p>

1. **Discovery.** At boot the device broadcasts `POCKET-TRANSLATOR?` on UDP port 5059. The bridge answers with its HTTP port and whether it is in demo mode, and the device takes the PC's address from the reply.
2. **Recording.** While A is held, a FreeRTOS task records 16 kHz mono audio in 40 ms blocks, always with two captures queued so there are no gaps. The main loop sends each block as an HTTP/1.1 chunk as soon as it arrives, so the device never holds the whole recording in RAM (the StickC Plus has no PSRAM). If WiFi falls behind and the queue fills up, the turn fails instead of translating a sentence with holes in it.
3. **Speech to text.** The bridge wraps the PCM in a WAV header, rejects silence, and sends it to `gpt-transcribe` with the expected language, or both languages in conversation mode.
4. **Translation.** In one-way mode the text goes to `gpt-4.1-mini` with a strict "translate only" prompt. In conversation mode the model must answer with JSON whose `source` is restricted, by a JSON schema, to the two languages of the pair; the target is simply the other one.
5. **Answer.** The bridge replies with JSON with an explicit length (`source`, `target`, `transcript`, `translation`). The device word-wraps it with the real font metrics and splits it into pages.
6. **Speech (Core2).** The device posts the translation to `/api/speech`; the bridge asks `gpt-4o-mini-tts` for raw 24 kHz PCM, which the Core2 keeps in PSRAM and plays. Press C to hear it again.

Each sentence is independent: no conversation history is sent to the API, and the bridge stores nothing on disk.

## Hardware

| Device | Status | Notes |
|---|---|---|
| M5StickC Plus | 🟡 compiles, not tested | Built-in PDM microphone, text only (its buzzer cannot play speech) |
| M5Stack Core2 | 🟡 compiles, not tested | Larger fonts, spoken translations through the speaker (needs PSRAM enabled) |

Nothing to wire: microphone, screen, buttons and battery are built in. You also need a PC on the same 2.4 GHz WiFi network to run the bridge, with the [.NET 10 SDK](https://dotnet.microsoft.com/download) and, for real translations, an [OpenAI API key](https://platform.openai.com/api-keys) with credit.

The firmware uses [M5Unified](https://github.com/m5stack/M5Unified), so other M5Stack devices with a microphone and screen may work, but only the two boards above are compiled and supported.

## Controls

<p align="center">
  <img src="docs/images/ready.png" width="280" alt="Ready screen">
  <img src="docs/images/recording.png" width="280" alt="Recording screen with the level meter">
</p>
<p align="center">
  <img src="docs/images/result.png" width="280" alt="Translation screen">
  <img src="docs/images/menu.png" width="280" alt="Settings menu">
</p>

| Button | M5StickC Plus | Core2 |
|---|---|---|
| Hold A | Record; release to translate | Same (left touch button) |
| B | Next page, then older translations | Same (middle touch button) |
| B while recording or translating | Cancel | Cancel |
| Hold B (0.8 s) | Settings menu | Settings menu |
| C | — | Speak the translation again / stop |

In the settings menu, **B** moves to the next row and **A** changes the value: *Language 1*, *Language 2*, *Mode* (Conversation / One way) and *Done*. On the Core2, C also closes the menu.

The header shows the language pair (`ES ⇄ EN` in conversation mode, `ES → EN` in one-way mode and on translations), a link dot (red: no WiFi, amber: looking for the bridge, green: ready), `DEMO` when the bridge runs in demo mode, and the battery.

<p align="center">
  <img src="docs/images/core2.png" width="360" alt="Core2 showing a German to Spanish translation while reading it aloud">
</p>

## Getting started

### 1. Start the bridge on the PC

Copy the example configuration and fill in a token and your API key:

```powershell
Copy-Item config/local.example.ps1 config/local.ps1
```

```powershell
$env:TRANSLATOR_TOKEN = 'a-long-random-token-shared-with-the-device'
$env:OPENAI_API_KEY = 'sk-...'
```

The token must be 16-128 printable ASCII characters without spaces, for example `[guid]::NewGuid().ToString('N')`. Then:

```powershell
./tools/start.ps1          # real translations
./tools/start.ps1 -Demo    # no API key: a fixed sentence and a chime instead of speech
```

The bridge listens on TCP and UDP port **5059** and prints this PC's IP addresses. Allow it through the firewall for private networks when Windows asks. On Linux or macOS, set the same environment variables and run `dotnet run --project pc/TranslatorBridge -c Release`.

### 2. Flash the device with the Arduino IDE

1. In *File → Preferences → Additional boards manager URLs* add `https://espressif.github.io/arduino-esp32/package_esp32_index.json`.
2. In *Tools → Board → Boards Manager* install **esp32 by Espressif Systems** (compiled with **4.0.0**).
3. In *Tools → Manage Libraries* install **M5Unified** (0.3.1 or later, it brings **M5GFX** 0.3.1) and **ArduinoJson** (6.19.2; 7.x also works).
4. Copy `PocketTranslator/secrets.example.h` to `PocketTranslator/secrets.h` and fill it in:

   ```cpp
   #define WIFI_SSID "your-2.4GHz-network"
   #define WIFI_PASSWORD "your-password"
   #define DEVICE_TOKEN "a-long-random-token-shared-with-the-device"   // = TRANSLATOR_TOKEN
   #define BRIDGE_HOST ""   // empty: find the PC automatically
   ```

5. Open `PocketTranslator/PocketTranslator.ino`.
6. Choose the board in *Tools → Board → esp32*: **M5StickCPlus** or **M5Core2** (for the Core2 keep *PSRAM: Enabled*, the default).
7. Select the port and upload.

Without `secrets.h` the sketch still compiles with the example values, and the device shows *Setup needed*.

With `arduino-cli`:

```bash
arduino-cli compile -b esp32:esp32:m5stack_stickc_plus PocketTranslator
arduino-cli upload  -b esp32:esp32:m5stack_stickc_plus -p COM5 PocketTranslator
```

(`esp32:esp32:m5stack_core2` for the Core2.)

### 3. Translate

The device connects to WiFi, finds the bridge and shows *Hold A and speak*. Hold A, say a sentence, release it, and read the translation.

## Configuration

**Device**, in [`PocketTranslator/Config.h`](PocketTranslator/Config.h):

| Constant | Default | What it does |
|---|---|---|
| `DEFAULT_LANGUAGE_1/2` | `es` / `en` | Language pair on first boot (then the menu choice is kept) |
| `MIC_GAIN` | `16` | Microphone gain; raise it if the meter barely moves |
| `MAX_RECORD_MS` | `20000` | Longest recording (the bridge accepts up to 20 s) |
| `HISTORY_SIZE` | `5` | Translations kept in RAM |
| `SPEAK_AUTOMATICALLY` | `true` | Core2: read each translation aloud as soon as it arrives |
| `SPEAKER_VOLUME` | `180` | Core2 speaker volume (0-255) |
| `SCREEN_BRIGHTNESS` | `110` | Backlight (0-255) |
| `MENU_HOLD_MS` | `800` | How long to hold B to open the settings |

Set `BRIDGE_HOST` in `secrets.h` to the PC's IP if your network blocks broadcasts (guest networks, some mesh routers).

**Bridge**, environment variables (see [`config/local.example.ps1`](config/local.example.ps1)):

| Variable | Default |
|---|---|
| `TRANSLATOR_TOKEN` | required, same as `DEVICE_TOKEN` |
| `OPENAI_API_KEY` | required unless in demo mode |
| `TRANSLATOR_DEMO` | `false` |
| `TRANSLATOR_STT_MODEL` | `gpt-transcribe` |
| `TRANSLATOR_TEXT_MODEL` | `gpt-4.1-mini` (any Chat Completions model with JSON schema output) |
| `TRANSLATOR_TTS_MODEL` | `gpt-4o-mini-tts` |
| `TRANSLATOR_TTS_VOICE` | `alloy` |
| `TRANSLATOR_DISCOVERY_PORT` | `5059` (UDP, `0` disables discovery) |
| `ASPNETCORE_URLS` | `http://0.0.0.0:5059` |

Each sentence makes two API calls (speech to text and translation), plus one for the voice on the Core2.

### Privacy and security

The link between the device and the bridge is plain HTTP on your local network, protected by the shared token. Use it on a network you trust and do not expose port 5059 to the Internet. The bridge talks to the API over HTTPS, keeps recordings and texts only in memory and never logs them. To use the translator away from home, put the PC and the device on the same private network, for example the phone's hotspot.

## Bridge protocol

| Request | Body | Answer |
|---|---|---|
| UDP `POCKET-TRANSLATOR?` to port 5059 | — | `POCKET-TRANSLATOR <http port> <api\|demo>` |
| `POST /api/translate` with `X-Device-Token`, `X-Source-Language`, `X-Target-Language`, `X-Mode: conversation\|one-way` | PCM 16 kHz mono s16le (`application/octet-stream`, usually chunked), 0.25-20 s | `{"source","target","transcript","translation","demo"}` |
| `POST /api/speech` with `X-Device-Token`, `X-Language` | UTF-8 text (`text/plain`) | PCM 24 kHz mono s16le, `X-Sample-Rate: 24000` |
| `GET /health` | — | Mode, sample rate, languages |

Errors: 400 bad request or too short, 401 wrong token, 409 busy, 413 longer than 20 s, 415 wrong content type, 422 no speech, 502 API failure, 504 timeout. The device shows a short explanation for each.

## Tests

```powershell
./tools/test.ps1
```

Builds the bridge and runs [`tests/integration.py`](tests/integration.py): 72 checks against the real bridge, in demo mode and against a local fake of the API, covering chunked streaming, WAV encoding, conversation-mode detection, speech, discovery, authentication, limits, accents and provider failures. No API key and no paid calls. GitHub Actions runs them, compiles the firmware for both boards and builds the simulator.

## Simulator

The images in this README are generated on a PC from the real drawing code, with the device's own fonts: see [`tools/simulator`](tools/simulator/README.md).

```bash
bash tools/simulator/make_images.sh
```

## Project structure

```text
PocketTranslator/          Arduino sketch
  PocketTranslator.ino     Setup, buttons and the state machine
  Bridge.h/.cpp            Discovery, microphone task, HTTP upload, answer and speech download
  TranslatorUI.h/.cpp      All the drawing (shared with the simulator)
  UiState.h                What the screen shows
  Languages.h, Config.h    Languages and settings
  secrets.example.h        WiFi and token template
pc/TranslatorBridge/       .NET 10 bridge
tests/integration.py       Bridge tests, no API calls
tools/                     start.ps1, test.ps1 and the simulator
docs/images/               README images (generated)
```

## License

MIT. Made by [Luis Llamas](https://www.luisllamas.es). The efont glyphs in `tools/simulator/fake/efont_latin.h` keep their BSD-style licence (see the file header).
