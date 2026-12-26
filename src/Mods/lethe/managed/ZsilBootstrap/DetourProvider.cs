using System;
using System.Runtime.InteropServices;
using Il2CppInterop.Runtime.Injection;

namespace ZsilBootstrap
{
    internal static class ZsilDetourNative
    {
        [DllImport("__Internal", CallingConvention = CallingConvention.Cdecl)]
        public static extern int zsil_detour_prepare(IntPtr target, IntPtr replacement, out IntPtr trampoline);

        [DllImport("__Internal", CallingConvention = CallingConvention.Cdecl)]
        public static extern int zsil_detour_apply(IntPtr target);

        [DllImport("__Internal", CallingConvention = CallingConvention.Cdecl)]
        public static extern int zsil_detour_remove(IntPtr target);
    }

    public sealed class ZsilDetourProvider : IDetourProvider
    {
        public IDetour Create<TDelegate>(nint original, TDelegate target) where TDelegate : Delegate
        {
            if (target == null) throw new ArgumentNullException(nameof(target));
            return new ZsilDetour(original, Marshal.GetFunctionPointerForDelegate(target), target);
        }
    }

    internal sealed class ZsilDetour : IDetour
    {
        private readonly nint target;
        private readonly nint detour;
        private readonly Delegate keepAlive;
        private nint trampoline;
        private bool prepared;
        private bool applied;

        public ZsilDetour(nint target, nint detour, Delegate keepAlive)
        {
            this.target = target;
            this.detour = detour;
            this.keepAlive = keepAlive;
        }

        public nint Target => target;
        public nint Detour => detour;
        public nint OriginalTrampoline => trampoline;

        private void Prepare()
        {
            if (prepared) return;
            IntPtr tramp;
            int ok = ZsilDetourNative.zsil_detour_prepare((IntPtr)target, (IntPtr)detour, out tramp);
            if (ok == 0) throw new InvalidOperationException("could not prepare native detour at 0x" + target.ToString("X"));
            trampoline = tramp;
            prepared = true;
        }

        public void Apply()
        {
            if (applied) return;
            Prepare();
            int ok = ZsilDetourNative.zsil_detour_apply((IntPtr)target);
            if (ok == 0) throw new InvalidOperationException("could not apply native detour at 0x" + target.ToString("X"));
            applied = true;
        }

        public T GenerateTrampoline<T>() where T : Delegate
        {
            Prepare();
            return Marshal.GetDelegateForFunctionPointer<T>((IntPtr)trampoline);
        }

        public void Dispose()
        {
            if (applied)
            {
                ZsilDetourNative.zsil_detour_remove((IntPtr)target);
                applied = false;
            }
            GC.KeepAlive(keepAlive);
        }
    }
}
