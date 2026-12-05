#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Bring-up: build the game for iOS and put it in the iOS Simulator (docs/IOS.md).

    python3 tools/ios_setup.py --game <Switch copy> --decomp <NSDiablo3Decomp checkout>

From the player's own Switch copy (the folder with exefs/ and romfs/) on this Mac, it:

  1. builds a private static libc++ and libc++abi for the iOS Simulator (or, with --device, for
     iPhone and iPad) from LLVM's source, into build/ios-deps/. The game defines the global
     operator new and delete on its own heap, so it cannot share the system's C++ library;
     the desktop builds take theirs from Homebrew's LLVM, which has none for iOS. The source
     archive is downloaded once from LLVM's GitHub releases and checked against its SHA-256;
  2. configures and builds the app, D3.app, with the ios-sim preset (CMakePresets.json),
     reading exefs/main at build time as every Switch build does;
  3. writes every shader program of the copy to the shader cache and translates the ones not
     translated yet to Metal (tools/switch_shaders.py, tools/shader_translate.py): the device
     cannot run Python;
  4. Simulator: boots one (the one named with --simulator, else a booted one, else the newest
     iPhone), installs the app and puts into its Documents folder what it reads there: the
     copy's RomFS as game/romfs (a link to the copy on this Mac: the Simulator runs on it, so
     the 17 GB need not be copied; --copy-romfs copies it), the translated shaders in shaders/
     and a d3.cfg with only comments. Shaders the game met and could not draw (<hash>.code
     left in shaders/) are brought back, translated and copied again. With --launch it starts
     the game, its output on this terminal.

D3.app holds code made from the player's own dump (tools/extract_data.py): it stays on their
Mac and their devices. Nothing is published, and nothing of the game is downloaded.

