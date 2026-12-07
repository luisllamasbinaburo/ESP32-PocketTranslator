// Pocket Translator bridge: receives the device's audio over the LAN, calls the OpenAI API
// for speech-to-text, translation and (optionally) text-to-speech, and answers with JSON or PCM.
// The API key never leaves this PC.

using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using TranslatorBridge;

if (args.Contains("--help"))
{
    Console.WriteLine("""
        Pocket Translator bridge (.NET 10). Configuration through environment variables:
          TRANSLATOR_TOKEN           Shared with DEVICE_TOKEN on the device (16-128 ASCII, no spaces)
          OPENAI_API_KEY             API key, stays on this PC
          TRANSLATOR_DEMO            true: fixed sentence and a chime, no API calls
          TRANSLATOR_STT_MODEL       gpt-transcribe
          TRANSLATOR_TEXT_MODEL      gpt-4.1-mini (Chat Completions)
          TRANSLATOR_TTS_MODEL       gpt-4o-mini-tts
          TRANSLATOR_TTS_VOICE       alloy
          TRANSLATOR_DISCOVERY_PORT  5059 (UDP), 0 disables discovery
          ASPNETCORE_URLS            http://0.0.0.0:5059
        """);
    return;
}

var settings = Settings.Load();
var builder = WebApplication.CreateBuilder(args);
builder.WebHost.UseUrls(settings.Urls);
// Kestrel counts the chunk framing too: 500 audio blocks add ~3.5 kB on the wire.
// Audio.ReadLimited below enforces the exact decoded PCM limit.
builder.WebHost.ConfigureKestrel(k => k.Limits.MaxRequestBodySize = Settings.MaxAudioBytes + 8192);
builder.Services.AddSingleton(settings);
builder.Services.AddHostedService<Discovery>();
builder.Services.AddHttpClient<Translator>(client =>
{
    client.BaseAddress = settings.ApiBase;
    client.Timeout = Timeout.InfiniteTimeSpan;
});
var app = builder.Build();

using var translateGate = new SemaphoreSlim(1, 1);
using var speechGate = new SemaphoreSlim(1, 1);
byte[] expectedToken = SHA256.HashData(Encoding.UTF8.GetBytes(settings.Token));
var jsonOptions = new JsonSerializerOptions { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };

app.Use(async (context, next) =>
{
    context.Response.Headers.CacheControl = "no-store";
    if (context.Request.Path.StartsWithSegments("/api"))
    {
        string token = context.Request.Headers["X-Device-Token"].ToString();
        if (token.Length > 128 || !CryptographicOperations.FixedTimeEquals(expectedToken, SHA256.HashData(Encoding.UTF8.GetBytes(token))))
        {
            context.Response.StatusCode = 401;
            return;
        }
    }
    await next(context);
});

app.MapGet("/", () => Results.Text("Pocket Translator bridge. Status: /health", "text/plain"));
app.MapGet("/health", () => Results.Json(new
{
    status = "ok", mode = settings.Demo ? "demo" : "api", sample_rate = Settings.SampleRate,
    max_seconds = 20, languages = Settings.Languages.Keys, discovery_port = settings.DiscoveryPort
}));

// Audio in (PCM 16 kHz mono s16le, usually chunked), JSON out
app.MapPost("/api/translate", async (HttpContext context, Translator translator) =>
{
    if (!string.Equals(context.Request.ContentType, "application/octet-stream", StringComparison.OrdinalIgnoreCase))
        return Results.Problem("Send PCM mono s16le at 16000 Hz as application/octet-stream.", statusCode: 415);
    if (context.Request.ContentLength > Settings.MaxAudioBytes) return Results.StatusCode(413);
    string first = context.Request.Headers["X-Source-Language"].ToString();
    string second = context.Request.Headers["X-Target-Language"].ToString();
    string mode = context.Request.Headers["X-Mode"].ToString();
    if (!Settings.Languages.ContainsKey(first) || !Settings.Languages.ContainsKey(second) || first == second)
        return Results.Problem("Two different languages: es, en, fr, de, it or pt.", statusCode: 400);
    if (mode is not ("" or "one-way" or "conversation"))
        return Results.Problem("X-Mode must be one-way or conversation.", statusCode: 400);

    if (!await translateGate.WaitAsync(0, context.RequestAborted)) return Results.StatusCode(409);
    using var timeout = CancellationTokenSource.CreateLinkedTokenSource(context.RequestAborted);
    timeout.CancelAfter(TimeSpan.FromSeconds(30));   // recording + upload
    try
    {
        byte[] pcm = await Audio.ReadLimited(context.Request.Body, Settings.MaxAudioBytes, timeout.Token);
        if (pcm.Length < Settings.SampleRate / 2 || (pcm.Length & 1) != 0)
            return Results.Problem("Record between 250 ms and 20 seconds.", statusCode: 400);
        if (Audio.IsSilent(pcm)) return Results.Problem("No speech signal.", statusCode: 422);

        timeout.CancelAfter(TimeSpan.FromSeconds(90));   // shared deadline for the API calls
        var result = await translator.Translate(pcm, first, second, mode == "conversation", timeout.Token);
        byte[] json = JsonSerializer.SerializeToUtf8Bytes(new
        {
            source = result.Source, target = result.Target, transcript = result.Transcript,
            translation = result.Text, demo = settings.Demo
        }, jsonOptions);
        if (json.Length > Settings.MaxResponseBytes) throw new ProviderException("Answer too large for the device.");
        app.Logger.LogInformation("Translated {Seconds:0.0} s of audio, {Source} -> {Target}",
            pcm.Length / (2.0 * Settings.SampleRate), result.Source, result.Target);
        // Explicit Content-Length: the device never has to decode chunked answers
        return Results.Bytes(json, "application/json; charset=utf-8");
    }
    catch (SizeLimitException) { return Results.StatusCode(413); }
    catch (BadHttpRequestException e) { return Results.StatusCode(e.StatusCode); }
    catch (NoSpeechException) { return Results.StatusCode(422); }
    catch (OperationCanceledException) { return Results.StatusCode(context.RequestAborted.IsCancellationRequested ? 499 : 504); }
    catch (Exception e) when (e is ProviderException or HttpRequestException or JsonException or IOException or InvalidOperationException)
    {
        // Never log recordings, text, tokens, API keys or upstream answers
        app.Logger.LogWarning("Translation failed: {Type}. {Detail}", e.GetType().Name,
            e is ProviderException ? e.Message : "Check the connection and the API settings.");
        return Results.Problem("The API failed. Check the key, credit, models and connection on the PC.", statusCode: 502);
    }
    finally { translateGate.Release(); }
});

