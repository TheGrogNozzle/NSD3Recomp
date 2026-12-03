#!/usr/bin/env python3
"""The release's setup step: builds the game from the player's own PS4 copy, with no window.

The release (tools/release/make_release.py for Windows, make_release_linux.py for Linux,
make_release_macos.py for macOS) ships
this repository's and the decomp's source, every tool the build needs, and one program,
NSD3Recomp.exe (tools/release/launcher.c) or NSD3Recomp.sh (tools/release/NSD3Recomp.sh). That
program runs this file for its setup step and starts the built game otherwise:

    NSD3Recomp.exe --prepare --game=<PS4 game folder> [--update=<PS4 update folder>] [--data=<folder>]

which runs

    <release>/toolchain/python/python.exe <release>/src/recomp/tools/release.py --prepare ...

(on Linux and macOS, ./NSD3Recomp.sh and toolchain/python/bin/python3).

It does every step of docs/PS4-ONLY.md, as the Mods page's PS4 build does (tools/mods.py's
build("ps4")), with everything it makes in the data folder: RecompLauncher's {data}
(RECOMPLAUNCHER_DATA), else `recompdata` beside the program.

    decomp/    a copy of the release's decomp, with the game data generated from your copy
    work/      the game folder (links to your archives; under RecompLauncher, a list of
               their paths), the metadata, the shader programs and their translations
    pack/      the files converted from your copy (about 30 GB)
    build/     the build; build/d3.exe is the game
    saves/     the game's saves and mods.txt
    logs/      the game's output (NSD3Recomp.exe writes it)
    built.txt  written last: the release and the copy the game was built from

It follows RecompLauncher's rules for a setup step (its docs/DEVELOPERS.md, "prepare"): it asks
nothing, prints `progress <0..1> <text>` lines, prints `wrong-input <id> <reason>` for a folder
that is not the game, ends with the reason when it fails, and exits 0 when the game is built.
Run again with the same release and copy, it prints `progress 1 Already built`; each step it
does is skipped once done, so a run that was cut short goes on where it stopped.

It runs on macOS and Linux too (with the tools installed there), which is how it is tested
without a Windows machine.
"""
import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time
import traceback

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / "ps4"))
import mods as mp  # noqa: E402  the PS4 build's steps

ROOT = mp.ROOT                        # <release>/src/recomp, or a checkout
RELEASE = ROOT.parent.parent          # <release>, when this is one
TOOLCHAIN = RELEASE / "toolchain"
IN_RELEASE = (RELEASE / "release.txt").is_file()
PACK_SPACE = 40 << 30                 # free space the pack's conversion wants
# The conversion's sections (tools/ps4/ps4pack.py's `[n/N] name` lines), in the order they
# run, with a rough share of its time each and what the progress text calls them.
CONVERSION = [("textures", 30, "textures"), ("ui", 1, "the menus"), ("materials", 3, "materials"),
              ("particles", 10, "effects"), ("models", 12, "models"), ("shaders", 6, "shaders"),
              ("sound banks", 38, "sounds")]


# --- what is printed ---------------------------------------------------------------------

class Progress:
    """`progress` lines for the launcher: each stage has a share of 0..1, and a build's
    `[n/N]` lines move it along within that share. A stage may be split into sections, by
    name: the converter's `[n/N] textures` lines (tools/ps4/ps4pack.py) move it along within
    that section's part and name it in the text."""

    def __init__(self):
        self.low, self.high, self.text, self.shown = 0.0, 0.0, "", -1.0
        self.sections = {}

    def stage(self, low, high, text, sections=None):
        """`sections`: [(name, weight, what the text calls it)], in the order they run."""
        self.low, self.high, self.text = low, high, text
        self.sections = {}
        total = sum(weight for _, weight, _ in sections or [])
        at = low
        for name, weight, label in sections or []:
            share = (high - low) * weight / total
            self.sections[name] = (at, at + share, label)
            at += share
        self.show(low, force=True)

    def show(self, value, force=False):
        if force or value - self.shown >= 0.005 or value == 1.0:
            self.shown = value
            number = f"{value:.3f}".rstrip("0").rstrip(".")
            print(f"progress {number} {self.text}", flush=True)

    def line(self, line):
        found = re.match(r"\[(\d+)/(\d+)\]\s*(.*)", line)
        if not found or not int(found[2]):
            return
        done, total = int(found[1]), int(found[2])
        if self.sections:
            if found[3] not in self.sections:
                return
            low, high, label = self.sections[found[3]]
            text = f"Converting {label} ({done:,} of {total:,})"
            new_section = not self.text.startswith(f"Converting {label} ")
            self.text = text
            self.show(low + (high - low) * done / total, force=new_section)
            return
        self.show(self.low + (self.high - self.low) * done / total)


