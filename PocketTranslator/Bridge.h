// Pocket Translator - talking to the bridge (the .NET service on the PC).
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.
//
//   Discovery    UDP broadcast "POCKET-TRANSLATOR?" -> "POCKET-TRANSLATOR <port> <api|demo>"
//   Translate    POST /api/translate, raw PCM 16 kHz mono s16le, HTTP/1.1 chunked upload
//   Speech       POST /api/speech, UTF-8 text -> raw PCM 24 kHz mono s16le
//
// The microphone runs in its own FreeRTOS task and hands 40 ms blocks to the main loop
// through a queue, so audio stays continuous while the loop writes to the socket.

#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <functional>
#include <string>
#include "UiState.h"

class Bridge
{
public:
	using CancelFn = std::function<bool()>;

	void Begin(const char* token, const char* fixedHost, uint16_t port);

	// Discovery: call often while WiFi is up. Ready() once the PC has answered.
	void Poll();
	bool Ready() const { return _found; }
	bool Demo() const { return _demo; }
	String Address() const;
	void Forget();   // after a failed connection: look for the PC again

	// --- translation turn ---------------------------------------------------------------
	// Opens the request and starts the microphone. false + error text on failure.
	bool StartTurn(const char* lang1, const char* lang2, Mode mode, String& error);
	// While A is held: forwards captured audio. false if the upload broke.
	bool PumpAudio(bool keepRecording, String& error);
	bool CaptureFinished() const;     // microphone stopped and every block sent
	bool FinishUpload(String& error); // terminating chunk
	uint32_t RecordedMs() const { return (uint32_t)(_bytesSent / (cfgBytesPerMs())); }
	uint8_t Level() const { return _level; }
	bool AnswerAvailable() { return _client.available() > 0; }
	bool Connected() { return _client.connected(); }
	// Reads and checks the JSON answer. Fills `entry` (language indexes as sent).
	bool ReadAnswer(Entry& entry, uint8_t lang1, uint8_t lang2, CancelFn cancel, String& error);
	void AbortTurn();

	// --- speech (boards with a speaker) -------------------------------------------------
	// Downloads the spoken translation into a PSRAM buffer the caller must free().
	bool FetchSpeech(const std::string& text, const char* lang, int16_t*& samples, size_t& count, CancelFn cancel, String& error);

private:
	static constexpr uint32_t cfgBytesPerMs() { return 32; }   // 16 kHz * 2 bytes

	WiFiClient _client;
	WiFiUDP _udp;
	String _token;
	String _fixedHost;
	IPAddress _host;
	uint16_t _port = 0;
	bool _found = false, _demo = false, _udpOpen = false;
	uint32_t _lastProbe = 0;
	size_t _bytesSent = 0;
	uint8_t _level = 0;

	bool Connect(String& error);
	bool WriteAll(const uint8_t* data, size_t count);
	bool WriteText(const String& text) { return WriteAll((const uint8_t*)text.c_str(), text.length()); }
	bool ReadLine(String& line, CancelFn cancel, uint32_t timeoutMs);
	int ReadHeaders(size_t& contentLength, String& contentType, CancelFn cancel, String& error);
	void StopMic();
};

const char* HttpErrorText(int status);
