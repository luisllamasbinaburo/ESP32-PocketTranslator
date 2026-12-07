// Pocket Translator - talking to the bridge (the .NET service on the PC).
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.

#include "Bridge.h"
#include "Config.h"
#include "Languages.h"

#include <ArduinoJson.h>
#include <M5Unified.h>
#include <atomic>
#include <math.h>

static const char DISCOVERY_PROBE[] = "POCKET-TRANSLATOR?";
static const char DISCOVERY_REPLY[] = "POCKET-TRANSLATOR";

// ------------------------------------------------------------------ microphone task

namespace
{
	struct AudioBlock { int16_t samples[cfg::BLOCK_SAMPLES]; };

	QueueHandle_t audioQueue = nullptr;
	std::atomic<bool> captureRequested{ false }, captureDone{ true }, captureFailed{ false };
	std::atomic<uint8_t> micLevel{ 0 };
	int16_t micBuffers[2][cfg::BLOCK_SAMPLES];

	// Two captures are always queued in M5.Mic, so there is no gap while the finished
	// block is copied out. Never drops audio: if the network falls behind and the queue
	// fills up, the turn fails instead of translating a sentence with holes in it.
	void RecordTask(void*)
	{
		size_t pending = 0, scheduled = 0, next = 0;
		for (size_t i = 0; i < 2; ++i)
		{
			if (!M5.Mic.record(micBuffers[i], cfg::BLOCK_SAMPLES, cfg::SAMPLE_RATE)) { captureFailed = true; break; }
			++pending; ++scheduled;
		}
		while (pending && !captureFailed.load())
		{
			const uint32_t started = millis();
			while (M5.Mic.isRecording() >= pending && !captureFailed.load())
			{
				if (millis() - started > 2000) { captureFailed = true; break; }
				vTaskDelay(pdMS_TO_TICKS(1));
			}
			if (captureFailed.load()) break;
			--pending;

			AudioBlock block;
			memcpy(block.samples, micBuffers[next], sizeof(block.samples));

			// Level for the on-screen meter: RMS without the DC offset, square-root scaled
			double sum = 0, squares = 0;
			for (int16_t s : block.samples) { sum += s; squares += (double)s * s; }
			const double mean = sum / cfg::BLOCK_SAMPLES;
			const double rms = sqrt(fmax(0.0, squares / cfg::BLOCK_SAMPLES - mean * mean));
			micLevel = (uint8_t)fmin(255.0, sqrt(rms) * 5.0);

			if (xQueueSend(audioQueue, &block, 0) != pdTRUE) { captureFailed = true; break; }
			if (captureRequested.load() && scheduled < cfg::MAX_BLOCKS)
			{
				if (!M5.Mic.record(micBuffers[next], cfg::BLOCK_SAMPLES, cfg::SAMPLE_RATE)) { captureFailed = true; break; }
				++pending; ++scheduled;
			}
			next ^= 1;
		}
		M5.Mic.end();
		captureRequested = false;
		captureDone = true;
		vTaskDelete(nullptr);
	}
}

// ------------------------------------------------------------------ discovery

void Bridge::Begin(const char* token, const char* fixedHost, uint16_t port)
{
	_token = token;
	_fixedHost = fixedHost;
	_port = port;
	if (!audioQueue) audioQueue = xQueueCreate(cfg::QUEUE_BLOCKS, sizeof(AudioBlock));
}

String Bridge::Address() const
{
	return _found ? _host.toString() + ":" + String(_port) : String();
}

void Bridge::Forget()
{
	if (_fixedHost.length() == 0) _found = false;
	_lastProbe = 0;
}

