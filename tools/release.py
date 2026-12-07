#!/usr/bin/env python3
"""The release's setup step: builds the game from the player's own PS4 or Switch copy, with no window.

A Switch copy is the folder the player extracted their own dump into, with the 2.7.7 update
applied (exefs/ and romfs/; docs/INSTALL.md, "Getting a Switch copy"), or a .nup they packed it into
with its update, which is unpacked into the data folder first (tools/nup.py; no keys, nothing
decrypted: a .nup's files are plain). For it the setup makes the
decomp's game data from the 2.7.7 program (the decomp's AGENTS.md), builds the Switch build,
and translates every shader program in the copy's shader files (tools/switch_shaders.py); then
`release.py --shaders`, run by the program before each start, translates the ones met since.
The rest of this describes the PS4 copy's steps.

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

With --server as well (`NSD3Recomp.exe --prepare --server`, after the game is built, or with
the game's own arguments to build both), it also builds the copy that hosts an online server
(docs/HOSTING.md): the same build with D3_HEADLESS_HOST on, no window and no sound, reading
the same converted files. It adds

    build-server/   that build; build-server/d3.exe is the server, built-server.txt its stamp
    server-save/    the server's save folder, copied from saves/ the first time (its selected
                    hero decides whether the game counts as seasonal; its mods.txt, which
                    item mods are on)

"Host Server.bat" (Windows), "Host Server.command" (macOS) and `./NSD3Recomp.sh --host`
(Linux) start it.

It follows RecompLauncher's rules for a setup step (its docs/DEVELOPERS.md, "prepare"): it asks
nothing, prints `progress <0..1> <text>` lines, prints `wrong-input <id> <reason>` for a folder
that is not the game, ends with the reason when it fails, and exits 0 when the game is built.
Run again with the same release and copy, it prints `progress 1 Already built`; each step it
does is skipped once done, so a run that was cut short goes on where it stopped.

`--check` does only the folders' checks and the free-space check, with nothing built, and
prints `ok <summary>` when they pass: the Windows setup window (tools/release/launcher.c) runs
it when the player picks a folder, and before it starts the setup.

It runs on macOS and Linux too (with the tools installed there), which is how it is tested
without a Windows machine.
"""
import argparse
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import time
import traceback

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / "ps4"))
import mods as mp  # noqa: E402  the PS4 build's steps
import nup  # noqa: E402  a Switch copy kept as a .nup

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
            # One copy of several (prepare_games): this run's share of the whole setup.
            low, high = (float(n) for n in os.environ.get("NSD3RECOMP_PROGRESS", "0 1").split())
            number = f"{low + (high - low) * value:.3f}".rstrip("0").rstrip(".")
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


GAME_INPUT = "game"   # the copy's input id in RecompLauncher: --input (switch or ps4) under its games list


def wrong_input(input_id, reason):
    if input_id == "game":
        input_id = GAME_INPUT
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
    elif os.environ.get("D3_VULKAN_INCLUDE"):   # a checkout: the Vulkan headers on this computer
        values["D3_VULKAN_INCLUDE"] = os.environ["D3_VULKAN_INCLUDE"]
    # The Linux and macOS releases' libc++ (make_release_linux.py, make_release_macos.py),
    # linked into the game.
    if (TOOLCHAIN / "llvm" / "include" / "c++" / "v1").is_dir():
        values["D3_LIBCXX_ROOT"] = str(TOOLCHAIN / "llvm")
    # zstd's source, for reading a PS4 copy kept as a .zar (make_release*.py); a checkout's build
    # downloads it.
    if (TOOLCHAIN / "zstd" / "lib" / "zstd.h").is_file():
        values["D3_ZSTD_DIR"] = str(TOOLCHAIN / "zstd")
    # Dear ImGui's source, for the overlay menu (make_release*.py); a checkout's build downloads it.
    if (TOOLCHAIN / "imgui" / "imgui.h").is_file():
        values["D3_IMGUI_DIR"] = str(TOOLCHAIN / "imgui")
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


def missing_tools(switch=False):
    """What the build is missing. A Switch copy needs no FFmpeg or PS4 shader translator: its
    sounds and shaders are the Switch's own."""
    path = tool_env()["PATH"]
    wanted = ["cmake", "ninja"] + ([] if switch else ["ffmpeg"]) + (["clang"] if mp.HOST != "macos" else [])
    missing = [t for t in wanted if not shutil.which(t, path=path)]
    if mp.HOST != "macos" and not (shutil.which("glslangValidator", path=path) or shutil.which("glslang", path=path)):
        missing.append("glslang")
    if mp.missing_packages():
        missing.append("numpy (Python)")
    if not protoc():
        missing.append("protoc 2.6.0")
    if IN_RELEASE and not switch and not mp.ps4shader_exe().exists():
        missing.append("the shader translator")
    return missing


# --- the player's copy ---------------------------------------------------------------------

