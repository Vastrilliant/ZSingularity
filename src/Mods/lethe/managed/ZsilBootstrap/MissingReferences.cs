using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Mono.Cecil;

namespace ZsilBootstrap
{
    internal static class ZsilMissingReferences
    {
        public static void Report(string pluginDir, string interopDir, string runtimeDir)
        {
            if (!Directory.Exists(pluginDir) || !Directory.Exists(interopDir)) return;
            try
            {
                using var resolver = new DefaultAssemblyResolver();
                foreach (string directory in new[] { interopDir, pluginDir, runtimeDir, AppContext.BaseDirectory })
                {
                    if (Directory.Exists(directory)) resolver.AddSearchDirectory(directory);
                }
                var interop = new HashSet<string>(Directory.GetFiles(interopDir, "*.dll").Select(Path.GetFileNameWithoutExtension));
                var parameters = new ReaderParameters { AssemblyResolver = resolver };
                foreach (string path in Directory.GetFiles(pluginDir, "*.dll", SearchOption.AllDirectories))
                {
                    Scan(path, parameters, interop);
                }
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] missing reference report failed: " + ex.Message);
            }
        }

        private static void Scan(string path, ReaderParameters parameters, HashSet<string> interop)
        {
            string name = Path.GetFileName(path);
            try
            {
                using var assembly = AssemblyDefinition.ReadAssembly(path, parameters);
                ModuleDefinition module = assembly.MainModule;
                var missing = new SortedSet<string>(StringComparer.Ordinal);
                foreach (TypeReference type in module.GetTypeReferences())
                {
                    if (interop.Contains(type.Scope.Name) && !Resolves(() => type.Resolve())) missing.Add("type " + type.FullName);
                }
                foreach (MemberReference member in module.GetMemberReferences())
                {
                    TypeReference owner = member.DeclaringType?.GetElementType();
                    if (owner == null || member.DeclaringType.IsArray || !interop.Contains(owner.Scope.Name) || !Resolves(() => owner.Resolve())) continue;
                    bool found = member is MethodReference method
                        ? Resolves(() => method.Resolve())
                        : Resolves(() => ((FieldReference)member).Resolve());
                    if (!found) missing.Add(member.FullName);
                }
                Console.WriteLine("[ZsilBootstrap] " + name + ": " + missing.Count + " missing references");
                foreach (string entry in missing) Console.WriteLine("[ZsilBootstrap] " + name + " missing " + entry);
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] could not scan " + name + ": " + ex.Message);
            }
        }

        private static bool Resolves(Func<object> resolve)
        {
            try
            {
                return resolve() != null;
            }
            catch (AssemblyResolutionException)
            {
                return false;
            }
        }
    }
}
