#!/usr/bin/env python3
"""Build the fork's native ShinkiEMU adapter and capture its Cargo receipt."""

import argparse
import json
import os
from pathlib import Path
import platform
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
RUST = "1.99.1"
NDK = "30.0.16248370"
PLUGIN = "krkr2"
TARGETS = {
    "aarch64-linux-android": "Linux",
    "x86_64-linux-android": "Linux",
    "aarch64-apple-ios": "Darwin",
    "aarch64-apple-ios-sim": "Darwin",
    "x86_64-apple-ios": "Darwin",
}
ANDROID_PACKAGES = "build-essential cmake ninja-build pkg-config nasm yasm autoconf autoconf-archive automake libtool-bin python3-jinja2 bison flex gperf libssl-dev"
APPLE_PACKAGES = "bison nasm yasm ninja pkgconf autoconf automake autoconf-archive libtool gperf"



def run(args, *, env=None, stdout=None):
    return subprocess.run(args, cwd=ROOT, env=env, stdout=stdout, check=True)


def persist(name, value):
    if os.environ.get("GITHUB_ENV"):
        with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as stream:
            stream.write(f"{name}={value}\n")


def setup_android(target, env, ci):
    sdk = env.get("ANDROID_HOME") or env.get("ANDROID_SDK_ROOT")
    ndk = env.get("ANDROID_NDK_HOME") or env.get("ANDROID_NDK_ROOT")
    if ci:
        if not sdk:
            raise RuntimeError("Android SDK root is not configured on the runner")
        sdk = Path(sdk)
        sdkmanager = sdk / "cmdline-tools/latest/bin/sdkmanager"
        with subprocess.Popen(["yes"], stdout=subprocess.PIPE) as yes:
            try:
                subprocess.run([sdkmanager, f"--sdk_root={sdk}", "--licenses"], stdin=yes.stdout, check=True)
            finally:
                yes.terminate()
        run([sdkmanager, f"--sdk_root={sdk}", "--channel=0", f"ndk;{NDK}"])
        ndk = sdk / "ndk" / NDK
    elif not ndk and sdk:
        ndk = Path(sdk) / "ndk" / NDK
    if not ndk:
        raise RuntimeError(f"set ANDROID_NDK_HOME to NDK {NDK}")
    ndk = Path(ndk).resolve()
    properties = dict(line.split("=", 1) for line in (ndk / "source.properties").read_text().splitlines() if "=" in line)
    if next((v.strip() for k, v in properties.items() if k.strip() == "Pkg.Revision"), None) != NDK:
        raise RuntimeError(f"expected NDK {NDK} at {ndk}")
    compiler = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
    env["ANDROID_NDK_HOME"] = str(ndk)
    env[f"CARGO_TARGET_{target.upper().replace('-', '_')}_LINKER"] = str(compiler / f"{target}28-clang")
    persist("ANDROID_NDK_HOME", ndk)
    return compiler


def prepare(target, mode, out):
    env = os.environ.copy()
    env["RUSTUP_TOOLCHAIN"] = RUST
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    work = Path(env["RUNNER_TEMP"]).resolve() / "shinki-native" if "RUNNER_TEMP" in env else out
    env.setdefault("CARGO_TARGET_DIR", str(work / "target"))
    env.setdefault("SHINKI_EMU_WORK_ROOT", str(work / target))
    persist("RUSTUP_TOOLCHAIN", RUST)
    ci = env.get("GITHUB_ACTIONS") == "true"
    android = target.endswith("-linux-android")
    host = platform.system()
    if android and (host != "Linux" or platform.machine() != "x86_64"):
        raise RuntimeError("the standalone Android recipe uses a Linux x86_64 host")
    if not android and not TARGETS[target] == host:
        raise RuntimeError(f"{target} requires a {TARGETS[target]} host")
    if not android and mode == "standalone":
        architecture = {"AMD64": "x86_64", "arm64": "aarch64"}.get(platform.machine(), platform.machine())
        if not target.startswith(architecture + "-"):
            raise RuntimeError(f"{target} requires a native {target.split('-')[0]} runner")
    if ci and host == "Linux":
        run(["sudo", "apt-get", "update"])
        run(["sudo", "apt-get", "install", "-y", "--no-install-recommends", *ANDROID_PACKAGES.split()])
    if ci and host == "Darwin":
        run(["brew", "install", *APPLE_PACKAGES.split()])
        bison = subprocess.check_output(["brew", "--prefix", "bison"], text=True).strip()
        env["BISON_EXECUTABLE"] = str(Path(bison) / "bin/bison")
    # rustup itself must be able to run before the selected toolchain exists.
    run(["rustup", "toolchain", "install", RUST, "--profile", "minimal", "--no-self-update"])
    run(["rustup", "target", "add", "--toolchain", RUST, target], env=env)
    if mode == "signed-input":
        run(["rustup", "component", "add", "--toolchain", RUST, "llvm-tools-preview"], env=env)
        env["IPHONEOS_DEPLOYMENT_TARGET"] = "16.0"
    return env, setup_android(target, env, ci) if android else None


