using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using System.Text;
using AsmResolver.DotNet;
using AssetRipper.Primitives;
using BepInEx.Logging;
using Cpp2IL.Core;
using Cpp2IL.Core.Api;
using Cpp2IL.Core.OutputFormats;
using Cpp2IL.Core.ProcessingLayers;
using Il2CppInterop.Generator;
using Il2CppInterop.Generator.Runners;

namespace ZsilBootstrap
{
    internal static class ZsilNative
    {
        [DllImport("__Internal", CallingConvention = CallingConvention.Cdecl)]
        public static extern void zsil_mono_log_message(string message);

        [DllImport("__Internal", CallingConvention = CallingConvention.Cdecl)]
        public static extern UIntPtr os_proc_available_memory();
    }

    internal sealed class ZsilLogWriter : TextWriter
    {
        private readonly StringBuilder buffer = new StringBuilder();
        private readonly string logPath;
        private readonly object gate = new object();

        public ZsilLogWriter(string logPath)
        {
            this.logPath = logPath;
        }

        public override Encoding Encoding => Encoding.UTF8;

        public override void Write(char value)
        {
            if (value == '\n') FlushLine();
            else if (value != '\r') buffer.Append(value);
        }

        private void FlushLine()
        {
            string line = buffer.ToString();
            buffer.Clear();
            if (line.Length == 0) return;
            try { ZsilNative.zsil_mono_log_message(line); } catch (Exception) { }
            if (!string.IsNullOrEmpty(logPath))
            {
                try
                {
                    lock (gate)
                    {
                        File.AppendAllText(logPath, DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") + " " + line + "\n");
                    }
                }
                catch (Exception)
                {
                }
            }
        }
    }

    internal sealed class ZsilBepInExLogListener : ILogListener
    {
        public LogLevel LogLevelFilter => LogLevel.All;

        public void LogEvent(object sender, LogEventArgs eventArgs)
        {
            try
            {
                ZsilNative.zsil_mono_log_message("[BepInEx] " + (eventArgs?.ToString() ?? ""));
            }
            catch (Exception)
            {
            }
        }

        public void Dispose()
        {
        }
    }

    public static class Bootstrap
    {
        private const string MarkerName = "zsil-interop.txt";
        private const string DummyFolderName = ".dummy";
        private static bool s_formatRegistered;

        private static void ConfigureHost()
        {
            string logPath = Environment.GetEnvironmentVariable("ZSIL_LOG_PATH");
            if (!string.IsNullOrEmpty(logPath))
            {
                var writer = new ZsilLogWriter(logPath);
                Console.SetOut(writer);
                Console.SetError(writer);
            }
            string interopDir = Environment.GetEnvironmentVariable("ZSIL_INTEROP_DIR");
            string runtimeDir = Environment.GetEnvironmentVariable("ZSIL_RUNTIME_DIR");
            string staticDir = Environment.GetEnvironmentVariable("ZSIL_STATIC_DIR");
            AppContext.SetData("TRUSTED_PLATFORM_ASSEMBLIES", string.Join(Path.PathSeparator, new[] { staticDir, interopDir, runtimeDir }
                .Where(Directory.Exists)
                .SelectMany(directory => Directory.GetFiles(directory, "*.dll"))));
        }

        public static int NeedsInterop()
        {
            return HasPrebuiltInterop(
                Environment.GetEnvironmentVariable("ZSIL_GLOBAL_METADATA"),
                Environment.GetEnvironmentVariable("ZSIL_UNITY_VERSION"),
                Environment.GetEnvironmentVariable("ZSIL_INTEROP_DIR")) ? 0 : 1;
        }

        public static int Generate()
        {
            ConfigureHost();
            try
            {
                PrebuildInterop(
                    Environment.GetEnvironmentVariable("ZSIL_GAME_BINARY"),
                    Environment.GetEnvironmentVariable("ZSIL_GLOBAL_METADATA"),
                    Environment.GetEnvironmentVariable("ZSIL_UNITY_VERSION"),
                    Environment.GetEnvironmentVariable("ZSIL_INTEROP_DIR"));
                return 0;
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] interop generation failed: " + ex);
                return 1;
            }
        }

        private static void Checkpoint(string stage)
        {
            GC.Collect();
            GC.WaitForPendingFinalizers();
            GC.Collect();
            ulong available;
            try { available = ZsilNative.os_proc_available_memory().ToUInt64() >> 20; }
            catch (Exception) { return; }
            Console.WriteLine("[ZsilBootstrap] " + stage + ", managed " + (GC.GetTotalMemory(false) >> 20) + " MB, available " + available + " MB");
            if (available > 0 && available < 256) throw new InvalidOperationException("not enough memory to continue after " + stage);
        }

