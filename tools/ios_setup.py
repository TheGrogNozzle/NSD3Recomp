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

--device builds for iPhone and iPad instead (the ios-arm64 preset) and signs D3.app for your own
development team (--team, or the one Xcode is signed in with): Xcode's automatic signing makes
the provisioning profile, by building a stand-in app with the game's bundle ID and entitlements
(cmake/ios/signing/, xcodebuild -allowProvisioningUpdates), whose profile and entitlements then
sign D3.app. Then, with
--install, it installs the app on the iPhone or iPad connected to this Mac (--phone names one)
and copies into its Documents folder the RomFS (about 17 GB; files already there are skipped),
the shaders and a d3.cfg, with `xcrun devicectl`. Without --install it stops once the app is
built and signed.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys
import re
import tarfile
import tempfile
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

def xcode_team():
    """The development team Xcode is signed in with, if there is just one."""
    r = subprocess.run(["defaults", "read", "com.apple.dt.Xcode", "IDEProvisioningTeamByIdentifier"],
                       capture_output=True, text=True)
    teams = sorted(set(re.findall(r"teamID = ([A-Z0-9]{10});", r.stdout)))
    return teams[0] if len(teams) == 1 else None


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


def precompile(cache, target):
    """Compiles each translated shader into a .metallib for the target (Simulator or device), in
    cache/metallib-<sdk>/, so the device loads it instead of compiling the source at every start
    (about 50 s on an iPhone). Needs Xcode's Metal Toolchain; without it the device compiles the
    source as before. Returns the folder, or None."""
    sdk = TARGETS[target][0]
    if subprocess.run(["xcrun", "-sdk", sdk, "metal", "--version"], capture_output=True).returncode:
        say("no Metal Toolchain (xcodebuild -downloadComponent MetalToolchain): the device compiles the shaders "
            "from source when the game starts")
        return None
    out = cache / f"metallib-{sdk}"
    out.mkdir(exist_ok=True)
    triple = "air64-apple-ios17.0" + ("-simulator" if target == "sim" else "")
    sources = list(cache.glob("*.metal"))
    for f in out.glob("*.metallib"):
        if not (cache / (f.stem + ".metal")).exists():
            f.unlink()
    todo = [f for f in sources if not (out / (f.stem + ".metallib")).exists()
            or (out / (f.stem + ".metallib")).stat().st_mtime < f.stat().st_mtime]

    def one(f):
        lib = out / (f.stem + ".metallib")
        r = subprocess.run(["xcrun", "-sdk", sdk, "metal", "-target", triple, "-o", lib, f], capture_output=True, text=True)
        if r.returncode:
            lib.unlink(missing_ok=True)   # the device compiles this one from its source
            return f.name
        return None

    if todo:
        say(f"precompiling {len(todo)} shaders for {sdk}")
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            failed = [n for n in pool.map(one, todo) if n]
        if failed:
            say(f"{len(failed)} shaders did not precompile (the device compiles them from source): {', '.join(failed[:5])}")
    say(f"shaders: {len(list(out.glob('*.metallib')))} of {len(sources)} precompiled in {out}")
    return out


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
        # Shows it: Xcode 27's DeviceHub, or the Simulator app of earlier Xcodes. The game runs without either.
        if subprocess.run(["open", "-b", "com.apple.dt.Devices"], stderr=subprocess.DEVNULL).returncode:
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
    libs = precompile(cache, "sim")
    files = list(cache.glob("*.metal")) + (list(libs.glob("*.metallib")) if libs else [])
    for f in files:
        there = shaders / f.name
        if not there.exists() or there.stat().st_size != f.stat().st_size or there.stat().st_mtime < f.stat().st_mtime:
            shutil.copy2(f, there)
            copied += 1
    # A .metallib whose source is gone or that was not made again is stale: the game would load it.
    keep = {f.name for f in files}
    for f in shaders.glob("*.metallib"):
        if f.name not in keep:
            f.unlink()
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


# ---- 5. a device ----

