// Pocket Translator
// Hold A, speak, release: the translation appears on screen (and, on boards with a
// speaker, is read aloud). A small .NET bridge on the PC does speech-to-text and
// translation with the OpenAI API, so no API key ever lives on the device.
//
// Boards: M5StickC Plus (tested) and M5Stack Core2, through M5Unified.
// Copyright (c) 2026 Luis Llamas (www.luisllamas.es). MIT License.

#include <M5Unified.h>
#include <Preferences.h>
#include <WiFi.h>

#include "Bridge.h"
#include "Config.h"
#include "Languages.h"
#include "TranslatorUI.h"
#include "UiState.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"   // builds out of the box; the device then asks for secrets.h
#endif

// Large fonts only where the screen is big enough to use them (saves ~750 KB of flash)
#if defined(ARDUINO_M5STACK_CORE2) || defined(ARDUINO_M5STACK_CORES3)
#define POCKET_LARGE_FONTS 1
#endif

M5Canvas canvas(&M5.Display);
TranslatorUI ui;
UiState view;
Bridge bridge;
Preferences prefs;

Entry history[cfg::HISTORY_SIZE];
size_t historyCount = 0, historyNewest = 0;
uint32_t historySerial[cfg::HISTORY_SIZE] = {}, nextSerial = 1;

bool useCanvas = false, hasVoice = false, configOk = false;
bool requireRelease = true;       // A must be released before it can start a new turn
bool dirty = true;
int ledPin = -1;
bool ledActiveLow = true;
uint32_t lastFrame = 0, lastBattery = 0, lastReconnect = 0, lastLevel = 0, waitStarted = 0;

// Cached speech of one history slot, kept for replays with C
int16_t* speech = nullptr;
size_t speechSamples = 0;
uint32_t speechSerial = 0;

// ------------------------------------------------------------------ helpers

void SetLed(bool on)
{
	if (ledPin >= 0) digitalWrite(ledPin, on != ledActiveLow ? HIGH : LOW);
}

void Show(Screen screen)
{
	view.screen = screen;
	dirty = true;
}

void Notice(const String& title, const String& body, bool error = true)
{
	view.title = title.c_str();
	view.body = body.c_str();
	view.error = error;
	Show(Screen::Notice);
}

Entry& HistoryAt(int pos)   // 0 = newest
{
	return history[(historyNewest + cfg::HISTORY_SIZE - pos) % cfg::HISTORY_SIZE];
}

uint32_t SerialAt(int pos)
{
	return historySerial[(historyNewest + cfg::HISTORY_SIZE - pos) % cfg::HISTORY_SIZE];
}

void ShowHistory(int pos)
{
	view.historyPos = pos;
	view.historyCount = (int)historyCount;
	view.entry = &HistoryAt(pos);
	view.page = 0;
	ui.Paginate(*view.entry);
	Show(Screen::Result);
}

void SaveSettings()
{
	prefs.putUChar("l1", view.lang1);
	prefs.putUChar("l2", view.lang2);
	prefs.putUChar("mode", (uint8_t)view.mode);
}

void LoadSettings()
{
	int l1 = FindLanguage(cfg::DEFAULT_LANGUAGE_1), l2 = FindLanguage(cfg::DEFAULT_LANGUAGE_2);
	l1 = prefs.getUChar("l1", l1 < 0 ? 0 : l1);
	l2 = prefs.getUChar("l2", l2 < 0 ? 1 : l2);
	if (l1 >= LANGUAGE_COUNT) l1 = 0;
	if (l2 >= LANGUAGE_COUNT || l2 == l1) l2 = NextLanguage(l1, l1);
	view.lang1 = (uint8_t)l1;
	view.lang2 = (uint8_t)l2;
	view.mode = prefs.getUChar("mode", 0) == 1 ? Mode::OneWay : Mode::Conversation;
}