void Bridge::Poll()
{
	if (_found || WiFi.status() != WL_CONNECTED) return;

	if (_fixedHost.length())
	{
		IPAddress ip;
		if (ip.fromString(_fixedHost) || WiFi.hostByName(_fixedHost.c_str(), ip)) { _host = ip; _found = true; }
		return;
	}

	if (!_udpOpen) _udpOpen = _udp.begin(cfg::DISCOVERY_PORT + 1);
	if (!_udpOpen) return;

	if (_lastProbe == 0 || millis() - _lastProbe > cfg::DISCOVERY_INTERVAL_MS)
	{
		_lastProbe = millis();
		_udp.beginPacket(WiFi.broadcastIP(), cfg::DISCOVERY_PORT);
		_udp.write((const uint8_t*)DISCOVERY_PROBE, sizeof(DISCOVERY_PROBE) - 1);
		_udp.endPacket();
	}

	while (_udp.parsePacket() > 0)
	{
		char reply[64] = {};
		_udp.read(reply, sizeof(reply) - 1);
		char name[24] = {}, mode[8] = {};
		unsigned port = 0;
		if (sscanf(reply, "%23s %u %7s", name, &port, mode) >= 2 && strcmp(name, DISCOVERY_REPLY) == 0 && port > 0 && port < 65536)
		{
			_host = _udp.remoteIP();
			_port = (uint16_t)port;
			_demo = strcmp(mode, "demo") == 0;
			_found = true;
		}
	}
}

// ------------------------------------------------------------------ HTTP helpers

bool Bridge::Connect(String& error)
{
	if (WiFi.status() != WL_CONNECTED) { error = "No WiFi. Check the 2.4 GHz network."; return false; }
	if (!_found) { error = "Bridge not found yet. Is it running on the PC?"; return false; }
	_client.stop();
	if (!_client.connect(_host, _port, cfg::CONNECT_TIMEOUT_MS))
	{
		error = "Cannot reach the bridge at " + Address() + ". Check that it is running and the firewall.";
		Forget();
		return false;
	}
	_client.setNoDelay(true);
	_client.setTimeout(2);
	return true;
}

bool Bridge::WriteAll(const uint8_t* data, size_t count)
{
	const uint32_t started = millis();
	while (count && _client.connected())
	{
		const size_t n = _client.write(data, count);
		data += n;
		count -= n;
		if (millis() - started > 3000) return false;
		if (!n) delay(1);
	}
	return count == 0;
}

bool Bridge::ReadLine(String& line, CancelFn cancel, uint32_t timeoutMs)
{
	line = "";
	const uint32_t started = millis();
	while (millis() - started < timeoutMs)
	{
		if (cancel && cancel()) return false;
		if (_client.available())
		{
			const char c = (char)_client.read();
			if (c == '\n') { if (line.endsWith("\r")) line.remove(line.length() - 1); return true; }
			if (line.length() >= 512) return false;
			line += c;
		}
		else if (!_client.connected()) return false;
		else delay(1);
	}
	return false;
}

// Status line and headers. Returns the HTTP status, or 0 on a broken response.
int Bridge::ReadHeaders(size_t& contentLength, String& contentType, CancelFn cancel, String& error)
{
	String line;
	if (!ReadLine(line, cancel, 30000) || !(line.startsWith("HTTP/1.1 ") || line.startsWith("HTTP/1.0 ")))
	{
		error = "No valid answer from the bridge.";
		return 0;
	}
	const int status = line.substring(9, 12).toInt();
	contentLength = 0;
	contentType = "";
	size_t headerBytes = 0;
	while (true)
	{
		if (!ReadLine(line, cancel, 5000)) { error = "Answer interrupted."; return 0; }
		headerBytes += line.length();
		if (headerBytes > 4096) { error = "Answer headers too large."; return 0; }
		if (line.length() == 0) break;
		line.toLowerCase();
		if (line.startsWith("content-length:")) contentLength = (size_t)line.substring(15).toInt();
		else if (line.startsWith("content-type:")) { contentType = line.substring(13); contentType.trim(); }
		else if (line.startsWith("transfer-encoding:") && line.indexOf("chunked") >= 0) { error = "Unexpected chunked answer."; return 0; }
	}
	return status;
}

