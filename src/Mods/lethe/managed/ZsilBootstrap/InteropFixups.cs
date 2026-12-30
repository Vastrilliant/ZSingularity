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
            FixAssetBundle(interopDir, parameters);
            FixRandom(interopDir, parameters);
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

            MethodDefinition preset = FindMethod(module, "UserAnnouncerData", "SetAnnouncerPreset");
            Rename(module, preset?.ReturnType.Resolve(), "Server", "AnnouncerPresetFormat", renamed);
            MethodDefinition enterStage = FindMethod(module, "GlobalGameManager", "EnterStageWithoutPartData");
            Rename(module, ListElement(enterStage, 4), "Server", "AbnormalityUnlockInformationFormat", renamed);
            MethodDefinition createEnemy = FindMethod(module, "BattleObjectManager", "CreateEnemyUnit");
            Rename(module, ParameterType(createEnemy, 5), "Server", "SaveDataForEach", renamed);

            FixStaticData(module, renamed);
            AddStaticDataAdder(module);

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

        private static void AddStaticDataAdder(ModuleDefinition module)
        {
            TypeDefinition type = module.Types.FirstOrDefault(value => value.Namespace == StaticData && value.Name == "StringStaticDataJson");
            PropertyDefinition texts = type?.Properties.FirstOrDefault(property => property.Name == "_textList");
            if (texts?.GetMethod == null || type.Methods.Any(method => method.Name == "AddData")) return;

            var list = (GenericInstanceType)texts.PropertyType;
            MethodDefinition source = list.ElementType.Resolve().Methods.First(method => method.Name == "Add" && method.Parameters.Count == 1);
            var add = new MethodReference("Add", module.TypeSystem.Void, list) { HasThis = true };
            add.Parameters.Add(new ParameterDefinition(source.Parameters[0].ParameterType));

            var adder = new MethodDefinition("AddData",
                MethodAttributes.Public | MethodAttributes.HideBySig, module.TypeSystem.Void);
            adder.Parameters.Add(new ParameterDefinition("dataString", ParameterAttributes.None, module.TypeSystem.String));
            ILProcessor il = adder.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Call, texts.GetMethod);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Callvirt, add);
            il.Emit(OpCodes.Ret);
            type.Methods.Add(adder);
        }

        private static void FixAssetBundle(string interopDir, ReaderParameters parameters)
        {
            string path = Path.Combine(interopDir, "UnityEngine.AssetBundleModule.dll");
            using var assembly = AssemblyDefinition.ReadAssembly(path, parameters);
            ModuleDefinition module = assembly.MainModule;
            bool changed = AddLoadFromFile(module);
            changed |= AddLoadAsset(module);
            changed |= AddGenericLoadAsset(module);
            changed |= AddAssetNames(module, "AllAssetNames");
            changed |= AddAssetNames(module, "GetAllAssetNames");
            if (changed) Save(assembly, path);
        }

        private static bool AddLoadFromFile(ModuleDefinition module)
        {
            TypeDefinition bundle = module.GetType("UnityEngine.AssetBundle");
            MethodDefinition load = FindSignature(bundle, "LoadFromFileAsync", "System.String", "System.UInt32");
            MethodDefinition result = module.GetType("UnityEngine.AssetBundleCreateRequest")?.Methods.FirstOrDefault(method => method.Name == "get_assetBundle");
            if (load == null || result == null || FindSignature(bundle, "LoadFromFile", "System.String", "System.UInt32") != null) return false;

            var sync = new MethodDefinition("LoadFromFile",
                MethodAttributes.Public | MethodAttributes.Static | MethodAttributes.HideBySig, bundle);
            sync.Parameters.Add(new ParameterDefinition("path", ParameterAttributes.None, load.Parameters[0].ParameterType));
            sync.Parameters.Add(new ParameterDefinition("crc", ParameterAttributes.None, load.Parameters[1].ParameterType));
            ILProcessor il = sync.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Call, load);
            il.Emit(OpCodes.Callvirt, result);
            il.Emit(OpCodes.Ret);
            bundle.Methods.Add(sync);
            return true;
        }

        private static bool AddLoadAsset(ModuleDefinition module)
        {
            TypeDefinition bundle = module.GetType("UnityEngine.AssetBundle");
            MethodDefinition load = bundle?.Methods.FirstOrDefault(method => method.Name == "LoadAssetAsync" &&
                !method.HasGenericParameters && method.Parameters.Count == 2);
            MethodDefinition result = module.GetType("UnityEngine.AssetBundleRequest")?.Methods.FirstOrDefault(method => method.Name == "get_asset");
            if (load == null || result == null || bundle.Methods.Any(method => method.Name == "LoadAsset" && method.Parameters.Count == 2)) return false;

            var sync = new MethodDefinition("LoadAsset",
                MethodAttributes.Public | MethodAttributes.HideBySig, result.ReturnType);
            sync.Parameters.Add(new ParameterDefinition("name", ParameterAttributes.None, load.Parameters[0].ParameterType));
            sync.Parameters.Add(new ParameterDefinition("type", ParameterAttributes.None, load.Parameters[1].ParameterType));
            ILProcessor il = sync.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Ldarg_2);
            il.Emit(OpCodes.Call, load);
            il.Emit(OpCodes.Callvirt, result);
            il.Emit(OpCodes.Ret);
            bundle.Methods.Add(sync);
            return true;
        }

        private static bool AddGenericLoadAsset(ModuleDefinition module)
        {
            TypeDefinition bundle = module.GetType("UnityEngine.AssetBundle");
            MethodDefinition load = bundle?.Methods.FirstOrDefault(method => method.Name == "LoadAssetAsync" &&
                method.HasGenericParameters && method.Parameters.Count == 1);
            MethodDefinition result = module.GetType("UnityEngine.AssetBundleRequest")?.Methods.FirstOrDefault(method => method.Name == "get_asset");
            if (load == null || result == null || bundle.Methods.Any(method => method.Name == "LoadAsset" && method.HasGenericParameters)) return false;

            TypeDefinition objectBase = result.ReturnType.Resolve();
            while (objectBase != null && objectBase.Name != "Il2CppObjectBase") objectBase = objectBase.BaseType?.Resolve();
            MethodDefinition cast = objectBase?.Methods.FirstOrDefault(method => method.Name == "TryCast" && method.HasGenericParameters);
            if (cast == null) return false;

            var sync = new MethodDefinition("LoadAsset",
                MethodAttributes.Public | MethodAttributes.HideBySig, module.TypeSystem.Void);
            var argument = new GenericParameter("T", sync);
            foreach (GenericParameterConstraint constraint in cast.GenericParameters[0].Constraints)
            {
                argument.Constraints.Add(new GenericParameterConstraint(module.ImportReference(constraint.ConstraintType)));
            }
            sync.GenericParameters.Add(argument);
            sync.ReturnType = argument;
            sync.Parameters.Add(new ParameterDefinition("name", ParameterAttributes.None, load.Parameters[0].ParameterType));

            var typedLoad = new GenericInstanceMethod(load);
            typedLoad.GenericArguments.Add(argument);
            var typedCast = new GenericInstanceMethod(module.ImportReference(cast));
            typedCast.GenericArguments.Add(argument);

            sync.Body.InitLocals = true;
            var missing = new VariableDefinition(argument);
            sync.Body.Variables.Add(missing);
            ILProcessor il = sync.Body.GetILProcessor();
            Instruction empty = il.Create(OpCodes.Pop);
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Call, typedLoad);
            il.Emit(OpCodes.Callvirt, result);
            il.Emit(OpCodes.Dup);
            il.Emit(OpCodes.Brfalse, empty);
            il.Emit(OpCodes.Callvirt, typedCast);
            il.Emit(OpCodes.Ret);
            il.Append(empty);
            il.Emit(OpCodes.Ldloc, missing);
            il.Emit(OpCodes.Ret);
            bundle.Methods.Add(sync);
            return true;
        }

        private static bool AddAssetNames(ModuleDefinition module, string name)
        {
            TypeDefinition bundle = module.GetType("UnityEngine.AssetBundle");
            MethodDefinition load = bundle?.Methods.FirstOrDefault(method => method.Name == "LoadAllAssetsAsync" &&
                !method.HasGenericParameters && method.Parameters.Count == 0);
            MethodDefinition result = module.GetType("UnityEngine.AssetBundleRequest")?.Methods.FirstOrDefault(method => method.Name == "get_allAssets");
            AssemblyNameReference interop = module.AssemblyReferences.FirstOrDefault(reference => reference.Name == "Il2CppInterop.Runtime");
            if (load == null || result == null || interop == null || bundle.Methods.Any(method => method.Name == name)) return false;

            AssemblyNameReference bootstrap = module.AssemblyReferences.FirstOrDefault(reference => reference.Name == "ZsilBootstrap");
            if (bootstrap == null)
            {
                bootstrap = new AssemblyNameReference("ZsilBootstrap", new Version(0, 0, 0, 0));
                module.AssemblyReferences.Add(bootstrap);
            }
            var strings = new ArrayType(module.TypeSystem.String);
            var helper = new TypeReference("ZsilBootstrap", "ZsilAssetNames", module, bootstrap);
            var from = new MethodReference("From", strings, helper);
            from.Parameters.Add(new ParameterDefinition(module.TypeSystem.Object));
            var array = new TypeReference("Il2CppInterop.Runtime.InteropTypes.Arrays", "Il2CppStringArray", module, interop);
            var create = new MethodReference(".ctor", module.TypeSystem.Void, array) { HasThis = true };
            create.Parameters.Add(new ParameterDefinition(strings));

            var names = new MethodDefinition(name, MethodAttributes.Public | MethodAttributes.HideBySig, array);
            ILProcessor il = names.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Callvirt, load);
            il.Emit(OpCodes.Callvirt, result);
            il.Emit(OpCodes.Call, from);
            il.Emit(OpCodes.Newobj, create);
            il.Emit(OpCodes.Ret);
            bundle.Methods.Add(names);
            return true;
        }

        private static void FixRandom(string interopDir, ReaderParameters parameters)
        {
            string path = Path.Combine(interopDir, "UnityEngine.CoreModule.dll");
            using var assembly = AssemblyDefinition.ReadAssembly(path, parameters);
            TypeDefinition random = assembly.MainModule.GetType("UnityEngine.Random");
            MethodDefinition range = FindSignature(random, "Range", "System.Single", "System.Single");
            if (range == null || FindSignature(random, "RandomRange", "System.Single", "System.Single") != null) return;

            var alias = new MethodDefinition("RandomRange",
                MethodAttributes.Public | MethodAttributes.Static | MethodAttributes.HideBySig, range.ReturnType);
            alias.Parameters.Add(new ParameterDefinition("min", ParameterAttributes.None, range.Parameters[0].ParameterType));
            alias.Parameters.Add(new ParameterDefinition("max", ParameterAttributes.None, range.Parameters[1].ParameterType));
            ILProcessor il = alias.Body.GetILProcessor();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Call, range);
            il.Emit(OpCodes.Ret);
            random.Methods.Add(alias);
            Save(assembly, path);
        }

        private static TypeDefinition ListElement(MethodDefinition method, int index)
        {
            return method != null && method.Parameters.Count > index &&
                   method.Parameters[index].ParameterType is GenericInstanceType list && list.GenericArguments.Count == 1
                ? list.GenericArguments[0].Resolve()
                : null;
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
            changed |= AddStyleMargin(module);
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

        private static bool AddStyleMargin(ModuleDefinition module)
        {
            TypeDefinition style = module.GetType("UnityEngine.GUIStyle");
            PropertyDefinition margin = style?.Properties.FirstOrDefault(property => property.Name == "margin");
            if (margin?.GetMethod == null || style.Methods.Any(method => method.Name == "set_margin")) return false;

            TypeDefinition offset = margin.PropertyType.Resolve();
            var sides = new List<(MethodDefinition Get, MethodDefinition Set)>();
            foreach (string side in new[] { "left", "right", "top", "bottom" })
            {
                MethodDefinition get = offset?.Methods.FirstOrDefault(method => method.Name == "get_" + side);
                MethodDefinition set = offset?.Methods.FirstOrDefault(method => method.Name == "set_" + side);
                if (get == null || set == null) return false;
                sides.Add((get, set));
            }

            var setter = new MethodDefinition("set_margin",
                MethodAttributes.Public | MethodAttributes.HideBySig | MethodAttributes.SpecialName, module.TypeSystem.Void);
            setter.Parameters.Add(new ParameterDefinition("value", ParameterAttributes.None, margin.PropertyType));
            ILProcessor il = setter.Body.GetILProcessor();
            foreach (var side in sides)
            {
                il.Emit(OpCodes.Ldarg_0);
                il.Emit(OpCodes.Call, margin.GetMethod);
                il.Emit(OpCodes.Ldarg_1);
                il.Emit(OpCodes.Callvirt, module.ImportReference(side.Get));
                il.Emit(OpCodes.Callvirt, module.ImportReference(side.Set));
            }
            il.Emit(OpCodes.Ret);
            style.Methods.Add(setter);
            margin.SetMethod = setter;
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
