using System;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.Json.Nodes;
using HarmonyLib;
using Il2CppInterop.Runtime.InteropTypes.Arrays;

namespace ZsilBootstrap
{
    internal static class ZsilServerInfoFix
    {
        private const string HandlerType = "UnityEngine.Networking.DownloadHandler, UnityEngine.UnityWebRequestModule";
        private const string SourcePlatform = "windows";
        private const string TargetPlatform = "ios";
        private const int MaxLength = 65536;
        private static bool s_installed;

        public static void Install()
        {
            if (s_installed) return;
            MethodInfo getter = Type.GetType(HandlerType)?.GetProperty("data", BindingFlags.Public | BindingFlags.Instance)?.GetGetMethod();
            if (getter == null)
            {
                Console.WriteLine("[ZsilBootstrap] server info fix unavailable: DownloadHandler.data not found");
                return;
            }
            new Harmony("zsil.serverinfo").Patch(getter, postfix: new HarmonyMethod(typeof(ZsilServerInfoFix), nameof(AddTargetPlatform)));
            s_installed = true;
            Console.WriteLine("[ZsilBootstrap] server info fix installed");
        }

        private static void AddTargetPlatform(ref Il2CppStructArray<byte> __result)
        {
            try
            {
                if (__result == null || __result.Length < 2 || __result.Length > MaxLength || __result[0] != (byte)'[') return;
                byte[] bytes = __result;
                string patched = Rewrite(Encoding.UTF8.GetString(bytes));
                if (patched == null) return;
                __result = Encoding.UTF8.GetBytes(patched);
                Console.WriteLine("[ZsilBootstrap] added " + TargetPlatform + " entry to server info");
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] server info fix failed: " + ex.Message);
            }
        }

        internal static string Rewrite(string json)
        {
            if (!json.Contains("\"serverId\"") || !json.Contains("\"platform\"")) return null;
            if (!(JsonNode.Parse(json) is JsonArray servers)) return null;
            var entries = servers.OfType<JsonObject>().ToList();
            if (entries.Any(entry => (string)entry["platform"] == TargetPlatform)) return null;
            var sources = entries.Where(entry => (string)entry["platform"] == SourcePlatform).ToList();
            if (sources.Count == 0) return null;
            foreach (JsonObject source in sources)
            {
                var copy = (JsonObject)source.DeepClone();
                copy["platform"] = TargetPlatform;
                servers.Add((JsonNode)copy);
            }
            return servers.ToJsonString();
        }
    }
}
