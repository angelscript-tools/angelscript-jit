# Benchmarks

How much faster the generated code is than the AngelScript interpreter, than the previous state of this fork, than
upstream angelsea, than the BlindMind Studios JIT, and than native C++ compiled with `-O2`.

## Method

- Scripts: `tests/bench/*.as`. Native equivalents of each one: `tests/bench/native/ceiling.cpp`.
- Runner: `python tests/bench/run.py --diff <angelsea-differential> --native <ceiling>`. It runs every script
  `--runs` times interleaved, each run being the best of `--inner` executions, and reports the median and the p95.
- The VM and the JIT run in separate AngelScript engine instances in the same process. `JIT/VM` is the speed-up
  (VM time divided by JIT time). Compare absolute times within each table.
- For the final x64 results, VM and JIT times are medians of seven interleaved runs, each taking the best of three
  inner executions.

## Results (this fork, Windows x64, ms)

MSVC Release, MIR level 2. The test harness enabled the array fast path with a host-provided descriptor.

| Benchmark | VM | JIT | JIT/VM |
| --- | --- | --- | --- |
| closures | 154.2 | 69.6 | x2.22 |
| fib | 110.9 | 37.9 | x2.92 |
| loops | 447.4 | 16.9 | x26.5 |
| matmul | 127.7 | 8.7 | x14.6 |
| nbody | 339.6 | 99.1 | x3.43 |
| objects | 223.6 | 77.1 | x2.90 |
| sieve | 200.1 | 37.9 | x5.28 |
| strings | 193.7 | 133.7 | x1.45 |
| virtual | 208.0 | 68.9 | x3.02 |

### Change from the previous build (Windows x64)

Same machine, interleaved runs of the builds before and after this work. The deltas cover the cumulative changes.
Times are JIT milliseconds.

| Benchmark | Before | After | Change |
| --- | --- | --- | --- |
| matmul | 19.2 | 8.7 | -54% |
| sieve | 52.6 | 37.7 | -28% |
| closures | 76.7 | 69.2 | -10% |
| virtual | 76.8 | 68.5 | -11% |

`objects` was about 3–7% faster, close to the alignment noise floor of a few percent. Other rows were within noise.
Host binary alignment can move timings by up to about 20% between builds even when the generated C is identical.
Use rows whose generated C changed to compare builds.

## Linux x64 (gcc Release, container, ms)

| Benchmark | VM | JIT | JIT/VM | Native C++ | Native/JIT |
| --- | --- | --- | --- | --- | --- |
| closures | 250.4 | 119.8 | x2.09 | 5.3 | 4% |
| fib | 158.3 | 76.9 | x2.06 | 4.4 | 6% |
| loops | 783.0 | 17.7 | x44.3 | 24.6 | 139% |
| matmul | 130.7 | 8.9 | x14.6 | 1.5 | 17% |
| nbody | 538.0 | 199.2 | x2.70 | 48.3 | 24% |
| objects | 329.9 | 119.5 | x2.76 | 6.3 | 5% |
| sieve | 248.2 | 62.4 | x3.98 | 13.8 | 22% |
| strings | 167.6 | 69.5 | x2.41 | 8.2 | 12% |
| virtual | 309.9 | 123.0 | x2.52 | 3.9 | 3% |

`Native/JIT` is native C++ time divided by JIT time. At 100% they take the same time. The JIT completed `loops` in
17.7 ms versus 24.6 ms for the native build in this measurement.

## AOT (`ExportModuleC` + `LoadAot`, ms)

Historical measurements of the same scripts, running only the library built from the export
(`ASEA_HITS=999999999`, so MIR never compiles) against the MIR code of the same build. Library compiled with `-O2`.

| Benchmark | Windows x64 clang | MIR (same run) | Linux x64 gcc 13 | MIR (same run) |
| --- | --- | --- | --- | --- |
| loops | 15.1 | 17.9 | - | - |
| nbody | 78.9 | 104.4 | 159.3 | 209.8 |
| matmul | 16.5 | 20.4 | 36.6 | 41.0 |
| fib(32) | 35.4 | 43.1 | 83.0 | 82.4 |
| sieve | 56.1 | 58.6 | - | - |

