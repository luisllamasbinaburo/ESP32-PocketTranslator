// Pocket Translator - screen drawing.
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.

#include "TranslatorUI.h"
#include "Languages.h"

#include <math.h>
#include <stdio.h>

namespace
{
	constexpr uint16_t COLOR_BG = Rgb565(12, 14, 20);
	constexpr uint16_t COLOR_PANEL = Rgb565(32, 36, 48);
	constexpr uint16_t COLOR_TEXT = Rgb565(240, 242, 246);
	constexpr uint16_t COLOR_MUTED = Rgb565(130, 138, 152);
	constexpr uint16_t COLOR_DIM = Rgb565(64, 70, 84);
	constexpr uint16_t COLOR_RED = Rgb565(255, 72, 72);
	constexpr uint16_t COLOR_GREEN = Rgb565(80, 220, 120);
	constexpr uint16_t COLOR_AMBER = Rgb565(255, 184, 0);
	constexpr int MARGIN = 6;

	// Length in bytes of the UTF-8 sequence that starts with `c`
	size_t Utf8Len(uint8_t c)
	{
		return c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
	}

	uint16_t Blend(uint16_t a, uint16_t b, float t)   // a -> b
	{
		auto ch = [&](int shift, int mask) {
			int ca = (a >> shift) & mask, cb = (b >> shift) & mask;
			return (uint16_t)((int)(ca + (cb - ca) * t) & mask) << shift;
		};
		return ch(11, 31) | ch(5, 63) | ch(0, 31);
	}

	std::string Upper(const char* s)
	{
		std::string r(s);
		for (char& c : r) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
		return r;
	}
}

void TranslatorUI::Begin(lgfx::LovyanGFX& gfx, const UiFonts& fonts)
{
	_g = &gfx;
	_f = fonts;
	_laidOut = nullptr;
}

int TranslatorUI::Width() const { return _g->width(); }
int TranslatorUI::Height() const { return _g->height(); }
int TranslatorUI::HeaderH() const { return _g->fontHeight(_f.small) + 8; }
int TranslatorUI::FooterH() const { return _g->fontHeight(_f.small) + 4; }

int TranslatorUI::LineHeight(LineKind kind) const
{
	switch (kind)
	{
	case LineKind::Translation: return _g->fontHeight(_f.body) + 2;
	case LineKind::Original: return _g->fontHeight(_f.small) + 2;
	default: return 7;
	}
}

void TranslatorUI::Text(const std::string& text, int x, int y, const lgfx::IFont* font, uint16_t color, textdatum_t datum)
{
	_g->setFont(font);
	_g->setTextColor(color);
	_g->setTextDatum(datum);
	_g->drawString(text.c_str(), x, y);
}

std::vector<std::string> TranslatorUI::Wrap(const std::string& text, int maxWidth)
{
	std::vector<std::string> lines;
	std::string line, word;

	auto fits = [&](const std::string& s) { return _g->textWidth(s.c_str()) <= maxWidth; };
	auto flushWord = [&] {
		if (word.empty()) return;
		std::string candidate = line.empty() ? word : line + " " + word;
		if (fits(candidate)) { line = candidate; word.clear(); return; }
		if (!line.empty()) { lines.push_back(line); line.clear(); }
		// A word wider than the screen is split between characters
		std::string piece;
		for (size_t p = 0; p < word.size();)
		{
			size_t n = Utf8Len((uint8_t)word[p]);
			std::string next = piece + word.substr(p, n);
			if (!fits(next) && !piece.empty()) { lines.push_back(piece); piece.clear(); continue; }
			piece = next;
			p += n;
		}
		line = piece;
		word.clear();
	};

	for (char c : text)
	{
		if (c == '\r') continue;
		if (c == ' ' || c == '\n')
		{
			flushWord();
			if (c == '\n') { lines.push_back(line); line.clear(); }
			continue;
		}
		word += c;
	}
	flushWord();
	if (!line.empty()) lines.push_back(line);
	return lines;
}

