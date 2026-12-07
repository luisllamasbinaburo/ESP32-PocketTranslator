// Pocket Translator - screen drawing.
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.
//
// Draws a UiState on any LovyanGFX target (an off-screen M5Canvas on the device, a plain
// framebuffer in the PC simulator). The layout follows the target size, so the same code
// serves the 240x135 M5StickC Plus and the 320x240 Core2.

#pragma once

#include <M5Unified.h>
#include <string>
#include <vector>
#include "UiState.h"

struct UiFonts
{
	const lgfx::IFont* small;   // header, footer, hints, original text
	const lgfx::IFont* body;    // translations, menu values
	const lgfx::IFont* big;     // titles
};

class TranslatorUI
{
public:
	void Begin(lgfx::LovyanGFX& gfx, const UiFonts& fonts);
	void Draw(const UiState& s);

	// Lays out a translation for this screen and returns how many pages it takes
	int Paginate(const Entry& entry);

	// UTF-8 aware word wrap with the current font
	std::vector<std::string> Wrap(const std::string& text, int maxWidth);

private:
	enum class LineKind : uint8_t { Translation, Gap, Original };
	struct Line { LineKind kind; std::string text; };

	lgfx::LovyanGFX* _g = nullptr;
	UiFonts _f = {};
	const Entry* _laidOut = nullptr;
	std::vector<Line> _lines;
	std::vector<size_t> _pageStart;

	int Width() const;
	int Height() const;
	int HeaderH() const;
	int FooterH() const;
	int LineHeight(LineKind kind) const;

	void DrawHeader(const UiState& s);
	void DrawFooter(const UiState& s);
	void DrawConnecting(const UiState& s);
	void DrawReady(const UiState& s);
	void DrawRecording(const UiState& s);
	void DrawTranslating(const UiState& s);
	void DrawResult(const UiState& s);
	void DrawMenu(const UiState& s);
	void DrawNotice(const UiState& s);

	int DrawChip(int x, int y, uint8_t lang, bool right = false);
	void DrawArrow(int x0, int x1, int y, uint16_t color, bool both);
	void DrawSpinner(int cx, int cy, int r, uint32_t now, uint16_t color);
	void DrawMic(int cx, int cy, int size, uint16_t color);
	void DrawBattery(int right, int cy, int percent);
	void Text(const std::string& text, int x, int y, const lgfx::IFont* font, uint16_t color, textdatum_t datum = textdatum_t::top_left);
};