def copy_folders(game, update):
    """The PS4 copy's folders, base game first, the update (with Update/CPKs) last. The game
    is the CUSA00242 (American), CUSA00243 (Brazilian) or CUSA00433 (European) folder itself, or a folder holding it
    and its update. The update is its own folder, or found beside the game (<game>-patch,
    <game>-UPDATE), or already copied into the game folder, and must hold the 2.7.7 patch, or
    the 2.7.6 one (update 1.46), which runs with 2.7.7's few changes left out (ps4pack.py,
    PREVIOUS_PATCH) when no folder of the copy holds a newer one.
    A merged dump can carry the patch's param.sfo if it holds both the base and update archives.
    A separate update's param.sfo must describe a patch (gp) of the same title. Each may be a
    folder or a .zar. The game reads the archives of one language (enUS, else enGB in a European
    copy, else ptBR in a Brazilian one: ps4pack.py GAME_LOCALES), so the copy must have them."""
    from ps4pack import (LAST_PATCH, PREVIOUS_PATCH, TITLES, game_folders, has_last_patch, has_patch, has_update,
                         game_locale, is_base_game, languages, patched_languages, read_sfo)
    import zar
    ids = " or ".join(TITLES)
    if not game or not zar.isdir(game):
        wrong_input("game", f"Choose your PS4 game folder ({ids}), the one holding eboot.bin and CPKs, or its .zar.")
    if (zar.is_zar(game) or zar.is_zar(update or "")) and not zar.has_zstd():
        wrong_input("game", "Reading a .zar needs Python 3.14 or the zstandard package; the release brings it.")
    if update:
        if not zar.isdir(os.path.join(update, "CPKs")) or not has_update(update):
            if zar.isdir(os.path.join(update, "CPKs")) and is_base_game(update, read_sfo(update)):
                wrong_input("update", f"{update} is the game, not its update. Choose the game folder ({ids}) as the "
                                      "game, and the update as its update.")
            wrong_input("update", f"Choose the dumped update folder (or its .zar) holding CPKs and Update/CPKs: {update}.")
    found = game_folders([game], find_neighbor=not update)
    if not found:
        wrong_input("game", f"No CPKs folder in {game}. Choose the dumped game folder ({ids}) itself.")
    base_folder = found[0]
    base = read_sfo(base_folder)
    if not is_base_game(base_folder, base):
        if base and str(base.get("CATEGORY", "")).startswith("gp"):
            wrong_input("game", f"{game} is the update (version {base.get('APP_VER', '?')}), not the game: it has "
                                f"no complete set of base game archives. Choose the game folder ({ids}) as the "
                                "game, and the update as its update.")
        wrong_input("game", f"{game} does not contain a complete set of base game archives. Choose the "
                            f"game folder ({ids}) as the game, and the update as its update.")
    if update and os.path.abspath(update) != os.path.abspath(base_folder):
        found = [f for f in found if os.path.abspath(f) != os.path.abspath(update)] + [update]
    update_folders = [f for f in found if has_update(f)]
    if not update_folders:
        wrong_input("update", "Your copy has no update. The game needs the PS4 update to game version 2.7.7 "
                              "(update 1.47 for CUSA00242; 1.46, game 2.7.6, works too): choose its dumped "
                              "folder or .zar, or put it beside the game as <game folder>-patch (CUSA00242-patch, "
                              "CUSA00433-patch; a .zar such as CUSA00242-patch.zar or CUSA00242-UPDATE.zar works "
                              "too). The game alone (version 1.00) can't be played here: its data is in an older "
                              "format than the 2.7.x game this is built from reads.")
    other_region = None
    for f in found[1:]:
        upd = read_sfo(f)
        if not upd or not has_update(f):
            continue
        if not str(upd.get("CATEGORY", "")).startswith("gp"):
            wrong_input("update", f"{f} is a game, not its update. Choose the update's folder (the one holding "
                                  "CPKs and Update).")
        if base and upd.get("TITLE_ID") and base.get("TITLE_ID") and upd["TITLE_ID"] != base["TITLE_ID"]:
            # Another region's update (an EU one over the American game, say) is the same game's
            # archives; only the languages it patches differ (said below). An unknown title is not.
            if upd["TITLE_ID"] not in TITLES or base["TITLE_ID"] not in TITLES:
                wrong_input("update", f"{f} is the update for {upd['TITLE_ID']}, but the game is "
                                      f"{base['TITLE_ID']}.")
            other_region = upd["TITLE_ID"]
    previous = False
    if not has_last_patch(update_folders[-1:]):
        version = (read_sfo(update_folders[-1]) or {}).get("APP_VER")
        # 2.7.6 (update 1.46) runs too, unless it would be read over a newer copy's patches.
        previous = has_patch(update_folders[-1:], PREVIOUS_PATCH) and not has_last_patch(found)
        if not previous:
            wrong_input("update", f"Your update{f' (version {version})' if version else ''} needs a readable "
                                  f"{LAST_PATCH} (or {PREVIOUS_PATCH}) in Update/CPKs. The game needs the last "
                                  "update (1.47 for CUSA00242), or the one before it (1.46).")
    langs = languages(found)
    if not game_locale(found):
        wrong_input("game", "Your copy has no English or Brazilian Portuguese archives (enUS, enGB or ptBR), one of "
                            "which the game reads. Its languages: "
                            f"{', '.join(langs) or 'none found'}. Please report this, with that list, at "
                            "https://github.com/loremipsum1077/NSD3Recomp/issues/18.")
    title = (base or {}).get("TITLE_ID")
    if title:
        print(f"Your copy: {title} ({TITLES.get(title, 'not a release this was tested with')}), "
              f"languages {', '.join(langs)}", flush=True)
    if other_region:
        unpatched = [lang for lang in langs if lang not in patched_languages(update_folders)]
        print(f"Your update is {other_region}'s ({TITLES[other_region]}), not {title}'s. Its game archives are the "
              "same; the languages it has no patches for"
              f"{' (' + ', '.join(unpatched) + ')' if unpatched else ''} keep the base game's text, so some "
              "names and descriptions may be missing or old. An update for your game's own title has them.",
              flush=True)
    if previous:
        print("Your update is game version 2.7.6 (update 1.46), the one before 2.7.7. The game runs on it, "
              "without 2.7.7's last changes: legendary item and set bonus balance, some skills, menus and "
              "text fixes. Update 1.47 has them.", flush=True)
    return [os.path.abspath(f) for f in found]


# --- a Switch copy -------------------------------------------------------------------------

SWITCH_VERSION = b"C2.7.7.92380"   # in the 2.7.7 update's program
SWITCH_MARK = "switch.txt"          # in the build folder: the game is a Switch build
WARM_UP_SECONDS = 45


def switch_copy(game, update):
    """The player's Switch copy, extracted with the 2.7.7 update applied: the folder holding
    exefs/main and romfs/ (docs/INSTALL.md, "Getting a Switch copy"). None when `game` is not one
    (a PS4 copy is checked by copy_folders). Nothing is decrypted here: the folder is what the
    player extracted from their own console's dump."""
    if not game or not os.path.isfile(os.path.join(game, "exefs", "main")):
        return None
    main = os.path.join(game, "exefs", "main")
    with open(main, "rb") as f:
        if f.read(4) != b"NSO0":
            wrong_input("game", f"{main} is not a Switch program (an NSO file). Choose the folder you extracted the "
                                "game into, the one holding exefs/ and romfs/.")
    if update:
        wrong_input("update", "A Switch copy has no separate update here: extract the game with its 2.7.7 update "
                              "applied into one folder (exefs/ and romfs/), choose that as the game, and leave the "
                              "update out.")
    from ps4pack import LAST_PATCH, game_folders, has_last_patch, languages
    romfs = os.path.join(game, "romfs")
    found = game_folders([romfs]) if os.path.isdir(romfs) else []
    if not found:
        wrong_input("game", f"No romfs/CPKs in {game}. Extract the game's RomFS there too: the game reads its "
                            "archives from it.")
    if not has_last_patch(found):
        wrong_input("game", f"{game}'s romfs has no Update/CPKs/{LAST_PATCH}: it is older than game version 2.7.7. "
                            "Extract it with the 2.7.7 update applied (the update's RomFS patches the base game's).")
    if "enUS" not in languages(found):
        wrong_input("game", f"{game}'s romfs has no English (enUS) archives, which the game reads.")
    print(f"Your copy: Nintendo Switch, extracted in {game}", flush=True)
    return os.path.abspath(game)


