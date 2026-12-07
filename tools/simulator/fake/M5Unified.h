// Just enough of M5Unified / M5GFX (LovyanGFX) to run TranslatorUI on a PC.
// The display is an RGB565 framebuffer; text uses the device's efont glyphs (efont_latin.h),
// laid out like LovyanGFX does with U8g2 fonts, so widths and line breaks match the device.
#pragma once

#include "Arduino.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

struct SimGlyph { uint16_t code; uint8_t w, h; int8_t xo, yo, dx; uint32_t offset; };
#include "efont_latin.h"

enum textdatum_t : uint8_t
{
	top_left = 0, top_center = 1, top_right = 2,
	middle_left = 4, middle_center = 5, middle_right = 6,
	bottom_left = 8, bottom_center = 9, bottom_right = 10,
};

namespace lgfx
{
	struct IFont
	{
		int height, baseline;
		const SimGlyph* glyphs;
		size_t count;
		const uint8_t* bits;

		const SimGlyph* Find(uint16_t code) const
		{
			for (size_t i = 0; i < count; i++) if (glyphs[i].code == code) return &glyphs[i];
			return nullptr;
		}
		int Advance(uint16_t code) const { const SimGlyph* g = Find(code); return g ? g->dx : height / 2; }
	};

	class LovyanGFX
	{
	public:
		std::vector<uint16_t> px;

		virtual ~LovyanGFX() = default;
		int32_t width() const { return _w; }
		int32_t height() const { return _h; }

