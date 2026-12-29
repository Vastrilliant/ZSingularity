using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Mono.Cecil;
using Mono.Cecil.Cil;

namespace ZsilBootstrap
{
    internal static class ZsilInteropFixups
    {
        private const string GameAssembly = "Assembly-CSharp";
        private const string StaticData = "LimbusCompany.StaticDataLibs";

        public static void Apply(string interopDir)
        {
            using var resolver = new DefaultAssemblyResolver();
            resolver.AddSearchDirectory(interopDir);
            resolver.AddSearchDirectory(AppContext.BaseDirectory);
            string runtimeDir = Environment.GetEnvironmentVariable("ZSIL_RUNTIME_DIR");
            if (!string.IsNullOrEmpty(runtimeDir)) resolver.AddSearchDirectory(runtimeDir);
            var parameters = new ReaderParameters { AssemblyResolver = resolver, InMemory = true };

            Dictionary<string, (string Namespace, string Name)> renamed = FixGameAssembly(interopDir, parameters);
            FixReferences(interopDir, parameters, renamed);
            FixWebRequest(interopDir, parameters);
            FixImgui(interopDir, parameters);
        }

        private static Dictionary<string, (string Namespace, string Name)> FixGameAssembly(string interopDir, ReaderParameters parameters)
        {
            var renamed = new Dictionary<string, (string, string)>();
            string path = Path.Combine(interopDir, GameAssembly + ".dll");
            using var assembly = AssemblyDefinition.ReadAssembly(path, parameters);
            ModuleDefinition module = assembly.MainModule;

            MethodDefinition addRequest = FindMethod(module, "Server.HttpApiRequester", "AddRequest");
            TypeDefinition schema = ParameterType(addRequest, 0);
            if (schema != null)
            {
                addRequest.Parameters[0].Name = "httpApiSchema";
                List<PropertyDefinition> texts = schema.Properties.Where(property => property.PropertyType.FullName == "System.String" && property.SetMethod != null).ToList();
                RenameProperty(texts.ElementAtOrDefault(0), "_url");
                RenameProperty(texts.ElementAtOrDefault(1), "_requestJson");
                RenameProperty(schema.Properties.SingleOrDefault(property => property.PropertyType.Name == "DelegateEventString" && property.SetMethod != null), "_responseEvent");
                Rename(module, schema, "Server", "HttpApiSchema", renamed);
            }

            MethodDefinition updateAuth = FindMethod(module, "UserAuthData", "UpdateData");
            Rename(module, ParameterType(updateAuth, 0), "Server", "UserAuthFormat", renamed);
            Rename(module, ParameterType(updateAuth, 1), "Server", "AccountInfoFormat", renamed);
            MethodDefinition toServer = FindMethod(module, "UserAuthData", "ToServerUserAuthFormat");
            Rename(module, toServer?.ReturnType.Resolve(), "Server", "ServerUserAuth", renamed);
            MethodDefinition announcer = FindMethod(module, "UserAnnouncerData", "UpdateData");
            Rename(module, ParameterType(announcer, 0), "Server", "AnnouncerFormat", renamed);

            FixStaticData(module, renamed);

            Save(assembly, path);
            return renamed;
        }

        private static void FixStaticData(ModuleDefinition module, Dictionary<string, (string, string)> renamed)
        {
            TypeDefinition source = ParameterType(FindMethod(module, "SkillStaticDataList", "Init"), 0);
            if (source == null) return;

            MethodDefinition dataClass = SingleMethod(source, "System.String");
            MethodDefinition count = SingleMethod(source, "System.Int32");
            MethodDefinition byIndex = SingleMethod(source, "System.String", "System.Int32");
            if (dataClass == null || count == null || byIndex == null)
            {
                Console.WriteLine("[ZsilBootstrap] interop fixup: static data members not identified");
                return;
            }
            var names = new Dictionary<string, string>
            {
                [dataClass.Name] = "GetDataClass",
                [count.Name] = "GetCount",
                [byIndex.Name] = "GetDataByIndex",
            };

            List<TypeDefinition> implementers = module.Types
                .Where(type => type != source && names.Keys.All(name => type.Methods.Any(method => method.Name == name)))
                .ToList();
            foreach (TypeDefinition type in implementers.Append(source))
            {
                foreach (MethodDefinition method in type.Methods)
                {
                    if (names.TryGetValue(method.Name, out string name)) method.Name = name;
                }
            }
            Rename(module, source, StaticData, "IStaticDataJson", renamed);

            foreach (TypeDefinition type in implementers)
            {
                PropertyDefinition text = SingleProperty(type, value => IsListOf(value, "System.String"));
                PropertyDefinition nodes = SingleProperty(type, value => IsListOf(value, "SimpleJSON.JSONNode"));
                if (text != null)
                {
                    RenameProperty(text, "_textList");
                    Rename(module, type, StaticData, "StringStaticDataJson", renamed);
                }
                else if (nodes != null)
                {
                    RenameProperty(nodes, "_nodeList");
                    Rename(module, type, StaticData, "LegacyStaticDataJson", renamed);
                }
            }
        }

