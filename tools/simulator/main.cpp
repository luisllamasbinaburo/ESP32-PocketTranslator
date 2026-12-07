// PC simulator for the Pocket Translator screens.
//
// Compiles the real TranslatorUI.cpp against a fake M5GFX (with the device's own efont glyphs),
// plays a scripted conversation and writes the README images:
//   demo.gif       M5StickC Plus: speak Spanish, read English, pass it over, read the Spanish reply
//   ready.png, recording.png, result.png, menu.png   single M5StickC Plus screens
//   core2.png      the same UI on a Core2 (320x240, larger fonts, speaking the translation)
//
// Usage: translator_sim <output folder>

#include "Arduino.h"
#include "M5Unified.h"
#include "Languages.h"
#include "TranslatorUI.h"
#include "UiState.h"

#include "GifWriter.h"
#include <algorithm>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------- devices

static constexpr uint32_t TRANSPARENT_KEY = 0x01000000;   // not a real RGB888 colour
static constexpr int SCALE = 2;

struct Image
{
	int w = 0, h = 0;
	std::vector<uint32_t> px;
};

struct Device
{
	SimScreen screen;
	UiFonts fonts;
	int padX, padTop, padBottom, radius;
	uint32_t body, edge;
	bool touchButtons;   // Core2: three circles under the screen
};

static Device stick{ SimScreen(240, 135), { &fonts::efontJA_12, &fonts::efontJA_16, &fonts::efontJA_16 }, 22, 16, 16, 20, 0xFF6A13, 0xC4500C, false };
static Device core2{ SimScreen(320, 240), { &fonts::efontJA_16, &fonts::efontJA_24, &fonts::efontJA_24 }, 18, 18, 44, 14, 0x2B2D33, 0x18191D, true };

static bool InRoundRect(int x, int y, int x0, int y0, int w, int h, int r)
{
	if (x < x0 || y < y0 || x >= x0 + w || y >= y0 + h) return false;
	int cx = x < x0 + r ? x0 + r : (x >= x0 + w - r ? x0 + w - r - 1 : x);
	int cy = y < y0 + r ? y0 + r : (y >= y0 + h - r ? y0 + h - r - 1 : y);
	return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

static uint32_t Rgb888(uint16_t c)
{
	uint32_t r = (c >> 11) * 255 / 31, g = ((c >> 5) & 63) * 255 / 63, b = (c & 31) * 255 / 31;
	return (r << 16) | (g << 8) | b;
}

// Screen contents inside a plain drawn body (no logos, just the shape)
static Image Compose(const Device& d)
{
	const int sw = d.screen.width(), sh = d.screen.height(), bezel = 5;
	Image img{ sw + 2 * d.padX, sh + d.padTop + d.padBottom };
	img.px.assign(size_t(img.w) * img.h, TRANSPARENT_KEY);
	for (int y = 0; y < img.h; y++)
		for (int x = 0; x < img.w; x++)
		{
			uint32_t c = TRANSPARENT_KEY;
			if (InRoundRect(x, y, 0, 0, img.w, img.h, d.radius)) c = d.edge;
			if (InRoundRect(x, y, 2, 2, img.w - 4, img.h - 4, d.radius - 2)) c = d.body;
			if (InRoundRect(x, y, d.padX - bezel, d.padTop - bezel, sw + 2 * bezel, sh + 2 * bezel, 4)) c = 0x0A0A0C;
			if (d.touchButtons)
				for (int i = 0; i < 3; i++)
				{
					const int cx = d.padX + sw * (1 + 2 * i) / 6, cy = d.padTop + sh + d.padBottom / 2 + 2;
					const int dist = (x - cx) * (x - cx) + (y - cy) * (y - cy);
					if (dist <= 36 && dist >= 16) c = 0x6A6D75;
				}
			img.px[size_t(y) * img.w + x] = c;
		}
	for (int y = 0; y < sh; y++)
		for (int x = 0; x < sw; x++)
			img.px[size_t(y + d.padTop) * img.w + x + d.padX] = Rgb888(d.screen.readPixel(x, y));
	return img;
}

// ---------------------------------------------------------------- PNG (stored deflate, no zlib needed)

static uint32_t Crc32(const uint8_t* data, size_t len, uint32_t crc = 0)
{
	crc = ~crc;
	for (size_t i = 0; i < len; i++)
	{
		crc ^= data[i];
		for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
	}
	return ~crc;
}

static void WritePng(const std::string& path, const Image& img)
{
	const int w = img.w * SCALE, h = img.h * SCALE;
	std::vector<uint8_t> raw;
	for (int y = 0; y < h; y++)
	{
		raw.push_back(0);   // filter: none
		for (int x = 0; x < w; x++)
		{
			uint32_t c = img.px[size_t(y / SCALE) * img.w + x / SCALE];
			bool clear = c == TRANSPARENT_KEY;
			raw.push_back(clear ? 0 : (c >> 16) & 255);
			raw.push_back(clear ? 0 : (c >> 8) & 255);
			raw.push_back(clear ? 0 : c & 255);
			raw.push_back(clear ? 0 : 255);
		}
	}

	std::vector<uint8_t> z = { 0x78, 0x01 };
	for (size_t pos = 0; pos < raw.size(); pos += 65535)
	{
		size_t n = std::min<size_t>(65535, raw.size() - pos);
		z.push_back(pos + n == raw.size() ? 1 : 0);
		z.push_back(uint8_t(n & 255)); z.push_back(uint8_t(n >> 8));
		z.push_back(uint8_t(~n & 255)); z.push_back(uint8_t((~n >> 8) & 255));
		z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
	}
	uint32_t a = 1, b = 0;
	for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
	uint32_t adler = (b << 16) | a;
	for (int i = 3; i >= 0; i--) z.push_back((adler >> (i * 8)) & 255);

	FILE* f = fopen(path.c_str(), "wb");
	if (!f) { printf("Cannot write %s\n", path.c_str()); return; }
	auto be32 = [&](uint32_t v) { uint8_t t[4] = { uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v) }; fwrite(t, 1, 4, f); };
	auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
		be32((uint32_t)data.size());
		std::vector<uint8_t> td(type, type + 4);
		td.insert(td.end(), data.begin(), data.end());
		fwrite(td.data(), 1, td.size(), f);
		be32(Crc32(td.data(), td.size()));
	};
	fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
	std::vector<uint8_t> ihdr = { uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w),
		uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h), 8, 6, 0, 0, 0 };
	chunk("IHDR", ihdr);
	chunk("IDAT", z);
	chunk("IEND", {});
	fclose(f);
	printf("Wrote %s\n", path.c_str());
}

