"""The version of a submodule: the one recorded in this repository, or the newest one of its main branch.

The recorded version is the rule: it is the one the rest was tested with, and the same versions make the same tileset again.
A submodule with changes or commits of your own is always left alone. Only the standard library."""
from __future__ import annotations

import os
import subprocess
from pathlib import Path
from typing import Callable


def git(where: Path, *args: str) -> subprocess.CompletedProcess:
    try:
        return subprocess.run(["git", "-C", str(where), *args], capture_output=True, text=True, timeout=600,
                              env={**os.environ, "GIT_TERMINAL_PROMPT": "0"})
    except (OSError, subprocess.TimeoutExpired) as e:
        return subprocess.CompletedProcess(args, 1, "", str(e))


def take(path: Path, which: str = "recorded", accept: Callable[[], bool] = lambda: True) -> tuple[bool, str]:
    """(it can be used, what was done in words). accept: whether a newest version fits; otherwise it is not taken."""
    path = Path(path)
    if not path.is_dir() or not any(path.iterdir()):
        r = git(path.parent, "submodule", "update", "--init", path.name)
        if r.returncode:
            return False, f"could not be fetched ({r.stderr.strip()})"
    if not (path / ".git").exists():      # without its history (the Windows run of the generator's own repository)
        return True, "a plain copy, taken as it is"
    head = lambda: git(path, "rev-parse", "HEAD").stdout.strip()
    before = head()
    if git(path, "status", "--porcelain", "--untracked-files=no").stdout.strip():
        return True, f"{before[:7]} with local changes, left as it is"
    if not git(path, "branch", "-r", "--contains", "HEAD").stdout.strip():
        return True, f"{before[:7]} is a commit of your own, left as it is"
    recorded = (git(path.parent, "ls-tree", "HEAD", path.name).stdout.split() + [""] * 3)[2]

    def back() -> bool:
        return not recorded or git(path, "checkout", "--quiet", "--detach", recorded).returncode == 0

    if which == "newest":
        if git(path.parent, "submodule", "update", "--remote", path.name).returncode:
            return True, f"no newer version could be fetched, using {before[:7]}"
        new = head()
        if not accept():
            back()
            return True, f"{new[:7]} does not fit this repository, back to {head()[:7]}"
        return True, f"{new[:7]}, the newest version" + ("" if new == recorded else f" (recorded: {recorded[:7]}; commit the submodule to keep it)")
    if before != recorded and not back():
        git(path, "fetch", "--quiet", "origin")
        if not back():
            return False, f"cannot go to the recorded version, {recorded[:7]}: git submodule update --init {path.name}"
    return True, f"{head()[:7]}, the recorded version" + ("" if head() == before else f" (was {before[:7]})")