// UTF-8 text in, PCM 24 kHz mono s16le out (for boards with a speaker)
app.MapPost("/api/speech", async (HttpContext context, Translator translator) =>
{
    if (context.Request.ContentType?.StartsWith("text/plain", StringComparison.OrdinalIgnoreCase) != true)
        return Results.Problem("Send the text as text/plain; charset=utf-8.", statusCode: 415);
    string language = context.Request.Headers["X-Language"].ToString();
    if (!Settings.Languages.ContainsKey(language))
        return Results.Problem("X-Language: es, en, fr, de, it or pt.", statusCode: 400);

    if (!await speechGate.WaitAsync(0, context.RequestAborted)) return Results.StatusCode(409);
    using var timeout = CancellationTokenSource.CreateLinkedTokenSource(context.RequestAborted);
    timeout.CancelAfter(TimeSpan.FromSeconds(60));
    try
    {
        byte[] raw = await Audio.ReadLimited(context.Request.Body, Settings.MaxSpeechTextBytes, timeout.Token);
        string text;
        try { text = Audio.Clean(new UTF8Encoding(false, true).GetString(raw)); }
        catch (DecoderFallbackException) { return Results.Problem("The text is not valid UTF-8.", statusCode: 400); }
        if (text.Length == 0 || text.EnumerateRunes().Count() > Settings.MaxTranslationRunes)
            return Results.Problem("Empty or too long text.", statusCode: 400);

        byte[] pcm = await translator.Speak(text, language, timeout.Token);
        context.Response.Headers["X-Sample-Rate"] = Settings.SpeechSampleRate.ToString();
        return Results.Bytes(pcm, "application/octet-stream");
    }
    catch (SizeLimitException) { return Results.StatusCode(413); }
    catch (BadHttpRequestException e) { return Results.StatusCode(e.StatusCode); }
    catch (OperationCanceledException) { return Results.StatusCode(context.RequestAborted.IsCancellationRequested ? 499 : 504); }
    catch (Exception e) when (e is ProviderException or HttpRequestException or IOException or InvalidOperationException)
    {
        app.Logger.LogWarning("Speech failed: {Type}. {Detail}", e.GetType().Name,
            e is ProviderException ? e.Message : "Check the connection and the API settings.");
        return Results.Problem("The speech API failed.", statusCode: 502);
    }
    finally { speechGate.Release(); }
});

app.Lifetime.ApplicationStarted.Register(() =>
{
    // Helps when discovery is blocked and the device needs BRIDGE_HOST
    var addresses = NetworkInterface.GetAllNetworkInterfaces()
        .Where(n => n.OperationalStatus == OperationalStatus.Up && n.NetworkInterfaceType != NetworkInterfaceType.Loopback)
        .SelectMany(n => n.GetIPProperties().UnicastAddresses)
        .Where(a => a.Address.AddressFamily == AddressFamily.InterNetwork)
        .Select(a => a.Address.ToString());
    app.Logger.LogInformation("Bridge ready ({Mode}) on port {Port}. This PC: {Addresses}",
        settings.Demo ? "demo" : "api", settings.HttpPort, string.Join(", ", addresses));
});

await app.RunAsync();
