# Changelog

## [Unreleased]

## [0.3.3] - 2026-11-29

### Added

- Opt-in primitive array indexing for JIT and AOT through `JitConfig::array_access`. AOT validates the host layout
  before installing affected functions.
- Differential and AOT coverage for floating-point casts to each integer width, and AOT probes for strict
  suspension compatibility with line cues and inline script calls.

### Changed

- Compile `SwapPtr`, `LdGRdR4`, `ChkRefS`, `ClrHi`, `AllocMem`, `SetListSize`, `PshListElmnt`, `SetListType` and
  list-pattern `FREE` for JIT and AOT.
- Inline `CALLINTF` and `CallPtr` frame preparation for resolved script callees in JIT and AOT when the call stack
  and current stack block have room.
- Batch eager compilation per module. Call known script functions directly by C symbol within the same eager JIT
  batch or AOT export, up to the existing script call-depth limit.
- Record direct-call dependencies in AOT exports so the loader can skip callers whose callees cannot be installed.
- Match the AOT library and manifest by export identifier, check versioned bytecode fingerprints and resolve externs
  for surviving functions. Regenerate older artifacts to load them.

### Fixed

- Disable the array fast path in strict suspension mode (`hack_ignore_suspend = false`) so the VM handles
  suspension at system call instructions. Variadic index methods use the regular call path.
- Report the caller's location when the call stack is exhausted before an indirect call pushes its frame.
- Initialize only heap object and funcdef pointer slots when the indirect call path uses the stack growth helper.
- Return to the VM when stack preparation fails for a known callee, before clearing its local slots or dispatching it.
- Retire direct-call batches when a member loses its native entry, and clean up pending registrations on V1 teardown.
- Fingerprint semantic bytecode operands for AOT. Skip functions when embedded IDs or known callee frame layouts
  change, including callees outside the export.
- Include the suspension mode in every AOT function fingerprint and reject artifacts exported in the other mode.
  The new fingerprint version requires regenerating previous artifacts.
- Skip AOT functions that depend on ambiguous function declarations or changed generic call and return-handle settings.
- Allow V1 function user-data cleanup after the JIT is detached and destroyed.
- Submit eager standalone functions that append lambdas during `CompileFunction` on AngelScript 2.35.1 and later.
- Cast to the signed result type before storing promoted float-to-integer results as raw bits. Match the VM's
  float-to-unsigned casts for negative inputs and upper-range positive inputs in both register and frame slots.
  Hand inputs outside the SDK's cast range back to the VM. SDKs before 2.39 always convert through the signed type,
  so on them the upper half of the unsigned range is also left to the VM.
- Compute the AOT fingerprint of reference-copy and free operands from the type declaration instead of its type ID.
  Asking an engine-internal type, such as the function handle type, for its ID registered it as a side effect, and
  the engine then crashed at shutdown on Windows x86 when an AOT library with funcdef handles was loaded. The
  fingerprint text is unchanged, so existing artifacts still load.
- Print the first differing lines when an AOT corpus script mismatches, so the CI log shows the cause.

**Full Changelog**: https://github.com/angelscript-tools/angelscript-jit/compare/v0.3.2...v0.3.3

## [0.3.2] - 2026-11-28

### Fixed

- Build on Linux with GCC: `bytecode2c.hpp`, `bytecode2c.cpp` and `mirjit.cpp` include `<cstdint>`, which fmt 12.2 no longer provides.
- Build the 32-bit AOT target: fmt moves back to the stable 12.1.0, because 12.2.0 and 12.2.1 removed `uint128_fallback::operator~`, which their hexfloat formatting still uses on targets without a native 128-bit integer.

**Full Changelog**: https://github.com/angelscript-tools/angelscript-jit/compare/v0.3.1...v0.3.2

## [0.3.1] - 2026-11-28

### Added

- `scripts/check-submodule-pins.py` fails when a submodule is pinned to a commit that is not a stable release tag (`--report` also lists newer releases); `scripts/submodule-pins.json` holds the exceptions and CI runs the gate in a `submodule-pins` job. `vendor/mir`, the fork without tags, is the only exception.

### Changed

