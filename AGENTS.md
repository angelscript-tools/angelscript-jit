# angelscript-jit

Maintained fork of [asumagic/angelsea](https://github.com/asumagic/angelsea): an AngelScript JIT compiler built on MIR (`c2mir` + `MIR_gen`), plus AOT compilation to C (`Jit::ExportModuleC` and `Jit::LoadAot`, including 32-bit x86 with `ASEA_NO_MIR`). Library, CMake target (`angelsea`), and namespace keep upstream names.

## Repository layout

| Path | Contents |
| --- | --- |
| `include/angelsea/`, `src/angelsea/` | Public headers and JIT/AOT/bytecode-to-C implementation |
| `tests/` | Catch2 suite, `tests/differential/`, `tests/aot/`, `tests/bench/` |
| `vendor/` | Submodules: `mir` (fork), `angelscript` (`v2.39.0`), `fmt` (`12.1.0`) |
| `tests/vendor/` | Test submodules: `Catch2` (`v3.16.1`), `nanobench` (`v4.6.0`) |
| `scripts/` | `check-submodule-pins.py` and `submodule-pins.json` |
| `docs/` | Guides (`BUILDING`, `USAGE`, `PLATFORMS`, `DESIGN`, `TESTS`, `ROADMAP`) and `.es.md` mirrors |
| `example/hello/` | Standalone example CMake project |

## Build and test

Configure and build (MSVC x64/x86 from a developer shell, or GCC/Clang with Ninja):

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DASEA_ENABLE_TESTING=ON
cmake --build build
```

Pass `-DASEA_ANGELSCRIPT_ROOT=<sdk>` to test AngelScript 2.37 or 2.38 (prepared by `angelscript-engine/scripts/prepare-sdk.py`). `ASEA_NO_MIR=ON` is automatic on 32-bit targets.

Run tests (Catch2 must run from `tests/`):

```sh
(cd tests && ../build/tests/angelsea-tests "~[benchmark]")
ctest --test-dir build/tests -R differential --output-on-failure
(cd tests && python differential/generate.py --seed 1 --count 120 --out build-gen && ../build/tests/angelsea-differential build-gen)
docker run --rm -v "$PWD:/src:ro" i386/debian:12 sh /src/tests/aot/ci-i386.sh
```

Windows 32-bit AOT (from an x86 developer shell): `CC=cl EXT=dll sh tests/aot/run.sh build/tests/angelsea-differential.exe <outdir>`.

## Dependencies and pin rules

- Every submodule gitlink is pinned to a stable release tag named by `tag =` in `.gitmodules`. Verify with `python scripts/check-submodule-pins.py --report` (CI job `submodule-pins`). `scripts/submodule-pins.json` holds exceptions (currently `{}`).
- `vendor/mir` points to the `angelscript-tools/mir` fork, released through `asea-N` tags (pinned at `asea-1`).
- Keep `vendor/fmt` pinned at `12.1.0`: `12.2.0` and `12.2.1` removed `uint128_fallback::operator~`, which hexfloat formatting still uses on 32-bit AOT targets without a native 128-bit integer, until a fixed release ships.
- Never run `git submodule update --remote` and never edit inside `vendor/` or `tests/vendor/`.

## Style, hygiene, and git

- Keep `.clang-format` and `.clang-tidy` (upstream angelsea style) unchanged; do not restyle existing source files.
- C++20, zero warnings under `-Wall -Wextra` (GCC/Clang) and MSVC. Python helpers use Python 3 stdlib only.
- Keep English docs and existing Spanish mirrors (`README.md`/`docs/README.es.md`, `CONTRIBUTING.md`/`docs/CONTRIBUTING.es.md`, `docs/BUILDING*.md`, `docs/PLATFORMS*.md`, `docs/USAGE*.md`) in sync.
- Never commit personal paths, emails, or usernames in tracked files.
- Commit format: `type(scope): short imperative description` (no trailing period). Only the user commits, tags, or pushes.

## Skills

- [build-and-test](.agents/skills/build-and-test/SKILL.md) — Configure, build, and run Catch2, differential, and 32-bit AOT suites.
- [bump-dependency](.agents/skills/bump-dependency/SKILL.md) — Bump a vendored submodule pin and `.gitmodules` tag safely.
- [release](.agents/skills/release/SKILL.md) — Prepare a tagged release (`CHANGELOG.md` and pre-release checks).