progress = Progress()


def say(line):
    line = line.rstrip("\n")
    print(line, flush=True)
    progress.line(line)


mp.say = say      # the PS4 steps in tools/mods.py print through mp.say


class Stop(Exception):
    """Ends the step: the message is printed last, for the player."""


def wrong_input(input_id, reason):
    print(f"wrong-input {input_id} {reason}", flush=True)
    raise Stop(reason)


# --- the tools -----------------------------------------------------------------------------

def tool_dirs():
    """The release's own tools, first on PATH. In a checkout there are none: the ones installed
    on this computer are used, as the Mods page does."""
    t = TOOLCHAIN
    dirs = [t / "llvm-mingw" / "bin", t / "llvm" / "bin", t / "cmake" / "bin", t / "ninja", t / "python",
            t / "python" / "Scripts", t / "python" / "bin", t / "glslang" / "bin", t / "ffmpeg" / "bin",
            t / "protoc" / "bin"]
    return [d for d in dirs if d.is_dir()]


def tool_env():
    env = dict(os.environ) if IN_RELEASE else mp_tool_env()
    if IN_RELEASE:
        env["PATH"] = os.pathsep.join([str(d) for d in tool_dirs()] + [env.get("PATH", "")])
        sdl = TOOLCHAIN / "sdl2" / "cmake"
        if sdl.is_dir():
            env["SDL2_DIR"] = str(sdl)
    env["PYTHONUTF8"] = "1"
    return env


mp_tool_env = mp.tool_env
mp.tool_env = tool_env


def protoc():
    """protoc 2.6.0: the release's own, else the decomp's cached one (game_protoc.py)."""
    own = TOOLCHAIN / "protoc" / "bin" / mp.PROTOC
    if own.exists():
        return own
    for decomp in (mp.find_decomp(), mp.PS4_DECOMP):
        if decomp and (decomp / "build" / "game-tools" / mp.PROTOC).exists():
            return decomp / "build" / "game-tools" / mp.PROTOC
    return None


def cmake_values():
    """Configure values beyond the PS4 build's own (tools/mods.py's ps4_configure)."""
    # The shader cache with everything else the game makes, in the data folder (PS4_BUILD's).
    values = {"Python3_EXECUTABLE": sys.executable, "D3_SHADER_CACHE": str(mp.PS4_BUILD.parent / "cache" / "shaders")}
    headers = TOOLCHAIN / "vulkan-headers" / "include"
    if headers.is_dir():
        values["D3_VULKAN_INCLUDE"] = str(headers)
    # The Linux and macOS releases' libc++ (make_release_linux.py, make_release_macos.py),
    # linked into the game.
    if (TOOLCHAIN / "llvm" / "include" / "c++" / "v1").is_dir():
        values["D3_LIBCXX_ROOT"] = str(TOOLCHAIN / "llvm")
    return values


# The oldest Apple clang the macOS release's libc++ (LLVM 22's, tools/release/make_release_macos.py)
# builds with: Xcode 16.3's Command Line Tools.
MIN_APPLE_CLANG = 17


def apple_compiler():
    """macOS: None when Apple's Command Line Tools are there and new enough, else what to do."""
    found = subprocess.run(["xcrun", "--find", "clang"], capture_output=True, text=True)
    if found.returncode != 0:
        return ("Apple's Command Line Tools (the compiler and the macOS SDK): run xcode-select --install "
                "in Terminal, then set up again")
    version = subprocess.run([found.stdout.strip(), "--version"], capture_output=True, text=True).stdout
    match = re.search(r"Apple clang version (\d+)", version)
    if IN_RELEASE and match and int(match.group(1)) < MIN_APPLE_CLANG:
        return (f"newer Command Line Tools (yours have Apple clang {match.group(1)}; the build needs "
                f"{MIN_APPLE_CLANG} or newer): update them in System Settings > General > Software Update")
    return None