- Submodules now sit on stable releases: fmt 12.2.1 (was a development commit after 11.2.0), Catch2 v3.16.1 (was v3.9.0 plus two commits) and nanobench v4.6.0 (was v4.3.11 plus six commits). The Catch2 suite passes (55 test cases).
- Include `<fmt/format.h>` and `<string>` where `fmt::format` and `std::string` are used, which fmt 12 no longer provides through `<fmt/core.h>`.
- The MIR submodule points to the angelscript-tools fork, and `CONTRIBUTING.md` says why `git submodule update --remote` must not be used.
- README links moved to the angelscript-tools organization and the README follows the shared structure.

**Full Changelog**: https://github.com/angelscript-tools/angelscript-jit/compare/v0.3.0...v0.3.1

## [0.3.0] - 2026-11-27

### Added

- JIT interface version 1 (`asIJITCompiler`): the JIT now runs on AngelScript 2.31.2 to 2.36.1 through `Jit::CompileFunction`, with `detail/compat.hpp` holding every difference between releases (`SetJITFunction`, `GetDeclaredAt`, `asINT32`, the call stack constants, `onHeap`, the composite and generic call properties). Speed-ups over the interpreter match 2.39's (`loops` x20-32, `fib` x2.2-3.4, `matmul` x5-7) and the differential corpus passes on Windows x64 from 2.31.2 to 2.36.1 and on Linux x64 with 2.35.1. 2.30.2 and earlier do not build.
- The call stack push and stack check of a script call to a known callee are generated inline, with the runtime helper as the slow path: `fib(32)` runs 16-20% faster.
- VM variables are promoted to C locals (`JitConfig::experimental_register_locals`, on by default; see `docs/DESIGN.md`). Measured on Windows x64 with AngelScript 2.39: `loops` 2.5 times faster, `nbody` 1.8 times, `matmul` 1.35 times; the other benchmarks are within noise. `experimental_spill_on_native_calls` (off) writes the locals back before every direct application call.
- `tests/bench/run.py` (interleaved runs, median and p95), `matmul`, `virtual` and `closures` benchmarks, native C++ equivalents in `tests/bench/native/ceiling.cpp`, and `docs/BENCHMARKS.md` with the comparison against upstream angelsea and BlindMind Studios.
- AOT: `Jit::ExportModuleC(module, base)` writes the C of a module to `<base>.c` and the symbols the loader must provide to `<base>.externs`; compiled to a shared library with clang or gcc, `Jit::LoadAot(module, library, manifest)` installs it (symbols are resolved by name at load, functions whose bytecode changed are skipped, a library for another AngelScript release is rejected). The script corpus passes against the VM running only AOT code (`tests/aot/run.sh`); on Windows x64 with clang `-O2`, `nbody` runs 25% faster than the MIR code, `matmul` 20% and `fib` 18%. `angelsea-differential` exposes both as `ASEA_EXPORT_C=<base>` and `ASEA_AOT=<base>`, see `docs/DESIGN.md`.
- The generated C no longer holds the address of the callee's bytecode (inline script calls) or of the function of a `FuncPtr` as literals: both are extern symbols, like the other addresses.
- The `**` instructions (`POWi`, `POWu`, `POWf`, `POWd`, `POWdi`, `POWi64`, `POWu64`) are compiled natively instead of going back to the interpreter, with the VM's overflow exception; covered by `tests/scripts/pow_ops.as`.
- Calls through a function pointer (`asBC_CallPtr`) to a script function are compiled natively, like virtual calls (a null pointer, a delegate or an application function still goes to the interpreter, which raises the exception or performs the call). `closures` runs 15% faster (95 to 81 ms on Windows x64).
- `asBC_FuncPtr` is compiled natively (it pushed through the interpreter before); covered by `tests/scripts/misc_ops.as`, now part of the differential test.
- `angelsea-differential` environment switches for diagnosis: `ASEA_NO_REGLOCALS`, `ASEA_MIR_LEVEL`, `ASEA_MIR_DEBUG`, `ASEA_DUMP_MIR`, `ASEA_SHOW_OUT`, `ASEA_HITS` (lazy compilation at N hits instead of eager).

