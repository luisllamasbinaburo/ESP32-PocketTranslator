// Pocket Translator - everything the screen shows, in one plain struct.
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.
//
// The sketch fills it in; TranslatorUI only reads it. No hardware or network here,
// so the PC simulator can draw exactly the same screens.

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>

enum class Screen : uint8_t
{
	Setup,         // secrets.h missing or invalid
	Connecting,    // WiFi or bridge not found yet
	Ready,         // waiting for A
	Recording,     // A held, streaming audio
	Translating,   // waiting for the bridge
	Result,        // showing a translation (current or from the history)
	Menu,          // language pair and mode
	Notice,        // error or information
};

// Conversation: speak either language, the bridge detects which one and translates into
// the other, so the device can be passed back and forth. OneWay: always language 1 -> 2.
enum class Mode : uint8_t { Conversation, OneWay };

struct Entry
{
	uint8_t from = 0, to = 1;          // indexes into LANGUAGES
	std::string transcript, translation;
	bool demo = false;                 // the bridge runs in demo mode (fixed sentence)
};

enum class MenuItem : uint8_t { Language1, Language2, Mode, Done, Count };

struct UiState
{
	static constexpr size_t LEVELS = 48;

	Screen screen = Screen::Connecting;
	uint32_t now = 0;                  // millis(), drives the animations

	// Header
	uint8_t lang1 = 0, lang2 = 1;
	Mode mode = Mode::Conversation;
	bool wifi = false, bridge = false, demo = false;
	int battery = -1;                  // percent, -1 unknown
	bool threeButtons = false;         // Core2: labels over the A/B/C touch buttons
	bool canSpeak = false;             // board plays the translation aloud

	// Connecting / Ready
	std::string status;                // e.g. "Looking for the bridge..." or the bridge address

	// Recording
	uint32_t recordMs = 0;
	uint8_t levels[LEVELS] = {};       // microphone level history, 0-255, newest at levelHead-1
	size_t levelHead = 0;

	// Result
	const Entry* entry = nullptr;
	int page = 0;
	int historyPos = 0, historyCount = 0;   // 0 = newest
	bool speaking = false;

	// Menu
	MenuItem menuCursor = MenuItem::Language1;

	// Notice
	std::string title, body;
	bool error = false;

	void PushLevel(uint8_t level)
	{
		levels[levelHead] = level;
		levelHead = (levelHead + 1) % LEVELS;
	}
};
