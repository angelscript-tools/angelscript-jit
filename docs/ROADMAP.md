# Roadmap

This file is written for LLM agents and contributors picking up the work. It states what the project is, what works,
the known limits, and what is planned next, in priority order. Verify claims against the code before acting on them.

## What this repository is

`angelscript-jit` is a fork of [asumagic/angelsea](https://github.com/asumagic/angelsea), a JIT for AngelScript.

1. AngelScript bytecode is translated to C (`src/angelsea/detail/bytecode2c.cpp`). All targets share the translator.
2. The C is turned into machine code by one of two back ends:
   - **MIR** (`vendor/mir`, c2mir + MIR_gen, level 2) at runtime: x86-64 and aarch64.
   - **AOT** uses `ExportModuleC` to write `<base>.c` and `<base>.externs`. gcc, clang or MSVC builds a shared library.
     `LoadAot` checks that the library and manifest came from the same export before installing entries.
3. Anything not translated stays in the AngelScript VM (interpreter fallback is always correct).

AngelScript 2.39.0 is the reference release. The minimum is 2.31.2. The JIT uses V2 from 2.37.0 and V1 on
2.31.2 through 2.36.1. See [Platforms](PLATFORMS.md) for verification by SDK and target.

## Status by platform

| Target | State | Notes |
| --- | --- | --- |
| Windows x64 (MSVC) | blocking CI | Local suite, differential and SDK coverage |
| Linux x64 (gcc) | blocking CI | Local suite, differential, SDK and AOT corpus coverage |
| Linux arm64 | verified under qemu, experimental CI | Suite, fuzz seeds 1–12 and AOT corpus |
| 32-bit x86 | AOT only, experimental CI | Local Linux i386 AOT corpus passed |
| macOS x64 and arm64 | unverified in this round, experimental CI | Requires both macOS CI targets |

The blocking Windows and Linux x64 CI jobs run Catch2 without benchmarks, the fixed VM/JIT differential corpus,
and 120 generated scripts per seed for seeds 1–3, on SDKs 2.37.0, 2.38.0 and 2.39.0. The experimental 32-bit x86
jobs run the AOT corpus. The local results above are from the verification before the final audit fixes.

The arm64 fixes are on `aarch64-unaligned-offsets` in `vendor/mir`. The build enables `ASEA_NO_MIR` automatically when
`sizeof(void*) == 4`.

Measured x64 speed-ups over the VM are x26.5–44.3 for loops, x2.70–3.43 for nbody and x2.06–2.92 for fib.
Historical 32-bit AOT speed-ups from the 0.3.0 release (2026-11-27) were x29-41 for loops, x5.5-8 for matmul,
x3.8-4.1 for sieve, x2.1-3.4 for fib and x2.2-3.8 for nbody. See `docs/BENCHMARKS.md`.

## Known limitations

- **No inlining** of script function bodies. Call-heavy code (`fib`) gains less than loop-heavy code.
- **No array bounds-check hoisting.** Array indexing in hot loops re-checks bounds on each access.
- **Some opcodes fall back to the VM or runtime helpers.** `CALLBND` still uses the VM.
- **Application function calls** can go through runtime helpers. On 32-bit MSVC, virtual thiscall and by-value
  object returns go through the slower `asea_call_system_function` helper.
- **32-bit x86 has no runtime JIT.** Only AOT libraries run natively. Unlisted functions run in the VM. Earlier
  measurements ruled out TinyCC as an in-process back end (fib x0.53, nbody x0.85 and loops x10 versus the VM).
- **32-bit x86 verified on 2.39.0 only.** 2.37, 2.38 and the V1 interface are untested on x86 and stay marked
  unsupported in the README matrix.
- **macOS x64 and arm64 need CI verification.** For the x64 failure reported upstream, investigate mmap/W^X in
  `MIR_gen` first, then `__USER_LABEL_PREFIX__` and `asea_*` symbol resolution in `mirjit.cpp`, `long double` and
  `va_list` in the c2mir headers, and vtable dereferences in virtual calls (`bytecode2c.cpp`, `MACOS_X86_64` branch).
- **AOT on macOS** is not implemented in `tests/aot/run.sh` (needs `-dynamiclib`, `.dylib`).

## Done

- Generate native C for former VM fallbacks: `SwapPtr`, `LdGRdR4`, `ChkRefS`, `ClrHi`, `AllocMem`, `SetListSize`,
  `PshListElmnt`, `SetListType` and list-pattern `FREE`. `LdGRdR4` requires an address that resolves to exactly one
  script or registered global.
- Prepare frames inline for `CALLINTF` and `CallPtr` on resolved script callees when the call stack and current
  stack block have room. Stack growth uses the runtime helper.
- Batch eager compilation per module. Known script callees in the same eager JIT batch or AOT export use direct
  C calls within the 256-frame guard. Removing or replacing an entry retires its direct-call group. Shared
  functions use the existing dispatch for calls to other script functions.
- Automatic eager grouping follows the SDK's full-module notification order. Moduleless and shared functions have
  individual submissions. For example, `direct_call_frames.as` instantiates `array<int>`, whose three factory stubs
  and one list-factory stub are reported individually during compilation, before the module's own notification pass.
  From AngelScript 2.35.1, `CompileFunction` can report an outer function alone. If only generated lambdas follow it,
  the JIT can submit it individually.
- Failed frame preparation for a known callee returns to the VM before clearing slots or dispatching the callee.
  If the caller can catch the exception, it uses the existing exit block to publish live promoted locals.
- AOT records dependencies between directly called functions. Fingerprints cover semantic operands, embedded IDs,
  known callee frame layouts and generic call mode. Every function fingerprint records `hack_ignore_suspend`, so
  a mode mismatch rejects all entries, including leaf functions and callers compiled with inline frame setup.
  The export identifier ties the library to its manifest. The loader skips changed functions, functions with
  missing or ambiguous externs, and callers that depend on them.
- Hosts can opt in to inline primitive array indexing through `JitConfig::array_access`. Each access reloads the
  buffer and length so it sees resizes. Strict suspension disables the fast path.
- `float` and `double` conversions to `uint` and `uint64` match the VM for representable inputs, including negative
  values converted through the signed type and, from SDK 2.39, positive values above its maximum. Older SDKs replay
  that upper half in the VM. Conversions to `uint8` and
  `uint16` narrow the `uint` result. Inputs outside the SDK cast range and NaNs go through the interpreter.
  Signed conversions use their declared type before storing promoted bits, just as frame stores use that type.

The J2 experiment kept register locals across `CALLINTF`, `CALLBND` and `CallPtr`. It was reverted after Windows
x64 measurements with MIR level 2 showed slower times for `virtual` (+8%), `closures` (+5%) and `objects` (+12%).
Retry only together with a change that reduces spill traffic around calls.

## Planned work, in priority order

### 1. macOS x64 and arm64 (needs CI)
1. Run the `macos-15-intel` and `macos-15` targets from `.github/workflows/ci.yml` and investigate failures.
2. Fix any failures at the source in MIR or in the `bytecode2c` ABI branch.
3. Add `.dylib` support to `tests/aot/run.sh` and an AOT step to the macOS CI jobs.
4. Mark each macOS target supported only when Catch2, the differential corpus, fuzz seeds 1-25 and AOT all pass in CI.

### 2. 32-bit x86 follow-ups
- Verify 2.37, 2.38 and V1 on x86 and update the README matrix rows.
- Add an ABI mask for Linux i386 if the generic stack-`this` path proves a bottleneck.
- Measure the opt-in primitive array fast path on x86 AOT. Other indexing calls follow the system call path.
- Expected ceiling: 70-90% of the x64 AOT speed-up (8 registers, 64-bit values in pairs).

### 3. Performance (shared by all targets)
- Inline small script functions.
- Hoist array bounds checks out of loops.
- Replace remaining opcode fallbacks, including `CALLBND`.
- Keep inlining `pow` helpers and speeding up `asea_cast` as ideas. Neither has a benchmark row to test against the
  acceptance rule.

Keep a change only if the target benchmark improves by at least 5% and no other row worsens by more than 3%.
See [Benchmarks](BENCHMARKS.md) for how to account for host binary alignment in build comparisons.

### 4. Tooling and integration
- CLI (`angelscript-cli`): wire AOT into x86 builds (`scripts/plan-engine-builds.py`, `scripts/build-engine.py`).
- Embedding host integration.

## Working rules for agents

- Never commit or push on the user's behalf; only the user commits.
- No personal paths, emails or usernames in tracked files.
- Configure with `cmake -S . -B build -G Ninja -DASEA_ENABLE_TESTING=ON`. Run Catch2 from the `tests` directory with
  `../build/tests/angelsea-tests "~[benchmark]"`. The differential host is `build/tests/angelsea-differential`.
  For the AOT corpus, use `CC=<cc> EXT=<so|dll> sh tests/aot/run.sh <differential exe> <outdir>`.
- 32-bit Linux checks run in Docker: `docker run --rm -v "$PWD:/src:ro" i386/debian:12 sh /src/tests/aot/ci-i386.sh`.
- Design details: `docs/DESIGN.md`. Measurements: `docs/BENCHMARKS.md`.