def cargo_report(path, target, mode):
    reports = []
    dylibs = []
    runtime = set()
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            message = json.loads(line)
            reason = message["reason"]
            if reason == "build-script-executed":
                directory = Path(message["out_dir"])
                native = directory / "native-inputs.json"
                if native.is_file():
                    runtime.update(Path(p).parent for p in json.loads(native.read_text(encoding="utf-8"))["runtime"])
                report = directory / "core-build.json"
                if report.is_file():
                    data = json.loads(report.read_text(encoding="utf-8"))
                    if data["plugin_id"] == PLUGIN:
                        reports.append(data)
            elif reason == "compiler-artifact" and "cdylib" in message["target"]["crate_types"]:
                dylibs.extend(Path(p) for p in message["filenames"] if p.endswith(".dylib"))
    report, = reports
    artifact_kind = "native-static" if mode == "signed-input" else "native-shared"
    if report["target"] != target or report["artifact_kind"] != artifact_kind:
        raise RuntimeError(f"wrong core-build.json target or artifact kind: {report}")
    library = Path(report["native_library"])
    if not library.is_absolute() or not library.is_file():
        raise RuntimeError(f"core-build.json native library is missing: {library}")
    if mode == "signed-input":
        library, = dylibs
    return library, runtime


def test_android(compiler, target, library):
    output = subprocess.check_output([
        compiler / "llvm-readelf", "-W", "-h", "-l", "--dyn-syms", library,
    ], text=True)
    machine = "AArch64" if target.startswith("aarch64-") else "X86-64"
    if not any(line.strip().startswith("Machine:") and machine.lower() in line.lower() for line in output.splitlines()):
        raise RuntimeError(f"wrong Android ELF machine: {library}")
    loads = [line.split() for line in output.splitlines() if line.lstrip().startswith("LOAD ")]
    if not loads or any(int(line[-1], 16) < 16384 for line in loads):
        raise RuntimeError(f"expected 16 KiB Android ELF LOAD alignment: {library}")
    if not any(line.endswith(" shinki_emu_query") and " GLOBAL " in line and " UND " not in line for line in output.splitlines()):
        raise RuntimeError(f"missing Android ABI query export: {library}")


def test_framework(library):
    names = subprocess.check_output(["xcrun", "otool", "-D", library], text=True).splitlines()
    if names[1:] != ["@rpath/krkr2.framework/krkr2"]:
        raise RuntimeError(f"unexpected KrKr2 install name: {names}")
    exports = subprocess.check_output(["xcrun", "nm", "-gUj", library], text=True).splitlines()
    if "_shinki_emu_query" not in exports or "_shinki_emu_krkr2_query" in exports:
        raise RuntimeError(f"incorrect KrKr2 framework query exports: {library}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=TARGETS, required=True)
    parser.add_argument("--mode", choices=("standalone", "signed-input"), required=True)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    target = args.target
    expected_mode = "signed-input" if "-apple-ios" in target else "standalone"
    if args.mode != expected_mode:
        parser.error(f"{target} requires --mode {expected_mode}")
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    env, compiler = prepare(target, args.mode, out)
    command = ["cargo", "build", "--locked", "--release", "--lib", "--target", target,
               "--manifest-path", "shinki/Cargo.toml", "-p", f"shinki-emu-{PLUGIN}"]
    if args.mode == "signed-input":
        command[1] = "rustc"
        command[-1] = "shinki-emu-core-krkr2"
    command.append("--message-format=json")
    if args.mode == "signed-input":
        command.extend(["--", "-C", "link-arg=-Wl,-install_name,@rpath/krkr2.framework/krkr2"])
    temporary = out / "cargo.jsonl.tmp"
    try:
        with temporary.open("xb") as stream:
            run(command, env=env, stdout=stream)
    except subprocess.CalledProcessError:
        # Cargo JSON contains rustc and build script diagnostics on a failed build.
        sys.stderr.write(temporary.read_text(encoding="utf-8"))
        raise
    library, _ = cargo_report(temporary, target, args.mode)
    if compiler:
        test_android(compiler, target, library)
    else:
        test_framework(library)
    temporary.rename(out / "cargo.jsonl")


if __name__ == "__main__":
    main()