bool ValidConfig()
{
	const String token = DEVICE_TOKEN;
	if (token.length() < 16 || token.length() > 128) return false;
	for (unsigned i = 0; i < token.length(); i++)
		if (token[i] < 33 || token[i] > 126) return false;
	return String(WIFI_SSID) != "your-2.4GHz-network" && token != "change-this-example-token-123456";
}

void Render()
{
	view.now = millis();
	ui.Draw(view);
	if (useCanvas) canvas.pushSprite(0, 0);
	lastFrame = view.now;
	dirty = false;
}

// B pressed (or WiFi lost) while waiting: polled inside the blocking network reads
bool CancelRequested()
{
	M5.update();
	return M5.BtnB.wasPressed() || WiFi.status() != WL_CONNECTED;
}

// ------------------------------------------------------------------ speech

void StopSpeech()
{
	if (!view.speaking) return;
	M5.Speaker.stop();
	M5.Speaker.end();
	view.speaking = false;
	dirty = true;
}

void Speak()
{
	if (!hasVoice || !view.entry) return;
	StopSpeech();
	const uint32_t serial = SerialAt(view.historyPos);
	if (!speech || speechSerial != serial)
	{
		free(speech);
		speech = nullptr;
		view.speaking = true;   // shows the speaker animation while downloading
		Render();
		String error;
		if (!bridge.FetchSpeech(view.entry->translation, LANGUAGES[view.entry->to].code, speech, speechSamples, CancelRequested, error))
		{
			view.speaking = false;
			if (error.length()) Notice("No voice", error);
			dirty = true;
			return;
		}
		speechSerial = serial;
	}
	M5.Speaker.begin();
	M5.Speaker.setVolume(cfg::SPEAKER_VOLUME);
	M5.Speaker.playRaw(speech, speechSamples, cfg::SPEECH_SAMPLE_RATE, false, 1, 0, true);
	view.speaking = true;
	dirty = true;
}

// ------------------------------------------------------------------ translation turn

void BeginTurn()
{
	StopSpeech();
	String error;
	if (!bridge.StartTurn(LANGUAGES[view.lang1].code, LANGUAGES[view.lang2].code, view.mode, error))
	{
		Notice("Not connected", error);
		return;
	}
	memset(view.levels, 0, sizeof(view.levels));
	view.recordMs = 0;
	lastLevel = millis();
	SetLed(true);
	Show(Screen::Recording);
}

void FailTurn(const String& title, const String& error)
{
	bridge.AbortTurn();
	SetLed(false);
	requireRelease = true;
	Notice(title, error);
}

void UpdateRecording()
{
	if (M5.BtnB.wasPressed()) { FailTurn("Cancelled", "Nothing was sent for translation."); return; }

	String error;
	if (!bridge.PumpAudio(M5.BtnA.isPressed(), error)) { FailTurn("Recording failed", error); return; }

	view.recordMs = bridge.RecordedMs();
	while (millis() - lastLevel >= 40)   // one bar per 40 ms block
	{
		lastLevel += 40;
		view.PushLevel(bridge.Level());
	}

	if (bridge.CaptureFinished())
	{
		SetLed(false);
		if (!bridge.FinishUpload(error)) { FailTurn("Recording failed", error); return; }
		waitStarted = millis();
		Show(Screen::Translating);
	}
}

void UpdateTranslating()
{
	if (M5.BtnB.wasPressed()) { FailTurn("Cancelled", "The translation was cancelled."); return; }
	if (WiFi.status() != WL_CONNECTED) { FailTurn("WiFi lost", "The connection dropped while translating."); return; }

	if (bridge.AnswerAvailable())
	{
		Entry entry;
		String error;
		if (!bridge.ReadAnswer(entry, view.lang1, view.lang2, CancelRequested, error))
		{
			FailTurn("Translation failed", error);
			return;
		}
		historyNewest = (historyNewest + 1) % cfg::HISTORY_SIZE;
		history[historyNewest] = entry;
		historySerial[historyNewest] = nextSerial++;
		if (historyCount < cfg::HISTORY_SIZE) historyCount++;
		view.demo = entry.demo;
		requireRelease = true;
		ShowHistory(0);
		if (hasVoice && cfg::SPEAK_AUTOMATICALLY) Speak();
	}
	else if (!bridge.Connected()) FailTurn("Translation failed", "The bridge closed the connection. Check its console on the PC.");
	else if (millis() - waitStarted > cfg::ANSWER_TIMEOUT_MS) FailTurn("Timed out", "No answer from the bridge. Check its connection to the API.");
}

