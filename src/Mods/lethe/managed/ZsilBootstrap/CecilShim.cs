using System;
using System.Collections;
using System.Reflection;
using System.Reflection.Emit;
using HarmonyLib;
using Mono.Cecil.Cil;

namespace ZsilBootstrap
{
    internal static class ZsilCecilShim
    {
        private static ConstructorInfo builderConstructor;
        private static FieldInfo positionField;
        private static FieldInfo pinnedField;
        private static FieldInfo processorField;
        private static FieldInfo variablesField;

        public static void Install()
        {
            Type builder = typeof(object).Assembly.GetType("System.Reflection.Emit.RuntimeLocalBuilder");
            if (builder == null) return;

            Type generator = AccessTools.TypeByName("MonoMod.Utils.Cil.CecilILGenerator") ??
                             throw new TypeLoadException("CecilILGenerator not found");
            builderConstructor = builder.GetConstructor(BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public,
                                     null, new[] { typeof(Type), typeof(ILGenerator) }, null) ??
                                 throw new MissingMethodException("RuntimeLocalBuilder..ctor");
            positionField = AccessTools.Field(builder, "position") ?? throw new MissingFieldException("RuntimeLocalBuilder.position");
            pinnedField = AccessTools.Field(builder, "is_pinned") ?? throw new MissingFieldException("RuntimeLocalBuilder.is_pinned");
            processorField = AccessTools.Field(generator, "IL") ?? throw new MissingFieldException("CecilILGenerator.IL");
            variablesField = AccessTools.Field(generator, "_Variables") ?? throw new MissingFieldException("CecilILGenerator._Variables");

            MethodInfo declare = AccessTools.Method(generator, "DeclareLocal", new[] { typeof(Type), typeof(bool) }) ??
                                 throw new MissingMethodException("CecilILGenerator.DeclareLocal");
            new Harmony("zsil.cecil").Patch(declare, prefix: new HarmonyMethod(typeof(ZsilCecilShim), nameof(DeclareLocal)));
            Console.WriteLine("[ZsilBootstrap] Cecil local builder shim installed");
        }

        private static bool DeclareLocal(object __instance, Type __0, bool __1, ref LocalBuilder __result)
        {
            var processor = (ILProcessor)processorField.GetValue(__instance);
            int index = processor.Body.Variables.Count;
            var handle = (LocalBuilder)builderConstructor.Invoke(new object[] { __0, null });
            positionField.SetValue(handle, (ushort)index);
            pinnedField.SetValue(handle, __1);

            Mono.Cecil.TypeReference reference = processor.Body.Method.Module.ImportReference(__0);
            if (__1) reference = new Mono.Cecil.PinnedType(reference);
            var variable = new VariableDefinition(reference);
            processor.Body.Variables.Add(variable);
            ((IDictionary)variablesField.GetValue(__instance))[handle] = variable;

            __result = handle;
            return false;
        }
    }
}
