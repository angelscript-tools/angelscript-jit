# Platforms

**[English](PLATFORMS.md)** | **[Español](PLATFORMS.es.md)**

## Systems and architectures

|    | OS       | Architecture | ABI   | Notes |
|----|----------|--------------|-------|-------|
| ✅ | Linux    | x86-64       | gcc   | Suite, fuzz and AOT corpus verified |
| ✅ | Windows  | x86-64       | MSVC  | Full suite verified |
| ✅ | Windows  | x86-64       | MinGW | Tested upstream |
| ⚠️ | Linux    | aarch64      | gcc   | Suite, fuzz seeds 1–12 and AOT corpus passed under QEMU |
| ⚠️ | macOS    | aarch64      | Apple | Unverified in this round |
| ⚠️ | macOS    | x86-64       | Apple | Unverified in this round. See [upstream issue #3][mir-macos-x64]. |
| ⚠️ | Windows  | 32-bit x86   | MSVC  | AOT only. Historical corpus pass at 0.3.0 (2026-11-27), SDK 2.39.0. |
| ⚠️ | Linux    | i386         | gcc   | AOT only. Corpus passed at 0.3.0 (2026-11-27) and in later local tests. |
| ❓ | Linux    | riscv64, ppc64le | gcc | Supported by MIR, not tested |
| ❌ | Linux    | s390x        | gcc   | Big-endian is not supported |

[mir-macos-x64]: https://github.com/asumagic/angelsea/issues/3

## Notes

- On Windows x64 with MSVC, SDKs from 2.31.2 through 2.39.0 built. SDKs from 2.33.0 run the full script corpus.
  SDKs 2.31.2 and 2.32.0 cannot compile five corpus scripts because of syntax that those releases lack.
  The same five scripts fail to compile with the interpreter alone.
- Windows x64 ran fuzz seeds 1–60 with register locals both enabled and disabled. Only seeds 18, 23, 36 and 44
  differed between JIT and VM, in the sign of NaNs.
- Linux x64 with gcc also verified SDKs 2.35.1 and 2.36.1. Older SDKs hit an upstream issue in `as_symboltable.h`
  with gcc 12. MSVC builds those releases down to 2.31.2.
- The minimum SDK is 2.31.2. SDK 2.30.2 fails to build. Releases before 2.37.0 use the version 1 interface through
  `Jit::CompileFunction`. A function user-data callback retires JIT records when the function is destroyed.
- 32-bit x86 has no MIR backend. The build sets `ASEA_NO_MIR` when pointers are 32 bits, so only the ahead-of-time
  path works. See [Benchmarks](BENCHMARKS.md). The alternative on 32-bit is the [BlindMind Studios JIT][blindmind-jit].
- Standalone functions built with `asIScriptModule::CompileFunction` receive a JIT notification from AngelScript
  2.35.1 onward. Earlier releases run those functions in the VM.
- The macOS x64 and arm64 jobs are experimental. Verification needs CI because no macOS host was available in
  this round.

## Status and compile cost

The test suite runs in CI. Compared to the [BlindMind Studios JIT][blindmind-jit], upstream measured 0–40% higher
runtime performance in an application. Compile times and memory use can be higher.

- Lazy compilation is enabled by default: cold functions are never compiled.
- `Jit::SetCompileCallback` can enable asynchronous compilation. Only one thread runs code generation at a time,
  but most of the process is asynchronous.
- The JIT skips huge functions (thousands of lines) by default because MIR's cost grows quickly with function size.
  The limit is adjustable.

## What this fork adds, in detail

- **Script exceptions raised by application functions are no longer lost.** Direct calls to `CScriptArray::At` with an
  out-of-bounds index or other functions that call `asIScriptContext::SetException` used to lose the exception.
  `SetException` requires the JIT to set `m_callingSystemFunction`. The JIT now sets and clears it around direct
  calls and, like the VM, returns as soon as the context is no longer active.
- **aarch64 loads and stores at unaligned offsets.** AngelScript aligns object properties to 4 bytes, so a `double`
  can sit at offset 12. MIR's aarch64 backend could not encode that access and aborted. The fix lives in `vendor/mir`.
- `hack_ignore_context_inspect` is **off** by default. The JIT saves the program pointer before direct calls, so
  exceptions report the right line and call stack. Turn it on for speed if your application functions never raise
  script exceptions or inspect the context.
- AngelScript 2.37 builds again. `asCScriptFunction::IsVariadic` requires 2.38 or later, and 2.37's `GetDeclaredAt`
  reads out of bounds for functions without a section.
- **VM variables live in registers** (`experimental_register_locals`) and script calls to a known callee are set up
  inline. Historical measurements showed up to a 2.5× speed-up for numeric loops and a 16–20% time reduction for
  `fib`.
  See [Benchmarks](BENCHMARKS.md).
- **JIT interface V1 and AOT.** Releases 2.31.2 to 2.36.1 run through `asIJITCompiler`. `Jit::ExportModuleC` writes
  the C of a module for compiling ahead of time with clang, gcc or MSVC into a shared library. `Jit::LoadAot` installs
  it without compiling with MIR at start-up. A historical Windows x64 measurement showed a 25% time reduction for
  AOT `nbody` compared to MIR. See [DESIGN.md](DESIGN.md).
- Three MIR defects were fixed in `vendor/mir` (operand renumbering after a copy-propagation swap, an operand overflow
  in the spill rewrite, and a silent assertion abort on aarch64).
- A **differential test** (`tests/differential`). `generate.py --seed N` writes random programs (arithmetic, loops,
  recursion, classes and interfaces, arrays and strings, try/catch), so a failure can be reproduced from the seed.
- `vendor/mir` points to a fork of asumagic/mir that carries the aarch64 fix. `vendor/angelscript` is pinned to v2.39.0.

[blindmind-jit]: https://github.com/BlindMindStudios/AngelScript-JIT-Compiler
