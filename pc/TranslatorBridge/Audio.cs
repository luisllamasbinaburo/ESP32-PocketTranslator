using System.Buffers.Binary;
using System.Text;

namespace TranslatorBridge;

public static class Audio
{
    public static async Task<byte[]> ReadLimited(Stream stream, int limit, CancellationToken ct)
    {
        using var buffer = new MemoryStream();
        byte[] chunk = new byte[8192];
        int n;
        while ((n = await stream.ReadAsync(chunk, ct)) > 0)
        {
            if (buffer.Length + n > limit) throw new SizeLimitException();
            buffer.Write(chunk, 0, n);
        }
        return buffer.ToArray();
    }

    public static bool IsSilent(byte[] pcm)
    {
        double sum = 0, squares = 0;
        int count = pcm.Length / 2;
        for (int i = 0; i + 1 < pcm.Length; i += 2)
        {
            short sample = BinaryPrimitives.ReadInt16LittleEndian(pcm.AsSpan(i));
            sum += sample;
            squares += (double)sample * sample;
        }
        // Remove DC offset so a stuck microphone does not count as voice.
        return count == 0 || Math.Sqrt(Math.Max(0, squares / count - Math.Pow(sum / count, 2))) < 60;
    }

    public static byte[] Wav(byte[] pcm)
    {
        byte[] wav = new byte[44 + pcm.Length];
        "RIFF"u8.CopyTo(wav);
        BinaryPrimitives.WriteInt32LittleEndian(wav.AsSpan(4), wav.Length - 8);
        "WAVEfmt "u8.CopyTo(wav.AsSpan(8));
        BinaryPrimitives.WriteInt32LittleEndian(wav.AsSpan(16), 16);
        BinaryPrimitives.WriteInt16LittleEndian(wav.AsSpan(20), 1);
        BinaryPrimitives.WriteInt16LittleEndian(wav.AsSpan(22), 1);
        BinaryPrimitives.WriteInt32LittleEndian(wav.AsSpan(24), Settings.SampleRate);
        BinaryPrimitives.WriteInt32LittleEndian(wav.AsSpan(28), Settings.SampleRate * 2);
        BinaryPrimitives.WriteInt16LittleEndian(wav.AsSpan(32), 2);
        BinaryPrimitives.WriteInt16LittleEndian(wav.AsSpan(34), 16);
        "data"u8.CopyTo(wav.AsSpan(36));
        BinaryPrimitives.WriteInt32LittleEndian(wav.AsSpan(40), pcm.Length);
        pcm.CopyTo(wav, 44);
        return wav;
    }

    /// <summary>Demo "speech": three soft notes, so the speaker path can be tested without an API key.</summary>
    public static byte[] Chime(int sampleRate)
    {
        double[] notes = [659.25, 783.99, 1046.5];
        int noteSamples = sampleRate * 22 / 100;
        byte[] pcm = new byte[notes.Length * noteSamples * 2];
        for (int n = 0; n < notes.Length; n++)
            for (int i = 0; i < noteSamples; i++)
            {
                double t = (double)i / sampleRate, envelope = Math.Exp(-6 * t) * Math.Min(1, i / 200.0);
                short sample = (short)(9000 * envelope * Math.Sin(2 * Math.PI * notes[n] * t));
                BinaryPrimitives.WriteInt16LittleEndian(pcm.AsSpan((n * noteSamples + i) * 2), sample);
            }
        return pcm;
    }

    public static string Clean(string text) => string.Concat(text.EnumerateRunes()
        .Where(r => !Rune.IsControl(r) || r.Value == '\n')
        .Select(r => r.ToString())).Trim();
}

public sealed class SizeLimitException : Exception;
public sealed class NoSpeechException : Exception;
public sealed class ProviderException(string message) : Exception(message);