def switch_program(decomp, folder):
    """The 2.7.7 program as an ELF, in the decomp where its game data step reads it
    (bootstrap_game_data.py --only), after checking that it is 2.7.7."""
    elf = decomp / "data" / "2.7.7" / "main.elf"
    source = elf.with_name("main.elf.from")
    if elf.exists() and source.exists() and source.read_text() == folder + "\n":
        return
    sys.path.insert(0, str(decomp / "tools"))
    import nso2elf
    main = pathlib.Path(folder, "exefs", "main")
    try:
        image = nso2elf.convert(main.read_bytes())
    except (ValueError, IndexError, struct.error) as e:
        wrong_input("game", f"Could not read {main}: {e}. Extract it again from your dump.")
    if SWITCH_VERSION not in image:
        wrong_input("game", f"{main} is not the 2.7.7 update's program ({SWITCH_VERSION.decode()}). Extract the game "
                            "with its 2.7.7 update applied.")
    elf.write_bytes(image)
    source.write_text(folder + "\n")


def switch_game_data(decomp, folder):
    """The decomp's game data from the 2.7.7 program (AGENTS.md, steps 2 and 3)."""
    marker = decomp / ".switch-data"
    if marker.exists() and marker.read_text() == folder + "\n":
        return
    switch_program(decomp, folder)
    if not mp.run([sys.executable, "tools/bootstrap_game_data.py", "--only", "2.7.7", folder], cwd=decomp):
        raise Stop("Could not make the game data from your copy's program: the lines above say why.")
    if not mp.run([sys.executable, "tools/bootstrap_protobuf.py", "--protoc", protoc()], cwd=decomp):
        raise Stop("Could not make the game's protobuf bindings: the lines above say why.")
    marker.write_text(folder + "\n")


def switch_configure(decomp, folder):
    """The Switch build's configure command. The build reads exefs/main from the player's
    folder (its data definitions); when playing, the game reads the archives from work/game.
    The 2.6.2 debug file only gave data sizes, so D3_SIZE_HINTS is empty."""
    command = ["cmake", "-B", mp.PS4_BUILD] if mp.cache_text(mp.PS4_BUILD) else \
        ["cmake", "--preset", mp.HOST, "-B", mp.PS4_BUILD]
    command += ["-DD3_SIZE_HINTS=", f"-DD3_DECOMP_DIR={decomp}", f"-DD3_GAME_DIR={folder}",
                f"-DD3_SAVE_DIR={mp.PS4_SAVE}"]
    return command + [f"-D{k}={v}" for k, v in cmake_values().items()]


def shader_cache(data):
    return data / "cache" / "shaders"


def waiting_shaders(data):
    """The Switch shaders the game met (<hash>.code) with no translation yet."""
    cache = shader_cache(data)
    wanted = ".metal" if mp.HOST == "macos" else ".spv"
    codes = cache.glob("*.code") if cache.is_dir() else []
    return [c for c in codes if not c.with_suffix(wanted).exists() and not c.with_suffix(".failed").exists()]


def translate_shaders(data):
    """Translates the shaders the game met since the last time (tools/shader_translate.py):
    they draw from the next start. Run by the setup, and by NSD3Recomp.exe or NSD3Recomp.sh
    before each start of a Switch build (--shaders)."""
    waiting = waiting_shaders(data)
    if not waiting:
        return True
    say(f"Translating {len(waiting)} new shader{'s' if len(waiting) != 1 else ''}.")
    command = [sys.executable, ROOT / "tools" / "shader_translate.py", "--cache", shader_cache(data)]
    if mp.HOST != "macos":
        command.append("--glsl")
    return mp.run(command)


def switch_shaders(data, folder):
    """Every shader program in the copy's shader files (tools/switch_shaders.py), translated
    before the game first starts, so that it draws everything from the first start and the
    Android step has them all. Should the copy's files hold none, the game is started hidden
    once, so that it meets its first shaders (warm_up)."""
    from switch_shaders import extract
    found, _ = extract(os.path.join(folder, "romfs"), shader_cache(data), say)
    if not found:
        warm_up(data)
    if not translate_shaders(data):
        raise Stop("Could not translate the game's shaders: the lines above say why.")
    if not list(shader_cache(data).glob("*.metal" if mp.HOST == "macos" else "*.spv")):
        raise Stop(f"No shader was translated into {shader_cache(data)}: the lines above say why.")