        public static int Run()
        {
            ConfigureHost();
            string gameBinary = Environment.GetEnvironmentVariable("ZSIL_GAME_BINARY");
            string metadata = Environment.GetEnvironmentVariable("ZSIL_GLOBAL_METADATA");
            string unityVersion = Environment.GetEnvironmentVariable("ZSIL_UNITY_VERSION");
            string interopDir = Environment.GetEnvironmentVariable("ZSIL_INTEROP_DIR");
            string runtimeDir = Environment.GetEnvironmentVariable("ZSIL_RUNTIME_DIR");
            string staticDir = Environment.GetEnvironmentVariable("ZSIL_STATIC_DIR");
            string executablePath = Environment.GetEnvironmentVariable("ZSIL_EXECUTABLE_PATH");
            Console.WriteLine("[ZsilBootstrap] binary=" + (gameBinary ?? ""));
            Console.WriteLine("[ZsilBootstrap] metadata=" + (metadata ?? ""));
            Console.WriteLine("[ZsilBootstrap] unity=" + (unityVersion ?? ""));
            Console.WriteLine("[ZsilBootstrap] interop=" + (interopDir ?? ""));
            try
            {
                if (!HasPrebuiltInterop(metadata, unityVersion, interopDir))
                {
                    Console.WriteLine("[ZsilBootstrap] prebuilt interop is missing or does not match this game version, run the Build IL2CPP Interop workflow and copy Interop into the app's documents");
                    return 1;
                }
                int loaded = InstallResolver(interopDir);
                Console.WriteLine("[ZsilBootstrap] preloaded " + loaded + " interop assemblies");
                Console.WriteLine("[ZsilBootstrap] installing module shim");
                try
                {
                    ZsilModuleShim.Install();
                }
                catch (Exception ex)
                {
                    Console.WriteLine("[ZsilBootstrap] module shim failed: " + ex);
                }
                Console.WriteLine("[ZsilBootstrap] starting Il2CppInterop");
                try
                {
                    bool started = InitializeIl2CppInterop(unityVersion);
                    Console.WriteLine("[ZsilBootstrap] Il2CppInterop runtime " + (started ? "started" : "not started"));
                    if (started)
                    {
                        ZsilCecilShim.Install();
                        ZsilLocatorShim.Install();
                        try
                        {
                            ZsilTrampolineAbiFix.Install();
                        }
                        catch (Exception ex)
                        {
                            Console.WriteLine("[ZsilBootstrap] trampoline ABI fix failed: " + ex);
                        }
                        ZsilStubPatcher.Install();
                        ZsilServerInfoFix.Install();
                    }
                }
                catch (Exception ex)
                {
                    Console.WriteLine("[ZsilBootstrap] Il2CppInterop runtime failed: " + ex);
                }
                try
                {
                    bool paths = InitializeBepInExPaths(executablePath, runtimeDir, staticDir);
                    Console.WriteLine("[ZsilBootstrap] BepInEx paths " + (paths ? "initialized" : "not initialized"));
                }
                catch (Exception ex)
                {
                    Console.WriteLine("[ZsilBootstrap] BepInEx paths failed: " + ex);
                }
                bool chainloader = false;
                try
                {
                    chainloader = InitializeBepInExChainloader();
                }
                catch (Exception ex)
                {
                    Console.WriteLine("[ZsilBootstrap] BepInEx chainloader failed: " + ex);
                }
                Console.WriteLine("[ZsilBootstrap] done (chainloader=" + (chainloader ? "ready" : "unavailable") + ")");
                return chainloader ? 0 : 2;
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] failed: " + ex);
                return 1;
            }
        }