// ---------------------------------------------------------------- GIF

static int Distance(uint32_t a, uint32_t b)
{
	const int dr = int((a >> 16) & 255) - int((b >> 16) & 255), dg = int((a >> 8) & 255) - int((b >> 8) & 255), db = int(a & 255) - int(b & 255);
	return dr * dr + dg * dg + db * db;
}

// GIFs hold 256 colours: the most used ones are kept, rare blends map to the nearest one
static void WriteGif(const std::string& path, const std::vector<Image>& frames, int delayCs)
{
	std::unordered_map<uint32_t, size_t> uses;
	for (auto& f : frames) for (uint32_t c : f.px) if (c != TRANSPARENT_KEY) uses[c]++;
	std::vector<std::pair<size_t, uint32_t>> byUse;
	for (auto& [c, n] : uses) byUse.push_back({ n, c });
	std::sort(byUse.rbegin(), byUse.rend());

	std::vector<uint32_t> palette = { 0 };   // index 0: transparent
	for (size_t i = 0; i < byUse.size() && palette.size() < 256; i++) palette.push_back(byUse[i].second);
	std::unordered_map<uint32_t, uint8_t> index = { { TRANSPARENT_KEY, 0 } };
	for (auto& [c, n] : uses)
	{
		int best = 1;
		for (int i = 1; i < (int)palette.size(); i++) if (Distance(c, palette[i]) < Distance(c, palette[best])) best = i;
		index[c] = (uint8_t)best;
	}

	GifWriter gif;
	if (!gif.Open(path.c_str(), frames[0].w, frames[0].h, SCALE, palette)) { printf("Cannot write %s\n", path.c_str()); return; }
	gif.SetTransparent(0);
	std::vector<uint8_t> idx(frames[0].px.size());
	for (auto& f : frames)
	{
		for (size_t i = 0; i < f.px.size(); i++) idx[i] = index[f.px[i]];
		gif.AddFrame(idx, delayCs);
	}
	gif.Close();
	printf("Wrote %s (%zu frames, %zu colours -> %zu)\n", path.c_str(), frames.size(), uses.size(), palette.size() - 1);
}

// ---------------------------------------------------------------- script

static constexpr uint32_t FRAME_MS = 66;   // 15 fps

static TranslatorUI ui;
static UiState view;
static uint32_t now = 0;
static std::vector<Image> frames;
static std::mt19937 rng(7);

