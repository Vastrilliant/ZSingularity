# Madeira JIT helper (vendored)

Upstream: https://github.com/willfaust/madeira
Commit: d7b30a32968c794f43ca5c8e3c249404b272703e
License: GPL-3.0-or-later (Madeira Converter Exception)

- `madeira-jit.js`: debugger script implementing the `BRK #0xf00d` protocol
  (x16 = 0 detach, x16 = 1 prepare executable region). Embedded into
  `ZSingularity.dylib` as the `__DATA,__zsjit` section.
- `JITAllocator.h`, `JITAllocator.c`: Madeira's JIT region allocator and
  `jit26_prepare_region` / `jit_install_trap_handler` reference implementation.

`src/Mods/lethe/interp/ZsilJit.c` uses the same protocol: it checks
`CS_DEBUGGED` via `csops`, installs the SIGTRAP fallback handler for
`brk #0xf00d`, asks the debugger script to turn a probe page executable
(`x16 = 1`), verifies the page protection, and exposes the
`zsil_jit_is_acquired()` gate that all managed loading waits on.
