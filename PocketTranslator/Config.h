// Pocket Translator - hold a button, speak, read (and hear) the translation.
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.
//
// Settings you may want to tune. Network credentials live in secrets.h.

#pragma once

#include <stddef.h>
#include <stdint.h>

namespace cfg
{
	// Languages used the first time the device boots. After that the pair chosen in the
	// settings menu (hold B) is stored in flash. Codes: es, en, fr, de, it, pt.
	constexpr const char* DEFAULT_LANGUAGE_1 = "es";
	constexpr const char* DEFAULT_LANGUAGE_2 = "en";

	// Microphone: 16 kHz mono, sent in 40 ms blocks while A is held.
	constexpr uint32_t SAMPLE_RATE = 16000;
	constexpr size_t BLOCK_SAMPLES = 640;                         // 40 ms
	constexpr uint32_t MAX_RECORD_MS = 20000;                     // the bridge accepts 20 s
	constexpr size_t MAX_BLOCKS = MAX_RECORD_MS / 40;
	constexpr size_t QUEUE_BLOCKS = 8;                            // ~320 ms of slack for WiFi hiccups
	constexpr uint8_t MIC_GAIN = 16;                              // raise if the level meter barely moves

	// Bridge (the .NET service on the PC)
	constexpr uint16_t BRIDGE_PORT = 5059;                        // TCP, HTTP
	constexpr uint16_t DISCOVERY_PORT = 5059;                     // UDP broadcast
	constexpr uint32_t DISCOVERY_INTERVAL_MS = 3000;
	constexpr uint32_t CONNECT_TIMEOUT_MS = 2500;
	constexpr uint32_t ANSWER_TIMEOUT_MS = 100000;                // transcription + translation
	constexpr size_t MAX_RESPONSE_BYTES = 20000;

	// Spoken translation (boards with a speaker and PSRAM, e.g. Core2)
	constexpr uint32_t SPEECH_SAMPLE_RATE = 24000;
	constexpr size_t MAX_SPEECH_BYTES = SPEECH_SAMPLE_RATE * 2 * 40;   // 40 s of 16-bit mono
	constexpr uint8_t SPEAKER_VOLUME = 180;
	constexpr bool SPEAK_AUTOMATICALLY = true;                   // false: only when C is pressed

	// User interface
	constexpr size_t HISTORY_SIZE = 5;                            // translations kept in RAM
	constexpr uint32_t MENU_HOLD_MS = 800;                        // hold B to open the settings
	constexpr uint8_t SCREEN_BRIGHTNESS = 110;
	constexpr uint32_t BATTERY_REFRESH_MS = 10000;
}
