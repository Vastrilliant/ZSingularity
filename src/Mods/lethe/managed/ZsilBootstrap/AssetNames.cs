using System;
using System.Collections;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Il2CppInterop.Runtime;
using Il2CppInterop.Runtime.InteropTypes;

namespace ZsilBootstrap
{
    public static class ZsilAssetNames
    {
        public static string[] From(object assets)
        {
            var names = new List<string>();
            var seen = new HashSet<string>(StringComparer.Ordinal);
            if (assets is IEnumerable entries)
            {
                foreach (object asset in entries)
                {
                    if (!(asset is Il2CppObjectBase wrapper)) continue;
                    string name = asset.GetType().GetProperty("name")?.GetValue(asset) as string;
                    if (string.IsNullOrEmpty(name)) continue;
                    name = name.ToLowerInvariant() + Extension(wrapper);
                    if (seen.Add(name)) names.Add(name);
                }
            }
            return names.ToArray();
        }

        private static string Extension(Il2CppObjectBase asset)
        {
            IntPtr type = IL2CPP.il2cpp_object_get_class(asset.Pointer);
            switch (Marshal.PtrToStringAnsi(IL2CPP.il2cpp_class_get_name(type)))
            {
                case "GameObject": return ".prefab";
                case "TextAsset": return ".bytes";
                case "TimelineAsset": return ".playable";
                default: return "";
            }
        }
    }
}