        private static void FixReferences(string interopDir, ReaderParameters parameters,
            Dictionary<string, (string Namespace, string Name)> renamed)
        {
            if (renamed.Count == 0) return;
            foreach (string path in Directory.GetFiles(interopDir, "*.dll"))
            {
                if (Path.GetFileNameWithoutExtension(path) == GameAssembly) continue;
                using var assembly = AssemblyDefinition.ReadAssembly(path, parameters);
                ModuleDefinition module = assembly.MainModule;
                if (!module.AssemblyReferences.Any(reference => reference.Name == GameAssembly)) continue;
                bool changed = false;
                foreach (TypeReference reference in module.GetTypeReferences().ToList())
                {
                    if (reference.Scope.Name != GameAssembly || !renamed.TryGetValue(reference.FullName, out var target)) continue;
                    reference.Namespace = target.Namespace;
                    reference.Name = target.Name;
                    changed = true;
                }
                if (changed) Save(assembly, path);
            }
        }

        private static void FixWebRequest(string interopDir, ReaderParameters parameters)
        {
            string path = Path.Combine(interopDir, "UnityEngine.UnityWebRequestModule.dll");
            using var assembly = AssemblyDefinition.ReadAssembly(path, parameters);
            TypeDefinition request = assembly.MainModule.GetType("UnityEngine.Networking.UnityWebRequest");
            if (request == null) return;
            MethodDefinition form = request.Methods.FirstOrDefault(method => IsStringPair(method, "PostWwwForm"));
            if (form == null || request.Methods.Any(method => IsStringPair(method, "Post"))) return;

            var post = new MethodDefinition("Post",
                MethodAttributes.Public | MethodAttributes.Static | MethodAttributes.HideBySig, form.ReturnType);
            post.Parameters.Add(new ParameterDefinition("uri", ParameterAttributes.None, form.Parameters[0].ParameterType));
            post.Parameters.Add(new ParameterDefinition("postData", ParameterAttributes.None, form.Parameters[1].ParameterType));
            ILProcessor il = post.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Call, form);
            il.Emit(OpCodes.Ret);
            request.Methods.Add(post);
            Save(assembly, path);
        }

        private static void FixImgui(string interopDir, ReaderParameters parameters)
        {
            string path = Path.Combine(interopDir, "UnityEngine.IMGUIModule.dll");
            using var assembly = AssemblyDefinition.ReadAssembly(path, parameters);
            ModuleDefinition module = assembly.MainModule;
            bool changed = AddButton(module);
            changed |= AddScrollView(module, "UnityEngine.GUILayoutOption[]");
            changed |= AddScrollView(module, "Il2CppInterop.Runtime.InteropTypes.Arrays.Il2CppReferenceArray`1<UnityEngine.GUILayoutOption>");
            if (changed) Save(assembly, path);
        }

