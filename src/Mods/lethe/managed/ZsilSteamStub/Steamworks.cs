namespace Steamworks
{
    public struct AppId
    {
        public uint Value;

        public static implicit operator AppId(uint value) => new AppId { Value = value };

        public static implicit operator AppId(int value) => new AppId { Value = (uint)value };
    }

    public struct SteamId
    {
        public ulong Value;
    }

    public static class SteamClient
    {
        public static AppId AppId { get; set; }

        public static bool initialized { get; set; }

        public static void Init(uint appid, bool asyncCallbacks = true)
        {
        }
    }

    public class AuthTicket
    {
        public byte[] Data { get; set; }
    }

    public class ISteamUser
    {
        public SteamId GetSteamID() => default;
    }

    public static class SteamUser
    {
        public static AuthTicket GetAuthSessionTicket() => null;
    }
}
