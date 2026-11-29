---
name: release
description: Prepare a tagged angelscript-jit release by verifying pins, running tests, and updating CHANGELOG.md without committing or pushing.
---

# Release checklist

## Rules

- Only the user runs `git add`, `git commit`, `git tag`, and `git push`.
- Never include personal paths, emails, or usernames in `CHANGELOG.md` or docs.
- Keep `.clang-format` and `.clang-tidy` unchanged.

## 1. Verify submodule pins

```sh
python scripts/check-submodule-pins.py --report
```

Expected: every submodule reports `ok   <path>: <tag>` and exits `0`, with `scripts/submodule-pins.json` as `{}`.

## 2. Run builds and tests

Follow the `build-and-test` skill:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DASEA_ENABLE_TESTING=ON
cmake --build build
(cd tests && ../build/tests/angelsea-tests "~[benchmark]")
ctest --test-dir build/tests -R differential --output-on-failure
(cd tests && python differential/generate.py --seed 1 --count 120 --out build-gen && ../build/tests/angelsea-differential build-gen)
docker run --rm -v "$PWD:/src:ro" i386/debian:12 sh /src/tests/aot/ci-i386.sh
```

Expected: zero build warnings, all Catch2 and differential checks pass, and 32-bit AOT exits `0`.

## 3. Update `CHANGELOG.md` and mirrored docs

1. Move entries from `## [Unreleased]` into `## [X.Y.Z] - YYYY-MM-DD` (Keep a Changelog sections `Added`, `Changed`, `Fixed`).
2. Add the comparison link at the end of the release section:
   `**Full Changelog**: https://github.com/angelscript-tools/angelscript-jit/compare/v<prev>...v<X.Y.Z>`
3. Keep `README.md` and `docs/README.es.md` (and `docs/PLATFORMS*.md` if support changed) in sync.

Expected: `CHANGELOG.md` has a clean `## [X.Y.Z]` section ready to be used verbatim as the GitHub release body.

## 4. Hand off to the user

Report the verified checks and modified files to the user so they can commit, tag `vX.Y.Z`, push, and publish the GitHub release.