- AOT libraries also build with MSVC `cl /TC` (the GCC type macros and `restrict` come from `tests/aot/msvc_shim.h`, forced with `/FI`); `tests/aot/run.sh` takes `CC=cl` and the 29 runnable scripts match on Windows x64. AOT on arm64 passes under qemu with gcc.
- 32-bit x86 builds (`ASEA_NO_MIR`, automatic when pointers are 32 bits): the JIT compiles without MIR and runs AOT libraries only. `loops` x29-41, `matmul` x5-8, `sieve` x4 and `fib` x2-3.4 over the VM; the 29 corpus scripts match on Windows x86 (MSVC) and Linux x86 (gcc, 32-bit container). Two new CI jobs (`x86-linux`, `x86-windows`, experimental) and `tests/aot/ci-i386.sh`. New ABI `AbiMask::WINDOWS_MSVC_X86`: non-virtual `thiscall` is called as `__fastcall` with a dummy EDX argument.
- `.github/workflows/ci.yml`: an experimental macOS x64 job (`macos-15-intel`) to reproduce the upstream failure; macOS x64 is still unsupported until it passes.

### Fixed

- Three MIR bugs, found because the promoted locals produce many more live registers (`vendor/mir`, a separate commit in the `mir` submodule):
  - copy propagation swapped the operands of an `and` without renumbering their SSA edges, which `gen_assert` caught on aarch64 (silent abort) and which corrupted memory on x64;
  - `try_spilled_reg_mem` overflowed its operand array when one pseudo register appeared three times in an instruction (`xors t, t, t`), and left a stale operand behind, so `x ^ x`, `x + x` and `x - x` returned a wrong value;
  - the aarch64 assertion macro now prints the line before aborting.

### Changed

- Restructured the README and moved `ROADMAP.md` to `docs/ROADMAP.md`.

---
**Full Changelog**: https://github.com/angelscript-tools/angelscript-jit/compare/v0.2.0...v0.3.0

## [0.2.0] - 2026-11-25

### Added

- A compiled function that calls another compiled function keeps running when the callee returns, instead of going back to the VM and being dispatched in again (`JitConfig::experimental_direct_continue`, on by default). It applies up to 256 nested script frames; deeper calls go through the VM, so deep recursion cannot exhaust the native stack. `fib(32)` runs about 28% faster.
- Interface method calls (`CALLINTF` on an interface) are compiled instead of left to the VM, through `asea_resolve_virtual_function`. A loop calling interface methods runs about 17% faster.
- `tests/bench` (six scripts) and `angelsea-differential --time N`, which reports the best of N runs of the VM and of the JIT. The `angelsea-bench` target runs them.
- `angelsea-differential` accepts a folder as an argument, so CI does not depend on shell patterns.
- Regression scripts: a `double` at an unaligned offset, recursion 20000 frames deep, and method calls through null handles.
- `README.es.md`, `CONTRIBUTING.md` (English and Spanish), `docs/THIRD_PARTY.md`, and a support table by AngelScript release and platform.

### Fixed

- aarch64: a load or store at an offset that is not a multiple of the access size aborted code generation with `fatal failure in matching insn` (AngelScript aligns object properties to 4 bytes, so a `double` can sit at offset 12). The offset is now rebuilt in a temporary register, in `vendor/mir`. Every generated script that had a class with an `int` before a `double` failed on Linux and macOS arm64.
- A virtual method call through a null handle crashed with a segmentation fault. The VM now executes the call and raises the script exception.

### Changed

- The upstream questions and answers moved to `docs/DESIGN.md`, and `doc/TESTS.md` to `docs/TESTS.md`.
- CI builds only `main` and pull requests, skips documentation-only changes, cancels superseded runs and caches the downloaded SDKs.

---
**Full Changelog**: https://github.com/angelscript-tools/angelscript-jit/compare/v0.1.0...v0.2.0

## [0.1.0] - 2026-11-25

First release of the fork of [asumagic/angelsea](https://github.com/asumagic/angelsea) at upstream commit `1d367d4`.

### Added

- A differential test host (`tests/differential`) and a seeded program generator (`generate.py`) that compare the plain VM with the JIT on every script.
- CI against AngelScript 2.37.0, 2.38.0 and 2.39.0 on Linux and Windows x86-64, plus Linux and macOS arm64 as experimental jobs.

### Changed

- The vendored AngelScript is pinned to v2.39.0.
- `JitConfig::hack_ignore_context_inspect` is `false` by default.
- The `mir` submodule URL is absolute.

### Fixed

- Script exceptions raised by application functions during direct system calls (an out of bounds `array` access, for example) were dropped, and the script crashed on the null reference that followed. The JIT now sets `m_callingSystemFunction` around direct calls and returns to the VM when the context is no longer active.
- AngelScript 2.37.0 did not build (`IsVariadic` exists from 2.38) and crashed with `human_readable` output (`GetDeclaredAt` reads out of bounds when a function has no section).
