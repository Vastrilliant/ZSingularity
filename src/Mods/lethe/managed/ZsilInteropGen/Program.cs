using System;

namespace ZsilInteropGen
{
    internal static class Program
    {
        private static int Main(string[] args)
        {
            if (args.Length != 4)
            {
                Console.Error.WriteLine("usage: ZsilInteropGen <UnityFramework> <global-metadata.dat> <unity-version> <output-dir>");
                return 2;
            }
            ZsilBootstrap.Bootstrap.PrebuildInterop(args[0], args[1], args[2], args[3]);
            return 0;
        }
    }
}