const char* HttpErrorText(int status)
{
	switch (status)
	{
	case 400: return "Hold A a little longer (at least a quarter of a second).";
	case 401: return "DEVICE_TOKEN does not match TRANSLATOR_TOKEN on the PC.";
	case 409: return "The bridge is busy with another sentence. Try again.";
	case 413: return "The recording is longer than 20 seconds.";
	case 415: return "Unexpected audio format. Update the bridge.";
	case 422: return "No speech detected. Hold the device closer and try again.";
	case 502: return "The translation API failed. Check the key, credit and models on the PC.";
	case 504: return "The API took too long. Try a shorter sentence.";
	default: return "Unexpected answer from the bridge. Check its console.";
	}
}

// ------------------------------------------------------------------ translation turn

bool Bridge::StartTurn(const char* lang1, const char* lang2, Mode mode, String& error)
{
	if (!audioQueue) { error = "Not enough memory for the audio queue."; return false; }
	if (!Connect(error)) return false;

	M5.Speaker.end();   // on Core2 the speaker and the microphone share the I2S port
	if (!M5.Mic.begin()) { _client.stop(); error = "The microphone did not start."; return false; }

	xQueueReset(audioQueue);
	captureFailed = false;
	captureDone = false;
	captureRequested = true;
	micLevel = 0;
	_bytesSent = 0;

	const String headers = String("POST /api/translate HTTP/1.1\r\n") +
		"Host: " + Address() + "\r\n" +
		"Content-Type: application/octet-stream\r\n" +
		"Transfer-Encoding: chunked\r\n" +
		"Connection: close\r\n" +
		"X-Device-Token: " + _token + "\r\n" +
		"X-Source-Language: " + lang1 + "\r\n" +
		"X-Target-Language: " + lang2 + "\r\n" +
		"X-Mode: " + (mode == Mode::Conversation ? "conversation" : "one-way") + "\r\n\r\n";
	if (!WriteText(headers))
	{
		M5.Mic.end();
		captureDone = true;
		_client.stop();
		error = "Could not start the upload.";
		return false;
	}
	if (xTaskCreate(RecordTask, "translator-mic", 8192, nullptr, 2, nullptr) != pdPASS)
	{
		M5.Mic.end();
		captureDone = true;
		_client.stop();
		error = "Not enough memory to record.";
		return false;
	}
	return true;
}

bool Bridge::PumpAudio(bool keepRecording, String& error)
{
	if (!keepRecording) captureRequested = false;
	_level = micLevel.load();
	if (captureFailed.load()) { error = "Recording interrupted. Move closer to the WiFi and try again."; return false; }

	AudioBlock block;
	while (xQueueReceive(audioQueue, &block, 0) == pdTRUE)
	{
		char size[16];
		snprintf(size, sizeof(size), "%x\r\n", (unsigned)sizeof(block.samples));
		if (!WriteText(size) || !WriteAll((const uint8_t*)block.samples, sizeof(block.samples)) || !WriteText("\r\n"))
		{
			error = "Lost the connection to the bridge.";
			return false;
		}
		_bytesSent += sizeof(block.samples);
	}
	return true;
}

bool Bridge::CaptureFinished() const
{
	return captureDone.load() && uxQueueMessagesWaiting(audioQueue) == 0;
}

bool Bridge::FinishUpload(String& error)
{
	if (captureFailed.load()) { error = "Recording interrupted. Try again."; return false; }
	if (!WriteText("0\r\n\r\n")) { error = "Could not finish the upload."; return false; }
	return true;
}

void Bridge::StopMic()
{
	captureRequested = false;
	captureFailed = true;
	const uint32_t started = millis();
	while (!captureDone.load() && millis() - started < 3000) delay(1);
	// A capture task that did not stop must never share its buffers with a new turn
	if (!captureDone.load()) ESP.restart();
}

void Bridge::AbortTurn()
{
	_client.stop();
	StopMic();
}