		void drawPixel(int32_t x, int32_t y, uint16_t c) { if (x >= 0 && y >= 0 && x < _w && y < _h) px[y * _w + x] = c; }
		uint16_t readPixel(int32_t x, int32_t y) const { return (x >= 0 && y >= 0 && x < _w && y < _h) ? px[y * _w + x] : 0; }
		void fillScreen(uint16_t c) { std::fill(px.begin(), px.end(), c); }
		void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
		{
			for (int32_t j = y; j < y + h; j++) for (int32_t i = x; i < x + w; i++) drawPixel(i, j, c);
		}
		void drawFastHLine(int32_t x, int32_t y, int32_t w, uint16_t c) { fillRect(x, y, w, 1, c); }
		void drawFastVLine(int32_t x, int32_t y, int32_t h, uint16_t c) { fillRect(x, y, 1, h, c); }
		void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
		{
			drawFastHLine(x, y, w, c); drawFastHLine(x, y + h - 1, w, c);
			drawFastVLine(x, y, h, c); drawFastVLine(x + w - 1, y, h, c);
		}
		void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c)
		{
			r = std::min(r, std::min(w, h) / 2);
			for (int32_t j = 0; j < h; j++)
				for (int32_t i = 0; i < w; i++)
				{
					const int32_t cx = i < r ? r : (i >= w - r ? w - r - 1 : i);
					const int32_t cy = j < r ? r : (j >= h - r ? h - r - 1 : j);
					if ((i - cx) * (i - cx) + (j - cy) * (j - cy) <= r * r) drawPixel(x + i, y + j, c);
				}
		}
		void fillCircle(int32_t x0, int32_t y0, int32_t r, uint16_t c)
		{
			drawFastVLine(x0, y0 - r, 2 * r + 1, c);
			int32_t f = 1 - r, ddx = 1, ddy = -2 * r, x = 0, y = r;
			while (x < y)
			{
				if (f >= 0) { y--; ddy += 2; f += ddy; }
				x++; ddx += 2; f += ddx;
				drawFastVLine(x0 + x, y0 - y, 2 * y + 1, c); drawFastVLine(x0 - x, y0 - y, 2 * y + 1, c);
				drawFastVLine(x0 + y, y0 - x, 2 * x + 1, c); drawFastVLine(x0 - y, y0 - x, 2 * x + 1, c);
			}
		}
		void fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t c)
		{
			const int32_t minX = std::min({ x0, x1, x2 }), maxX = std::max({ x0, x1, x2 });
			const int32_t minY = std::min({ y0, y1, y2 }), maxY = std::max({ y0, y1, y2 });
			auto edge = [](int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t qx, int32_t qy) {
				return (bx - ax) * (qy - ay) - (by - ay) * (qx - ax);
			};
			for (int32_t y = minY; y <= maxY; y++)
				for (int32_t x = minX; x <= maxX; x++)
				{
					const int32_t a = edge(x0, y0, x1, y1, x, y), b = edge(x1, y1, x2, y2, x, y), d = edge(x2, y2, x0, y0, x, y);
					if ((a >= 0 && b >= 0 && d >= 0) || (a <= 0 && b <= 0 && d <= 0)) drawPixel(x, y, c);
				}
		}

		// Text
		void setFont(const IFont* font) { _font = font; }
		void setTextColor(uint16_t c) { _textColor = c; }
		void setTextDatum(textdatum_t d) { _datum = d; }
		int32_t fontHeight() const { return _font ? _font->height : 8; }
		int32_t fontHeight(const IFont* font) const { return font ? font->height : 8; }
		int32_t textWidth(const char* s) const
		{
			int32_t w = 0;
			for (uint16_t code; (code = NextCode(s)) != 0;) w += _font->Advance(code);
			return w;
		}
		int32_t drawString(const char* s, int32_t x, int32_t y)
		{
			const int32_t w = textWidth(s), h = fontHeight();
			const int d = (int)_datum;
			if ((d & 3) == 1) x -= w / 2; else if ((d & 3) == 2) x -= w;
			if ((d & 12) == 4) y -= h / 2; else if ((d & 12) == 8) y -= h;
			for (uint16_t code; (code = NextCode(s)) != 0;)
			{
				if (const SimGlyph* g = _font->Find(code))
				{
					// Same placement as LovyanGFX's U8g2font::drawChar
					const int32_t top = y + _font->baseline - (g->yo + g->h);
					for (int j = 0; j < g->h; j++)
						for (int i = 0; i < g->w; i++)
						{
							const uint32_t bit = g->offset + j * g->w + i;
							if (_font->bits[bit >> 3] & (0x80 >> (bit & 7))) drawPixel(x + g->xo + i, top + j, _textColor);
						}
					x += g->dx;
				}
				else x += _font->height / 2;
			}
			return w;
		}

	protected:
		int32_t _w = 0, _h = 0;
		const IFont* _font = nullptr;
		uint16_t _textColor = 0xFFFF;
		textdatum_t _datum = top_left;

		void Resize(int32_t w, int32_t h) { _w = w; _h = h; px.assign(size_t(w) * h, 0); }

		// Decodes one UTF-8 character and advances `s`; 0 at the end
		static uint16_t NextCode(const char*& s)
		{
			const uint8_t c = (uint8_t)*s;
			if (!c) return 0;
			if (c < 0x80) { s++; return c; }
			if ((c & 0xE0) == 0xC0 && s[1]) { uint16_t r = ((c & 0x1F) << 6) | (s[1] & 0x3F); s += 2; return r; }
			if ((c & 0xF0) == 0xE0 && s[1] && s[2]) { uint16_t r = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F); s += 3; return r; }
			s++;
			return '?';
		}
	};
}

namespace fonts
{
	inline const lgfx::IFont efontJA_12 = { EFONT12_HEIGHT, EFONT12_BASELINE, EFONT12_GLYPHS, sizeof(EFONT12_GLYPHS) / sizeof(SimGlyph), EFONT12_BITS };
	inline const lgfx::IFont efontJA_16 = { EFONT16_HEIGHT, EFONT16_BASELINE, EFONT16_GLYPHS, sizeof(EFONT16_GLYPHS) / sizeof(SimGlyph), EFONT16_BITS };
	inline const lgfx::IFont efontJA_24 = { EFONT24_HEIGHT, EFONT24_BASELINE, EFONT24_GLYPHS, sizeof(EFONT24_GLYPHS) / sizeof(SimGlyph), EFONT24_BITS };
}

// A framebuffer of any size: the simulator makes one per simulated board
class SimScreen : public lgfx::LovyanGFX
{
public:
	SimScreen(int32_t w, int32_t h) { Resize(w, h); }
};