        private static bool AddButton(ModuleDefinition module)
        {
            TypeDefinition gui = module.GetType("UnityEngine.GUI");
            MethodDefinition target = FindSignature(gui, "Button", "UnityEngine.Rect", "UnityEngine.GUIContent", "UnityEngine.GUIStyle");
            MethodDefinition temp = FindSignature(module.GetType("UnityEngine.GUIContent"), "Temp", "System.String");
            if (target == null || temp == null || FindSignature(gui, "Button", "UnityEngine.Rect", "System.String", "UnityEngine.GUIStyle") != null) return false;

            var button = new MethodDefinition("Button",
                MethodAttributes.Public | MethodAttributes.Static | MethodAttributes.HideBySig, target.ReturnType);
            button.Parameters.Add(new ParameterDefinition("position", ParameterAttributes.None, target.Parameters[0].ParameterType));
            button.Parameters.Add(new ParameterDefinition("text", ParameterAttributes.None, temp.Parameters[0].ParameterType));
            button.Parameters.Add(new ParameterDefinition("style", ParameterAttributes.None, target.Parameters[2].ParameterType));
            ILProcessor il = button.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Call, temp);
            il.Emit(OpCodes.Ldarg_2);
            il.Emit(OpCodes.Call, target);
            il.Emit(OpCodes.Ret);
            gui.Methods.Add(button);
            return true;
        }

        private static bool AddScrollView(ModuleDefinition module, string options)
        {
            TypeDefinition layout = module.GetType("UnityEngine.GUILayout");
            const string style = "UnityEngine.GUIStyle";
            MethodDefinition target = FindSignature(layout, "BeginScrollView", "UnityEngine.Vector2", "System.Boolean", "System.Boolean", style, style, style, options);
            MethodDefinition none = module.GetType(style)?.Methods.FirstOrDefault(method => method.Name == "get_none" && method.IsStatic);
            if (target == null || none == null || FindSignature(layout, "BeginScrollView", "UnityEngine.Vector2", style, style, options) != null) return false;

            var scroll = new MethodDefinition("BeginScrollView",
                MethodAttributes.Public | MethodAttributes.Static | MethodAttributes.HideBySig, target.ReturnType);
            string[] names = { "scrollPosition", "horizontalScrollbar", "verticalScrollbar", "options" };
            int[] sources = { 0, 3, 4, 6 };
            for (int i = 0; i < names.Length; i++)
            {
                scroll.Parameters.Add(new ParameterDefinition(names[i], ParameterAttributes.None, target.Parameters[sources[i]].ParameterType));
            }
            ILProcessor il = scroll.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldc_I4_0);
            il.Emit(OpCodes.Ldc_I4_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Ldarg_2);
            il.Emit(OpCodes.Call, none);
            il.Emit(OpCodes.Ldarg_3);
            il.Emit(OpCodes.Call, target);
            il.Emit(OpCodes.Ret);
            layout.Methods.Add(scroll);
            return true;
        }

        private static MethodDefinition FindSignature(TypeDefinition type, string name, params string[] arguments)
        {
            return type?.Methods.FirstOrDefault(method => method.Name == name && method.IsStatic &&
                method.Parameters.Select(parameter => parameter.ParameterType.FullName).SequenceEqual(arguments));
        }

        private static bool IsStringPair(MethodDefinition method, string name)
        {
            return method.Name == name && method.IsStatic && method.Parameters.Count == 2 &&
                   method.Parameters.All(parameter => parameter.ParameterType.FullName == "System.String");
        }

        private static MethodDefinition FindMethod(ModuleDefinition module, string typeName, string methodName)
        {
            MethodDefinition method = module.GetType(typeName)?.Methods.FirstOrDefault(value => value.Name == methodName);
            if (method == null) Console.WriteLine("[ZsilBootstrap] interop fixup: " + typeName + "." + methodName + " not found");
            return method;
        }

        private static TypeDefinition ParameterType(MethodDefinition method, int index)
        {
            return method != null && method.Parameters.Count > index ? method.Parameters[index].ParameterType.Resolve() : null;
        }

        private static MethodDefinition SingleMethod(TypeDefinition type, string returnType, params string[] arguments)
        {
            List<MethodDefinition> matches = type.Methods.Where(method =>
                    !method.IsStatic && !method.IsConstructor && !method.IsGetter && !method.IsSetter &&
                    method.ReturnType.FullName == returnType &&
                    method.Parameters.Select(parameter => parameter.ParameterType.FullName).SequenceEqual(arguments))
                .ToList();
            return matches.Count == 1 ? matches[0] : null;
        }

        private static PropertyDefinition SingleProperty(TypeDefinition type, Func<TypeReference, bool> matches)
        {
            List<PropertyDefinition> found = type.Properties.Where(property => matches(property.PropertyType)).ToList();
            return found.Count == 1 ? found[0] : null;
        }

        private static bool IsListOf(TypeReference type, string argument)
        {
            return type is GenericInstanceType generic && generic.ElementType.Name == "List`1" &&
                   generic.GenericArguments.Count == 1 && generic.GenericArguments[0].FullName == argument;
        }

        private static void RenameProperty(PropertyDefinition property, string name)
        {
            if (property == null)
            {
                Console.WriteLine("[ZsilBootstrap] interop fixup: property " + name + " not identified");
                return;
            }
            property.Name = name;
            if (property.GetMethod != null) property.GetMethod.Name = "get_" + name;
            if (property.SetMethod != null) property.SetMethod.Name = "set_" + name;
        }

        private static void Rename(ModuleDefinition module, TypeDefinition type, string targetNamespace, string targetName,
            Dictionary<string, (string, string)> renamed)
        {
            if (type == null || type.Module != module || type.IsNested ||
                module.Types.Any(value => value.Namespace == targetNamespace && value.Name == targetName)) return;
            Console.WriteLine("[ZsilBootstrap] interop fixup: " + type.FullName + " -> " + targetNamespace + "." + targetName);
            renamed[type.FullName] = (targetNamespace, targetName);
            type.Namespace = targetNamespace;
            type.Name = targetName;
        }

        private static void Save(AssemblyDefinition assembly, string path)
        {
            string temporary = path + ".tmp";
            assembly.Write(temporary);
            File.Move(temporary, path, true);
        }
    }
}
