using System;
using System.Reflection;
using HarmonyLib.Public.Patching;
using MonoMod.Utils;

namespace ZsilBootstrap
{
    internal sealed class ZsilStubPatcher : MethodPatcher
    {
        private const string SteamStubName = "Facepunch.Steamworks.Win64";
        private static bool s_installed;

        private ZsilStubPatcher(MethodBase original) : base(original)
        {
        }

        public override DynamicMethodDefinition PrepareOriginal() => null;

        public override MethodBase DetourTo(MethodBase replacement) => Original;

        public override DynamicMethodDefinition CopyOriginal() => null;

        public static void Install()
        {
            if (s_installed) return;
            s_installed = true;
            PatchManager.ResolvePatcher += TryResolve;
            try
            {
                Assembly.Load(SteamStubName);
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] Steamworks stub not loaded: " + ex.Message);
            }
        }

        private static void TryResolve(object sender, PatchManager.PatcherResolverEventArgs args)
        {
            Type type = args.Original?.DeclaringType;
            if (type == null) return;
            bool steam = type.Assembly.GetName().Name == SteamStubName;
            bool forwarder = type.FullName == "UnityEngine.Networking.UnityWebRequest" &&
                             args.Original.Name == "Post" && IsStringPair(args.Original);
            if (steam || forwarder) args.MethodPatcher = new ZsilStubPatcher(args.Original);
        }

        private static bool IsStringPair(MethodBase method)
        {
            ParameterInfo[] parameters = method.GetParameters();
            return parameters.Length == 2 && parameters[0].ParameterType == typeof(string) &&
                   parameters[1].ParameterType == typeof(string);
        }
    }
}