// ------------------------------------------------------------------ idle screens and menu

void UpdateMenu()
{
	const bool done = M5.BtnC.wasClicked() || M5.BtnB.wasHold() ||
		(M5.BtnA.wasClicked() && view.menuCursor == MenuItem::Done);
	if (done)
	{
		SaveSettings();
		requireRelease = true;
		if (historyCount) ShowHistory(view.historyPos);
		else Show(view.wifi && view.bridge ? Screen::Ready : Screen::Connecting);
		return;
	}
	if (M5.BtnB.wasClicked())
	{
		view.menuCursor = (MenuItem)(((int)view.menuCursor + 1) % (int)MenuItem::Count);
		dirty = true;
	}
	if (M5.BtnA.wasClicked())
	{
		switch (view.menuCursor)
		{
		case MenuItem::Language1: view.lang1 = NextLanguage(view.lang1, view.lang2); break;
		case MenuItem::Language2: view.lang2 = NextLanguage(view.lang2, view.lang1); break;
		case MenuItem::Mode: view.mode = view.mode == Mode::Conversation ? Mode::OneWay : Mode::Conversation; break;
		default: break;
		}
		dirty = true;
	}
}

void UpdateIdle()
{
	// Connection status screen until both WiFi and the bridge are there
	const bool online = view.wifi && view.bridge;
	if (view.screen == Screen::Connecting && online) { view.status = ("Bridge " + bridge.Address()).c_str(); Show(Screen::Ready); }
	if (view.screen == Screen::Ready && !online) Show(Screen::Connecting);
	if (view.screen == Screen::Connecting)
	{
		const char* status = !view.wifi ? "Connecting to WiFi..." : "Looking for the bridge on the PC...";
		if (view.status != status) { view.status = status; dirty = true; }
	}

	if (M5.BtnB.wasHold())
	{
		StopSpeech();
		view.menuCursor = MenuItem::Language1;
		Show(Screen::Menu);
		return;
	}

	if (!M5.BtnA.isPressed()) requireRelease = false;
	if (!requireRelease && M5.BtnA.wasPressed())
	{
		requireRelease = true;
		BeginTurn();
		return;
	}

	if (M5.BtnB.wasClicked() && historyCount)
	{
		if (view.screen != Screen::Result) ShowHistory(0);
		else if (view.page + 1 < ui.Paginate(*view.entry)) { view.page++; dirty = true; }
		else { StopSpeech(); ShowHistory((view.historyPos + 1) % (int)historyCount); }
	}

	if (view.screen == Screen::Result && M5.BtnC.wasClicked())
	{
		if (view.speaking) StopSpeech();
		else Speak();
	}
	if (view.speaking && !M5.Speaker.isPlaying()) StopSpeech();
}

// ------------------------------------------------------------------ setup / loop

void SetupDisplay()
{
	if (M5.Display.height() > M5.Display.width()) M5.Display.setRotation(1);   // StickC: landscape
	M5.Display.setBrightness(cfg::SCREEN_BRIGHTNESS);

	UiFonts uiFonts = { &fonts::efontJA_12, &fonts::efontJA_16, &fonts::efontJA_16 };
#ifdef POCKET_LARGE_FONTS
	if (M5.Display.width() >= 320) uiFonts = { &fonts::efontJA_16, &fonts::efontJA_24, &fonts::efontJA_24 };
#endif

	// Draw off-screen and push whole frames: no flicker. Allocated before WiFi starts,
	// while the heap still has a 64 KB block (StickC Plus has no PSRAM).
	canvas.setPsram(psramFound());
	canvas.setColorDepth(16);
	useCanvas = canvas.createSprite(M5.Display.width(), M5.Display.height()) != nullptr;
	if (!useCanvas)
	{
		canvas.setColorDepth(8);
		useCanvas = canvas.createSprite(M5.Display.width(), M5.Display.height()) != nullptr;
	}
	if (useCanvas) ui.Begin(canvas, uiFonts);
	else ui.Begin(M5.Display, uiFonts);
}