bool Bridge::ReadAnswer(Entry& entry, uint8_t lang1, uint8_t lang2, CancelFn cancel, String& error)
{
	size_t length;
	String type;
	const int status = ReadHeaders(length, type, cancel, error);
	if (status == 0) { _client.stop(); return false; }
	if (status != 200) { _client.stop(); error = HttpErrorText(status); return false; }
	if (type.indexOf("application/json") < 0 || length == 0 || length > cfg::MAX_RESPONSE_BYTES)
	{
		_client.stop();
		error = "Unexpected answer format.";
		return false;
	}

	String body;
	if (!body.reserve(length)) { _client.stop(); error = "Not enough memory for the answer."; return false; }
	const uint32_t started = millis();
	while (body.length() < length && millis() - started < 8000)
	{
		if (cancel && cancel()) break;
		if (_client.available()) body += (char)_client.read();
		else if (!_client.connected()) break;
		else delay(1);
	}
	_client.stop();
	if (body.length() != length) { error = "Answer interrupted."; return false; }

#if ARDUINOJSON_VERSION_MAJOR >= 7
	JsonDocument doc;
#else
	DynamicJsonDocument doc(cfg::MAX_RESPONSE_BYTES + 2048);
#endif
	if (deserializeJson(doc, body)) { error = "Invalid JSON from the bridge."; return false; }
	const int from = FindLanguage(doc["source"] | "");
	const int to = FindLanguage(doc["target"] | "");
	const char* transcript = doc["transcript"] | "";
	const char* translation = doc["translation"] | "";
	const bool pairOk = (from == lang1 && to == lang2) || (from == lang2 && to == lang1);
	if (!pairOk || !*translation) { error = "The bridge answered with another language pair."; return false; }

	entry.from = (uint8_t)from;
	entry.to = (uint8_t)to;
	entry.transcript = transcript;
	entry.translation = translation;
	entry.demo = doc["demo"] | false;
	_demo = entry.demo;
	return true;
}

// ------------------------------------------------------------------ speech

bool Bridge::FetchSpeech(const std::string& text, const char* lang, int16_t*& samples, size_t& count, CancelFn cancel, String& error)
{
	samples = nullptr;
	count = 0;
	if (!Connect(error)) return false;

	const String headers = String("POST /api/speech HTTP/1.1\r\n") +
		"Host: " + Address() + "\r\n" +
		"Content-Type: text/plain; charset=utf-8\r\n" +
		"Content-Length: " + String((unsigned)text.size()) + "\r\n" +
		"Connection: close\r\n" +
		"X-Device-Token: " + _token + "\r\n" +
		"X-Language: " + lang + "\r\n\r\n";
	if (!WriteText(headers) || !WriteAll((const uint8_t*)text.data(), text.size()))
	{
		_client.stop();
		error = "Could not request the speech.";
		return false;
	}

	size_t length;
	String type;
	const int status = ReadHeaders(length, type, cancel, error);
	if (status != 200 || length == 0 || length > cfg::MAX_SPEECH_BYTES || (length & 1))
	{
		_client.stop();
		if (status && status != 200) error = HttpErrorText(status);
		else if (status) error = "Unexpected speech size.";
		return false;
	}

	uint8_t* buffer = (uint8_t*)ps_malloc(length);
	if (!buffer) { _client.stop(); error = "Not enough PSRAM for the speech."; return false; }
	size_t got = 0;
	uint32_t lastData = millis();
	while (got < length && millis() - lastData < 8000)
	{
		if (cancel && cancel()) break;
		const int n = _client.read(buffer + got, length - got);
		if (n > 0) { got += n; lastData = millis(); }
		else if (!_client.connected() && !_client.available()) break;
		else delay(1);
	}
	_client.stop();
	if (got != length) { free(buffer); error = "Speech download interrupted."; return false; }

	samples = (int16_t*)buffer;
	count = length / 2;
	return true;
}
