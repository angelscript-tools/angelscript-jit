#!/usr/bin/env python3
"""Fail when a git submodule is not pinned to the stable release tag that .gitmodules names.

A submodule always pins a commit (the gitlink). This gate makes sure that commit is the one of a
released, stable tag (no -rc, -beta, -alpha, -dev) and not an arbitrary point of a development branch.
Each submodule entry of .gitmodules carries a `tag = <name>` key (git ignores it) that names the release;
the gate resolves that tag on the remote, with `git ls-remote`, and compares its commit with the pin.
A shallow checkout is enough.

The pin is the gitlink recorded in the index, which is what the next commit records (HEAD's when the index
has none). When the submodule is checked out, its HEAD must equal that gitlink: after moving a submodule to a
new tag, stage it with `git add <path>`, together with .gitmodules, before running the gate.

.gitmodules is read from the index too (the working file only before it is first staged), so the tag edit and
the gitlink must be staged together. Every recorded gitlink must have a .gitmodules entry (path and url); an
entry that is missing or incomplete fails.

Exceptions live in scripts/submodule-pins.json as {"<submodule path>": "<reason>"}, read from the working
tree. An exception needs a nonblank reason and skips every check for that path, the entry check included.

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

UNSTABLE = re.compile(r"(?i)(?:^|[-_.])(rc|beta|alpha|dev|pre|snapshot)\d*(?:$|[-_.+])")
VERSION = re.compile(r"(\d+(?:\.\d+)*)([a-z]?)")


def run(args, cwd):
    """Run git and return its stdout decoded as UTF-8; a failure raises CalledProcessError with stderr."""
    done = subprocess.run(args, cwd=cwd, capture_output=True, check=True)
    return done.stdout.decode("utf-8", errors="replace")


def submodules(root):
    """The .gitmodules entries as (path, url, tag) tuples; an entry without path or url is left out."""
    out = ""
    # The index copy is what the next commit records; the working file is the fallback before it is staged.
    for source in (["--blob", ":.gitmodules"], ["-f", ".gitmodules"]):
        try:
            out = run(["git", "config", "-z", *source, "--get-regexp", r"^submodule\..*\.(path|url|tag)$"], root)
            break
        except subprocess.CalledProcessError:
            continue
    found = {}
    for record in out.split("\0"):
        if not record:
            continue
        key, _, value = record.partition("\n")
        name, field = key[len("submodule."):].rsplit(".", 1)
        found.setdefault(name, {})[field] = value.strip()
    return [(v["path"], v["url"], v.get("tag")) for v in found.values() if "path" in v and "url" in v]


def recorded_gitlinks(root):
    """The gitlinks (mode 160000) recorded in the index as {path: sha}; empty without a repository."""
    try:
        out = run(["git", "ls-files", "-s", "-z"], root)
    except subprocess.CalledProcessError:
        return {}
    links = {}
    for record in out.split("\0"):
        meta, _, path = record.partition("\t")
        fields = meta.split()
        if len(fields) == 3 and fields[0] == "160000":
            links[path] = fields[1]
    return links


def checkout_sha(root, path):
    """The commit a submodule's working copy is on, or None when it is not checked out."""
    if not (root / path / ".git").exists():
        return None
    try:
        return run(["git", "rev-parse", "HEAD"], root / path).strip()
    except subprocess.CalledProcessError:
        return None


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


def git_error(error):
    lines = (error.stderr or b"").decode("utf-8", errors="replace").strip().splitlines()
    return lines[-1] if lines else f"git exited with {error.returncode}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--report", action="store_true", help="also warn about newer stable tags")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = parser.parse_args()
    root = Path(args.root)
    exceptions_file = root / "scripts" / "submodule-pins.json"
    exceptions = json.loads(exceptions_file.read_text(encoding="utf-8")) if exceptions_file.exists() else {}

    failures = 0
    entries = submodules(root)
    gitlinks = recorded_gitlinks(root)
    configured = {path for path, _, _ in entries}

    def excepted(path):
        """True when the path has an exception; prints skip, or FAIL for a blank reason."""
        nonlocal failures
        if path not in exceptions:
            return False
        reason = exceptions[path]
        if not isinstance(reason, str) or not reason.strip():
            print(f"FAIL {path}: the exception in scripts/submodule-pins.json needs a nonblank reason")
            failures += 1
        else:
            print(f"skip {path}: {reason}")
        return True

    for path in sorted(set(gitlinks) - configured):
        if excepted(path):
            continue
        print(f"FAIL {path}: recorded gitlink has no complete .gitmodules entry (path and url)")
        failures += 1
    for path, url, tag in entries:
        if excepted(path):
            continue
        sha = gitlinks.get(path)
        if sha is None:
            print(f"FAIL {path}: no gitlink is recorded for it; add the submodule with `git submodule add`")
            failures += 1
            continue
        if not tag:
            print(f"FAIL {path}: .gitmodules has no tag key")
            failures += 1
            continue
        checked_out = checkout_sha(root, path)
        if checked_out is not None and checked_out != sha:
            print(f"FAIL {path}: checkout is at {checked_out[:10]} but the recorded gitlink is {sha[:10]}; run `git add {path}`")
            failures += 1
            continue
        try:
            remote = remote_tags(url)
        except subprocess.CalledProcessError as error:
            print(f"FAIL {path}: cannot read the tags of {url}: {git_error(error)}")
            failures += 1
            continue
        tags = {t: s for t, s in remote.items() if not UNSTABLE.search(t)}
        if tag not in tags:
            print(f"FAIL {path}: tag {tag} is not a stable tag of {url}")
            failures += 1
            continue
        if tags[tag] != sha:
            print(f"FAIL {path}: tag {tag} is {tags[tag][:10]} but the pin is {sha[:10]}")
            failures += 1
            continue
        newer = [t for t in tags if sort_key(t) > sort_key(tag)]
        note = f" (newer stable: {max(newer, key=sort_key)})" if args.report and newer else ""
        print(f"ok   {path}: {tag}{note}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