void setup()
{
	auto config = M5.config();
	config.serial_baudrate = 115200;
	config.internal_mic = true;
	config.internal_imu = false;
	config.internal_rtc = false;
	M5.begin(config);
	M5.Speaker.end();   // only on while a translation is spoken

	const auto board = M5.getBoard();
	if (board == m5::board_t::board_M5StickC || board == m5::board_t::board_M5StickCPlus) { ledPin = 10; ledActiveLow = true; }
	if (board == m5::board_t::board_M5StickCPlus2) { ledPin = 19; ledActiveLow = false; }
	if (ledPin >= 0) { pinMode(ledPin, OUTPUT); SetLed(false); }

	hasVoice = (board == m5::board_t::board_M5StackCore2 || board == m5::board_t::board_M5StackCoreS3) && psramFound();
	view.canSpeak = hasVoice;
	view.threeButtons = board == m5::board_t::board_M5StackCore2;
	M5.BtnB.setHoldThresh(cfg::MENU_HOLD_MS);

	SetupDisplay();

	prefs.begin("translator", false);
	LoadSettings();

	configOk = ValidConfig();
	if (!configOk)
	{
		view.title = "Setup needed";
		view.body = "Copy secrets.example.h to secrets.h, enter your WiFi and the token of the bridge, and upload again.";
		view.error = true;
		Show(Screen::Setup);
		Render();
		return;
	}

	auto mic = M5.Mic.config();
	mic.sample_rate = cfg::SAMPLE_RATE;
	mic.magnification = cfg::MIC_GAIN;
	mic.noise_filter_level = 0;
	M5.Mic.config(mic);
	M5.Mic.end();   // only records while A is held

	bridge.Begin(DEVICE_TOKEN, BRIDGE_HOST, cfg::BRIDGE_PORT);
	WiFi.mode(WIFI_STA);
	WiFi.setAutoReconnect(true);
	WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

	Show(Screen::Connecting);
	Render();
	Serial.println("Pocket Translator ready");
}

void loop()
{
	M5.update();
	if (!configOk) { delay(100); return; }

	// Connection status for the header
	const bool wifi = WiFi.status() == WL_CONNECTED;
	if (!wifi && millis() - lastReconnect > 15000) { lastReconnect = millis(); WiFi.reconnect(); }
	if (wifi) bridge.Poll();
	if (wifi != view.wifi || bridge.Ready() != view.bridge || bridge.Demo() != view.demo)
	{
		view.wifi = wifi;
		view.bridge = bridge.Ready();
		view.demo = bridge.Demo();
		dirty = true;
	}
	if (lastBattery == 0 || millis() - lastBattery > cfg::BATTERY_REFRESH_MS)
	{
		lastBattery = millis();
		const int level = M5.Power.getBatteryLevel();
		if (level != view.battery) { view.battery = level; dirty = true; }
	}

	switch (view.screen)
	{
	case Screen::Recording: UpdateRecording(); break;
	case Screen::Translating: UpdateTranslating(); break;
	case Screen::Menu: UpdateMenu(); break;
	default: UpdateIdle(); break;
	}

	// Animated screens at ~30 fps, the rest only when something changed
	const bool animated = view.screen == Screen::Connecting || view.screen == Screen::Recording ||
		view.screen == Screen::Translating || view.speaking;
	if (dirty || (animated && millis() - lastFrame >= 33)) Render();
	delay(1);
}