        private static object GetBepInExChainloader(bool create)
        {
            Type chainloaderType = Type.GetType("BepInEx.Unity.IL2CPP.IL2CPPChainloader, BepInEx.Unity.IL2CPP");
            if (chainloaderType == null) return null;
            PropertyInfo instanceProp = chainloaderType.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static);
            object instance = instanceProp != null ? instanceProp.GetValue(null) : null;
            if (instance != null || !create) return instance;
            instance = Activator.CreateInstance(chainloaderType);
            if (instanceProp != null && instanceProp.CanWrite) instanceProp.SetValue(null, instance);
            MethodInfo initialize = chainloaderType.GetMethod("Initialize", BindingFlags.Public | BindingFlags.Instance);
            if (initialize == null) return instance;
            try
            {
                initialize.Invoke(instance, new object[] { null });
            }
            catch (TargetInvocationException tie)
            {
                Console.WriteLine("[ZsilBootstrap] IL2CPPChainloader.Initialize threw: " + (tie.InnerException ?? tie));
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] IL2CPPChainloader.Initialize threw: " + ex);
            }
            return instanceProp != null ? (instanceProp.GetValue(null) ?? instance) : instance;
        }

        public static bool InitializeBepInExChainloader()
        {
            Type chainloaderType = Type.GetType("BepInEx.Unity.IL2CPP.IL2CPPChainloader, BepInEx.Unity.IL2CPP");
            if (chainloaderType == null)
            {
                Console.WriteLine("[ZsilBootstrap] BepInEx.Unity.IL2CPP is not available");
                return false;
            }
            try
            {
                BepInEx.ConsoleManager.ConfigConsoleEnabled.Value = false;
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] could not disable BepInEx console: " + ex.Message);
            }
            object instance = GetBepInExChainloader(true);
            bool ok = instance != null && chainloaderType.IsInstanceOfType(instance);
            Console.WriteLine("[ZsilBootstrap] IL2CPPChainloader " + (ok ? "initialized" : "unavailable"));
            return ok;
        }

        public static int ExecuteBepInExPlugins()
        {
            Type chainloaderType = Type.GetType("BepInEx.Unity.IL2CPP.IL2CPPChainloader, BepInEx.Unity.IL2CPP");
            object instance = GetBepInExChainloader(false);
            if (instance == null) return -1;
            MethodInfo execute = chainloaderType.GetMethod("Execute", BindingFlags.Public | BindingFlags.Instance);
            if (execute == null) return -1;
            ZsilMissingReferences.Report(Environment.GetEnvironmentVariable("ZSIL_STATIC_DIR"), Environment.GetEnvironmentVariable("ZSIL_INTEROP_DIR"),
                Environment.GetEnvironmentVariable("ZSIL_RUNTIME_DIR"));
            try
            {
                execute.Invoke(instance, null);
            }
            catch (TargetInvocationException tie)
            {
                Console.WriteLine("[ZsilBootstrap] IL2CPPChainloader.Execute failed: " + (tie.InnerException ?? tie));
                return -1;
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] IL2CPPChainloader.Execute failed: " + ex);
                return -1;
            }
            return 0;
        }

        public static string PrebuiltMarker(string metadata, string unityVersion)
        {
            long metadataSize = File.Exists(metadata) ? new FileInfo(metadata).Length : -1;
            return (unityVersion ?? "") + "|" + metadataSize + "|v7";
        }

        public static bool HasPrebuiltInterop(string metadata, string unityVersion, string interopDir)
        {
            if (string.IsNullOrEmpty(interopDir)) return false;
            string markerPath = Path.Combine(interopDir, MarkerName);
            return File.Exists(markerPath) && File.ReadAllText(markerPath) == PrebuiltMarker(metadata, unityVersion);
        }

        public static void PrebuildInterop(string gameBinary, string metadata, string unityVersion, string interopDir)
        {
            if (string.IsNullOrEmpty(interopDir)) throw new ArgumentException("interop directory is required");
            if (Directory.Exists(interopDir)) Directory.Delete(interopDir, true);
            Directory.CreateDirectory(interopDir);
            GenerateInterop(gameBinary, metadata, unityVersion, interopDir);
            Checkpoint("interop written");
            ZsilInteropFixups.Apply(interopDir);
            File.WriteAllText(Path.Combine(interopDir, MarkerName), PrebuiltMarker(metadata, unityVersion));
        }

        public static void GenerateInterop(string gameBinary, string metadata, string unityVersion, string interopDir)
        {
            if (string.IsNullOrEmpty(gameBinary) || !File.Exists(gameBinary)) throw new FileNotFoundException("game binary not found", gameBinary);
            if (string.IsNullOrEmpty(metadata) || !File.Exists(metadata)) throw new FileNotFoundException("global-metadata.dat not found", metadata);
            if (string.IsNullOrEmpty(unityVersion)) throw new ArgumentException("Unity version is required");
            string dummyDir = Path.Combine(interopDir, DummyFolderName);
            Checkpoint("starting");
            WriteDummyAssemblies(gameBinary, metadata, unityVersion, dummyDir);
            Cpp2IlApi.ResetInternalState();
            Checkpoint("Cpp2IL released");
            RunGenerator(dummyDir, interopDir);
            try
            {
                Directory.Delete(dummyDir, true);
            }
            catch (Exception)
            {
            }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private static void WriteDummyAssemblies(string gameBinary, string metadata, string unityVersion, string dummyDir)
        {
            UnityVersion version = UnityVersion.Parse(unityVersion);

            if (!s_formatRegistered)
            {
                Cpp2IlApi.Init();
                s_formatRegistered = true;
            }
            Console.WriteLine("[ZsilBootstrap] running Cpp2IL for Unity " + unityVersion);
            Cpp2IlApi.InitializeLibCpp2Il(gameBinary, metadata, version, false);
            var layers = new List<Cpp2IlProcessingLayer> { new AttributeInjectorProcessingLayer() };
            foreach (var layer in layers) layer.PreProcess(Cpp2IlApi.CurrentAppContext, layers);
            foreach (var layer in layers) layer.Process(Cpp2IlApi.CurrentAppContext);
            var format = new AsmResolverDllOutputFormatDefault();
            List<AssemblyDefinition> dummyAssemblies = format.BuildAssemblies(Cpp2IlApi.CurrentAppContext);
            Console.WriteLine("[ZsilBootstrap] Cpp2IL produced " + dummyAssemblies.Count + " dummy assemblies");

            if (Directory.Exists(dummyDir)) Directory.Delete(dummyDir, true);
            Directory.CreateDirectory(dummyDir);
            foreach (var assembly in dummyAssemblies)
            {
                string file = Path.Combine(dummyDir, assembly.Name + ".dll");
                assembly.Write(file);
            }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private static void RunGenerator(string dummyDir, string interopDir)
        {
            var source = new List<AssemblyDefinition>();
            foreach (string file in Directory.GetFiles(dummyDir, "*.dll"))
            {
                source.Add(AssemblyDefinition.FromFile(file, createRuntimeContext: false));
            }
            var mscorlibVersion = new Version(4, 0, 0, 0);
            foreach (var assembly in source)
            {
                if (string.Equals(assembly.Name.ToString(), "mscorlib", StringComparison.OrdinalIgnoreCase))
                {
                    assembly.Version = mscorlibVersion;
                }
                foreach (var module in assembly.Modules)
                {
                    foreach (var reference in module.AssemblyReferences)
                    {
                        if (string.Equals(reference.Name.ToString(), "mscorlib", StringComparison.OrdinalIgnoreCase))
                        {
                            reference.Version = mscorlibVersion;
                        }
                    }
                }
            }
            var context = new RuntimeContext(DotNetRuntimeInfo.NetCoreApp(9, 0), new EmptyAssemblyResolver());
            foreach (var assembly in source) context.AddAssembly(assembly);

            var options = new GeneratorOptions
            {
                Source = source,
                OutputDir = interopDir,
                UnityBaseLibsDir = null,
                GameAssemblyPath = null,
                Parallel = Environment.GetEnvironmentVariable("ZSIL_GAME_BINARY") == null,
            };
            Console.WriteLine("[ZsilBootstrap] generating interop for " + source.Count + " assemblies");
            var generator = Il2CppInteropGenerator.Create(options);
            InteropAssemblyGenerator.AddInteropAssemblyGenerator(generator);
            generator.Run();
            Console.WriteLine("[ZsilBootstrap] generated " + Directory.EnumerateFiles(interopDir, "*.dll").Count() + " interop assemblies");
        }

        private sealed class EmptyAssemblyResolver : IAssemblyResolver
        {
            public ResolutionStatus Resolve(AssemblyDescriptor assembly, ModuleDefinition originModule, out AssemblyDefinition result)
            {
                result = null;
                return ResolutionStatus.AssemblyNotFound;
            }
        }

        public static int InstallResolver(string interopDir)
        {
            if (string.IsNullOrEmpty(interopDir) || !Directory.Exists(interopDir)) return 0;
            int loaded = 0;
            AssemblyLoadContext.Default.Resolving += (context, name) =>
            {
                string candidate = Path.Combine(interopDir, name.Name + ".dll");
                if (File.Exists(candidate)) return context.LoadFromAssemblyPath(candidate);
                return null;
            };
            foreach (string file in Directory.EnumerateFiles(interopDir, "*.dll"))
            {
                try
                {
                    AssemblyLoadContext.Default.LoadFromAssemblyPath(file);
                    loaded++;
                }
                catch (Exception ex)
                {
                    Console.WriteLine("[ZsilBootstrap] could not load " + Path.GetFileName(file) + ": " + ex.Message);
                }
            }
            return loaded;
        }

        public static bool InitializeIl2CppInterop(string unityVersion)
        {
            Type runtimeType = Type.GetType("Il2CppInterop.Runtime.Startup.Il2CppInteropRuntime, Il2CppInterop.Runtime");
            Type configType = Type.GetType("Il2CppInterop.Runtime.Startup.RuntimeConfiguration, Il2CppInterop.Runtime");
            if (runtimeType == null || configType == null)
            {
                Console.WriteLine("[ZsilBootstrap] Il2CppInterop.Runtime is not available");
                return false;
            }
            object config = Activator.CreateInstance(configType);
            PropertyInfo versionProperty = configType.GetProperty("UnityVersion", BindingFlags.Public | BindingFlags.Instance);
            if (versionProperty != null && !string.IsNullOrEmpty(unityVersion))
            {
                versionProperty.SetValue(config, UnityVersion.Parse(unityVersion));
            }
            PropertyInfo detourProperty = configType.GetProperty("DetourProvider", BindingFlags.Public | BindingFlags.Instance);
            if (detourProperty != null)
            {
                detourProperty.SetValue(config, new ZsilDetourProvider());
            }
            MethodInfo create = runtimeType.GetMethod("Create", BindingFlags.Public | BindingFlags.Static);
            if (create == null)
            {
                Console.WriteLine("[ZsilBootstrap] Il2CppInteropRuntime.Create not found");
                return false;
            }
            object runtime = create.Invoke(null, new object[] { config });
            Type loggerExtensionsType = Type.GetType("Il2CppInterop.Common.LoggerExtensions, Il2CppInterop.Common");
            MethodInfo addLogger = loggerExtensionsType?.GetMethod("AddLogger", BindingFlags.Public | BindingFlags.Static);
            addLogger?.MakeGenericMethod(runtimeType).Invoke(null, new object[] { runtime, new ZsilInteropLogger() });
            Type harmonyType = Type.GetType("Il2CppInterop.HarmonySupport.HarmonySupport, Il2CppInterop.HarmonySupport");
            MethodInfo addHarmony = harmonyType != null
                ? harmonyType.GetMethod("AddHarmonySupport", BindingFlags.Public | BindingFlags.Static)
                : null;
            if (addHarmony != null && addHarmony.IsGenericMethodDefinition)
            {
                addHarmony.MakeGenericMethod(runtimeType).Invoke(null, new object[] { runtime });
            }
            MethodInfo start = runtimeType.GetMethod("Start", BindingFlags.Public | BindingFlags.Instance);
            if (start == null || runtime == null)
            {
                Console.WriteLine("[ZsilBootstrap] Il2CppInteropRuntime.Start not found");
                return false;
            }
            start.Invoke(runtime, null);
            return true;
        }

        public static bool InitializeBepInExPaths(string executablePath, string runtimeDir, string pluginDir)
        {
            Type pathsType = Type.GetType("BepInEx.Paths, BepInEx.Core");
            if (pathsType == null)
            {
                Console.WriteLine("[ZsilBootstrap] BepInEx.Core is not available");
                return false;
            }
            string root = string.IsNullOrEmpty(runtimeDir) ? null : Path.GetDirectoryName(runtimeDir.TrimEnd('/', '\\'));
            if (!string.IsNullOrEmpty(root))
            {
                foreach (string sub in new[] { "config", "plugins", "patchers", "cache" })
                {
                    try { Directory.CreateDirectory(Path.Combine(root, sub)); } catch (Exception) { }
                }
            }
            MethodInfo setExecutable = pathsType.GetMethod("SetExecutablePath", BindingFlags.Public | BindingFlags.Static);
            if (setExecutable == null) return false;
            string[] search = new string[] { runtimeDir, pluginDir }.Where(s => !string.IsNullOrEmpty(s)).ToArray();
            setExecutable.Invoke(null, new object[] { executablePath, root, runtimeDir, false, search });
            MethodInfo setPlugin = pathsType.GetMethod("SetPluginPath", BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static);
            if (setPlugin != null && !string.IsNullOrEmpty(pluginDir))
            {
                setPlugin.Invoke(null, new object[] { pluginDir });
            }
            PropertyInfo pluginPath = pathsType.GetProperty("PluginPath", BindingFlags.Public | BindingFlags.Static);
            PropertyInfo configPath = pathsType.GetProperty("ConfigPath", BindingFlags.Public | BindingFlags.Static);
            Console.WriteLine("[ZsilBootstrap] BepInEx PluginPath=" + (pluginPath != null ? (pluginPath.GetValue(null) ?? "") : "") +
                              " ConfigPath=" + (configPath != null ? (configPath.GetValue(null) ?? "") : ""));
            try
            {
                Logger.Listeners.Add(new ZsilBepInExLogListener());
                Console.WriteLine("[ZsilBootstrap] BepInEx log listener attached");
            }
            catch (Exception ex)
            {
                Console.WriteLine("[ZsilBootstrap] BepInEx log listener failed: " + ex.Message);
            }
            return true;
        }
    }
}