int TranslatorUI::Paginate(const Entry& entry)
{
	const int width = Width() - 2 * MARGIN;
	_lines.clear();
	_pageStart.assign(1, 0);

	_g->setFont(_f.body);
	for (auto& l : Wrap(entry.translation, width)) _lines.push_back({ LineKind::Translation, l });
	_lines.push_back({ LineKind::Gap, "" });
	_g->setFont(_f.small);
	for (auto& l : Wrap(entry.transcript, width)) _lines.push_back({ LineKind::Original, l });

	const int area = Height() - HeaderH() - FooterH() - 6;
	int used = 0;
	for (size_t i = 0; i < _lines.size(); i++)
	{
		const int h = LineHeight(_lines[i].kind);
		if (_lines[i].kind == LineKind::Gap && used > 0)
		{
			// Keep the original text together: if it fits on a page of its own but not
			// below the translation, it starts on the next page
			int rest = 0;
			for (size_t j = i + 1; j < _lines.size(); j++) rest += LineHeight(_lines[j].kind);
			if (used + h + rest > area && rest <= area)
			{
				_pageStart.push_back(i + 1);
				used = 0;
				continue;
			}
		}
		if (used + h > area && used > 0)
		{
			_pageStart.push_back(i);
			used = 0;
			if (_lines[i].kind == LineKind::Gap) continue;   // never start a page with the gap
		}
		used += h;
	}
	_laidOut = &entry;
	return (int)_pageStart.size();
}

// ------------------------------------------------------------------ frame

void TranslatorUI::Draw(const UiState& s)
{
	_g->fillScreen(COLOR_BG);
	DrawHeader(s);
	switch (s.screen)
	{
	case Screen::Connecting: DrawConnecting(s); break;
	case Screen::Ready: DrawReady(s); break;
	case Screen::Recording: DrawRecording(s); break;
	case Screen::Translating: DrawTranslating(s); break;
	case Screen::Result: DrawResult(s); break;
	case Screen::Menu: DrawMenu(s); break;
	case Screen::Setup:
	case Screen::Notice: DrawNotice(s); break;
	}
	DrawFooter(s);
}

// Language chip ("ES" on its colour). Returns its width.
int TranslatorUI::DrawChip(int x, int y, uint8_t lang, bool right)
{
	const std::string code = Upper(LANGUAGES[lang].code);
	_g->setFont(_f.small);
	const int h = _g->fontHeight(_f.small) + 2, w = _g->textWidth(code.c_str()) + 8;
	if (right) x -= w;
	_g->fillRoundRect(x, y, w, h, 3, LANGUAGES[lang].color);
	Text(code, x + w / 2, y + h / 2 + 1, _f.small, COLOR_BG, textdatum_t::middle_center);
	return w;
}

void TranslatorUI::DrawArrow(int x0, int x1, int y, uint16_t color, bool both)
{
	const int head = 3;
	if (!both)
	{
		_g->drawFastHLine(x0, y, x1 - x0, color);
		_g->fillTriangle(x1, y, x1 - head, y - head, x1 - head, y + head, color);
		return;
	}
	_g->drawFastHLine(x0, y - 2, x1 - x0, color);
	_g->fillTriangle(x1, y - 2, x1 - head, y - 2 - head, x1 - head, y - 2 + head, color);
	_g->drawFastHLine(x0, y + 2, x1 - x0, color);
	_g->fillTriangle(x0, y + 2, x0 + head, y + 2 - head, x0 + head, y + 2 + head, color);
}

void TranslatorUI::DrawSpinner(int cx, int cy, int r, uint32_t now, uint16_t color)
{
	const int dots = 10, phase = (int)(now / 90) % dots;
	for (int i = 0; i < dots; i++)
	{
		const float a = (float)i / dots * 6.2831853f - 1.5707963f;
		const int age = (phase - i + dots) % dots;   // 0 = leading dot
		const int dr = age == 0 ? 3 : age < 3 ? 2 : 1;
		_g->fillCircle(cx + (int)lroundf(cosf(a) * r), cy + (int)lroundf(sinf(a) * r), dr, Blend(color, COLOR_BG, age / (float)dots));
	}
}

void TranslatorUI::DrawMic(int cx, int cy, int size, uint16_t color)
{
	const int w = size * 2 / 5, h = size * 3 / 5, top = cy - size / 2;
	_g->fillRoundRect(cx - w / 2, top, w, h, w / 2, color);
	const int cupTop = top + h / 2, cupW = w + 8, cupBottom = top + h + 4;
	_g->fillRect(cx - cupW / 2, cupTop, 2, cupBottom - cupTop, color);
	_g->fillRect(cx + cupW / 2 - 2, cupTop, 2, cupBottom - cupTop, color);
	_g->fillRect(cx - cupW / 2, cupBottom - 2, cupW, 2, color);
	_g->fillRect(cx - 1, cupBottom, 2, size / 2 - (cupBottom - cy) , color);
	_g->fillRect(cx - w / 2, cy + size / 2 - 2, w, 2, color);
}