The compiler optimises the arithmetic better than MIR (nbody -25%, loops -16%), but the cost that remains is the same
in both: calls into the runtime, reference counting and application functions, which the AOT code reaches through the
same table of addresses. AOT is therefore worth it for numeric scripts and for avoiding the 4.5 ms compile cost per
function at start-up; it does not approach native C++ on call-heavy code.

## 32-bit x86 (AOT only, ms)

MIR has no 32-bit backend, so on x86 the JIT is built without it (`ASEA_NO_MIR`) and the only compiled code is an AOT
library: export the module, build the C with gcc or MSVC, load it. Everything not in the library runs in the
interpreter. The historical 0.3.0 results (release dated 2026-11-27) used `--time 3` on AngelScript 2.39.0.
Each speed-up compares against the VM of the same build.

| Benchmark | Windows x86 (MSVC `cl /O2`) | Linux x86 (gcc 13 -O2, Docker) |
| --- | --- | --- |
| loops | x29.3 | x40.8 |
| matmul | x8.0 | x5.5 |
| sieve | x4.1 | x3.75 |
| fib(32) | x3.4 | x2.07 |
| nbody | x2.2 | x3.83 |

At 0.3.0, all 29 runnable corpus scripts matched the VM on both x86 targets. Later local AOT corpus verification
covered Linux i386. For direct application method calls such as `array::opIndex`, gcc uses the Itanium i386
convention with `this` as the first stack argument. MSVC uses `__fastcall` with `this` in ECX, a dummy EDX
argument, and the remaining arguments on the stack. Virtual `thiscall` and `thiscall` with a by-value object return
use the runtime helper. Before the MSVC calling convention was added, `matmul` and `sieve` ran at x0.4 on Windows x86.

A runtime compiler for 32-bit was measured and rejected: compiling the generated C with TinyCC 0.9.27 in-process gives
`loops` x10 but `fib` x0.53, `nbody` x0.85, `sieve` x1.29 and `matmul` x1.41 (Linux x64, same code, MIR in the same run:
x44, x2.1, x2.7, x3.4, x3.5), so a TinyCC backend would be slower than the interpreter on call-heavy code.

## Against other JITs (same scripts, x64)

Earlier measurements with the fork build used for that comparison.

| Benchmark | This fork (earlier build) | Upstream angelsea | BlindMind (2.30.2) |
| --- | --- | --- | --- |
| loops | x28.0 | x12.0 | x9.3 |
| matmul | x6.4 | x6.5 | x0.56 |
| sieve | x3.8 | x4.5 | x0.68 |
| nbody | x3.3 | x1.9 | x1.75 |
| virtual | x2.7 | x2.5 | x0.59 |
| objects | x2.6 | x2.2 | x0.58 |
| fib(32) | x3.3 | x2.0 | x1.44 |
| closures | x2.1 | x1.9 | x0.53 |
| strings | x1.46 | x1.48 | x1.04 |

Speed-up over the interpreter of the same build (higher is better; below 1 is slower than the interpreter).

- **Upstream angelsea** is commit `1d367d4` of this repository, built and measured with the same runner. It does
  not pass this fork's exception and null-handle tests. It was faster on `sieve` in this historical comparison
  (x4.5 against x3.8). The cause was not isolated. The fork's direct application calls keep the context valid for
  script exceptions.
- **BlindMind Studios** (`BlindMindStudios/AngelScript-JIT-Compiler`) only builds against old releases: measured with
  AngelScript 2.30.2 and one source change (`auxiliary` was renamed `objForThiscall`) on x64. It is slower than the
  interpreter on everything that calls an application function or the array add-on (`sieve`, `matmul`, `objects`,
  `virtual`, `closures`), and faster on pure arithmetic. It targets the `asIJITCompiler` V1 interface.
- **An engine-specific x86-32 JIT plugin** (V1, GPL-3) was not measured: it needs a 32-bit build against 2.36.1 and the
  code cannot be reused under this license. It is x86-32 only, like BlindMind it is a template JIT.

