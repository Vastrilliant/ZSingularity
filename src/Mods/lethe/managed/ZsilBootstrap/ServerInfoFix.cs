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
        private const string ApplicationType = "UnityEngine.Application, UnityEngine.CoreModule";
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
                string version = Type.GetType(ApplicationType)?.GetProperty("version", BindingFlags.Public | BindingFlags.Static)?.GetValue(null) as string;
                string patched = Rewrite(Encoding.UTF8.GetString(bytes), version);
                if (patched == null) return;
                __result = Encoding.UTF8.GetBytes(patched);
                Console.WriteLine("[ZsilBootstrap] added " + TargetPlatform + " server info for client " + version);
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] server info fix failed: " + ex.Message);
            }
        }

        internal static string Rewrite(string json, string version)
        {
            if (!json.Contains("\"serverId\"") || !json.Contains("\"platform\"")) return null;
            if (!(JsonNode.Parse(json) is JsonArray servers)) return null;
            var entries = servers.OfType<JsonObject>().ToList();
            var targets = entries.Where(entry => (string)entry["platform"] == TargetPlatform).ToList();
            bool changed = false;
            if (targets.Count == 0)
            {
                foreach (JsonObject source in entries.Where(entry => (string)entry["platform"] == SourcePlatform))
                {
                    var copy = (JsonObject)source.DeepClone();
                    copy["platform"] = TargetPlatform;
                    servers.Add((JsonNode)copy);
                    targets.Add(copy);
                    changed = true;
                }
            }
            if (!string.IsNullOrEmpty(version))
            {
                foreach (JsonObject target in targets)
                {
                    if (!(target["versions"] is JsonArray versions) || versions.Any(item => (string)item == version)) continue;
                    versions.Add((JsonNode)JsonValue.Create(version));
                    changed = true;
                }
            }
            return changed ? servers.ToJsonString() : null;
        }
    }
}
