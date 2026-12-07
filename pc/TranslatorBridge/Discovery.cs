using System.Net;
using System.Net.Sockets;
using System.Text;

namespace TranslatorBridge;

/// <summary>
/// Answers the device's UDP broadcast "POCKET-TRANSLATOR?" with "POCKET-TRANSLATOR &lt;http port&gt; &lt;api|demo&gt;",
/// so the device finds the PC without an IP address in its secrets.h.
/// </summary>
public sealed class Discovery(Settings settings, ILogger<Discovery> logger) : BackgroundService
{
    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        if (settings.DiscoveryPort == 0) return;

        UdpClient udp;
        try
        {
            udp = new UdpClient(AddressFamily.InterNetwork);
            udp.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
            udp.Client.Bind(new IPEndPoint(IPAddress.Any, settings.DiscoveryPort));
        }
        catch (SocketException e)
        {
            logger.LogWarning("Discovery disabled: UDP port {Port} unavailable ({Error}). Set BRIDGE_HOST on the device.",
                settings.DiscoveryPort, e.SocketErrorCode);
            return;
        }

        using (udp)
        {
            byte[] reply = Encoding.ASCII.GetBytes($"{Settings.DiscoveryReply} {settings.HttpPort} {(settings.Demo ? "demo" : "api")}");
            logger.LogInformation("Discovery listening on UDP {Port}", settings.DiscoveryPort);
            while (!stoppingToken.IsCancellationRequested)
            {
                UdpReceiveResult probe;
                try { probe = await udp.ReceiveAsync(stoppingToken); }
                catch (OperationCanceledException) { break; }
                catch (SocketException) { continue; }   // e.g. ICMP port unreachable from an earlier reply

                if (probe.Buffer.Length > 64 || Encoding.ASCII.GetString(probe.Buffer).Trim() != Settings.DiscoveryProbe) continue;
                try
                {
                    await udp.SendAsync(reply, probe.RemoteEndPoint, stoppingToken);
                    logger.LogInformation("Device at {Address} found the bridge", probe.RemoteEndPoint.Address);
                }
                catch (SocketException) { }
            }
        }
    }
}