void TranslatorUI::DrawBattery(int right, int cy, int percent)
{
	const int w = 18, h = 9, x = right - w - 2, y = cy - h / 2;
	const uint16_t c = percent < 0 ? COLOR_DIM : percent <= 15 ? COLOR_RED : COLOR_MUTED;
	_g->drawRect(x, y, w, h, c);
	_g->fillRect(x + w, y + 2, 2, h - 4, c);
	if (percent > 0) _g->fillRect(x + 2, y + 2, (w - 4) * (percent > 100 ? 100 : percent) / 100, h - 4, percent <= 15 ? COLOR_RED : COLOR_GREEN);
}

void TranslatorUI::DrawHeader(const UiState& s)
{
	const int hh = HeaderH(), chipY = (hh - (_g->fontHeight(_f.small) + 2)) / 2;
	_g->fillRect(0, 0, Width(), hh, COLOR_PANEL);

	// Language pair, or the direction of the translation on screen
	uint8_t a = s.lang1, b = s.lang2;
	bool both = s.mode == Mode::Conversation;
	if (s.screen == Screen::Result && s.entry) { a = s.entry->from; b = s.entry->to; both = false; }
	int x = MARGIN;
	x += DrawChip(x, chipY, a);
	DrawArrow(x + 4, x + 18, hh / 2, COLOR_TEXT, both);
	x += 22;
	x += DrawChip(x, chipY, b);

	if (s.screen == Screen::Result && s.speaking)   // animated speaker bars while the translation is read
		for (int i = 0; i < 4; i++)
		{
			const int h = 3 + ((s.now / 110 + i * 2) % 4) * 2;
			_g->fillRect(x + 8 + i * 4, hh / 2 - h / 2, 2, h, LANGUAGES[b].color);
		}

	// Status: battery, link dot (red: no WiFi, amber: no bridge, green: ready), demo tag
	int right = Width() - MARGIN;
	DrawBattery(right, hh / 2, s.battery);
	right -= 28;
	_g->fillCircle(right, hh / 2, 3, !s.wifi ? COLOR_RED : !s.bridge ? COLOR_AMBER : COLOR_GREEN);
	right -= 8;
	if (s.demo) Text("DEMO", right, hh / 2 + 1, _f.small, COLOR_AMBER, textdatum_t::middle_right);
}

void TranslatorUI::DrawFooter(const UiState& s)
{
	const int fh = FooterH(), y = Height() - fh;
	_g->drawFastHLine(0, y - 1, Width(), COLOR_PANEL);

	// What each button does on this screen: A, B (click / hold), C
	const char* a = "";
	const char* b = "";
	const char* c = "";
	const bool result = s.screen == Screen::Result;
	switch (s.screen)
	{
	case Screen::Ready:
	case Screen::Notice: a = "Hold A: talk"; b = "Hold B: settings"; break;
	case Screen::Recording: a = "Release A: translate"; b = "B: cancel"; break;
	case Screen::Translating: b = "B: cancel"; break;
	case Screen::Result: a = "Hold A: talk"; b = "B: next"; if (s.canSpeak) c = s.speaking ? "C: stop" : "C: speak"; break;
	case Screen::Menu: a = "A: change"; b = "B: next"; c = "C: done"; break;
	case Screen::Connecting: b = "Hold B: settings"; break;
	case Screen::Setup: break;
	}

	char pages[24] = "";
	if (result && s.entry)
	{
		const int count = s.entry == _laidOut ? (int)_pageStart.size() : 1;
		if (count > 1) snprintf(pages, sizeof(pages), "%d/%d", s.page + 1, count);
		if (s.historyCount > 1) snprintf(pages + strlen(pages), sizeof(pages) - strlen(pages), "  #%d", s.historyPos + 1);
	}

	const int ty = y + fh / 2 + 1;
	if (s.threeButtons)
	{
		// Core2: one label centred over each touch button, without the "X: " prefix
		auto label = [&](const char* t, int cx) {
			const char* colon = strchr(t, ':');
			if (*t) Text(colon ? colon + 2 : t, cx, ty, _f.small, COLOR_MUTED, textdatum_t::middle_center);
		};
		label(a, Width() / 6);
		label(b, Width() / 2);
		label(c, Width() * 5 / 6);
		if (*pages) Text(pages, Width() - MARGIN, y - 4, _f.small, COLOR_DIM, textdatum_t::bottom_right);
		return;
	}

	std::string hint = a;
	if (*b) hint += hint.empty() ? b : std::string("  ") + b;
	if (result) hint = "A: talk  B: next";
	Text(hint, MARGIN, ty, _f.small, COLOR_MUTED, textdatum_t::middle_left);
	if (*pages) Text(pages, Width() - MARGIN, ty, _f.small, COLOR_DIM, textdatum_t::middle_right);
}