def missing_tools():
    path = tool_env()["PATH"]
    wanted = ["cmake", "ninja", "ffmpeg"] + (["clang"] if mp.HOST != "macos" else [])
    missing = [t for t in wanted if not shutil.which(t, path=path)]
    if mp.HOST != "macos" and not (shutil.which("glslangValidator", path=path) or shutil.which("glslang", path=path)):
        missing.append("glslang")
    if mp.missing_packages():
        missing.append("numpy (Python)")
    if not protoc():
        missing.append("protoc 2.6.0")
    if IN_RELEASE and not mp.ps4shader_exe().exists():
        missing.append("the shader translator")
    return missing


# --- the player's copy ---------------------------------------------------------------------

def copy_folders(game, update):
    """The PS4 copy's folders, base game first, the update (with Update/CPKs) last. The game
    is the CUSA00242 (American) or CUSA00433 (European) folder itself, or a folder holding it
    and its update. The update is its own folder, or found beside the game (<game>-patch,
    <game>-UPDATE), or already copied into the game folder, and must hold the 2.7.7 patch.
    Where sce_sys/param.sfo can be read, it must say a game (CATEGORY gd) for the game and
    an update of the same title (gp) for the update. The game reads the English (enUS)
    archives, so the copy must have them."""
    from ps4pack import LAST_PATCH, TITLES, game_folders, has_last_patch, has_update, languages, read_sfo
    ids = " or ".join(TITLES)
    if not game or not os.path.isdir(game):
        wrong_input("game", f"Choose your PS4 game folder ({ids}), the one holding eboot.bin and CPKs.")
    sfo = read_sfo(game)
    if sfo and str(sfo.get("CATEGORY", "")).startswith("gp"):
        wrong_input("game", f"{game} is the update (version {sfo.get('APP_VER', '?')}), not the game. Choose the "
                            f"game folder ({ids}) as the game, and the update as its update.")
    if update:
        if not os.path.isdir(update) or not os.path.isdir(os.path.join(update, "CPKs")):
            wrong_input("update", f"No CPKs folder in {update}. Choose the dumped update folder itself.")
    found = game_folders([game] + ([update] if update else []))
    if not found:
        wrong_input("game", f"No CPKs folder in {game}. Choose the dumped game folder ({ids}) itself.")
    if update:
        found = [f for f in found if os.path.abspath(f) != os.path.abspath(update)] + [update]
    if not any(has_update(f) for f in found):
        wrong_input("update", "Your copy has no update. The game needs the PS4 update to game version 2.7.7 "
                              "(update 1.47 for CUSA00242): choose its dumped folder, or put it beside the "
                              "game as <game folder>-patch (CUSA00242-patch, CUSA00433-patch).")
    base = read_sfo(found[0])
    for f in found[1:]:
        upd = read_sfo(f)
        if not upd or not has_update(f):
            continue
        if not str(upd.get("CATEGORY", "")).startswith("gp"):
            wrong_input("update", f"{f} is a game, not its update. Choose the update's folder (the one holding "
                                  "CPKs and Update).")
        if base and upd.get("TITLE_ID") and base.get("TITLE_ID") and upd["TITLE_ID"] != base["TITLE_ID"]:
            wrong_input("update", f"{f} is the update for {upd['TITLE_ID']}, but the game is {base['TITLE_ID']}.")
    if not has_last_patch(found):
        version = next((s.get("APP_VER") for s in map(read_sfo, reversed(found)) if s and s.get("APP_VER")), None)
        wrong_input("update", f"Your update{f' (version {version})' if version else ''} is older than game "
                              f"version 2.7.7: its Update/CPKs has no {LAST_PATCH}. The game needs the last "
                              "update (1.47 for CUSA00242).")
    langs = languages(found)
    if "enUS" not in langs:
        wrong_input("game", "Your copy has no English (enUS) archives, which the game reads. Its languages: "
                            f"{', '.join(langs) or 'none found'}. Please report this, with that list, at "
                            "https://github.com/loremipsum1077/NSD3Recomp/issues/18.")
    title = (base or {}).get("TITLE_ID")
    if title:
        print(f"Your copy: {title} ({TITLES.get(title, 'not a release this was tested with')}), "
              f"languages {', '.join(langs)}", flush=True)
    return [os.path.abspath(f) for f in found]


