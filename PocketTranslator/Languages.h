// Pocket Translator - languages offered on the device.
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.
//
// The bridge accepts the same six codes. They all use Latin script, which the efont
// bitmap fonts on the device cover (accents, ß, œ, ¿, ¡, €...).

#pragma once

#include <stdint.h>
#include <string.h>

constexpr uint16_t Rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

struct Language
{
	const char* code;    // ISO 639-1, as sent to the bridge
	const char* name;    // in its own language
	uint16_t color;      // accent used for chips and text of this language
};

constexpr Language LANGUAGES[] = {
	{ "es", "Español",   Rgb565(255, 196,  64) },
	{ "en", "English",   Rgb565( 90, 170, 255) },
	{ "fr", "Français",  Rgb565(170, 140, 255) },
	{ "de", "Deutsch",   Rgb565(255, 120,  80) },
	{ "it", "Italiano",  Rgb565( 80, 220, 140) },
	{ "pt", "Português", Rgb565(255, 110, 180) },
};
constexpr uint8_t LANGUAGE_COUNT = sizeof(LANGUAGES) / sizeof(LANGUAGES[0]);

// Index of a language code, or -1 if it is not one of LANGUAGES
inline int FindLanguage(const char* code)
{
	for (uint8_t i = 0; i < LANGUAGE_COUNT; i++)
		if (code && strcmp(code, LANGUAGES[i].code) == 0) return i;
	return -1;
}

// Next language after `current`, skipping `other` (both slots must stay different)
inline uint8_t NextLanguage(uint8_t current, uint8_t other)
{
	uint8_t next = current;
	do next = (next + 1) % LANGUAGE_COUNT; while (next == other);
	return next;
}
