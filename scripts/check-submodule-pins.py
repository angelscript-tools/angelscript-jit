#!/usr/bin/env python3
"""Fail when a git submodule is pinned to a commit that is not a stable release tag.

A submodule always pins a commit; this gate makes sure that commit is the one of a
released, stable tag (no -rc, -beta, -alpha, -dev) and not an arbitrary point of a
development branch. It reads the remote tags with `git ls-remote`, so a shallow
checkout is enough.

Exceptions live in scripts/submodule-pins.json as {"<submodule path>": "<reason>"}.

Usage:
  python scripts/check-submodule-pins.py            # fail on unpinned submodules
  python scripts/check-submodule-pins.py --report   # also list newer stable tags
"""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

UNSTABLE = re.compile(r"(?i)(?:^|[-_.])(rc|beta|alpha|dev|pre|snapshot)\d*(?:$|[-_.])")
VERSION = re.compile(r"(\d+(?:\.\d+)*)([a-z]?)")


def run(args, cwd):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True, check=True).stdout


def submodules(root):
    out = run(["git", "config", "-f", ".gitmodules", "--get-regexp", r"^submodule\..*\.(path|url)$"], root)
    found = {}
    for line in out.splitlines():
        key, value = line.split(" ", 1)
        name, field = key[len("submodule."):].rsplit(".", 1)
        found.setdefault(name, {})[field] = value.strip()
    return [(v["path"], v["url"]) for v in found.values() if "path" in v and "url" in v]


def pinned_sha(root, path):
    """The commit a submodule is on: its checkout when present, else the one recorded in HEAD."""
    if (root / path / ".git").exists():
        try:
            return run(["git", "rev-parse", "HEAD"], root / path).strip()
        except subprocess.CalledProcessError:
            pass
    out = run(["git", "ls-tree", "HEAD", path], root).split()
    return out[2] if len(out) >= 3 and out[1] == "commit" else None


def remote_tags(url):
    tags = {}
    for line in run(["git", "ls-remote", "--tags", url], None).splitlines():
        sha, ref = line.split("\t")
        name = ref[len("refs/tags/"):]
        peeled = name.endswith("^{}")
        name = name[:-3] if peeled else name
        if peeled or name not in tags:
            tags[name] = sha
    return tags


def sort_key(tag):
    match = VERSION.search(tag)
    if not match:
        return ((), "")
    return (tuple(int(part) for part in match.group(1).split(".")), match.group(2))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--report", action="store_true", help="also warn about newer stable tags")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = parser.parse_args()
    root = Path(args.root)
    exceptions_file = root / "scripts" / "submodule-pins.json"
    exceptions = json.loads(exceptions_file.read_text(encoding="utf-8")) if exceptions_file.exists() else {}

    failures = 0
    for path, url in submodules(root):
        sha = pinned_sha(root, path)
        if sha is None:
            print(f"FAIL {path}: not a pinned submodule in HEAD")
            failures += 1
            continue
        if path in exceptions:
            print(f"skip {path}: {exceptions[path]}")
            continue
        tags = {t: s for t, s in remote_tags(url).items() if not UNSTABLE.search(t)}
        on_sha = sorted((t for t, s in tags.items() if s == sha), key=sort_key)
        if not on_sha:
            print(f"FAIL {path}: {sha[:10]} is not a stable release of {url}")
            failures += 1
            continue
        current = on_sha[-1]
        newer = [t for t in tags if sort_key(t) > sort_key(current)]
        note = f" (newer stable: {max(newer, key=sort_key)})" if args.report and newer else ""
        print(f"ok   {path}: {current}{note}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