// ------------------------------------------------------------------ screens

void TranslatorUI::DrawConnecting(const UiState& s)
{
	const int top = HeaderH(), bottom = Height() - FooterH();
	const int cy = top + (bottom - top) * 2 / 5;
	DrawSpinner(Width() / 2, cy, _g->fontHeight(_f.body), s.now, COLOR_TEXT);
	Text(s.status, Width() / 2, cy + _g->fontHeight(_f.body) * 2, _f.small, COLOR_MUTED, textdatum_t::middle_center);
}

void TranslatorUI::DrawReady(const UiState& s)
{
	const int top = HeaderH(), bottom = Height() - FooterH();
	const int bodyH = _g->fontHeight(_f.big), smallH = _g->fontHeight(_f.small);
	const int mic = bodyH * 2;
	const int statusH = s.status.empty() ? 0 : smallH + 4;
	const int total = mic + 8 + bodyH + 6 + smallH + statusH;
	int y = top + (bottom - top - total) / 2;

	DrawMic(Width() / 2, y + mic / 2, mic, COLOR_TEXT);
	y += mic + 8;
	Text("Hold A and speak", Width() / 2, y, _f.big, COLOR_TEXT, textdatum_t::top_center);
	y += bodyH + 6;

	// "Español <-> English" with each name in its colour
	const Language& l1 = LANGUAGES[s.lang1];
	const Language& l2 = LANGUAGES[s.lang2];
	_g->setFont(_f.small);
	const int w1 = _g->textWidth(l1.name), w2 = _g->textWidth(l2.name), gap = 26;
	int x = (Width() - (w1 + gap + w2)) / 2;
	Text(l1.name, x, y, _f.small, l1.color);
	DrawArrow(x + w1 + 5, x + w1 + gap - 5, y + smallH / 2, COLOR_MUTED, s.mode == Mode::Conversation);
	Text(l2.name, x + w1 + gap, y, _f.small, l2.color);

	if (statusH) Text(s.status, Width() / 2, y + smallH + 4, _f.small, COLOR_DIM, textdatum_t::top_center);
}

void TranslatorUI::DrawRecording(const UiState& s)
{
	const int top = HeaderH() + 4, bottom = Height() - FooterH() - 4;
	const int smallH = _g->fontHeight(_f.small);

	// REC dot (blinking), elapsed time and what to speak
	if ((s.now / 400) % 2 == 0) _g->fillCircle(MARGIN + 5, top + smallH / 2, 5, COLOR_RED);
	char time[16];
	snprintf(time, sizeof(time), "REC %.1f s", s.recordMs / 1000.0f);
	Text(time, MARGIN + 14, top, _f.small, COLOR_TEXT);

	const Language& l1 = LANGUAGES[s.lang1];
	if (s.mode == Mode::OneWay)
		Text(l1.name, Width() - MARGIN, top, _f.small, l1.color, textdatum_t::top_right);
	else
	{
		const Language& l2 = LANGUAGES[s.lang2];
		_g->setFont(_f.small);
		const int w2 = _g->textWidth(l2.name), wOr = _g->textWidth(" or ");
		Text(l2.name, Width() - MARGIN, top, _f.small, l2.color, textdatum_t::top_right);
		Text(" or ", Width() - MARGIN - w2, top, _f.small, COLOR_MUTED, textdatum_t::top_right);
		Text(l1.name, Width() - MARGIN - w2 - wOr, top, _f.small, l1.color, textdatum_t::top_right);
	}

	// Level history as a mirrored bar graph, newest on the right
	const int barsTop = top + smallH + 6, barsBottom = bottom - 10;
	const int mid = (barsTop + barsBottom) / 2, half = (barsBottom - barsTop) / 2;
	const int slot = (Width() - 2 * MARGIN) / (int)UiState::LEVELS;
	const int x0 = (Width() - slot * (int)UiState::LEVELS) / 2;
	for (size_t i = 0; i < UiState::LEVELS; i++)
	{
		const uint8_t level = s.levels[(s.levelHead + i) % UiState::LEVELS];
		const int h = 1 + level * half / 255;
		const uint16_t c = Blend(COLOR_DIM, s.mode == Mode::OneWay ? l1.color : COLOR_TEXT, 0.35f + 0.65f * i / UiState::LEVELS);
		_g->fillRect(x0 + (int)i * slot, mid - h, slot > 2 ? slot - 1 : slot, 2 * h, c);
	}

	// Time left before the 20 s limit
	const int barW = Width() - 2 * MARGIN;
	_g->fillRoundRect(MARGIN, bottom - 5, barW, 5, 2, COLOR_PANEL);
	const int used = (int)(barW * (s.recordMs > 20000 ? 20000 : s.recordMs) / 20000);
	if (used > 0) _g->fillRoundRect(MARGIN, bottom - 5, used, 5, 2, s.recordMs > 17000 ? COLOR_AMBER : COLOR_RED);
}

