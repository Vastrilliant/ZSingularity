using System;
using System.Collections.Generic;
using System.Reflection;
using System.Reflection.Emit;
using HarmonyLib;
using Il2CppInterop.Runtime;
using Mono.Cecil;
using Mono.Cecil.Cil;
using MonoMod.Cil;
using MonoMod.RuntimeDetour;
using FieldAttributes = System.Reflection.FieldAttributes;
using OpCodes = Mono.Cecil.Cil.OpCodes;
using TypeAttributes = System.Reflection.TypeAttributes;

namespace ZsilBootstrap
{
    internal static class ZsilTrampolineAbiFix
    {
        private static readonly Dictionary<int, Type> s_structs = new Dictionary<int, Type>();
        private static readonly List<ILHook> s_hooks = new List<ILHook>();
        private static ModuleBuilder s_module;
        private static Func<Type, Type> s_nativeType;

        public static void Install()
        {
            Type patcher = Type.GetType("Il2CppInterop.HarmonySupport.Il2CppDetourMethodPatcher, Il2CppInterop.HarmonySupport", true);
            Type helpers = Type.GetType("Il2CppInterop.Runtime.Injection.TrampolineHelpers, Il2CppInterop.Runtime", true);
            s_nativeType = (Func<Type, Type>)Delegate.CreateDelegate(typeof(Func<Type, Type>), AccessTools.Method(helpers, "NativeType"));

            s_hooks.Add(new ILHook(AccessTools.Method(patcher, "GenerateNativeToManagedTrampoline"), UseStructParameters));
            s_hooks.Add(new ILHook(AccessTools.Method(patcher, "EmitConvertArgumentToManaged"), UseArgumentAddress));
            Console.WriteLine("[ZsilBootstrap] trampoline ABI fix installed");
        }

        private static void UseStructParameters(ILContext il)
        {
            MethodReference replacement = il.Import(AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(ParameterNativeType)));
            int replaced = 0;
            foreach (Instruction instruction in il.Instrs)
            {
                if (instruction.OpCode != OpCodes.Ldftn || !(instruction.Operand is MethodReference method) || method.Name != "NativeType") continue;
                instruction.Operand = replacement;
                replaced++;
            }
            if (replaced != 1) throw new InvalidOperationException("parameter type lookup not found, matches=" + replaced);
        }

        private static void UseArgumentAddress(ILContext il)
        {
            MethodReference replacement = il.Import(AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(PassesStructsByPointer)));
            int replaced = 0;
            foreach (Instruction instruction in il.Instrs)
            {
                if (instruction.OpCode != OpCodes.Call || !(instruction.Operand is MethodReference method) ||
                    method.Name != "get_Is64BitProcess" || method.DeclaringType.FullName != "System.Environment") continue;
                instruction.Operand = replacement;
                replaced++;
            }
            if (replaced == 0) throw new InvalidOperationException("struct argument load not found");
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