# --- the steps -----------------------------------------------------------------------------

def release_text():
    if IN_RELEASE:
        return (RELEASE / "release.txt").read_text().strip()
    head = subprocess.run(["git", "-C", ROOT, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    return f"checkout {head}"


def stamp(folders):
    return json.dumps({"release": release_text(), "copy": folders}, indent=2) + "\n"


def decomp_source():
    if IN_RELEASE:
        return RELEASE / "src" / "decomp"
    found = mp.find_decomp()
    if not found:
        raise Stop("No NSDiablo3Decomp checkout found (next to this one, or D3_DECOMP_DIR).")
    return found


def copy_decomp(data):
    """The decomp, copied into the data folder once per release: its game data is generated
    inside it, and the release's own folder is replaced by each update."""
    target = data / "decomp"
    marker = target / ".release"
    if marker.exists() and marker.read_text() == release_text() + "\n":
        return target
    source = decomp_source()
    say(f"Copying the decomp from {source} to {target}.")
    if target.exists():
        shutil.rmtree(target)
    if (source / ".git").exists():
        # A checkout: its tracked files only, as the release has them (no generated data).
        listed = subprocess.run(["git", "-C", source, "ls-files", "-z"], capture_output=True, check=True).stdout
        for name in filter(None, listed.decode().split("\0")):
            if (source / name).is_file():
                (target / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source / name, target / name)
    else:
        shutil.copytree(source, target, symlinks=True)
    marker.write_text(release_text() + "\n")
    return target


def game_data(decomp, folders):
    """The decomp's game data from the PS4 copy's metadata (as tools/mods.py's set_up_ps4)."""
    if (decomp / "src" / "X" / "Common" / "generated-game-data" / ".desktop-v1").exists():
        return
    metadata = mp.PS4_WORK / "metadata"
    if metadata.exists():
        shutil.rmtree(metadata)
    staging = [sys.executable, ROOT / "tools" / "stage_desktop_metadata.py"]
    for folder in folders:
        staging += ["--ps4", folder]
    if not mp.run(staging + ["--out", metadata]):
        raise Stop("Could not read your copy's metadata: the lines above say why. Check that the update is the "
                   "one to game version 2.7.7.")
    if not mp.run([sys.executable, "tools/bootstrap_game_data.py", "--no-switch", metadata, "--protoc", protoc()],
                  cwd=decomp):
        raise Stop("Could not make the game data from your copy: the lines above say why.")


def prepare(args):
    data = pathlib.Path(args.data).resolve()
    data.mkdir(parents=True, exist_ok=True)
    progress.stage(0.0, 0.01, "Checking your PS4 copy")
    folders = copy_folders(args.game, args.update)
    built = data / "built.txt"
    exe = data / "build" / mp.EXE
    if built.exists() and exe.exists() and built.read_text() == stamp(folders):
        progress.stage(1.0, 1.0, "Already built")
        return

    # Where tools/mods.py's PS4 steps put things: all in the data folder.
    mp.PS4_BUILD = data / "build"
    mp.PS4_WORK = data / "work"
    mp.PS4_SAVE = data / "saves"
    mp.PS4_DEFAULT_PACK = data / "pack"
    if IN_RELEASE:
        mp.PS4SHADER_BUILD = TOOLCHAIN / "ps4shader"
    if built.exists():
        built.unlink()

    compiler = apple_compiler() if mp.HOST == "macos" else None
    if compiler:
        raise Stop(f"This Mac needs {compiler}.")
    missing = missing_tools()
    if missing:
        raise Stop("Missing: " + ", ".join(missing) + ". " + (
            "The release is incomplete: download it again." if IN_RELEASE else "Install them, then run this again."))

    progress.stage(0.01, 0.03, "Copying the game's source")
    mp.PS4_DECOMP = copy_decomp(data)

    progress.stage(0.03, 0.05, "Linking your archives")
    mp.PS4_WORK.mkdir(parents=True, exist_ok=True)
    linking = [sys.executable, ROOT / "tools" / "ps4" / "ps4game.py"]
    for folder in folders:
        linking += ["--ps4", folder]
    # Under RecompLauncher, a list of the archives' paths and no links: Play writes it again
    # from the copy the launcher passes (tools/release/launcher.c, NSD3Recomp.sh).
    if os.environ.get("RECOMPLAUNCHER_DATA"):
        linking.append("--list")
    if not mp.run(linking + ["--out", mp.PS4_WORK / "game"]):
        raise Stop("Could not set up the game folder: the lines above say why.")

    progress.stage(0.05, 0.10, "Reading the game data from your copy")
    game_data(mp.PS4_DECOMP, folders)

    # A new release builds afresh. Its files keep the zip's fixed date (make_release.py), older
    # than the last build's objects, so Ninja would not see what changed.
    release_mark = mp.PS4_BUILD / ".release"
    if mp.PS4_BUILD.exists() and not (release_mark.exists() and release_mark.read_text() == release_text() + "\n"):
        say(f"A new release: building afresh in {mp.PS4_BUILD}.")
        shutil.rmtree(mp.PS4_BUILD)
    mp.PS4_BUILD.mkdir(parents=True, exist_ok=True)
    release_mark.write_text(release_text() + "\n")

    values = cmake_values()
    pack = mp.PS4_DEFAULT_PACK
    if not mp.check_pack(pack):
        progress.stage(0.10, 0.40, "Building the game (first pass)")
        if not (mp.run(mp.ps4_configure(values, False, pack)) and mp.run(["cmake", "--build", mp.PS4_BUILD])):
            raise Stop("The build failed: the lines above say why.")
        free = shutil.disk_usage(data).free
        if free < PACK_SPACE:
            raise Stop(f"Converting your copy needs about {PACK_SPACE >> 30} GB free on the game's drive; "
                       f"it has {free >> 30} GB. Free some space, then set up again.")
        progress.stage(0.40, 0.80, "Converting your copy (about 30 GB; this takes a while)", CONVERSION)
    else:
        progress.stage(0.40, 0.85, "Your converted copy is already there")
    # finish_ps4: the data layouts, the pack, the shaders' translations and the final build.
    # Its own steps are skipped once done; the final build's [n/N] lines go to 0.85..1.
    original_run = mp.run

    def run(command, *a, **k):
        if command[:2] == ["cmake", "--build"]:
            progress.stage(0.85, 0.99, "Building the game")
        elif command and str(command[0]).endswith(("ps4shader", "ps4shader.exe")):
            progress.stage(0.80, 0.85, "Translating the shaders")
        return original_run(command, *a, **k)

    mp.run = run
    try:
        ok = mp.finish_ps4({**values, "D3_SNO_DIR": str(pack)}, folders, archive=True)
    finally:
        mp.run = original_run
    if not ok or not exe.exists():
        raise Stop("The setup stopped: the lines above say why.")
    built.write_text(stamp(folders))
    progress.stage(1.0, 1.0, "Ready to play")


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
        sys.stderr.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--prepare", action="store_true", help="build the game (the only thing this does)")
    ap.add_argument("--game", help="your dumped PS4 game folder (CUSA00242 or CUSA00433)")
    ap.add_argument("--update", help="your dumped PS4 update folder, when it is not inside --game")
    ap.add_argument("--data", help="where everything is made (default: RECOMPLAUNCHER_DATA, else "
                                   "recompdata beside the program)")
    args = ap.parse_args()
    if not args.prepare:
        ap.error("only --prepare is handled here; NSD3Recomp.exe starts the game")
    args.data = args.data or os.environ.get("RECOMPLAUNCHER_DATA") or str(RELEASE / "recompdata")
    started = time.monotonic()
    try:
        prepare(args)
    except Stop as e:
        print(str(e), flush=True)
        return 1
    except Exception:
        traceback.print_exc(file=sys.stdout)
        print("The setup stopped with the error above.", flush=True)
        return 1
    minutes = (time.monotonic() - started) / 60
    print(f"Done in {minutes:.0f} minutes." if minutes >= 1 else "Done in under a minute.", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
