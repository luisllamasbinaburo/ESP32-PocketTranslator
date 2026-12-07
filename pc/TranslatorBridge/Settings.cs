namespace TranslatorBridge;

/// <summary>Configuration, read from environment variables (see config/local.example.ps1).</summary>
public sealed record Settings
{
    public const int SampleRate = 16000;
    public const int MaxAudioBytes = SampleRate * 2 * 20;
    public const int SpeechSampleRate = 24000;
    public const int MaxSpeechBytes = SpeechSampleRate * 2 * 40;
    public const int MaxSpeechTextBytes = 8192;
    public const int MaxTranscriptRunes = 1200;
    public const int MaxTranslationRunes = 2000;
    public const int MaxResponseBytes = 20000;
    public const string DiscoveryProbe = "POCKET-TRANSLATOR?";
    public const string DiscoveryReply = "POCKET-TRANSLATOR";

    public static readonly IReadOnlyDictionary<string, string> Languages = new Dictionary<string, string>
    {
        ["es"] = "Spanish", ["en"] = "English", ["fr"] = "French",
        ["de"] = "German", ["it"] = "Italian", ["pt"] = "Portuguese"
    };

    public string Token { get; init; } = "";
    public string ApiKey { get; init; } = "";
    public bool Demo { get; init; }
    public string SttModel { get; init; } = "gpt-transcribe";
    public string TranslationModel { get; init; } = "gpt-4.1-mini";
    public string TtsModel { get; init; } = "gpt-4o-mini-tts";
    public string TtsVoice { get; init; } = "alloy";
    public Uri ApiBase { get; init; } = new("https://api.openai.com/v1/");
    public string Urls { get; init; } = "http://0.0.0.0:5059";
    public int HttpPort { get; init; } = 5059;
    public int DiscoveryPort { get; init; } = 5059;

    public static Settings Load()
    {
        static string Env(string key, string fallback = "") =>
            Environment.GetEnvironmentVariable(key) is { Length: > 0 } v ? v : fallback;

        string urls = Env("ASPNETCORE_URLS", "http://0.0.0.0:5059");
        var result = new Settings
        {
            Token = Env("TRANSLATOR_TOKEN"),
            ApiKey = Env("OPENAI_API_KEY"),
            Demo = Env("TRANSLATOR_DEMO", "false").Equals("true", StringComparison.OrdinalIgnoreCase),
            SttModel = Env("TRANSLATOR_STT_MODEL", "gpt-transcribe"),
            TranslationModel = Env("TRANSLATOR_TEXT_MODEL", "gpt-4.1-mini"),
            TtsModel = Env("TRANSLATOR_TTS_MODEL", "gpt-4o-mini-tts"),
            TtsVoice = Env("TRANSLATOR_TTS_VOICE", "alloy"),
            ApiBase = new Uri(Env("TRANSLATOR_API_BASE", "https://api.openai.com/v1/"), UriKind.Absolute),
            Urls = urls,
            HttpPort = PortOf(urls),
            DiscoveryPort = int.TryParse(Env("TRANSLATOR_DISCOVERY_PORT", "5059"), out int dp) ? dp : -1
        };

        if (result.Token.Length is < 16 or > 128 || result.Token.Any(c => c < 33 || c > 126))
            throw new InvalidOperationException("TRANSLATOR_TOKEN must be 16-128 printable ASCII characters without spaces.");
        if (!result.Demo && string.IsNullOrWhiteSpace(result.ApiKey))
            throw new InvalidOperationException("OPENAI_API_KEY is missing. To try without an API key use TRANSLATOR_DEMO=true.");
        if ((result.ApiBase.Scheme != "https" && !(result.ApiBase.Scheme == "http" && result.ApiBase.IsLoopback)) ||
            !result.ApiBase.AbsolutePath.EndsWith('/') || result.ApiBase.UserInfo.Length != 0 ||
            result.ApiBase.Query.Length != 0 || result.ApiBase.Fragment.Length != 0)
            throw new InvalidOperationException("TRANSLATOR_API_BASE needs HTTPS and a trailing /. Plain HTTP is only allowed on loopback, for tests.");
        if (result.DiscoveryPort is < 0 or > 65535)
            throw new InvalidOperationException("TRANSLATOR_DISCOVERY_PORT must be 1-65535, or 0 to disable discovery.");
        return result;
    }

    // Port of the first URL in ASPNETCORE_URLS ("http://0.0.0.0:5059;http://..." -> 5059)
    private static int PortOf(string urls)
    {
        string first = urls.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).FirstOrDefault() ?? "";
        first = first.Replace("://*", "://localhost").Replace("://+", "://localhost");
        return Uri.TryCreate(first, UriKind.Absolute, out var uri) ? uri.Port : 5059;
    }
}