## JIT interface V1 (releases before 2.37, Windows x64)

Speed-up over the interpreter of the same release, `angelsea-differential --time 3`:

| Release | loops | fib(32) | sieve | nbody | matmul |
| --- | --- | --- | --- | --- | --- |
| 2.36.1 | x28.7 | x3.5 | x3.9 | x3.9 | x6.2 |
| 2.35.1 | x31.8 | x3.4 | x4.8 | x4.1 | x7.0 |
| 2.34.0 | x23.7 | x2.3 | x3.1 | x3.1 | x4.9 |
| 2.33.0 | x20.4 | x2.2 | x2.9 | x3.1 | x5.0 |
| 2.32.0 | x23.8 | x2.4 | x3.2 | x2.9 | x5.3 |
| 2.31.2 | x19.6 | x2.3 | x3.2 | x3.0 | x5.2 |

The ratio depends on how fast each release's interpreter is, so only compare rows of the same column loosely. Single
runs of `--time 3`, not the interleaved median of `run.py`.

## What was done, what it cost, what is left

| Item | Result | Complexity |
| --- | --- | --- |
| Variables in registers | Historical: loops x2.5, nbody x1.8, matmul x1.35 | High: dataflow, spills, 3 MIR defects |
| Inline call setup | Historical: fib -16..20% | Medium |
| Native `FuncPtr`, `**`, `CallPtr` | closures -15%, no interpreter round trip for `**` | Low to medium |
| JIT interface V1 | 2.31.2 to 2.36.1 work, same speed-ups | High: one header of per-release differences, internals differ |
| AOT export and load | Historical: nbody -25% against MIR. No compile at start-up. | High: extern address table |
| MIR level 3, compile thresholds | no gain, defaults kept | Measured only |
| Native C for former VM fallbacks | Pointer, global, null-check, high-byte, allocation and list opcodes | — |
| Inline frames for indirect calls | Resolved interface and function-pointer calls can prepare frames inline | — |
| Direct calls within a module | Eager JIT batches and AOT exports can call known script callees directly | — |
| Opt-in primitive array fast path | Present in the Windows interleaved comparison: `matmul` -54%, `sieve` -28% | — |
| `CALLBND` | Still falls back to the interpreter | — |
| Inlining of small callees | not done: it would fuse frames and change what `GetCallstack` and exceptions see; the inline call setup already took the cheap part | Very high |
| `array<T>` bounds-check hoisting | not done: depends on the add-on's layout in each release | High |
| Releases before 2.31.2 | do not build (no `asIStringFactory`-era API, older internals) | - |

## Limits

- Calls into application functions such as `string` and `dictionary` retain their C++ cost. Hosts can opt in to
  inline primitive array indexing with `JitConfig::array_access`, except in strict suspension mode.
- Reference counting and handle bookkeeping are not eliminated (no escape analysis): `objects`, `virtual`, `closures`.
- Variables promoted to registers are written back before every call into the interpreter and when control leaves the
  function, but not before every direct application call (`experimental_spill_on_native_calls`, off by default),
  so a callee that reads script variables through the context sees stale values.
- Functions with interface, bound or function pointer calls keep their variables in the frame. Register locals
  across those calls measured slower and were reverted. Resolved interface and function pointer calls to script
  callees can prepare frames inline.
- MIR optimisation level 3 was measured against level 2 on `loops`, `sieve`, `nbody`, `matmul` and `fib`: the differences
  (-5% to +6%) are inside the noise, so level 2 stays the default.
- Compile trigger (`hits_before_func_compile`, default 15000) measured with `ASEA_HITS` on `fib(22)` and `fib(27)`:
  compiling a function costs about 4.5 ms (C generation, c2m and MIR) whatever the threshold, and 15000 hits of a
  small function is under a millisecond of interpreter time, so thresholds of 100, 1000 and 15000 finish within 2%
  of each other. A program that runs less than about 5 ms in total is slower with the JIT than without it; the default
  is kept.
