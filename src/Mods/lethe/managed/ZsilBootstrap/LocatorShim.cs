using System;
using System.Reflection;
using System.Runtime.InteropServices;
using HarmonyLib;

namespace ZsilBootstrap
{
    internal static class ZsilLocatorShim
    {
        [DllImport("__Internal")]
        private static extern IntPtr zsil_il2cpp_locate(string name);

        private const string Namespace = "Il2CppInterop.Runtime.Injection.";

        public static void Install()
        {
            var harmony = new Harmony("zsil.locator");
            var prefix = new HarmonyMethod(typeof(ZsilLocatorShim), nameof(FindTargetMethod));
            Patch(harmony, prefix, "GenericMethod_GetMethod_Unity6_Hook");
            Patch(harmony, prefix, "MetadataCache_GetTypeInfoFromTypeDefinitionIndex_Hook");
            Patch(harmony, prefix, "Class_GetFieldDefaultValue_Hook");
            Patch(harmony, prefix, "Class_FromIl2CppType_Hook");
            Patch(harmony, prefix, "Class_FromName_Hook");
            SetClassInit();
            Console.WriteLine("[ZsilBootstrap] ARM64 locator installed");
        }

        private static void Patch(Harmony harmony, HarmonyMethod prefix, string name)
        {
            Type type = AccessTools.TypeByName(Namespace + "Hooks." + name) ??
                        throw new TypeLoadException(name + " not found");
            harmony.Patch(AccessTools.Method(type, "FindTargetMethod"), prefix: prefix);
        }

        private static bool FindTargetMethod(object __instance, ref IntPtr __result)
        {
            Type type = __instance.GetType();
            string name = type.Name.Replace("_Unity6", "").Replace("_Hook", "");
            if (name == "GenericMethod_GetMethod")
            {
                ParameterInfo[] parameters = type.GetNestedType("MethodDelegate", BindingFlags.Public | BindingFlags.NonPublic)
                                                 .GetMethod("Invoke").GetParameters();
                Console.WriteLine("[ZsilBootstrap] GetMethod hook takes " + string.Join(", ", Array.ConvertAll(parameters, p => p.ParameterType.Name)));
                if (parameters.Length > 2)
                {
                    __result = IntPtr.Zero;
                    return false;
                }
            }
            __result = zsil_il2cpp_locate(name);
            return false;
        }

        private static void SetClassInit()
        {
            Type helpers = AccessTools.TypeByName(Namespace + "InjectorHelpers") ??
                           throw new TypeLoadException("InjectorHelpers not found");
            FieldInfo field = AccessTools.Field(helpers, "ClassInit") ??
                              throw new MissingFieldException("InjectorHelpers.ClassInit");
            IntPtr address = zsil_il2cpp_locate("Class_Init");
            if (address == IntPtr.Zero) throw new InvalidOperationException("Class::Init was not located");
            field.SetValue(null, Marshal.GetDelegateForFunctionPointer(address, field.FieldType));
        }
    }
}
