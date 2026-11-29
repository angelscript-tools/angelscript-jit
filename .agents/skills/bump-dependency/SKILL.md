---
name: bump-dependency
description: Update a vendored submodule pin and .gitmodules tag in angelscript-jit while enforcing release-tag and fmt constraints.
---

# Bump a dependency

## Rules

- Never run `git submodule update --remote`.
- Never edit files inside `vendor/` or `tests/vendor/`.
- Only pin stable release tags (no `-rc`, `-beta`, `-alpha`, `-dev`, `-pre`, `-snapshot`).
- Keep `vendor/fmt` at `12.1.0` until a fixed release ships that restores `uint128_fallback::operator~` (required for 32-bit AOT hexfloat formatting).
- `vendor/mir` is the `angelscript-tools/mir` fork and uses `asea-N` tags (currently `asea-1`).
- Only the user commits or pushes.

## 1. Check current pins and newer stable tags

```sh
python scripts/check-submodule-pins.py --report
```

Expected: prints `ok   <path>: <tag>` for each submodule (and `(newer stable: <tag>)` if an update exists) and exits `0`.

## 2. Check out the target stable tag in the submodule

```sh
git -C <submodule-path> fetch --tags
git -C <submodule-path> checkout <new-tag>
```

Expected: the submodule `HEAD` sits at the exact commit of `<new-tag>`.

## 3. Update `.gitmodules` and verify the gate

Set `tag = <new-tag>` under `[submodule "<submodule-path>"]` in `.gitmodules`. Keep `scripts/submodule-pins.json` as `{}`.

```sh
python scripts/check-submodule-pins.py --report
```

Expected: `ok   <submodule-path>: <new-tag>` and exit code `0`.

## 4. Rebuild, test, and update docs

Run the `build-and-test` skill (Catch2, differential corpus, and `docker run --rm -v "$PWD:/src:ro" i386/debian:12 sh /src/tests/aot/ci-i386.sh`, especially for `vendor/fmt`, `vendor/mir`, or `vendor/angelscript`).

If the AngelScript version changed, update `README.md`, `docs/README.es.md`, `docs/PLATFORMS.md`, `docs/PLATFORMS.es.md`, and `.github/workflows/ci.yml`, and record the bump under `## [Unreleased]` in `CHANGELOG.md`.

Expected: all builds and tests pass with uncommitted changes ready for the user to commit.
