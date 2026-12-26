# Madeira JIT helper (vendored / adapted)

Upstream: https://github.com/willfaust/madeira
Commit: d7b30a32968c794f43ca5c8e3c249404b272703e
License: GPL-3.0-or-later (Madeira Converter Exception)

- `madeira-jit.js`: debugger script implementing the `BRK #0xf00d` protocol
  (x16 = 0 detach, x16 = 1 prepare executable region). Embedded into
  `ZSingularity.dylib` as the `__DATA,__zsjit` section.
  Modified from upstream: `zsilPrepareMemoryRegion` sends full 64-bit page addresses
  (`M<addr>,1:69`) for pages at or above 64 GiB, because StikJIT's host
  `prepare_memory_region` writes only 9 hex digits of the address (Husk PR #295 /
  StikJIT #5) and would corrupt unrelated memory.
- `JITAllocator.h`, `JITAllocator.c`: Madeira's JIT region allocator and
  `jit26_prepare_region` / `jit_install_trap_handler` reference implementation.
- `appex/ZSJitHelper.swift`, `appex/Info.plist`: JIT helper app extension
  adapted from Madeira's `MadeiraJITHelper.swift` and `JITBuiltInMessages.swift`.
  It links `StikJIT.framework` from the official StikJIT 2.0.1 release
  (https://github.com/StikDebug/StikJIT/releases/tag/2.0.1) and forwards
  `enable` / `prepare` requests to StikJIT, which attaches the debugger and runs
  `madeira-jit.js` for the current process.
- `appex/RSDPortResolver.swift`, `appex/RSDPortScanner.swift`: copied from Henge
  (https://github.com/Leviidev/Henge, GPL-2.0-or-later) to find the dynamic
  RemotePairing port (`_remotepairing._tcp`) and scan open ports when Bonjour
  gives nothing, because every Apple device on the LAN advertises
  `_remotepairing._tcp`.
- `rppairing/MadeiraRPPairing.h`: C interface of Madeira's on-device remote
  pairing library (`build/rppairing-ios`, linked as `libmadeira_rppairing.a`).
  The build step compiles it from the Madeira source; `ZSJitHelper.m` resolves
  its symbols with `dlsym` so the tweak still links if the library is absent.

`src/Mods/lethe/interp/ZsilJit.c` uses the same protocol: it checks
`CS_DEBUGGED` via `csops`, installs the SIGTRAP fallback handler for
`brk #0xf00d`, tries a direct RWX mapping first, and on TXM devices asks the
debugger to allocate and bless an executable region (`x16 = 1`, `x0 = NULL`),
exposing the `zsil_jit_is_acquired()` gate that all managed loading waits on.
After acquisition an `mmap` wrapper (only for callers inside
`ZSingularity.dylib`) asks the debugger for blessed, writable arenas for
Mono's `PROT_EXEC` JIT allocations.

`src/Mods/lethe/jit/ZSJitHelper.m` talks to the appex through `NSExtension`
(principal class `ZSJitHelperHandler`, request key `zsjit-request`, response key
`zsjit-response`), stores the RPPairing file in the Keychain (`ZSJitPairing` /
`rppairing`), advertises `_remotepairing-pairable-host._tcp` for pairing from
Settings > Privacy & Security > Developer Mode, and exposes
`+beginPairingWithCompletion:` / `+enableJitWithCompletion:`.