static void Draw(Device&)
{
	view.now = now;
	ui.Draw(view);
}

static void Record(int count)
{
	for (int i = 0; i < count; i++)
	{
		Draw(stick);
		frames.push_back(Compose(stick));
		now += FRAME_MS;
	}
}

// Speech-like microphone levels: syllables (fast bumps) inside words (slow envelope)
static void Speak(int count)
{
	view.screen = Screen::Recording;
	view.recordMs = 0;
	std::fill(std::begin(view.levels), std::end(view.levels), 0);
	std::uniform_real_distribution<float> noise(0.75f, 1.0f);
	float t = 0;
	for (int i = 0; i < count; i++)
	{
		for (uint32_t ms = 0; ms + 40 <= FRAME_MS + (i % 3 == 2 ? 2 : 0); ms += 40)   // ~1.65 blocks per frame
		{
			t += 0.04f;
			const float word = std::max(0.0f, sinf(t * 2.6f)), syllable = fabsf(sinf(t * 17.0f));
			view.PushLevel((uint8_t)std::min(255.0f, (18 + 230 * word * (0.35f + 0.65f * syllable)) * noise(rng)));
		}
		view.recordMs += FRAME_MS;
		Record(1);
	}
}

static void Translate(int count)
{
	view.screen = Screen::Translating;
	Record(count);
}

static void ShowEntry(const Entry& e, int historyCount)
{
	view.screen = Screen::Result;
	view.entry = &e;
	view.page = 0;
	view.historyPos = 0;
	view.historyCount = historyCount;
	ui.Paginate(e);
}

static void Prepare(Device& d)
{
	ui.Begin(d.screen, d.fonts);
	view = UiState();
	view.lang1 = (uint8_t)FindLanguage("es");
	view.lang2 = (uint8_t)FindLanguage("en");
	view.mode = Mode::Conversation;
	view.wifi = view.bridge = true;
	view.battery = 82;
	view.threeButtons = d.touchButtons;
	view.canSpeak = d.touchButtons;
	view.status = "Bridge 192.168.1.20:5059";
	view.screen = Screen::Ready;
}

int main(int argc, char** argv)
{
	std::string out = argc > 1 ? argv[1] : ".";
	if (!out.empty() && out.back() != '/' && out.back() != '\\') out += '/';

	Entry first, second;
	first.from = (uint8_t)FindLanguage("es"); first.to = (uint8_t)FindLanguage("en");
	first.transcript = "¿Dónde está la estación de tren?";
	first.translation = "Where is the train station?";
	second.from = (uint8_t)FindLanguage("en"); second.to = (uint8_t)FindLanguage("es");
	second.transcript = "It's a five minute walk. Go straight and turn left at the café.";
	second.translation = "Está a cinco minutos andando. Siga recto y gire a la izquierda en la cafetería.";

	// --- demo.gif: a two-way conversation on the StickC Plus
	Prepare(stick);
	Record(18);
	Speak(40);
	Translate(22);
	ShowEntry(first, 1);
	Record(40);
	Speak(36);
	Translate(18);
	ShowEntry(second, 2);
	Record(48);
	WriteGif(out + "demo.gif", frames, FRAME_MS / 10 + 1);

	// --- single StickC Plus screens
	Prepare(stick);
	Draw(stick);
	WritePng(out + "ready.png", Compose(stick));

	frames.clear();
	Speak(30);
	WritePng(out + "recording.png", frames.back());

	ShowEntry(second, 2);
	Draw(stick);
	WritePng(out + "result.png", Compose(stick));

	view.screen = Screen::Menu;
	view.lang2 = (uint8_t)FindLanguage("fr");
	view.menuCursor = MenuItem::Language2;
	Draw(stick);
	WritePng(out + "menu.png", Compose(stick));

	// --- Core2: German <-> Spanish, the translation being read aloud
	Entry german;
	german.from = (uint8_t)FindLanguage("de"); german.to = (uint8_t)FindLanguage("es");
	german.transcript = "Entschuldigung, wo ist der Bahnhof? Ich muss um halb drei in München sein.";
	german.translation = "Perdone, ¿dónde está la estación? Tengo que estar en Múnich a las dos y media.";
	Prepare(core2);
	view.lang1 = (uint8_t)FindLanguage("es");
	view.lang2 = (uint8_t)FindLanguage("de");
	ShowEntry(german, 3);
	view.speaking = true;
	now = 240;
	Draw(core2);
	WritePng(out + "core2.png", Compose(core2));
	return 0;
}