def sign(app, team, increased_memory):
    """Signs D3.app with a development profile Xcode makes for the team (see the docstring)."""
    stub = ROOT / "build" / "ios-signing"
    run(["cmake", "-G", "Xcode", "-S", ROOT / "cmake" / "ios" / "signing", "-B", stub, "-DCMAKE_SYSTEM_NAME=iOS",
         "-DCMAKE_OSX_SYSROOT=iphoneos", "-DCMAKE_OSX_ARCHITECTURES=arm64", f"-DD3_IOS_TEAM={team}",
         f"-DD3_IOS_BUNDLE_ID={BUNDLE_ID}", f"-DD3_IOS_INCREASED_MEMORY={'ON' if increased_memory else 'OFF'}"],
        stdout=subprocess.DEVNULL)
    # Makes (or renews: a free team's lasts 7 days) the profile, registering the connected
    # device on the team when it is not yet.
    run(["xcodebuild", "-project", stub / "D3Signing.xcodeproj", "-target", "D3", "-configuration", "Release",
         "-sdk", "iphoneos", "-allowProvisioningUpdates", "build"], cwd=stub, stdout=subprocess.DEVNULL)
    signed = stub / "Release-iphoneos" / "D3.app"
    profile = signed / "embedded.mobileprovision"
    if not profile.exists():
        stop("Xcode made no provisioning profile; open Xcode > Settings > Accounts and check the team")
    entitlements = stub / "signed.entitlements"
    entitlements.write_text(output(["codesign", "-d", "--entitlements", "-", "--xml", signed]))
    authority = re.search(r"^Authority=(.+)$", subprocess.run(["codesign", "-dvv", signed], capture_output=True,
                                                               text=True).stderr, re.M)
    if not authority:
        stop("could not read the stand-in app's signing identity")
    shutil.copy2(profile, app / "embedded.mobileprovision")
    run(["codesign", "--force", "--sign", authority.group(1), "--entitlements", entitlements,
         "--timestamp=none", "--generate-entitlement-der", app])
    say(f"signed {app} as {authority.group(1)}")

def phone(name):
    with tempfile.NamedTemporaryFile(suffix=".json") as f:
        run(["xcrun", "devicectl", "list", "devices", "--json-output", f.name], stdout=subprocess.DEVNULL)
        devices = json.load(open(f.name))["result"]["devices"]
    real = [d for d in devices if d.get("hardwareProperties", {}).get("reality") == "physical"
            and d.get("hardwareProperties", {}).get("platform") == "iOS"]
    if name:
        real = [d for d in real if name in (d.get("identifier"), d.get("hardwareProperties", {}).get("udid"),
                                            d.get("deviceProperties", {}).get("name"))]
    if not real:
        stop("no iPhone or iPad connected (and paired, with Developer Mode on); see docs/IOS.md")
    if len(real) > 1:
        stop("several devices: name one with --phone (xcrun devicectl list devices)")
    d = real[0]
    say(f"device: {d.get('deviceProperties', {}).get('name')} ({d['identifier']})")
    return d["identifier"]


def device_copy(device, bundle_id, source, destination):
    run(["xcrun", "devicectl", "device", "copy", "to", "--device", device, "--domain-type", "appDataContainer",
         "--domain-identifier", bundle_id, "--source", source, "--destination", destination])


def install_device(device, app, game, cache, bundle_id):
    run(["xcrun", "devicectl", "device", "install", "app", "--device", device, app])
    with tempfile.TemporaryDirectory() as tmp:
        cfg = pathlib.Path(tmp) / "d3.cfg"
        cfg.write_text(D3_CFG)
        device_copy(device, bundle_id, cfg, "Documents/d3.cfg")
        shaders = pathlib.Path(tmp) / "shaders"
        shaders.mkdir()
        libs = precompile(cache, "device")
        for f in list(cache.glob("*.metal")) + (list(libs.glob("*.metallib")) if libs else []):
            shutil.copy2(f, shaders / f.name)
        device_copy(device, bundle_id, shaders, "Documents/shaders")
    say("copying the RomFS (about 17 GB; files already on the device are skipped)")
    device_copy(device, bundle_id, (game / "romfs").resolve(), "Documents/game/romfs")
    say("done: start Diablo III from the home screen. If iOS says the developer is not trusted, allow it in "
        "Settings > General > VPN & Device Management")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--game", type=pathlib.Path, help="your Switch copy: the folder with exefs/ and romfs/")
    p.add_argument("--decomp", type=pathlib.Path, help="the NSDiablo3Decomp checkout, with its generated bindings")
    p.add_argument("--shaders", type=pathlib.Path, default=ROOT / "cache" / "shaders-2.7.7",
                   help="the shader cache (default: cache/shaders-2.7.7, the desktop build's)")
    p.add_argument("--device", action="store_true", help="build for iPhone and iPad instead, signed")
    p.add_argument("--team", help="--device: your Apple development team ID (default: the one Xcode is signed in with)")
    p.add_argument("--no-sign", action="store_true", help="--device: build without signing (a compile check)")
    p.add_argument("--no-increased-memory", action="store_true",
                   help="--device: leave out the Increased Memory Limit entitlement (if your team cannot have it)")
    p.add_argument("--install", action="store_true", help="--device: install on the connected device and copy the files")
    p.add_argument("--phone", help="--device: the device to install on, by name or identifier")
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
    team = None
    if a.device and not a.no_sign:
        team = a.team or xcode_team()
        if not team:
            stop("--team: your development team ID (Xcode > Settings > Accounts shows it)")
        say(f"signing with team {team}")
    if a.no_build:
        app = ROOT / "build" / TARGETS[target][1] / "D3.app"
    else:
        app = build_app(target, game, a.decomp.resolve(), cache)
    if a.device:
        if not a.no_sign:
            sign(app, team, not a.no_increased_memory)
        if not a.install:
            say(f"built {app}; --install puts it on the connected device")
            return
        install_device(phone(a.phone), app, game, cache, BUNDLE_ID)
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
