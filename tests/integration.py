"""Exercise the real bridge, streamed audio, and API wire format without paid API calls."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from email import policy
from email.parser import BytesParser
import http.client
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
import math
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import threading
import time
import wave

ROOT = Path(__file__).resolve().parents[1]
DLL = ROOT / "pc/TranslatorBridge/bin/Release/net10.0/TranslatorBridge.dll"
TOKEN = "translator-offline-test-token-12345"
SIGNAL = struct.pack("<8000h", *(int(2400 * math.sin(i * 0.13)) for i in range(8000)))
checks = 0


def check(condition, name):
    global checks
    assert condition, name
    checks += 1
    print("PASS", name, flush=True)


def request(port, body=SIGNAL, *, method="POST", path="/api/translate", token=TOKEN,
            source="es", target="en", mime="application/octet-stream", chunked=False, mode=None,
            language=None):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=15)
    headers = {"Content-Type": mime, "X-Device-Token": token,
               "X-Source-Language": source, "X-Target-Language": target}
    if mode is not None:
        headers["X-Mode"] = mode
    if language is not None:
        headers["X-Language"] = language
    try:
        if chunked:
            payload = body
            body = (payload[i:i + 1280] for i in range(0, len(payload), 1280))
        conn.request(method, path, body=body, headers=headers, encode_chunked=chunked)
        response = conn.getresponse()
        return response.status, dict(response.getheaders()), response.read()
    finally:
        conn.close()


def speech(port, text="Where is the train station?", language="en", **kwargs):
    kwargs.setdefault("mime", "text/plain; charset=utf-8")
    return request(port, text.encode("utf-8"), path="/api/speech", language=language, **kwargs)


def discover(udp_port, probe=b"POCKET-TRANSLATOR?"):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.settimeout(2)
        sock.sendto(probe, ("127.0.0.1", udp_port))
        try:
            return sock.recvfrom(128)[0].decode()
        except socket.timeout:
            return None


DISCOVERY = {}


@contextmanager
def bridge(demo, api_base=None):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        DISCOVERY["port"] = sock.getsockname()[1]
    env = dict(os.environ, TRANSLATOR_TOKEN=TOKEN, TRANSLATOR_DEMO=str(demo).lower(),
               OPENAI_API_KEY="offline-fake-key", ASPNETCORE_URLS=f"http://127.0.0.1:{port}",
               TRANSLATOR_STT_MODEL="gpt-transcribe", TRANSLATOR_TEXT_MODEL="gpt-4.1-mini",
               TRANSLATOR_TTS_MODEL="gpt-4o-mini-tts", TRANSLATOR_TTS_VOICE="alloy",
               TRANSLATOR_DISCOVERY_PORT=str(DISCOVERY["port"]))
    env.pop("TRANSLATOR_API_BASE", None)
    if api_base:
        env["TRANSLATOR_API_BASE"] = api_base
    if demo:
        env.pop("OPENAI_API_KEY", None)
    with tempfile.TemporaryFile(mode="w+b") as log:
        process = subprocess.Popen(["dotnet", str(DLL)], cwd=ROOT, env=env,
                                   stdout=log, stderr=subprocess.STDOUT)
        try:
            for _ in range(100):
                try:
                    status, _, _ = request(port, b"", method="GET", path="/health")
                    if status == 200:
                        break
                except OSError:
                    pass
                if process.poll() is not None:
                    log.seek(0)
                    raise RuntimeError(log.read().decode(errors="replace"))
                time.sleep(0.1)
            else:
                log.seek(0)
                raise RuntimeError("Server startup failed:\n" + log.read().decode(errors="replace"))
            yield port
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


class MockApi(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    fault = None
    stt_calls = 0
    chat_calls = 0
    transcript = "¿Dónde está la estación de tren?"
    translation = "Where is the train station?"
    captured_pcm = None
    languages = None
    messages = None
    response_format = None
    detected = "en"
    speech_request = None
    speech_pcm = struct.pack("<2400h", *(int(3000 * math.sin(i * 0.2)) for i in range(2400)))
    entered = threading.Event()
    release = threading.Event()

    def log_message(self, *_):
        pass

    def reply(self, body, status=200):
        raw = json.dumps(body, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(raw)
        self.close_connection = True

    def do_POST(self):
        cls = type(self)
        if self.headers.get("Transfer-Encoding") == "chunked":
            chunks = []
            while True:
                size = int(self.rfile.readline().strip(), 16)
                if size == 0:
                    assert self.rfile.readline() == b"\r\n"
                    break
                chunks.append(self.rfile.read(size))
                assert self.rfile.read(2) == b"\r\n"
            raw = b"".join(chunks)
        else:
            raw = self.rfile.read(int(self.headers["Content-Length"]))
        assert self.headers["Authorization"] == "Bearer offline-fake-key"
        if self.path == "/v1/audio/transcriptions":
            cls.stt_calls += 1
            if cls.fault == "block":
                cls.entered.set()
                assert cls.release.wait(10)
            if cls.fault == "stt_error":
                self.reply({"error": "fake failure"}, 429)
                return
            mime = BytesParser(policy=policy.default).parsebytes(
                b"Content-Type: " + self.headers["Content-Type"].encode() + b"\r\n\r\n" + raw)
            parts, cls.languages = {}, []
            for part in mime.iter_parts():
                name = part.get_param("name", header="content-disposition")
                parts[name] = part.get_payload(decode=True)
                if name == "languages[]":
                    cls.languages.append(parts[name])
            assert parts["model"] == b"gpt-transcribe"
            assert "language" not in parts
            with wave.open(io.BytesIO(parts["file"])) as wav:
                assert (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) == (1, 2, 16000)
                cls.captured_pcm = wav.readframes(wav.getnframes())
            transcript = "" if cls.fault == "empty_stt" else cls.transcript
            if cls.fault == "long_stt":
                transcript = "a" * 1201
            self.reply({"text": transcript})
        elif self.path == "/v1/chat/completions":
            cls.chat_calls += 1
            data = json.loads(raw)
            assert data["store"] is False and data["model"] == "gpt-4.1-mini"
            assert data["max_completion_tokens"] >= 1000
            cls.messages = data["messages"]
            cls.response_format = data.get("response_format")
            if cls.fault == "chat_error":
                self.reply({"error": "fake failure"}, 500)
                return
            if cls.fault == "malformed":
                self.reply({"unexpected": True})
                return
            text = cls.translation
            if cls.response_format:
                text = json.dumps({"source": cls.detected, "translation": cls.translation}, ensure_ascii=False)
                if cls.fault == "bad_json":
                    text = "not json"
            if cls.fault == "empty_chat":
                text = ""
            if cls.fault == "long_chat":
                text = "x" * 2001
            self.reply({"choices": [{"finish_reason": "length" if cls.fault == "truncated" else "stop",
                                     "message": {"content": text}}]})
        elif self.path == "/v1/audio/speech":
            cls.speech_request = json.loads(raw)
            if cls.fault == "tts_error":
                self.reply({"error": "fake failure"}, 500)
                return
            self.send_response(200)
            self.send_header("Content-Type", "audio/pcm")
            self.send_header("Content-Length", str(len(cls.speech_pcm)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(cls.speech_pcm)
            self.close_connection = True
        else:
            self.reply({}, 404)


def main():
    if not DLL.is_file():
        raise SystemExit("Build first: dotnet build pc/TranslatorBridge -c Release")
    with bridge(True) as port:
        status, _, body = request(port, b"", method="GET", path="/health", token="")
        check(status == 200 and json.loads(body)["mode"] == "demo", "Demo starts without API key")
        check(request(port, token="wrong")[0] == 401, "Wrong token rejected")
        check(request(port, token="")[0] == 401, "Missing token rejected")
        check(request(port, mime="audio/wav")[0] == 415, "Wrong audio content type rejected")
        check(request(port, source="xx")[0] == 400, "Unknown source rejected")
        check(request(port, target="xx")[0] == 400, "Unknown target rejected")
        check(request(port, source="en", target="en")[0] == 400, "Identical languages rejected")
        check(request(port, source="")[0] == 400, "Missing language rejected")
        check(request(port, b"")[0] == 400, "Empty recording rejected")
        check(request(port, SIGNAL[:7998])[0] == 400, "Under 250 ms rejected")
        check(request(port, SIGNAL + b"\x00")[0] == 400, "Odd PCM byte count rejected")
        check(request(port, b"\x00" * 8000)[0] == 422, "Silence rejected")
        check(request(port, struct.pack("<4000h", *([4000] * 4000)))[0] == 422, "DC fault rejected as silence")
        check(request(port, b"\x00" * 640002)[0] == 413, "Content-Length above 20 seconds rejected")
        status, headers, body = request(port, SIGNAL, chunked=True)
        result = json.loads(body)
        check(status == 200 and result["demo"] is True, "Chunked streaming from Stick accepted")
        check(result["source"] == "es" and result["target"] == "en", "Response echoes direction")
        check(result["translation"] == MockApi.translation, "Fixed demo translation returned")
        check(headers.get("Content-Length") == str(len(body)), "Explicit response length matches bytes")
        check(headers.get("Cache-Control") == "no-store", "Translations are not cached")
        check("application/json" in headers.get("Content-Type", ""), "Response is JSON")
        check(request(port, SIGNAL[:8000])[0] == 200, "Exactly 250 ms accepted")
        check(request(port, SIGNAL * 40, chunked=True)[0] == 200, "Exactly 20 seconds streamed without PSRAM")
        for language in ("en", "fr", "de", "it", "pt"):
            status, _, body = request(port, source=language, target="es")
            check(status == 200 and json.loads(body)["target"] == "es", f"Reverse direction {language} > es")
        status, _, body = request(port, mode="conversation", chunked=True)
        check(status == 200 and json.loads(body)["source"] == "es", "Conversation mode accepted in demo")
        check(request(port, mode="sideways")[0] == 400, "Unknown mode rejected")

        status, headers, body = speech(port)
        check(status == 200 and headers.get("X-Sample-Rate") == "24000", "Demo speech returns 24 kHz PCM")
        check(len(body) > 4800 and len(body) % 2 == 0 and headers.get("Content-Length") == str(len(body)),
              "Demo speech has an explicit, even length")
        check(speech(port, language="xx")[0] == 400, "Speech with unknown language rejected")
        check(speech(port, text="  ")[0] == 400, "Empty speech text rejected")
        check(speech(port, mime="application/json")[0] == 415, "Speech needs text/plain")
        check(speech(port, token="wrong")[0] == 401, "Speech needs the token")
        check(request(port, b"\xff\xfe", path="/api/speech", mime="text/plain", language="en")[0] == 400,
              "Speech text must be UTF-8")

        check(discover(DISCOVERY["port"]) == f"POCKET-TRANSLATOR {port} demo", "Discovery answers with port and mode")
        check(discover(DISCOVERY["port"], b"HELLO") is None, "Discovery ignores other packets")

    server = ThreadingHTTPServer(("127.0.0.1", 0), MockApi)
    worker = threading.Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with bridge(False, f"http://127.0.0.1:{server.server_port}/v1/") as port:
            status, _, body = request(port, chunked=True)
            result = json.loads(body)
            check(status == 200 and result["demo"] is False, "Real API pipeline works against local mock")
            check(MockApi.captured_pcm == SIGNAL, "WAV payload preserves all signed PCM samples")
            check(MockApi.languages == [b"es"], "Transcription receives languages[] hint")
            check(result["transcript"] == MockApi.transcript, "UTF-8 transcription preserved")
            check(MockApi.messages[1]["content"] == MockApi.transcript, "Translator receives original text")
            prompt = MockApi.messages[0]["content"]
            check("Spanish" in prompt and "English" in prompt and "Do not answer" in prompt,
                  "Translation prompt sets direction and treats speech as text")
            request(port, source="en", target="fr")
            check(MockApi.languages == [b"en"] and "French" in MockApi.messages[0]["content"],
                  "Changing direction updates both API stages")
            check(MockApi.response_format is None, "One-way translation asks for plain text")

            MockApi.translation = "¿Dónde está la estación de tren?"
            MockApi.detected = "en"
            status, _, body = request(port, mode="conversation", chunked=True)
            result = json.loads(body)
            check(status == 200 and MockApi.languages == [b"es", b"en"], "Conversation hints both languages")
            check(MockApi.response_format["json_schema"]["schema"]["properties"]["source"]["enum"] == ["es", "en"],
                  "Conversation constrains detection to the pair")
            check(result["source"] == "en" and result["target"] == "es", "Detected English is translated into Spanish")
            MockApi.detected = "es"
            result = json.loads(request(port, mode="conversation")[2])
            check(result["source"] == "es" and result["target"] == "en", "Detected Spanish is translated into English")
            MockApi.detected = "fr"
            check(request(port, mode="conversation")[0] == 502, "Detection outside the pair rejected")
            MockApi.detected = "en"
            MockApi.fault = "bad_json"
            check(request(port, mode="conversation")[0] == 502, "Invalid detection JSON rejected")
            MockApi.fault = None

            status, headers, body = speech(port, "Où est la gare ?", "fr")
            check(status == 200 and body == MockApi.speech_pcm, "Speech PCM passed through unchanged")
            check(MockApi.speech_request["response_format"] == "pcm" and MockApi.speech_request["input"] == "Où est la gare ?"
                  and MockApi.speech_request["voice"] == "alloy" and "French" in MockApi.speech_request["instructions"],
                  "Speech request asks for PCM in the right language")
            MockApi.fault = "tts_error"
            check(speech(port)[0] == 502, "Speech provider fault handled")
            MockApi.fault = None
            check(discover(DISCOVERY["port"]) == f"POCKET-TRANSLATOR {port} api", "Discovery reports API mode")

            MockApi.translation = "Où est la gare ? À côté du café."
            status, _, body = request(port, target="fr")
            check(status == 200 and json.loads(body)["translation"] == MockApi.translation,
                  "Accents survive API and bridge JSON")
            for fault, expected in (("stt_error", 502), ("empty_stt", 422), ("long_stt", 502),
                                    ("chat_error", 502), ("empty_chat", 502), ("long_chat", 502),
                                    ("truncated", 502), ("malformed", 502)):
                MockApi.fault = fault
                before = MockApi.chat_calls
                check(request(port)[0] == expected, f"Provider fault handled: {fault}")
                if fault in ("stt_error", "empty_stt", "long_stt"):
                    check(before == MockApi.chat_calls, f"No translation call after {fault}")
            MockApi.fault = "block"
            MockApi.entered.clear()
            MockApi.release.clear()
            with ThreadPoolExecutor(max_workers=1) as pool:
                first = pool.submit(request, port)
                try:
                    check(MockApi.entered.wait(5), "First request reaches provider")
                    check(request(port)[0] == 409, "Concurrent recordings rejected as busy")
                finally:
                    MockApi.release.set()
                check(first.result()[0] == 200, "First translation completes after busy response")
            MockApi.fault = None
            check(request(port)[0] == 200, "Gate recovers after provider failures")
    finally:
        MockApi.release.set()
        server.shutdown()
        server.server_close()
        worker.join(timeout=3)
    print(f"{checks} checks passed. No external API calls made.")


if __name__ == "__main__":
    main()
