using System;
using System.Diagnostics;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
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
                var module = (ProcessModule)RuntimeHelpers.GetUninitializedObject(typeof(ProcessModule));
                Set(module, nameof(ProcessModule.FileName), path);
                Set(module, nameof(ProcessModule.ModuleName), "UnityFramework");
                Set(module, nameof(ProcessModule.BaseAddress), header);
                Set(module, nameof(ProcessModule.ModuleMemorySize), TextSize(header));
                return module;
            }
            throw new InvalidOperationException("UnityFramework is not loaded");
        }

        private static void Set(ProcessModule module, string name, object value)
        {
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
            Type type = typeof(ProcessModule);
            PropertyInfo property = type.GetProperty(name, flags);
            if (property != null && property.CanWrite)
            {
                property.SetValue(module, value);
                return;
            }
            FieldInfo field = type.GetField("<" + name + ">k__BackingField", flags) ??
                              type.GetField("_" + char.ToLowerInvariant(name[0]) + name.Substring(1), flags);
            if (field == null)
            {
                throw new MissingFieldException("ProcessModule." + name + " has no setter; fields: " +
                                                string.Join(", ", type.GetFields(flags).Select(f => f.Name)));
            }
            field.SetValue(module, value);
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
