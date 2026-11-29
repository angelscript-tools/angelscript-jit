---
name: build-and-test
description: Configure, build, and run the Catch2, differential, and 32-bit AOT test suites in angelscript-jit.
---

# Build and test

## Rules

- Never edit inside `vendor/` or `tests/vendor/`.
- Never run `git submodule update --remote`.
- Run `angelsea-tests` from `tests/` (running from the repo root causes false failures).

## 1. Initialize submodules (if missing)

```sh
git submodule update --init --recursive
```

Expected: all `vendor/*` and `tests/vendor/*` checkouts match the gitlinks in `HEAD`.

## 2. Configure and build (GCC, Clang, or MSVC developer shell)

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DASEA_ENABLE_TESTING=ON
cmake --build build
```

Optional for AngelScript 2.37 or 2.38: add `-DASEA_ANGELSCRIPT_ROOT=<sdk>` (prepared with `angelscript-engine/scripts/prepare-sdk.py`). On 32-bit targets `ASEA_NO_MIR` defaults to `ON`.

Expected: `angelsea`, `build/tests/angelsea-tests`, and `build/tests/angelsea-differential` build with zero warnings.

## 3. Run Catch2 and differential tests

```sh
(cd tests && ../build/tests/angelsea-tests "~[benchmark]")
ctest --test-dir build/tests -R differential --output-on-failure
```

Expected: all Catch2 test cases pass and `ctest` reports `100% tests passed`.

## 4. Run generated differential fuzz corpus

```sh
(cd tests && python differential/generate.py --seed 1 --count 120 --out build-gen && ../build/tests/angelsea-differential build-gen)
```

Expected: prints `all scripts match` with exit code `0`.

## 5. Run 32-bit AOT checks (Docker i386 and Windows x86)

Linux 32-bit AOT in Docker (CI `x86-linux` command):

```sh
docker run --rm -v "$PWD:/src:ro" i386/debian:12 sh /src/tests/aot/ci-i386.sh
```

Windows 32-bit AOT (from an x86 MSVC developer shell, in a fresh `build-x86` directory so an x64 build is never reused; run the script under Bash, as CI does):

```sh
cmake -S . -B build-x86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DASEA_ENABLE_TESTING=ON
cmake --build build-x86 --target angelsea-differential
CC=cl EXT=dll sh tests/aot/run.sh build-x86/tests/angelsea-differential.exe <outdir>
```

Expected: exits `0` and prints `ok <script> (aot functions: ...)` for each corpus script that runs; a script that does not run with the JIT alone prints `skip <script> ...`.
