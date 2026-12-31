#!/usr/bin/env python3
"""Package the fork's Java host from a clean checkout for Manager composition."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
PLUGIN = "krkr2"
REPO = f"https://github.com/Project-Shinkirou/{PLUGIN}"
ACTIVITY = "org.shinkirou.krk2.AndroidActivityAdapter"
LICENSES = {
    "licenses/LICENSE_cocos2d-x.txt": "1596874c92682574236e3a5b1b3001e269ce53b0ebae7a46148514749eecd3c6",
    "licenses/LICENSE_cocosdenshion.txt": "729506543f408f5176db96e2a2dceebeb0f3d2b4be6a58e643b40f197aec9c88",
    "licenses/LICENSE_com.android.vending.expansion.zipfile.txt": "cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30",
}


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def verify_checkout(expected):
    if git("config", "--get", "remote.origin.url") not in {REPO, REPO + ".git"}:
        raise ValueError(f"origin must be {REPO}")
    commit = git("rev-parse", "--verify", "HEAD^{commit}")
    if commit != expected:
        raise ValueError(f"expected source commit {expected}, found {commit}")
    if git("status", "--porcelain=v1", "--untracked-files=all", "--ignore-submodules=none"):
        raise ValueError("Android host packaging requires a clean checkout")
    return commit


def file_records(staged):
    paths = {}
    for area, suffixes in (("java", {".java", ".aidl"}), ("libs", {".jar"}), ("licenses", {".txt"})):
        root = staged / area
        if root.is_symlink() or not root.is_dir():
            raise ValueError(f"missing or invalid Android host directory: {area}")
        for path in root.rglob("*"):
            name = path.relative_to(staged).as_posix()
            if not path.is_symlink() and area == "java" and path.is_dir():
                continue
            if (path.is_symlink() or not path.is_file() or path.suffix not in suffixes
                    or (area != "java" and path.parent != root)):
                raise ValueError(f"unexpected Android host input: {name}")
            with path.open("rb") as source:
                paths[name] = hashlib.file_digest(source, "sha256").hexdigest()

    actual_licenses = {name: digest for name, digest in paths.items() if name.startswith("licenses/")}
    if actual_licenses != LICENSES:
        invalid = sorted(name for name in actual_licenses.keys() | LICENSES.keys()
                         if actual_licenses.get(name) != LICENSES.get(name))
        raise ValueError(f"missing, unexpected, or incorrect Android host licenses: {', '.join(invalid)}")
    for name in (f"java/{ACTIVITY.replace('.', '/')}.java",
                 "java/com/krkr2xx/gameservice/IGameTuningService.aidl",
                 "libs/com.android.vending.expansion.zipfile.jar"):
        if name not in paths:
            raise ValueError(f"missing Android host input: {name}")
    return [{"path": path, "sha256": paths[path]} for path in sorted(paths)]


def archive_work_root(path):
    if not path.is_absolute():
        raise ValueError("SHINKI_EMU_WORK_ROOT must be an absolute path")
    resolved = str(path.resolve())
    if os.name != "nt" or resolved.startswith("\\\\?\\"):
        return resolved
    # CoreKit's archive cache nests files under a 128-character SHA-512.
    # tempfile's Win32 rename needs an extended path for long cache entries.
    if resolved.startswith("\\\\"):
        return "\\\\?\\UNC\\" + resolved[2:]
    return "\\\\?\\" + resolved


def package(output, expected):
    commit = verify_checkout(expected)
    output = output.resolve()
    if output == ROOT or ROOT in output.parents:
        raise ValueError("the artifact output must be outside the source checkout")
    parent = output / "android-host"
    if parent.is_symlink():
        raise ValueError(f"artifact parent is a symlink: {parent}")
    parent.mkdir(parents=True, exist_ok=True)
    destination = parent / PLUGIN
    if destination.exists() or destination.is_symlink():
        raise ValueError(f"artifact already exists: {destination}")

    with tempfile.TemporaryDirectory(prefix=f".{PLUGIN}-", dir=parent) as temp:
        work = Path(temp)
        staged = work / PLUGIN
        env = os.environ.copy()
        env.setdefault("CARGO_TARGET_DIR", str(work / "target"))
        env["SHINKI_EMU_WORK_ROOT"] = archive_work_root(
            Path(env.get("SHINKI_EMU_WORK_ROOT", work / "inputs"))
        )
        subprocess.run(
            ["cargo", "run", "--locked", "--manifest-path", "shinki/android-host/Cargo.toml",
             "--example", "stage", "--", str(staged)],
            cwd=ROOT, env=env, check=True,
        )
        (staged / "jni-contract.json").unlink()
        files = file_records(staged)
        receipt = {"repo": REPO, "commit": commit, "activity_class": ACTIVITY, "files": files}
        (staged / "host.json").write_bytes((json.dumps(receipt, indent=2) + "\n").encode("utf-8"))
        verify_checkout(commit)
        staged.rename(destination)
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--expected-commit", required=True, help="full SHA checked out by CI")
    parser.add_argument("output", type=Path, help="staging root outside the source checkout")
    args = parser.parse_args()
    try:
        print(package(args.output, args.expected_commit))
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Android host packaging failed: {exc}\n")


if __name__ == "__main__":
    main()
