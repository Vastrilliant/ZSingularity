using System;
using System.Collections.Generic;
using System.Reflection;
using System.Reflection.Emit;
using HarmonyLib;
using Il2CppInterop.Runtime;
using Il2CppInterop.Runtime.InteropTypes;
using Il2CppInterop.Runtime.Runtime;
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
        private static ConvertArgument s_convertArgument;
        private static readonly Dictionary<IntPtr, IntPtr> s_placeholders = new Dictionary<IntPtr, IntPtr>();

        private delegate void ConvertArgument(ILGenerator il, int argIndex, Type managedType, out LocalBuilder variable);

        public static void Install()
        {
            Type patcher = Type.GetType("Il2CppInterop.HarmonySupport.Il2CppDetourMethodPatcher, Il2CppInterop.HarmonySupport", true);
            Type helpers = Type.GetType("Il2CppInterop.Runtime.Injection.TrampolineHelpers, Il2CppInterop.Runtime", true);
            s_nativeType = (Func<Type, Type>)Delegate.CreateDelegate(typeof(Func<Type, Type>), AccessTools.Method(helpers, "NativeType"));

            s_hooks.Add(new ILHook(AccessTools.Method(patcher, "GenerateNativeToManagedTrampoline"), UseStructParameters));
            MethodInfo convert = AccessTools.Method(patcher, "EmitConvertArgumentToManaged");
            s_hooks.Add(new ILHook(convert, UseArgumentAddress));
            s_convertArgument = (ConvertArgument)Delegate.CreateDelegate(typeof(ConvertArgument), convert);
            s_hooks.Add(new ILHook(AccessTools.Method(patcher, "GenerateNativeToManagedTrampoline"), GuardObjectPointers));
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

        private static void GuardObjectPointers(ILContext il)
        {
            MethodReference instance = il.Import(AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(ConvertInstance)));
            MethodReference parameter = il.Import(AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(ConvertParameter)));
            int replaced = 0;
            foreach (Instruction instruction in il.Instrs)
            {
                if (instruction.OpCode != OpCodes.Call || !(instruction.Operand is MethodReference method) ||
                    method.Name != "EmitConvertArgumentToManaged") continue;
                instruction.Operand = replaced++ == 0 ? instance : parameter;
            }
            if (replaced != 2) throw new InvalidOperationException("argument conversions not found, matches=" + replaced);
        }

        private static void ConvertInstance(ILGenerator il, int argIndex, Type type, out LocalBuilder variable)
        {
            IntPtr klass = Il2CppClassPointerStore.GetNativeClassPointer(type);
            if (IsStructWrapper(type))
            {
                variable = null;
                il.Emit(System.Reflection.Emit.OpCodes.Ldc_I8, klass.ToInt64());
                il.Emit(System.Reflection.Emit.OpCodes.Conv_I);
                il.Emit(System.Reflection.Emit.OpCodes.Ldarg_S, argIndex);
                il.Emit(System.Reflection.Emit.OpCodes.Call, AccessTools.Method(typeof(IL2CPP), nameof(IL2CPP.il2cpp_value_box)));
                il.Emit(System.Reflection.Emit.OpCodes.Call,
                    AccessTools.Method(typeof(Il2CppObjectPool), nameof(Il2CppObjectPool.Get)).MakeGenericMethod(type));
                return;
            }
            il.Emit(System.Reflection.Emit.OpCodes.Ldarg_S, argIndex);
            il.Emit(System.Reflection.Emit.OpCodes.Ldc_I8, klass.ToInt64());
            il.Emit(System.Reflection.Emit.OpCodes.Conv_I);
            il.Emit(System.Reflection.Emit.OpCodes.Call, AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(InstanceOrPlaceholder)));
            il.Emit(System.Reflection.Emit.OpCodes.Starg_S, argIndex);
            s_convertArgument(il, argIndex, type, out variable);
        }

        private static void ConvertParameter(ILGenerator il, int argIndex, Type type, out LocalBuilder variable)
        {
            if (!type.IsByRef && !IsStructWrapper(type) && (type == typeof(string) || type.IsSubclassOf(typeof(Il2CppObjectBase))))
            {
                il.Emit(System.Reflection.Emit.OpCodes.Ldarg_S, argIndex);
                il.Emit(System.Reflection.Emit.OpCodes.Call, AccessTools.Method(typeof(ZsilTrampolineAbiFix), nameof(ObjectOrNull)));
                il.Emit(System.Reflection.Emit.OpCodes.Starg_S, argIndex);
            }
            s_convertArgument(il, argIndex, type, out variable);
        }

        private static bool IsObjectAddress(IntPtr pointer)
        {
            ulong address = unchecked((ulong)pointer.ToInt64());
            return address >= 0x100000000UL && (address & 7) == 0;
        }

        private static IntPtr ObjectOrNull(IntPtr pointer) => IsObjectAddress(pointer) ? pointer : IntPtr.Zero;

        private static IntPtr InstanceOrPlaceholder(IntPtr pointer, IntPtr klass)
        {
            if (IsObjectAddress(pointer)) return pointer;
            lock (s_placeholders)
            {
                if (s_placeholders.TryGetValue(klass, out IntPtr placeholder)) return placeholder;
                placeholder = IL2CPP.il2cpp_object_new(klass);
                IL2CPP.il2cpp_gchandle_new(placeholder, false);
                return s_placeholders[klass] = placeholder;
            }
        }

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
