using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Reflection.Emit;
using HarmonyLib;
using Il2CppInterop.Runtime;

namespace ZsilBootstrap
{
    internal static class ZsilTrampolineAbiFix
    {
        private static readonly Dictionary<int, Type> s_structs = new Dictionary<int, Type>();
        private static ModuleBuilder s_module;
        private static Func<Type, Type> s_nativeType;

        public static void Install()
        {
            Type patcher = Type.GetType("Il2CppInterop.HarmonySupport.Il2CppDetourMethodPatcher, Il2CppInterop.HarmonySupport", true);
            Type helpers = Type.GetType("Il2CppInterop.Runtime.Injection.TrampolineHelpers, Il2CppInterop.Runtime", true);
            s_nativeType = (Func<Type, Type>)Delegate.CreateDelegate(typeof(Func<Type, Type>), AccessTools.Method(helpers, "NativeType"));

            var harmony = new Harmony("zsil.trampoline-abi");
            harmony.Patch(AccessTools.Method(patcher, "GenerateNativeToManagedTrampoline"),
                transpiler: new HarmonyMethod(typeof(ZsilTrampolineAbiFix), nameof(UseStructParameters)));
            harmony.Patch(AccessTools.Method(patcher, "EmitConvertArgumentToManaged"),
                transpiler: new HarmonyMethod(typeof(ZsilTrampolineAbiFix), nameof(UseArgumentAddress)));
        }

        private static IEnumerable<CodeInstruction> UseStructParameters(IEnumerable<CodeInstruction> instructions)
        {
            List<CodeInstruction> code = instructions.ToList();
            int replaced = 0;
            foreach (CodeInstruction instruction in code)
            {
                if (instruction.opcode != OpCodes.Ldftn || !(instruction.operand is MethodInfo method) || method.Name != "NativeType") continue;
                instruction.operand = AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(ParameterNativeType));
                replaced++;
            }
            if (replaced != 1) throw new InvalidOperationException("parameter type lookup not found, matches=" + replaced);
            return code;
        }

        private static IEnumerable<CodeInstruction> UseArgumentAddress(IEnumerable<CodeInstruction> instructions)
        {
            List<CodeInstruction> code = instructions.ToList();
            MethodInfo is64 = AccessTools.PropertyGetter(typeof(Environment), nameof(Environment.Is64BitProcess));
            int replaced = 0;
            foreach (CodeInstruction instruction in code)
            {
                if (instruction.opcode != OpCodes.Call || !Equals(instruction.operand, is64)) continue;
                instruction.operand = AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(PassesStructsByPointer));
                replaced++;
            }
            if (replaced == 0) throw new InvalidOperationException("struct argument load not found");
            return code;
        }

        private static bool PassesStructsByPointer() => false;

        private static Type ParameterNativeType(Type type)
        {
            if (type.IsByRef || !IsStructWrapper(type)) return s_nativeType(type);
            uint align = 0;
            int size = IL2CPP.il2cpp_class_value_size(Il2CppClassPointerStore.GetNativeClassPointer(type), ref align);
            return StructOfSize(size);
        }

        private static bool IsStructWrapper(Type type)
        {
            for (Type parent = type.BaseType; parent != null; parent = parent.BaseType)
            {
                if (parent.FullName == "Il2CppSystem.ValueType") return true;
            }
            return false;
        }

        private static Type StructOfSize(int size)
        {
            int words = (size + 7) / 8;
            lock (s_structs)
            {
                if (s_structs.TryGetValue(words, out Type type)) return type;
                s_module ??= AssemblyBuilder.DefineDynamicAssembly(new AssemblyName("ZsilAbiStructs"), AssemblyBuilderAccess.Run)
                    .DefineDynamicModule("ZsilAbiStructs");
                TypeBuilder builder = s_module.DefineType("ZsilAbiStruct" + words,
                    TypeAttributes.Public | TypeAttributes.SequentialLayout | TypeAttributes.Sealed, typeof(System.ValueType));
                for (int i = 0; i < words; i++) builder.DefineField("word" + i, typeof(long), FieldAttributes.Public);
                return s_structs[words] = builder.CreateType();
            }
        }
    }
}
