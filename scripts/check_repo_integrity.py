#!/usr/bin/env python3
"""Repository integrity check for NEVO.

Motivation
----------
An unanchored ``NEVO/`` rule in .gitignore matched the C++ package directory
``src/**/include/nevo/`` on case-insensitive filesystems (Windows).  As a
result, 21 required source files (C++ headers and Kotlin sources) were never
committed while local builds kept working -- a fresh clone could not build.

This script has two independent checks:

1. Working-tree check (local development):
   Source files under the project's source roots that exist on disk but are
   NOT tracked by git -- either untracked or (worse) silently ignored.

2. Include-closure check (works in CI on a clean clone):
   Every ``#include "nevo/..."`` in a tracked C++ source must resolve to a
   tracked header.  This catches headers that are referenced by committed
   sources but missing from the repository.

Exit code 0 = OK, 1 = problems found.  ASCII output only (CI/Windows safe).
"""

from __future__ import annotations

import os
import re
import subprocess
import sys

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SOURCE_ROOTS = {
    "src", "tests", "mobile", "proto", "webclient",
    "web", "scripts", "installer", "cmake", "tools",
}
SOURCE_EXTS = {
    ".h", ".hpp", ".hh", ".c", ".cc", ".cpp",
    ".kt", ".kts", ".java", ".gradle",
    ".py", ".js", ".mjs", ".ts", ".tsx",
    ".swift", ".proto", ".cmake", ".spec",
}
# Directories that legitimately contain generated / vendored / build output.
EXCLUDE_DIR_NAMES = {
    "node_modules", "build", "dist", "generated", "__pycache__",
    ".venv", "vcpkg", "3rdparty", "NEVO", ".gradle", ".idea",
}
CPP_EXTS = {".h", ".hpp", ".hh", ".c", ".cc", ".cpp"}


def git_lines(*args: str) -> list[str]:
    out = subprocess.check_output(
        ["git", *args], cwd=PROJECT_ROOT, text=True, encoding="utf-8",
        errors="replace")
    return [line for line in out.splitlines() if line.strip()]


def norm(path: str) -> str:
    return path.replace("\\", "/")


def is_source_path(path: str) -> bool:
    path = norm(path)
    parts = path.split("/")
    if not parts or parts[0] not in SOURCE_ROOTS:
        return False
    if any(p in EXCLUDE_DIR_NAMES or p.startswith("build_") for p in parts[:-1]):
        return False
    return os.path.splitext(parts[-1])[1].lower() in SOURCE_EXTS


def check_working_tree(tracked: set[str]) -> list[str]:
    problems: list[str] = []
    for label, args in (
        ("untracked", ["ls-files", "--others", "--exclude-standard"]),
        ("ignored", ["ls-files", "--others", "--ignored", "--exclude-standard"]),
    ):
        for path in git_lines(*args):
            if path in tracked:
                continue
            if is_source_path(path):
                problems.append(
                    f"source file present on disk but {label} by git: {path}")
    return problems


def build_include_map(tracked: set[str]) -> dict[str, str]:
    """Map ``nevo/...`` include keys to tracked headers.

    Headers live in per-module include roots such as
    ``src/core/include/nevo/core/...`` or
    ``src/server/ui/include/nevo/server/ui/...``, so key off the
    ``/include/`` segment instead of hard-coding module paths.
    """
    include_map: dict[str, str] = {}
    for path in tracked:
        p = norm(path)
        marker = "/include/"
        idx = p.find(marker)
        if idx != -1:
            include_map[p[idx + len(marker):]] = p
    return include_map


def check_cpp_includes(tracked: set[str]) -> list[str]:
    problems: list[str] = []
    include_re = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)
    include_map = build_include_map(tracked)

    for path in sorted(tracked):
        if os.path.splitext(path)[1].lower() not in CPP_EXTS:
            continue
        full = os.path.join(PROJECT_ROOT, path)
        if not os.path.exists(full):
            problems.append(f"tracked C++ source missing from working tree: {path}")
            continue
        try:
            with open(full, "r", encoding="utf-8", errors="ignore") as f:
                content = f.read()
        except OSError as exc:
            problems.append(f"cannot read {path}: {exc}")
            continue

        for include in include_re.findall(content):
            include = norm(include)
            if not include.startswith("nevo/"):
                continue
            if include not in include_map:
                problems.append(
                    f"{path}: includes '{include}' but no tracked header under an "
                    f"include/ root provides it")

    return sorted(set(problems))


def main() -> int:
    try:
        tracked = set(git_lines("ls-files"))
    except (OSError, subprocess.CalledProcessError) as exc:
        print(f"[FAIL] git is unavailable: {exc}")
        return 1

    problems = check_working_tree(tracked) + check_cpp_includes(tracked)

    if problems:
        print(f"[FAIL] repository integrity: {len(problems)} problem(s)")
        for p in problems:
            print(f"  - {p}")
        print("\nFix: add the missing files with `git add`, or fix the .gitignore rule.")
        return 1

    print(f"OK: repository integrity verified "
          f"({len(tracked)} tracked files; no untracked/ignored sources, "
          f"include closure satisfied).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