void TranslatorUI::DrawTranslating(const UiState& s)
{
	const int top = HeaderH(), bottom = Height() - FooterH();
	const int r = _g->fontHeight(_f.body);
	const int cy = top + (bottom - top) / 2 - r / 2;
	DrawSpinner(Width() / 2, cy, r, s.now, LANGUAGES[s.lang2].color);
	Text("Translating...", Width() / 2, cy + r + 10, _f.big, COLOR_TEXT, textdatum_t::top_center);
}

void TranslatorUI::DrawResult(const UiState& s)
{
	if (!s.entry) return;
	if (_laidOut != s.entry) Paginate(*s.entry);
	const int page = s.page < (int)_pageStart.size() ? s.page : 0;
	const size_t first = _pageStart[page];
	const size_t last = page + 1 < (int)_pageStart.size() ? _pageStart[page + 1] : _lines.size();

	int y = HeaderH() + 4;
	const uint16_t toColor = LANGUAGES[s.entry->to].color;
	for (size_t i = first; i < last; i++)
	{
		const Line& line = _lines[i];
		if (line.kind == LineKind::Translation)
		{
			_g->fillRect(0, y, 3, LineHeight(line.kind) - 1, toColor);
			Text(line.text, MARGIN, y + 1, _f.body, COLOR_TEXT);
		}
		else if (line.kind == LineKind::Original) Text(line.text, MARGIN, y + 1, _f.small, COLOR_MUTED);
		else if (i + 1 < last) _g->drawFastHLine(MARGIN, y + 3, Width() - 2 * MARGIN, COLOR_PANEL);   // no rule at a page end
		y += LineHeight(line.kind);
	}

}

void TranslatorUI::DrawMenu(const UiState& s)
{
	const int top = HeaderH() + 2, bottom = Height() - FooterH() - 2;
	const int rows = (int)MenuItem::Count, rowH = (bottom - top) / rows;
	for (int i = 0; i < rows; i++)
	{
		const int y = top + i * rowH, cy = y + rowH / 2 + 1;
		const bool selected = (int)s.menuCursor == i;
		if (selected) _g->fillRoundRect(2, y + 1, Width() - 4, rowH - 2, 4, COLOR_PANEL);
		const uint16_t labelColor = selected ? COLOR_TEXT : COLOR_MUTED;

		switch ((MenuItem)i)
		{
		case MenuItem::Language1:
		case MenuItem::Language2:
		{
			const uint8_t lang = (MenuItem)i == MenuItem::Language1 ? s.lang1 : s.lang2;
			Text((MenuItem)i == MenuItem::Language1 ? "Language 1" : "Language 2", MARGIN + 4, cy, _f.small, labelColor, textdatum_t::middle_left);
			Text(LANGUAGES[lang].name, Width() - MARGIN - 4, cy, _f.body, LANGUAGES[lang].color, textdatum_t::middle_right);
			break;
		}
		case MenuItem::Mode:
			Text("Mode", MARGIN + 4, cy, _f.small, labelColor, textdatum_t::middle_left);
			Text(s.mode == Mode::Conversation ? "Conversation" : "One way", Width() - MARGIN - 4, cy, _f.body, COLOR_TEXT, textdatum_t::middle_right);
			break;
		default:
			Text("Done", Width() / 2, cy, _f.body, selected ? COLOR_GREEN : COLOR_MUTED, textdatum_t::middle_center);
			break;
		}
	}
}

void TranslatorUI::DrawNotice(const UiState& s)
{
	int y = HeaderH() + 6;
	const uint16_t accent = s.error ? COLOR_RED : COLOR_AMBER;
	_g->fillRect(0, y, 3, _g->fontHeight(_f.big), accent);
	Text(s.title, MARGIN, y, _f.big, accent);
	y += _g->fontHeight(_f.big) + 6;
	_g->setFont(_f.small);
	const int lineH = _g->fontHeight(_f.small) + 2, bottom = Height() - FooterH() - 2;
	for (auto& line : Wrap(s.body, Width() - 2 * MARGIN))
	{
		if (y + lineH > bottom) break;
		Text(line, MARGIN, y, _f.small, COLOR_TEXT);
		y += lineH;
	}
}
