using System;
using System.Diagnostics;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using HarmonyLib;

namespace ZsilBootstrap
{
    internal static class ZsilModuleShim
    {
        [DllImport("__Internal")]
        private static extern uint _dyld_image_count();

        [DllImport("__Internal")]
        private static extern IntPtr _dyld_get_image_name(uint index);

        [DllImport("__Internal")]
        private static extern IntPtr _dyld_get_image_header(uint index);

        private const int SegmentCommand64 = 0x19;
        private static ProcessModule s_module;

        public static void Install()
        {
            s_module = CreateModule();
            MethodInfo getter = AccessTools.PropertyGetter(typeof(Process), nameof(Process.Modules));
            new Harmony("zsil.modules").Patch(getter, postfix: new HarmonyMethod(typeof(ZsilModuleShim), nameof(Postfix)));
            int visible = Process.GetCurrentProcess().Modules.Cast<ProcessModule>().Count(m => m.ModuleName == "UnityFramework");
            Console.WriteLine("[ZsilBootstrap] UnityFramework module at 0x" + s_module.BaseAddress.ToString("X") +
                              " size=0x" + s_module.ModuleMemorySize.ToString("X") + " visible=" + visible);
        }

        private static void Postfix(ref ProcessModuleCollection __result)
        {
            var modules = __result.Cast<ProcessModule>().ToList();
            if (modules.Any(m => m.ModuleName == s_module.ModuleName)) return;
            modules.Add(s_module);
            __result = new ProcessModuleCollection(modules.ToArray());
        }

        private static ProcessModule CreateModule()
        {
            uint count = _dyld_image_count();
            for (uint i = 0; i < count; i++)
            {
                string path = Marshal.PtrToStringUTF8(_dyld_get_image_name(i));
                if (path == null || !path.EndsWith("/UnityFramework", StringComparison.Ordinal)) continue;
                IntPtr header = _dyld_get_image_header(i);
                const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
                var module = (ProcessModule)Activator.CreateInstance(typeof(ProcessModule), flags, null, new object[] { path, "UnityFramework" }, null);
                typeof(ProcessModule).GetProperty(nameof(ProcessModule.BaseAddress)).SetValue(module, header);
                typeof(ProcessModule).GetProperty(nameof(ProcessModule.ModuleMemorySize)).SetValue(module, TextSize(header));
                return module;
            }
            throw new InvalidOperationException("UnityFramework is not loaded");
        }

        private static int TextSize(IntPtr header)
        {
            int commands = Marshal.ReadInt32(header, 16);
            int offset = 32;
            for (int i = 0; i < commands; i++)
            {
                if (Marshal.ReadInt32(header, offset) == SegmentCommand64 &&
                    Marshal.PtrToStringAnsi(header + offset + 8, 16).TrimEnd('\0') == "__TEXT")
                {
                    return checked((int)Marshal.ReadInt64(header, offset + 32));
                }
                offset += Marshal.ReadInt32(header, offset + 4);
            }
            throw new InvalidOperationException("UnityFramework has no __TEXT segment");
        }
    }
}