def warm_up(data):
    """Starts the game once with no window, a throwaway save folder and no sound, so that it
    meets the shaders of its first screens, which are then translated. Nothing is pressed."""
    say(f"Starting the game hidden for {WARM_UP_SECONDS} seconds, so it meets its first shaders.")
    env = tool_env()
    env.update(D3_WINDOW_HIDDEN="1", D3_NO_SOUND="1", D3_GAME_DIR=str(mp.PS4_WORK / "game"),
               D3_SAVE_DIR=str(mp.PS4_WORK / "warm-up-save"), D3_SHADER_CACHE=str(shader_cache(data)))
    shader_cache(data).mkdir(parents=True, exist_ok=True)
    with open(mp.PS4_BUILD / "warm-up.log", "w") as log:
        game = subprocess.Popen([str(mp.PS4_BUILD / mp.EXE)], cwd=data, env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            game.wait(WARM_UP_SECONDS)
        except subprocess.TimeoutExpired:
            game.terminate()
            try:
                game.wait(10)
            except subprocess.TimeoutExpired:
                game.kill()
                game.wait()


def prepare_switch(data, folder):
    built = data / "built.txt"
    exe = data / "build" / mp.EXE
    if built.exists() and exe.exists() and built.read_text() == stamp([folder]):
        progress.stage(1.0, 1.0, "Already built")
        return
    use_data_folder(data)
    if built.exists():
        built.unlink()
    check_tools(switch=True)

    progress.stage(0.01, 0.03, "Copying the game's source")
    decomp = copy_decomp(data, "switch")

    progress.stage(0.03, 0.04, "Linking your archives")
    link_archives([folder])

    progress.stage(0.04, 0.15, "Reading the game data from your copy's program")
    switch_game_data(decomp, folder)

    fresh_build("switch")
    progress.stage(0.15, 0.92, "Building the game")
    if not (mp.run(switch_configure(decomp, folder)) and mp.run(["cmake", "--build", mp.PS4_BUILD])) \
            or not exe.exists():
        raise Stop("The build failed: the lines above say why.")
    if mp.HOST != "macos" and mp.cache_value(mp.PS4_BUILD, "D3_VULKAN_INCLUDE").endswith("NOTFOUND"):
        raise Stop("The build found no Vulkan headers, so the game would draw nothing. "
                   + ("The release is incomplete: download it again." if IN_RELEASE else
                      "Set D3_VULKAN_INCLUDE to a folder holding vulkan/vulkan.h, then set up again."))
    (mp.PS4_BUILD / SWITCH_MARK).write_text(folder + "\n")

    progress.stage(0.92, 0.99, "Translating the game's shaders")
    switch_shaders(data, folder)
    built.write_text(stamp([folder]))
    progress.stage(1.0, 1.0, "Ready to play")


# --- the steps -----------------------------------------------------------------------------

def release_text():
    if IN_RELEASE:
        return (RELEASE / "release.txt").read_text().strip()
    head = subprocess.run(["git", "-C", ROOT, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    return f"checkout {head}"


def stamp(folders, voices=None, chosen=""):
    """built.txt: the release and the copy the game was built from, and for a PS4 copy the other
    languages whose voices were converted and the voices_<code> chosen in mods.txt (chosen_voices:
    the setup window opens again when they change, tools/release/launcher.c)."""
    made = {"release": release_text(), "copy": folders}
    if voices:
        made["voices"] = voices
    if chosen:
        made["chosen"] = chosen
    return json.dumps(made, indent=2) + "\n"


# --- voice languages ---------------------------------------------------------------------------

VOICE_SPACE = 11 << 30   # free space each other language's converted voices take (about 10 GB)


def mods_file(data):
    """The settings file the game and RecompLauncher's settings page share."""
    return pathlib.Path(os.environ.get("D3_MODS_FILE") or data / "saves" / "mods.txt")


def read_settings(path):
    """[(name, value)] from mods.txt ("name = value" or "name value" a line), in order."""
    out = []
    try:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return out
    for line in lines:
        line = line.strip()
        if not line or line[0] in "#;[":
            continue
        name, _, value = line.replace("=", " ", 1).partition(" ")
        out.append((name.strip(), value.strip()))
    return out


def choose_voices(data, chosen):
    """--voices from the setup window (a comma list of language codes): written to mods.txt as
    voices_<code> = 1 or 0, where RecompLauncher's settings show them too."""
    from ps4pack import VOICE_NAMES
    wanted = {v.strip() for v in chosen.split(",") if v.strip()}
    path = mods_file(data)
    settings = [(n, v) for n, v in read_settings(path) if not n.startswith("voices_")]
    settings += [(f"voices_{code}", "1" if code in wanted else "0") for code in sorted(VOICE_NAMES)]
    path.parent.mkdir(parents=True, exist_ok=True)
    text = "".join(f"{n} = {v}\n" for n, v in settings)
    if not path.exists() or path.read_text(encoding="utf-8", errors="replace") != text:
        path.write_text("# The mods' settings, chosen in the game's Options menu (Mods pages) or in RecompLauncher. "
                        "One\n# \"name = value\" a line (\"name value\" is read too); a name left out takes the "
                        "build's value.\n" + text, encoding="utf-8")


def chosen_voices(data):
    """The voices_<code> = 1 in mods.txt, as "deDE,itIT" (VOICE_NAMES' codes, sorted), as
    tools/release/launcher.c reads them."""
    from ps4pack import VOICE_NAMES
    settings = dict(read_settings(mods_file(data)))
    return ",".join(c for c in sorted(VOICE_NAMES) if settings.get(f"voices_{c}") == "1")


def wanted_voices(data, folders):
    """The other languages of the copy whose voices the player chose (mods.txt voices_<code> = 1),
    besides the one the game runs in, which is always converted. Each takes about 10 GB."""
    from ps4pack import VOICE_NAMES, font_locales, game_locale
    chosen = [c for c in chosen_voices(data).split(",") if c]
    langs, own = font_locales(folders), game_locale(folders)
    missing = [c for c in chosen if c not in langs and c != own]
    if missing:
        print("Your copy has no voices in " + ", ".join(VOICE_NAMES.get(c, c) for c in missing) + "; its languages: "
              + ", ".join(langs) + ".", flush=True)
    return sorted(c for c in set(chosen) if c in langs and c != own)


def decomp_source():
    if IN_RELEASE:
        return RELEASE / "src" / "decomp"
    found = mp.find_decomp()
    if not found:
        raise Stop("No NSDiablo3Decomp checkout found (next to this one, or D3_DECOMP_DIR).")
    return found


def copy_decomp(data, kind="ps4"):
    """The decomp, copied into the data folder once per release and kind of copy (`ps4` or
    `switch`): its game data is generated inside it, differently for each kind, and the
    release's own folder is replaced by each update."""
    target = data / "decomp"
    marker = target / ".release"
    wanted = f"{release_text()}\n{kind}\n"
    if marker.exists() and marker.read_text() == wanted:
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
    marker.write_text(wanted)
    return target


def fresh_build(kind):
    """A new release, or the other kind of copy, builds afresh. The release's files keep the
    zip's fixed date (make_release.py), older than the last build's objects, so Ninja would not
    see what changed; and a PS4 build's settings are not a Switch build's."""
    mark = mp.PS4_BUILD / ".release"
    wanted = f"{release_text()}\n{kind}\n"
    if mp.PS4_BUILD.exists() and not (mark.exists() and mark.read_text() == wanted):
        say(f"A new release or copy: building afresh in {mp.PS4_BUILD}.")
        shutil.rmtree(mp.PS4_BUILD)
    mp.PS4_BUILD.mkdir(parents=True, exist_ok=True)
    mark.write_text(wanted)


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
                   "one to game version 2.7.7 (or 2.7.6).")
    if not mp.run([sys.executable, "tools/bootstrap_game_data.py", "--no-switch", metadata, "--protoc", protoc()],
                  cwd=decomp):
        raise Stop("Could not make the game data from your copy: the lines above say why.")


def use_data_folder(data):
    """Where tools/mods.py's steps put things: all in the data folder."""
    mp.PS4_BUILD = data / "build"
    mp.PS4_WORK = data / "work"
    mp.PS4_SAVE = data / "saves"
    mp.PS4_DEFAULT_PACK = data / "pack"
    if IN_RELEASE:
        mp.PS4SHADER_BUILD = TOOLCHAIN / "ps4shader"


def check_tools(switch=False):
    compiler = apple_compiler() if mp.HOST == "macos" else None
    if compiler:
        raise Stop(f"This Mac needs {compiler}.")
    missing = missing_tools(switch)
    if missing:
        raise Stop("Missing: " + ", ".join(missing) + ". " + (
            "The release is incomplete: download it again." if IN_RELEASE else "Install them, then run this again."))


def link_archives(folders):
    """The game folder (work/game) holding the copy's archives: links, or a list of their paths
    (tools/ps4/ps4game.py). A Switch copy's romfs has the same CPKs and Update/CPKs as a PS4
    copy's folders, so it is linked the same way."""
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


NUP_FOLDER = "switch-copy"   # in the data folder: the game unpacked from the player's .nup, in a
                             # folder named by the .nup's content ID (its title and versions)
NUP_SPACE = 1 << 30          # free space to leave beside the unpacked game


def is_nup(game):
    if not game or not os.path.isfile(game):
        return False
    with open(game, "rb") as f:
        return f.read(4) == nup.MAGIC


def unpack_nup(game, data):
    """The player's .nup (tools/nup.py), unpacked into <data>/switch-copy/<content ID>: its base
    game with the updates it holds laid over it, as exefs/ and romfs/. Its files are plain already:
    the player made it from their own extracted dump, and nothing is decrypted here. The game then
    reads its archives from that folder, so the .nup itself is not read again. Another .nup's
    folder is removed: a .nup of another version is another folder, so it is built again."""
    try:
        container = nup.Nup(game)
        out = data / NUP_FOLDER / container.uuid.hex()
        if nup.unpacked(container, out):
            return str(out)
        (data / NUP_FOLDER).mkdir(parents=True, exist_ok=True)
        for other in (data / NUP_FOLDER).glob("*"):
            if other != out and other.is_dir():
                shutil.rmtree(other)
        files, used = container.game()
        print(f"Your .nup: {', '.join(p.name for p in used)}", flush=True)
        if "exefs/main" not in files:
            wrong_input("game", f"{game} holds no game program (exefs/main). Make it from your extracted game with "
                                "its 2.7.7 update.")
        if any(r.codec == nup.ZSTD for r in files.values()) and not nup.has_zstd():
            raise Stop("Unpacking a .nup needs Python 3.14 or the zstandard package; the release brings it.")
        have = sum(os.path.getsize(os.path.join(r, n)) for r, _, names in os.walk(out) for n in names) \
            if out.is_dir() else 0
        need = sum(r.size for r in files.values()) - have + NUP_SPACE
        free = shutil.disk_usage(data).free
        if free < need:
            raise Stop(f"Unpacking your .nup needs about {need >> 30} GB free here; there is {free >> 30} GB. "
                       "Free some space, then set up again.")
        progress.stage(0.01, 0.10, "Unpacking your .nup")
        nup.unpack(container, str(out), lambda done, _: progress.show(0.01 + 0.09 * done))
        return str(out)
    except nup.NupError as e:
        wrong_input("game", f"{game}: {e}")


# --- checking the folders before a setup ---------------------------------------------------

SWITCH_SPACE = 2 << 30      # free space a Switch build wants
PS4_SPACE = 45 << 30        # free space a PS4 build wants, its converted copy included


def gb(n):
    return f"{n / (1 << 30):.0f} GB"


def check_place(data):
    """The data folder can be written to: not inside Program Files without rights, nor a
    read-only folder."""
    try:
        data.mkdir(parents=True, exist_ok=True)
        probe = data / ".write-test"
        probe.write_text("ok\n")
        probe.unlink()
    except OSError as e:
        raise Stop(f"Can't write to {data} ({e.strerror or e}). Move the release's folder somewhere you can write "
                   "to, such as C:\\Games\\NSD3Recomp (not Program Files), and start it from there.")


def check_space(data, need, what):
    free = shutil.disk_usage(data).free
    if free < need:
        raise Stop(f"{what} needs about {gb(need)} free on the drive of {data}; it has {gb(free)}. Free some "
                   "space (or move the release's folder to a bigger drive), then check again.")


def check_switch_program(folder):
    """Whether the Switch copy's program is 2.7.7's, before the build reads it (switch_program)."""
    tools = decomp_source() / "tools"
    if not (tools / "nso2elf.py").is_file():
        return
    sys.path.insert(0, str(tools))
    import nso2elf
    main = pathlib.Path(folder, "exefs", "main")
    try:
        image = nso2elf.convert(main.read_bytes())
    except (ValueError, IndexError, struct.error) as e:
        wrong_input("game", f"Could not read {main}: {e}. Extract it again from your dump.")
    if SWITCH_VERSION not in image:
        wrong_input("game", f"{main} is not the 2.7.7 update's program. Extract the game with its 2.7.7 update "
                            "applied (the update's ExeFS replaces the base game's).")


def check(args):
    """--check: the folders' checks the setup starts with, and the free space it needs, with
    nothing built or unpacked, so a setup window can say what is wrong before the long build.
    Prints `wrong-input <id> <reason>` and the reason, as --prepare does, or `ok <summary>`."""
    data = pathlib.Path(args.data).resolve()
    check_place(data)
    built = (data / "built.txt").exists() and (data / "build" / mp.EXE).exists()
    game = args.game
    if not game:
        wrong_input("game", "Choose your game folder first.")
    if not os.path.exists(game):
        wrong_input("game", f"{game} doesn't exist (or can't be read). Choose it again.")
    if is_nup(game):
        if args.update:
            wrong_input("update", "A .nup holds its update: leave the update out.")
        try:
            container = nup.Nup(game)
            files, used = container.game()
        except nup.NupError as e:
            wrong_input("game", f"{game}: {e}")
        if "exefs/main" not in files:
            wrong_input("game", f"{game} holds no game program (exefs/main). Make it from your extracted game with "
                                "its 2.7.7 update.")
        out = data / NUP_FOLDER / container.uuid.hex()
        if not nup.unpacked(container, out):
            check_space(data, sum(r.size for r in files.values()) + NUP_SPACE + SWITCH_SPACE, "Unpacking your .nup")
        print(f"ok A Switch .nup: {', '.join(p.name for p in used)}", flush=True)
        return
    import zar
    if zar.is_zar(game):
        try:
            zar.archive(game)
        except (OSError, zar.ZarError) as e:
            wrong_input("game", f"{game}: {e}")
        if args.expect == "switch":
            wrong_input("game", f"{game} is a .zar, which holds a PS4 game here. Choose \"A PS4 copy\", or pick the "
                                "folder you extracted your Switch game into (exefs and romfs), or its .nup.")
    elif os.path.isfile(game):
        wrong_input("game", f"{game} is a file, not a folder, a .zar or a .nup. Choose the folder holding eboot.bin "
                            "and CPKs (PS4) or its .zar, or exefs and romfs (Switch).")
    looks_ps4 = any(zar.exists(os.path.join(game, n)) for n in ("eboot.bin", "CPKs", "sce_sys"))
    if args.expect == "switch" and looks_ps4 and not os.path.isdir(os.path.join(game, "exefs")):
        wrong_input("game", f"{game} is a PS4 game folder (it holds eboot.bin or CPKs). Choose \"A PS4 copy\", or "
                            "pick the folder you extracted your Switch game into (exefs and romfs).")
    switch = switch_copy(game, args.update)
    if switch and args.expect == "ps4":
        wrong_input("game", f"{game} is a Switch copy (it holds exefs and romfs). Choose \"A Switch copy\", or pick "
                            "your PS4 game folder (CUSA00242, CUSA00243 or CUSA00433).")
    if switch:
        check_switch_program(switch)
        if not built:
            check_space(data, SWITCH_SPACE, "The setup")
        print(f"ok A Switch copy at game version 2.7.7, in {switch}", flush=True)
        return
    if os.path.isdir(os.path.join(game, "exefs")) or os.path.isdir(os.path.join(game, "romfs")):
        wrong_input("game", f"{game} has no exefs\\main. Extract both the game's ExeFS (exefs) and RomFS (romfs) "
                            "into this folder, with the 2.7.7 update applied.")
    folders = copy_folders(game, args.update)
    if getattr(args, "voices", None) is not None:
        choose_voices(data, args.voices)
    voices = wanted_voices(data, folders)
    if voices:
        print(f"Voices: your copy's English, and {', '.join(voices)} (about {len(voices) * 10} GB more)", flush=True)
    if not built and not mp.check_pack(data / "pack"):
        check_space(data, PS4_SPACE + VOICE_SPACE * len(voices), "The setup")
    elif mp.check_pack(data / "pack"):
        have = mp.pack_voices(data / "pack") or []
        check_space(data, VOICE_SPACE * len(set(voices) - set(have[1:])), "Converting the voices you chose")
    from ps4pack import read_sfo
    title = (read_sfo(folders[0]) or {}).get("TITLE_ID", "")
    from ps4pack import has_last_patch
    version = "2.7.7" if has_last_patch(folders) else "2.7.6"
    # The setup window shows only this line: the voices chosen that the copy lacks go in it too.
    from ps4pack import VOICE_NAMES, font_locales, game_locale
    lacks = [VOICE_NAMES[c] for c in chosen_voices(data).split(",")
             if c and c not in font_locales(folders) and c != game_locale(folders)]
    print(f"ok A PS4 copy{f' ({title})' if title else ''} with the {version} update, in "
          f"{', '.join(folders)}{'. It has no voices in ' + ', '.join(lacks) if lacks else ''}", flush=True)


def prepare(args):
    data = pathlib.Path(args.data).resolve()
    data.mkdir(parents=True, exist_ok=True)
    progress.stage(0.0, 0.01, "Checking your copy")
    game = args.game
    if is_nup(game):
        if args.update:
            wrong_input("update", "A .nup holds its update: make it with the 2.7.7 update in it and leave the "
                                  "update out here.")
        game = unpack_nup(game, data)
    switch = switch_copy(game, args.update)
    if switch and args.expect == "ps4":
        wrong_input("game", f"{args.game} is a Switch copy (it holds exefs and romfs). Pick your PS4 game folder "
                            "(CUSA00242, CUSA00243 or CUSA00433) or its .zar here, and the Switch copy for the Switch game.")
    if not switch and args.expect == "switch":
        wrong_input("game", f"{args.game} is not a Switch copy. Pick the folder you extracted your Switch game into "
                            "(exefs and romfs) or its .nup here, and the PS4 copy for the PS4 game.")
    if switch:
        prepare_switch(data, switch)
        return switch
    if args.android:
        wrong_input("game", "The Android step needs a Switch copy (exefs/ and romfs/, or a .nup of it): Android "
                            "runs the Switch build only (docs/ANDROID.md).")
    folders = copy_folders(args.game, args.update)
    if getattr(args, "voices", None) is not None:
        choose_voices(data, args.voices)
    voices = wanted_voices(data, folders)
    built = data / "built.txt"
    exe = data / "build" / mp.EXE
    if built.exists() and exe.exists() and built.read_text() == stamp(folders, voices, chosen_voices(data)):
        progress.stage(1.0, 1.0, "Already built")
        return

    use_data_folder(data)
    if built.exists():
        built.unlink()
    check_tools()

    progress.stage(0.01, 0.03, "Copying the game's source")
    mp.PS4_DECOMP = copy_decomp(data)

    progress.stage(0.03, 0.05, "Linking your archives")
    link_archives(folders)

    progress.stage(0.05, 0.10, "Reading the game data from your copy")
    game_data(mp.PS4_DECOMP, folders)

    fresh_build("ps4")

    values = cmake_values()
    pack = mp.PS4_DEFAULT_PACK
    if not mp.check_pack(pack):
        progress.stage(0.10, 0.40, "Building the game (first pass)")
        if not (mp.run(mp.ps4_configure(values, False, pack)) and mp.run(["cmake", "--build", mp.PS4_BUILD])):
            raise Stop("The build failed: the lines above say why.")
        free, need = shutil.disk_usage(data).free, PACK_SPACE + VOICE_SPACE * len(voices)
        if free < need:
            raise Stop(f"Converting your copy needs about {need >> 30} GB free on the game's drive"
                       f"{' (with the voices you chose)' if voices else ''}; it has {free >> 30} GB. Free some "
                       "space, or choose fewer voices, then set up again.")
        progress.stage(0.40, 0.80, "Converting your copy (about 30 GB; this takes a while)", CONVERSION)
    elif mp.pack_voices(pack) is None or sorted((mp.pack_voices(pack) or [])[1:]) != voices:
        # A converted copy from before voices.txt, or other voices chosen (tools/mods.py update_pack).
        need = VOICE_SPACE * len(set(voices) - set((mp.pack_voices(pack) or [])[1:]))
        free = shutil.disk_usage(data).free
        if free < need:
            raise Stop(f"Converting the voices you chose needs about {need >> 30} GB free on the game's drive; it "
                       f"has {free >> 30} GB. Free some space, or choose fewer voices, then set up again.")
        progress.stage(0.40, 0.80, "Converting your copy's voices (a few minutes)", [("sound banks", 1, "voices")])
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
        ok = mp.finish_ps4({**values, "D3_SNO_DIR": str(pack)}, folders, archive=True, voices=voices)
    finally:
        mp.run = original_run
    if not ok or not exe.exists():
        raise Stop("The setup stopped: the lines above say why.")
    built.write_text(stamp(folders, voices, chosen_voices(data)))
    progress.stage(1.0, 1.0, "Ready to play")


SERVER_BUILD = "build-server"
SERVER_SAVE = "server-save"
# The game's build settings the server's build takes too: every D3_ setting but the ones that
# make it the server, and the compiler.
SERVER_OWN = {"D3_HEADLESS_HOST", "D3_DEDICATED_PROBE", "D3_SAVE_DIR"}
SERVER_SHARED = {"CMAKE_BUILD_TYPE", "CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER", "Python3_EXECUTABLE",
                 "CMAKE_OSX_ARCHITECTURES", "CMAKE_OSX_DEPLOYMENT_TARGET", "CMAKE_OSX_SYSROOT"}


def server_configure(data):
    """The server's configure command: the game's own settings (its CMakeCache.txt), with the
    headless host on and the server's save folder."""
    game_build = data / "build"
    command = ["cmake", "-S", ROOT, "-B", data / SERVER_BUILD, "-G", "Ninja"]
    for line in mp.cache_text(game_build).splitlines():
        found = re.match(r"^([A-Za-z_][A-Za-z0-9_]*):([A-Z]+)=(.*)$", line)
        if not found or found[2] in ("INTERNAL", "STATIC", "UNINITIALIZED"):
            continue
        name, value = found[1], found[3]
        if (name.startswith("D3_") and name not in SERVER_OWN) or name in SERVER_SHARED:
            command.append(f"-D{name}={value}")
    command += ["-DD3_HEADLESS_HOST=ON", f"-DD3_SAVE_DIR={data / SERVER_SAVE}"]
    if (game_build / SWITCH_MARK).exists():
        # The Switch build reads the copy's program (exefs/main) where the game was set up from.
        # The game keeps playing when that folder is moved (work/game links its archives), so the
        # server then takes the game's own extraction from it (issue #52).
        copy = mp.cache_value(game_build, "D3_GAME_DIR")
        generated = game_build / "generated"
        if not (copy and os.path.isfile(os.path.join(copy, "exefs", "main"))):
            if not all((generated / name).is_file() for name in ("extracted_data.c", "vorbis_setups.c")):
                raise Stop(f"The server's build reads your Switch copy's program, and {copy or 'your copy'} has "
                           "no exefs/main any more. Put the copy back there, or set the game up again from where "
                           "it is now, then start Host Server again.")
            say(f"Your Switch copy is no longer in {copy}: the server takes the game's build's data from it.")
        command.append(f"-DD3_EXTRACTED_FROM={generated}")
    return command


PROFILE = "44330000000000000000000000000001"   # the one local user's save folder (src/nn/account)


def has_hero(saves):
    """A profile that has played: its prefs (licence accepted, the hero selected) and a hero."""
    profile = saves / PROFILE
    return (profile / "prefs.dat").is_file() and any((profile / "heroes").glob("*.dat"))


def server_save(data):
    """The server's save folder: a copy of the player's, made once (never their own folder).
    A copy with no hero in it (made before the player had one) is made again; the server's
    own files there (its key, name and passcode) are kept."""
    target = data / SERVER_SAVE
    if target.is_dir() and (target / PROFILE).is_dir() and has_hero(target):
        return
    source = data / "saves"
    if not source.is_dir() or not (source / PROFILE).is_dir() or not has_hero(source):
        raise Stop("The server copies your saves, and they have no hero yet: play the game once and make a hero "
                   "(of the kind your friends play, seasonal or not), then start Host Server again.")
    say(f"Copying your saves to {target} for the server (your own saves are not used by it).")
    shutil.copytree(source, target, ignore=shutil.ignore_patterns("loose", "*.log", "cache", "servers.txt", "online-servers.txt", "player-key.txt"),
                    dirs_exist_ok=True)   # not the servers this player joins, or its own key


def prepare_server(data):
    """The server's build, beside the game's (docs/HOSTING.md)."""
    use_data_folder(data)     # the release's tools (its shader translator) when run without --game
    built = data / "built.txt"
    game_exe = data / "build" / mp.EXE
    if not (built.exists() and game_exe.exists() and mp.cache_text(data / "build")):
        raise Stop("Set the game up first, then set up the server.")
    server = data / SERVER_BUILD
    stamp_file = data / "built-server.txt"
    wanted = built.read_text()
    server_save(data)
    if stamp_file.exists() and (server / mp.EXE).exists() and stamp_file.read_text() == wanted:
        progress.stage(1.0, 1.0, "The server is already built")
        return
    check_tools(switch=(data / "build" / SWITCH_MARK).exists())
    if stamp_file.exists():
        stamp_file.unlink()
    mark = server / ".release"
    if server.exists() and not (mark.exists() and mark.read_text() == wanted):
        say(f"A new release or copy: building the server afresh in {server}.")
        shutil.rmtree(server)
    server.mkdir(parents=True, exist_ok=True)
    mark.write_text(wanted)
    progress.stage(0.0, 0.99, "Building the server")
    if not (mp.run(server_configure(data)) and mp.run(["cmake", "--build", server, "--target", "d3"])) \
            or not (server / mp.EXE).exists():
        raise Stop("The server's build failed: the lines above say why.")
    stamp_file.write_text(wanted)
    progress.stage(1.0, 1.0, "The server is ready: start it with Host Server (docs/HOSTING.md)")


# --- RecompLauncher's games list: a Switch game and a PS4 game in one install ----------------
#
# recomplauncher.json lists two games, each with its own copy (inputs `switch` and `ps4`). The
# setup step gets whichever copies the player has picked (--switch=, --ps4=, and --update= for the
# PS4's) and builds each into a folder of its own, <data>/switch and <data>/ps4, by running
# itself once per copy. Each game starts with --data=<data>/<kind>, its saves in <data>/<kind>/saves:
# the two builds' saves differ (a PS4 build's is marked "desktop v1" and refuses a Switch one, and
# the Switch build deletes a PS4 build's heroes). Both read one mods.txt, <data>/mods.txt
# (D3_MODS_FILE), which the launcher's settings page writes.

GAMES = {"switch": "Switch", "ps4": "PS4"}
GAMES_DONE = "games.txt"       # in the data folder: the copies built, one kind a line
# What one copy's setup made in the data folder before the games list.
OLD_LAYOUT = ["decomp", "work", "pack", "build", "build-server", "server-save", "cache", "logs", "saves",
              "switch-copy", "setup-folders.txt", "built.txt", "built-server.txt"]


def move_old_layout(data):
    """A data folder set up before the games list held one copy's files at its top: they move
    into that copy's folder (a rename on the same drive, so the converted files are kept), saves
    too. Its mods.txt is copied to the shared one, <data>/mods.txt, when there is none yet."""
    if not any((data / name).exists() for name in ("built.txt", "build", "pack", NUP_FOLDER)):
        return
    kind = "switch" if (data / "build" / SWITCH_MARK).exists() or (data / NUP_FOLDER).exists() else "ps4"
    target = data / kind
    # v0.4.17 moved a v0.4.16 game back to the top and could leave its emptied folder behind:
    # that one is filled. One that still holds any of the same files (an older build or saves) is
    # never merged: keeping either side could open the wrong saves, so nothing moves and the
    # player chooses.
    clashes = [name for name in OLD_LAYOUT if (data / name).exists() and (target / name).exists()]
    if clashes:
        raise Stop(f"Setup stopped and moved nothing: {data} and {target} both hold a {GAMES[kind]} game "
                   f"({', '.join(clashes)}), so either could have your newest saves. Keep the one you play "
                   f"(its saves folder holds your heroes): move or rename the other out of {data} "
                   f"(for example, rename {target} to {kind}-old), then set up again.")
    say(f"Moving the {GAMES[kind]} game set up before, with its saves, into {target}.")
    target.mkdir(exist_ok=True)
    for name in OLD_LAYOUT:
        if (data / name).exists():
            os.replace(data / name, target / name)
    if (target / "saves" / "mods.txt").is_file() and not (data / "mods.txt").exists():
        shutil.copy2(target / "saves" / "mods.txt", data / "mods.txt")


def prepare_games(args):
    """--prepare with --switch= and/or --ps4=: each copy built into its own folder."""
    data = pathlib.Path(args.data).resolve()
    data.mkdir(parents=True, exist_ok=True)
    move_old_layout(data)
    copies = [(kind, getattr(args, kind)) for kind in GAMES if getattr(args, kind)]
    for i, (kind, copy) in enumerate(copies):
        command = [sys.executable, "-u", __file__, "--prepare", f"--game={copy}", f"--data={data / kind}",
                   f"--expect={kind}", f"--input={kind}"]
        if kind == "ps4" and args.update:
            command.append(f"--update={args.update}")
        if kind == "ps4" and getattr(args, "voices", None) is not None:
            command.append(f"--voices={args.voices}")
        if args.server:
            command.append("--server")
        say(f"Setting up the {GAMES[kind]} game from {copy}.")
        # Both games read one mods.txt (the voices to convert, too), as their start's D3_MODS_FILE.
        env = dict(os.environ, NSD3RECOMP_PROGRESS=f"{i / len(copies):.4f} {(i + 1) / len(copies):.4f}",
                   D3_MODS_FILE=os.environ.get("D3_MODS_FILE") or str(data / "mods.txt"))
        code = subprocess.run(command, env=env).returncode
        if code:
            return code
    built = [kind for kind in GAMES if (data / kind / "built.txt").exists()]
    (data / GAMES_DONE).write_text("".join(f"{kind}\n" for kind in built))
    return 0


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
        sys.stderr.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--prepare", action="store_true", help="build the game")
    ap.add_argument("--check", action="store_true",
                    help="only check the folders and the free space, as the setup window does before it builds")
    ap.add_argument("--expect", choices=["ps4", "switch"],
                    help="with --check: the kind of copy the player chose, so a folder of the other kind is "
                         "named as such")
    ap.add_argument("--shaders", action="store_true",
                    help="a Switch build: translate the shaders the game met since the last time (the program "
                         "runs this before each start)")
    ap.add_argument("--game", help="your dumped PS4 game folder (CUSA00242, CUSA00243 or CUSA00433), or the folder you "
                                   "extracted your Switch copy into, with its 2.7.7 update (exefs/ and romfs/), "
                                   "or a .nup holding it")
    ap.add_argument("--update", help="your dumped PS4 update folder, when it is not inside --game")
    ap.add_argument("--voices", help="PS4: the other languages whose voices to convert besides the game's English, a "
                                     "comma list such as frFR,itIT (about 10 GB each); kept in mods.txt as "
                                     "voices_<code> (default: as mods.txt has them)")
    ap.add_argument("--switch", help="with --prepare, in place of --game: your Switch copy, built into <data>/switch "
                                     "(RecompLauncher's Switch game)")
    ap.add_argument("--ps4", help="with --prepare, in place of --game: your PS4 copy, built into <data>/ps4 "
                                  "(RecompLauncher's PS4 game)")
    ap.add_argument("--input", default="game", help=argparse.SUPPRESS)   # the copy's input id in wrong-input lines
    ap.add_argument("--server", action="store_true",
                    help="with --prepare: also build the copy that hosts an online server (docs/HOSTING.md); "
                         "without --game, the game must be built already")
    ap.add_argument("--data", help="where everything is made (default: RECOMPLAUNCHER_DATA, else "
                                   "recompdata beside the program)")
    ap.add_argument("--android", action="store_true",
                    help="beta: after the setup, build the game for the Android device connected with USB and put "
                         "it there with your copy's files and the translated shaders (tools/android_setup.py, "
                         "docs/ANDROID.md); a Switch copy only")
    ap.add_argument("--accept-android-licence", action="store_true",
                    help="with --android: accept Google's licence for the Android SDK, which is shown first")
    ap.add_argument("--android-device", help="with --android: the device's serial (adb devices), when several "
                                             "are connected")
    args = ap.parse_args()
    if not (args.prepare or args.shaders or args.check or args.android):
        ap.error("only --prepare, --check, --shaders and --android are handled here; NSD3Recomp.exe starts the game")
    args.data = args.data or os.environ.get("RECOMPLAUNCHER_DATA") or str(RELEASE / "recompdata")
    global GAME_INPUT
    GAME_INPUT = args.input
    if args.prepare and (args.switch or args.ps4):
        try:
            return prepare_games(args)
        except Stop as e:
            print(str(e), flush=True)
            return 1
    if args.shaders:
        data = pathlib.Path(args.data).resolve()
        if not (data / "build" / SWITCH_MARK).exists():
            return 0
        use_data_folder(data)
        return 0 if translate_shaders(data) else 1
    if args.check:
        try:
            check(args)
        except Stop as e:
            print(str(e), flush=True)
            return 1
        except Exception:
            traceback.print_exc(file=sys.stdout)
            print("The check stopped with the error above.", flush=True)
            return 1
        return 0
    started = time.monotonic()
    try:
        switch = None
        if args.game or not args.server:
            switch = prepare(args)
        if args.server:
            prepare_server(pathlib.Path(args.data).resolve())
        if args.android:
            from android_setup import Android
            data = pathlib.Path(args.data).resolve()
            use_data_folder(data)
            Android(sys.modules[__name__], data, switch, args.android_device, args.accept_android_licence).all()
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