--device builds for iPhone and iPad (the ios-arm64 preset) but installs nothing: signing and
installing on a device are not done yet (docs/IOS.md).
"""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tarfile
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
BUNDLE_ID = "com.nsd3recomp.game"
DEPLOYMENT_TARGET = "17.0"

# LLVM's source for libc++ and libc++abi, the same version as the headers' Homebrew LLVM on the
# Mac that brought this up. Only the folders the runtimes build reads are unpacked.
LLVM_VERSION = "23.1.5"
LLVM_URL = (f"https://github.com/llvm/llvm-project/releases/download/llvmorg-{LLVM_VERSION}/"
            f"llvm-project-{LLVM_VERSION}.src.tar.xz")
LLVM_SHA256 = "fb50b1eac93ddeb3aa8dab4cfe324dff74f4a9c2bdee6160c9e36188f8d06a6e"
LLVM_PARTS = ["cmake", "runtimes", "libcxx", "libcxxabi", "libunwind", "libc", "llvm/cmake",
              "llvm/utils/llvm-lit", "third-party"]

TARGETS = {
    # name: (SDK, preset, libc++ folder)
    "sim": ("iphonesimulator", "ios-sim", "libcxx-iossim"),
    "device": ("iphoneos", "ios-arm64", "libcxx-ios"),
}

D3_CFG = """# NSD3Recomp settings for iOS, one KEY=VALUE per line (docs/IOS.md).
# Only D3_ settings are read. For example:
# D3_FPS=1
# D3_METAL_STATS=1
# D3_INPUT_FILE=input.txt
"""


def say(line):
    print(f"ios: {line}", flush=True)


def stop(text):
    sys.exit(f"ios: {text}")


def run(command, **kw):
    say("$ " + " ".join(str(c) for c in command))
    return subprocess.run([str(c) for c in command], check=True, **kw)


def output(command):
    return subprocess.run([str(c) for c in command], check=True, capture_output=True, text=True).stdout


# ---- 1. libc++ ----

def llvm_source(deps):
    src = deps / f"llvm-project-{LLVM_VERSION}.src"
    if all((src / part).exists() for part in LLVM_PARTS):
        return src
    archive = deps / f"llvm-project-{LLVM_VERSION}.src.tar.xz"
    if not archive.exists():
        say(f"downloading LLVM {LLVM_VERSION}'s source (about 170 MB) from {LLVM_URL}")
        part = archive.with_suffix(".part")
        with urllib.request.urlopen(LLVM_URL) as r, open(part, "wb") as f:
            shutil.copyfileobj(r, f, 1 << 20)
        part.rename(archive)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if digest != LLVM_SHA256:
        archive.unlink()
        stop(f"{archive.name} is not the expected file (SHA-256 {digest}); removed, run again")
    say(f"unpacking {', '.join(LLVM_PARTS)}")
    prefix = f"llvm-project-{LLVM_VERSION}.src/"
    with tarfile.open(archive) as t:
        members = [m for m in t.getmembers()
                   if any(m.name == prefix + p or m.name.startswith(prefix + p + "/") for p in LLVM_PARTS)]
        t.extractall(deps, members=members, filter="data")
    return src


def libcxx(target):
    sdk, _, folder = TARGETS[target]
    deps = ROOT / "build" / "ios-deps"
    prefix = deps / folder
    if (prefix / "lib" / "libc++.a").exists() and (prefix / "lib" / "libc++abi.a").exists():
        say(f"libc++ for {sdk}: {prefix} (already built)")
        return prefix
    deps.mkdir(parents=True, exist_ok=True)
    src = llvm_source(deps)
    build = deps / f"{folder}-build"
    run(["cmake", "-G", "Ninja", "-S", src / "runtimes", "-B", build,
         "-DLLVM_ENABLE_RUNTIMES=libcxx;libcxxabi",
         "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_SYSTEM_NAME=iOS", f"-DCMAKE_OSX_SYSROOT={sdk}",
         "-DCMAKE_OSX_ARCHITECTURES=arm64", f"-DCMAKE_OSX_DEPLOYMENT_TARGET={DEPLOYMENT_TARGET}",
         "-DCMAKE_C_COMPILER=" + output(["xcrun", "-f", "clang"]).strip(),
         "-DCMAKE_CXX_COMPILER=" + output(["xcrun", "-f", "clang++"]).strip(),
         "-DLIBCXX_ENABLE_SHARED=OFF", "-DLIBCXXABI_ENABLE_SHARED=OFF",
         "-DLIBCXX_ENABLE_STATIC=ON", "-DLIBCXXABI_ENABLE_STATIC=ON",
         "-DLIBCXX_INCLUDE_BENCHMARKS=OFF", "-DLIBCXX_INCLUDE_TESTS=OFF", "-DLIBCXXABI_INCLUDE_TESTS=OFF",
         "-DLLVM_INCLUDE_TESTS=OFF", "-DLIBCXX_INCLUDE_DOCS=OFF",
         # Apple's own unwinder (libSystem), as every iOS program uses.
         "-DLIBCXXABI_USE_LLVM_UNWINDER=OFF",
         # The static library has everything; no OS version marks parts unavailable.
         "-DLIBCXX_ENABLE_VENDOR_AVAILABILITY_ANNOTATIONS=OFF",
         "-DLIBCXX_HARDENING_MODE=fast",
         f"-DCMAKE_INSTALL_PREFIX={prefix}"], stdout=subprocess.DEVNULL)
    run(["ninja", "-C", build, "install-cxx", "install-cxxabi"], stdout=subprocess.DEVNULL)
    return prefix


# ---- 2. the app ----

def build_app(target, game, decomp, shader_cache):
    _, preset, _ = TARGETS[target]
    build = ROOT / "build" / preset
    configure = ["cmake", "--preset", preset, f"-DD3_DECOMP_DIR={decomp}", f"-DD3_GAME_DIR={game}",
                 f"-DD3_SHADER_CACHE={shader_cache}"]
    hints = game / "romfs" / "DiabloIIINX64r.nss"
    configure.append(f"-DD3_SIZE_HINTS={hints if hints.exists() else ''}")
    run(configure, cwd=ROOT, stdout=subprocess.DEVNULL)
    run(["cmake", "--build", build], cwd=ROOT)
    app = build / "D3.app"
    if not (app / "D3").exists():
        stop(f"no {app} after the build")
    return app


# ---- 3. shaders ----

def translate(game, cache):
    cache.mkdir(parents=True, exist_ok=True)
    run([sys.executable, HERE / "switch_shaders.py", "--romfs", game / "romfs", "--cache", cache])
    run([sys.executable, HERE / "shader_translate.py", "--cache", cache])


# ---- 4. the Simulator ----

def simulator(name):
    devices = json.loads(output(["xcrun", "simctl", "list", "devices", "available", "--json"]))["devices"]
    every = [(runtime, d) for runtime, ds in devices.items() if "iOS" in runtime for d in ds]
    if name:
        found = [d for _, d in every if name in (d["udid"], d["name"])]
        if not found:
            stop(f"no available iOS Simulator called {name} (xcrun simctl list devices)")
        device = found[0]
    else:
        booted = [d for _, d in every if d["state"] == "Booted"]
        phones = sorted(((r, d) for r, d in every if d["name"].startswith("iPhone")),
                        key=lambda rd: [int(x) for x in rd[0].rsplit("iOS-", 1)[-1].split("-") if x.isdigit()])
        if booted:
            device = booted[0]
        elif phones:
            device = phones[-1][1]
        else:
            stop("no iOS Simulator to use: add one in Xcode (Window > Devices and Simulators)")
    if device["state"] != "Booted":
        run(["xcrun", "simctl", "boot", device["udid"]])
        # Shows it, where Xcode's Simulator app is installed; the game runs without it.
        subprocess.run(["open", "-a", "Simulator"], check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    run(["xcrun", "simctl", "bootstatus", device["udid"], "-b"], stdout=subprocess.DEVNULL)
    say(f"Simulator: {device['name']} ({device['udid']})")
    return device["udid"]


def copy_shaders(cache, documents, game, udid):
    shaders = documents / "shaders"
    shaders.mkdir(parents=True, exist_ok=True)
    # Brought back: programs the game met that the cache has no translation of.
    met = [f for f in shaders.glob("*.code") if not (cache / (f.stem + ".metal")).exists()]
    if met:
        say(f"{len(met)} shaders the game met are not translated yet; translating them here")
        for f in met:
            shutil.copy2(f, cache / f.name)
        run([sys.executable, HERE / "shader_translate.py", "--cache", cache])
    copied = 0
    for f in cache.glob("*.metal"):
        there = shaders / f.name
        if not there.exists() or there.stat().st_size != f.stat().st_size:
            shutil.copy2(f, there)
            copied += 1
    say(f"shaders: {copied} copied to {shaders}")


def put_files(udid, game, cache, copy_romfs):
    data = pathlib.Path(output(["xcrun", "simctl", "get_app_container", udid, BUNDLE_ID, "data"]).strip())
    documents = data / "Documents"
    (documents / "game").mkdir(parents=True, exist_ok=True)
    romfs = documents / "game" / "romfs"
    source = (game / "romfs").resolve()
    if copy_romfs:
        if romfs.is_symlink():
            romfs.unlink()
        say(f"copying the RomFS into {romfs} (about 17 GB)")
        run(["rsync", "-a", f"{source}/", f"{romfs}/"])
    elif not romfs.exists() or romfs.is_symlink():
        if romfs.is_symlink():
            romfs.unlink()
        romfs.symlink_to(source, target_is_directory=True)
        say(f"game/romfs: a link to {source}")
    copy_shaders(cache, documents, game, udid)
    cfg = documents / "d3.cfg"
    if not cfg.exists():
        cfg.write_text(D3_CFG)
    say(f"the app's Documents folder: {documents}")
    return documents


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--game", type=pathlib.Path, help="your Switch copy: the folder with exefs/ and romfs/")
    p.add_argument("--decomp", type=pathlib.Path, help="the NSDiablo3Decomp checkout, with its generated bindings")
    p.add_argument("--shaders", type=pathlib.Path, default=ROOT / "cache" / "shaders-2.7.7",
                   help="the shader cache (default: cache/shaders-2.7.7, the desktop build's)")
    p.add_argument("--device", action="store_true", help="build for iPhone and iPad instead (installs nothing yet)")
    p.add_argument("--simulator", help="the Simulator to use, by name or UDID")
    p.add_argument("--copy-romfs", action="store_true", help="copy the RomFS into the app instead of linking it")
    p.add_argument("--libcxx-only", action="store_true", help="only build libc++ (step 1)")
    p.add_argument("--no-build", action="store_true", help="use the app already built")
    p.add_argument("--launch", action="store_true", help="start the game in the Simulator afterwards")
    a = p.parse_args()
    if sys.platform != "darwin":
        stop("iOS builds need a Mac with Xcode")
    target = "device" if a.device else "sim"
    libcxx(target)
    if a.libcxx_only:
        return
    if not a.game or not (a.game / "exefs" / "main").exists() or not (a.game / "romfs").is_dir():
        stop("--game must name your Switch copy: the folder holding exefs/main and romfs/")
    if not a.decomp and not a.no_build:
        stop("--decomp must name your NSDiablo3Decomp checkout")
    game = a.game.resolve()
    cache = a.shaders.resolve()
    translate(game, cache)
    if a.no_build:
        app = ROOT / "build" / TARGETS[target][1] / "D3.app"
    else:
        app = build_app(target, game, a.decomp.resolve(), cache)
    if a.device:
        say(f"built {app}; installing on a device is not done yet (docs/IOS.md)")
        return
    udid = simulator(a.simulator)
    run(["xcrun", "simctl", "install", udid, app])
    put_files(udid, game, cache, a.copy_romfs)
    launch = ["xcrun", "simctl", "launch", "--console-pty", "--terminate-running-process", udid, BUNDLE_ID]
    if a.launch:
        run(launch)
    else:
        say("start it from the Simulator's home screen, or with its output here:\n  " + " ".join(launch))


if __name__ == "__main__":
    main()
