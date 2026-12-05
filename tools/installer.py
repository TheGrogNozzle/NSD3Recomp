#!/usr/bin/env python3
"""Set up and play: one local page that takes a new player from their game files to the game.

    python3 tools/installer.py     (or double-click "Diablo III.command" on macOS,
                                    "Diablo III.bat" on Windows, ./diablo3.sh on Linux)

It serves one page on this computer only (127.0.0.1) and opens it in the browser. The page
walks through each step and does the ones it can by itself:

  1. Tools       checks the compilers and libraries the build needs. On macOS it installs
                 the missing ones with Homebrew (Homebrew itself and Apple's command line
                 tools ask for the user's password, so the page says how to get them).
  2. Game files  the folder holding your own extracted 2.7.7 Switch game (exefs/ and
                 romfs/), or your own PS4 copy (docs/PS4-ONLY.md). Nothing from the game is
                 downloaded, and the page explains how to make these folders.
  3. Decomp      the NSDiablo3Decomp source the game is built from: an existing checkout is
                 used where cmake/Decomp.cmake would find one; otherwise it is downloaded
                 into extern/NSDiablo3Decomp (ignored by git), and can be updated later.
  4. Game data   the decomp's private inputs, generated from your game files once
                 (bootstrap_game_data.py --only 2.7.7 and bootstrap_protobuf.py, with a
                 protoc 2.6.0 built from Google's pinned release). For PS4 files this is
                 part of the build (tools/mods.py's set_up_ps4).
  5. Build       configures and builds the game.
  6. Graphics    translates every shader program in the copy's shader files
                 (tools/switch_shaders.py), before the game first starts. Should the game
                 still meet one that is not translated, it is translated after that game
                 and draws from the next start.

"Set up everything" does every step not done yet, in order; after that the page is where
the game is started from. Mods are chosen in the game itself (the pause menu's Mods entry).
The choices made here are kept in build/installer.json.

Inside a release (a folder unpacked from a release zip, with this checkout as src/recomp and
its tools in toolchain/), the page does not use these steps: they look for tools installed on
this computer (build\\win-tools on Windows) and miss the release's own. It checks the release's
tools, then hands the setup to the release's own setup step (tools/release.py --prepare) and
plays with the release's program, as NSD3Recomp.exe or NSD3Recomp.sh would.
"""
import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import threading
import time
import traceback
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import mods as mp  # noqa: E402  the Mods page's build helpers: run, say, the PS4 steps

ROOT = mp.ROOT
HOST = mp.HOST
DECOMP_URL = "https://github.com/loremipsum1077/NSDiablo3Decomp"
DECOMP_BRANCH = "dev"
OWN_DECOMP = ROOT / "extern" / "NSDiablo3Decomp"
SETTINGS = ROOT / "build" / "installer.json"
WARMUP_SAVE = ROOT / "build" / "installer-warmup-save"
VENV = ROOT / ".venv"

lock = mp.lock
state = mp.state
state.update(busy="", step="")
game = None

# A release: <release>/src/recomp is this checkout (tools/release/make_release*.py).
RELEASE = ROOT.parent.parent
IN_RELEASE = (RELEASE / "release.txt").is_file()
RELEASE_DATA = RELEASE / "recompdata"    # where the release's program keeps everything


def release_python():
    return RELEASE / "toolchain" / "python" / ("python.exe" if HOST == "windows" else "bin/python3")


def release_program():
    return RELEASE / ("NSD3Recomp.exe" if HOST == "windows" else "NSD3Recomp.sh")


def release_game():
    return RELEASE_DATA / "build" / mp.EXE


# --- settings --------------------------------------------------------------------------

def settings():
    try:
        found = json.loads(SETTINGS.read_text())
    except (OSError, ValueError):
        found = {}
    found.setdefault("source", "switch")
    found.setdefault("switch_dir", str(ROOT / "game" / "2.7.7"))
    found.setdefault("ps4_dir", str(mp.PS4_DEFAULT_COPY))
    return found


def save_settings(values):
    SETTINGS.parent.mkdir(parents=True, exist_ok=True)
    SETTINGS.write_text(json.dumps(values, indent=2) + "\n")


# --- 1. tools --------------------------------------------------------------------------

def brew():
    return shutil.which("brew") or next((p for p in ("/opt/homebrew/bin/brew", "/usr/local/bin/brew") if os.path.exists(p)), None)


def brew_has(*names):
    """Whether Homebrew has one of these formulae (by its opt/ folder: a name may be an alias,
    as sdl2 is now of sdl2-compat)."""
    b = brew()
    prefix = pathlib.Path(b).resolve().parent.parent if b else None
    return bool(prefix) and any((prefix / "opt" / n).exists() for n in names)


def cmake_version():
    env = mp.tool_env()
    # Windows looks a program up on this program's own PATH, not the one handed over.
    cmake = shutil.which("cmake", path=env.get("PATH")) or "cmake"
    try:
        out = subprocess.run([cmake, "--version"], capture_output=True, text=True, env=env).stdout
    except OSError:
        return None
    found = re.search(r"(\d+)\.(\d+)", out)
    return (int(found[1]), int(found[2])) if found else None


def tools_check(source):
    """Each tool the build needs: (name, present, brew formula or None)."""
    env_path = mp.tool_env().get("PATH")
    have = lambda name: shutil.which(name, path=env_path) is not None  # noqa: E731
    version = cmake_version()
    checks = [("git", have("git"), None),
              ("CMake 3.24 or later", version is not None and version >= (3, 24), "cmake"),
              ("Ninja", have("ninja"), "ninja")]
    if HOST == "macos":
        clt = subprocess.run(["xcode-select", "-p"], capture_output=True).returncode == 0
        checks.insert(0, ("Apple's command line tools", clt, None))
        checks += [("SDL2", brew_has("sdl2", "sdl2-compat"), "sdl2"),
                   ("LLVM (its libc++)", pathlib.Path("/opt/homebrew/opt/llvm/lib/c++/libc++.a").exists() or brew_has("llvm"), "llvm"),
                   ("make (for protoc)", have("make"), None)]
    elif HOST == "linux":
        checks += [("clang", have("clang"), None), ("make (for protoc)", have("make"), None),
                   ("SDL2", subprocess.run(["sh", "-c", "pkg-config --exists sdl2 || sdl2-config --version"],
                                           capture_output=True).returncode == 0, None),
                   ("glslang", have("glslangValidator") or have("glslang"), None)]
    else:
        # Recent glslang releases call the program glslang; shader_translate.py takes either.
        checks += [("clang (llvm-mingw)", have("clang"), None),
                   ("glslang", have("glslangValidator") or have("glslang"), None)]
    if source == "ps4":
        checks.append(("ffmpeg (for the PS4's sounds)", have("ffmpeg"), "ffmpeg"))
        checks.append(("numpy (Python)", not mp.missing_packages(), None))
    return checks


def tools_hint(missing):
    if HOST == "macos":
        names = [n for n, _, _ in missing]
        if "Apple's command line tools" in names:
            return "Apple's command line tools are needed first: press Install, and accept the dialog that opens."
        if not brew():
            return ("Homebrew installs the rest. Install it from brew.sh (it asks for your password), "
                    "then come back and press Install.")
        return "Press Install to get them with Homebrew."
    if HOST == "linux":
        return "Install them with your package manager: docs/LINUX.md lists the packages."
    return ("Put llvm-mingw, SDL2, the Vulkan headers, glslang, CMake and Ninja in build\\win-tools: the README's "
            "\"Windows tools\" section lists each download and where it goes. Then press Check again.")


def install_tools(source):
    missing = [c for c in tools_check(source) if not c[1]]
    if not missing:
        mp.say("Every tool is here.")
        return True
    names = [n for n, _, _ in missing]
    if HOST == "macos" and "Apple's command line tools" in names:
        mp.say("Opening Apple's installer for the command line tools; press Check again when it has finished.")
        subprocess.run(["xcode-select", "--install"])
        return False
    ok = True
    formulas = [f for _, _, f in missing if f]
    if formulas:
        if HOST == "macos" and brew():
            mp.say("Installing with Homebrew: " + ", ".join(formulas))
            ok = mp.run([brew(), "install", *formulas]) and ok
        else:
            ok = False
    if "numpy (Python)" in names:
        ok = install_numpy() and ok
    still = [n for n, present, _ in tools_check(source) if not present]
    if still:
        mp.say("Still missing: " + ", ".join(still) + ". " + tools_hint([c for c in tools_check(source) if not c[1]]))
        return False
    return ok


def venv_python():
    return VENV / ("Scripts/python.exe" if HOST == "windows" else "bin/python3")


def use_venv():
    """Use the private environment's packages from now on, in this program and the tools it
    runs (the launchers start this program with it once it exists)."""
    import site
    import importlib
    python = venv_python()
    if not python.exists():
        return
    found = subprocess.run([python, "-c", "import site; print(site.getsitepackages()[0])"], capture_output=True, text=True)
    if found.returncode == 0:
        site.addsitedir(found.stdout.strip())
        importlib.invalidate_caches()
    sys.executable = str(python)


def install_numpy():
    """The PS4 tools' Python packages (requirements.txt), in a private environment in .venv:
    Homebrew's Python refuses packages installed into it."""
    if not venv_python().exists():
        mp.say("Making a private Python environment in .venv for the PS4 tools' packages.")
        if not mp.run([sys.executable, "-m", "venv", VENV]):
            return False
    if not mp.run([venv_python(), "-m", "pip", "install", "-r", ROOT / "requirements.txt"]):
        return False
    use_venv()
    return not mp.missing_packages()


# --- 2. game files ---------------------------------------------------------------------

def switch_files(folder):
    """Whether `folder` holds an extracted Switch game: (ok, message)."""
    f = pathlib.Path(folder) if folder else None
    if not f or not f.is_dir():
        return False, "Choose the folder holding your extracted game's exefs and romfs folders."
    main = f / "exefs" / "main"
    if not main.is_file():
        return False, f"No exefs/main in {f}: choose the folder that holds exefs/ and romfs/."
    with main.open("rb") as m:
        if m.read(4) != b"NSO0":
            return False, f"{main} is not the game's program (an NSO file)."
    if not (f / "romfs").is_dir():
        return False, f"No romfs folder in {f}: the game reads its data from there."
    return True, f"Found exefs/main and romfs/ in {f}."


def ps4_files(folder):
    sys.path.insert(0, str(ROOT / "tools" / "ps4"))
    import zar   # a copy kept as a .zar (tools/ps4/zar.py), as shadPS4 runs it
    if not folder or not (pathlib.Path(folder).is_dir() or zar.is_zar(folder)):
        return False, "Choose the folder holding your PS4 copy's base game and update folders."
    try:
        from ps4pack import game_folders
        found = game_folders([str(folder)])
    except Exception as e:  # a folder the tool cannot read
        return False, f"Could not read {folder}: {e}"
    if not found:
        return False, f"No CPKs folder found in {folder}: choose the folder holding the base game's and the update's folders."
    return True, f"Found {len(found)} game folder{'s' if len(found) != 1 else ''} with CPKs in {folder}."


def files_check(values):
    if values["source"] == "ps4":
        return ps4_files(values["ps4_dir"])
    return switch_files(values["switch_dir"])


def choose_folder(prompt):
    """A native folder chooser on this computer; the chosen path, or ""."""
    try:
        if HOST == "macos":
            script = f'POSIX path of (choose folder with prompt "{prompt}")'
            out = subprocess.run(["osascript", "-e", script], capture_output=True, text=True, timeout=600)
        elif HOST == "windows":
            ps = ("Add-Type -AssemblyName System.Windows.Forms; $d = New-Object System.Windows.Forms.FolderBrowserDialog; "
                  f"$d.Description = '{prompt}'; if ($d.ShowDialog() -eq 'OK') {{ $d.SelectedPath }}")
            out = subprocess.run(["powershell", "-NoProfile", "-STA", "-Command", ps], capture_output=True, text=True, timeout=600)
        elif shutil.which("zenity"):
            out = subprocess.run(["zenity", "--file-selection", "--directory", f"--title={prompt}"],
                                 capture_output=True, text=True, timeout=600)
        else:
            return ""
    except (OSError, subprocess.TimeoutExpired):
        return ""
    return out.stdout.strip().rstrip("/\\") if out.returncode == 0 else ""


# --- 3. decomp -------------------------------------------------------------------------

def decomp():
    found = mp.find_decomp()
    if found:
        return found
    return OWN_DECOMP if (OWN_DECOMP / ".git").exists() else None


def git(*args, cwd=None):
    out = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True)
    return out.stdout.strip() if out.returncode == 0 else ""


def decomp_info():
    d = decomp()
    if not d:
        return None
    return {"path": str(d), "own": d.resolve() == OWN_DECOMP.resolve(),
            "commit": git("log", "-1", "--format=%h %cs %s", cwd=d)}


def get_decomp():
    d = decomp()
    if d:
        mp.say(f"Using the decomp in {d}.")
        return True
    mp.say(f"Downloading the decomp ({DECOMP_URL}, branch {DECOMP_BRANCH}) into {OWN_DECOMP.relative_to(ROOT)}.")
    OWN_DECOMP.parent.mkdir(parents=True, exist_ok=True)
    return mp.run(["git", "clone", "--depth", "1", "--branch", DECOMP_BRANCH, DECOMP_URL, OWN_DECOMP])


def update_decomp():
    """Updates the decomp this page downloaded. A checkout of the player's own is theirs to update."""
    d = decomp()
    if not d or d.resolve() != OWN_DECOMP.resolve():
        mp.say("The decomp in use is your own checkout: update it with git yourself.")
        return False
    before = git("rev-parse", "HEAD", cwd=d)
    if not mp.run(["git", "-C", d, "pull", "--ff-only"]):
        return False
    if git("rev-parse", "HEAD", cwd=d) != before:
        mp.say("The decomp changed: Set up makes its game data again and rebuilds the game.")
    else:
        mp.say("The decomp is already up to date.")
    return True


# --- 4. game data (Switch) -------------------------------------------------------------

def data_marker(d):
    return d / "src" / "X" / "Common" / "generated-game-data" / ".installer"


def data_ready():
    d = decomp()
    if not d:
        return False
    generated = d / "src" / "X" / "Common" / "generated-game-data"
    protobuf = d / "src" / "X" / "Common" / "Protobuf"
    made = ((d / "data" / "2.7.7" / "main.elf").exists() and len(list(generated.glob("*.inc"))) >= 16
            and any(protobuf.glob("*.pb.cc")))
    if not made:
        return False
    # The decomp this page downloaded is made again after each update: the marker names the
    # commit its data was made from. A checkout of the player's own is theirs to keep current.
    if d.resolve() == OWN_DECOMP.resolve():
        marker = data_marker(d)
        return marker.exists() and marker.read_text().strip() == git("rev-parse", "HEAD", cwd=d)
    return True


def make_data(values):
    d = decomp()
    game_dir = values["switch_dir"]
    mp.say("Generating the decomp's game data from your 2.7.7 program (a few minutes).")
    command = [sys.executable, "tools/bootstrap_game_data.py", "--only", "2.7.7", game_dir]
    objdump = pathlib.Path("/opt/homebrew/opt/llvm/bin/llvm-objdump")
    if not shutil.which("llvm-objdump") and objdump.exists():
        command += ["--objdump", objdump]
    if not mp.run(command, cwd=d):
        mp.say("The game data could not be made from your files: the messages above say why. "
               "Check that the folder holds the 2.7.7 update's program (C2.7.7.92380).")
        return False
    protoc = d / "build" / "game-tools" / mp.PROTOC
    if not protoc.exists():
        mp.say("Building protoc 2.6.0 from Google's published release (once; a few minutes).")
        script = ("import sys, pathlib; sys.path.insert(0, 'tools'); from game_protoc import build_protoc; "
                  "print(build_protoc(pathlib.Path('build')))")
        if not mp.run([sys.executable, "-c", script], cwd=d):
            return False
    mp.say("Generating the game's protobuf bindings.")
    if not mp.run([sys.executable, "tools/bootstrap_protobuf.py", "--protoc", protoc], cwd=d):
        return False
    data_marker(d).write_text(git("rev-parse", "HEAD", cwd=d) + "\n")
    return True


# --- 5. build --------------------------------------------------------------------------

def build_dir(values):
    return mp.PS4_BUILD if values["source"] == "ps4" else mp.build_dir_for("2.7.7")


def exe(values):
    return build_dir(values) / mp.EXE


def build_switch(values):
    d = build_dir(values)
    configure = ["cmake", "-B", d] if mp.cache_text(d) else (
        ["cmake", "--preset", d.name] if d.name in ("macos", "windows", "linux") else
        ["cmake", "-B", d, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo"])
    configure += [f"-DD3_DECOMP_DIR={decomp()}", f"-DD3_GAME_DIR={values['switch_dir']}"]
    # The 2.6.2 cartridge's debug file only gives data sizes; without one the build works them out.
    hints = mp.cache_value(d, "D3_SIZE_HINTS") or str(ROOT / "game" / "romfs" / "DiabloIIINX64r.nss")
    if not pathlib.Path(hints).exists():
        configure.append("-DD3_SIZE_HINTS=")
    mp.say("Building the game (the first build takes a while).")
    return mp.run(configure) and mp.run(["cmake", "--build", d])


def build_ps4(values):
    """Every step of docs/PS4-ONLY.md, as the Mods page did it (tools/mods.py)."""
    mp.build("ps4", {"D3_PS4_DIR": values["ps4_dir"]})
    with lock:
        return state.get("result") == "ok"


# --- 6. graphics -----------------------------------------------------------------------

def shader_cache(values):
    found = mp.cache_value(build_dir(values), "D3_SHADER_CACHE")
    return pathlib.Path(found) if found else ROOT / "cache" / "shaders-2.7.7"


def shader_counts(values):
    cache = shader_cache(values)
    wanted = ".metal" if HOST == "macos" else ".spv"
    codes = list(cache.glob("*.code")) if cache.is_dir() else []
    done = sum(1 for c in codes if c.with_suffix(wanted).exists())
    waiting = sum(1 for c in codes if not c.with_suffix(wanted).exists() and not c.with_suffix(".failed").exists())
    return done, waiting


def translate(values):
    if values["source"] == "ps4":
        return True
    done, waiting = shader_counts(values)
    if not waiting:
        return True
    mp.say(f"Translating {waiting} new shaders.")
    command = [sys.executable, ROOT / "tools" / "shader_translate.py", "--cache", shader_cache(values)]
    if HOST != "macos":
        command.append("--glsl")
    return mp.run(command)


def all_shaders(values):
    """Every shader program in the copy's shader files, written to the cache and translated
    (tools/switch_shaders.py). Should the copy's files hold none, the game is started hidden
    once, so it meets its first shaders (warm_up)."""
    from switch_shaders import extract
    found, _ = extract(str(pathlib.Path(values["switch_dir"]) / "romfs"), str(shader_cache(values)), mp.say)
    return translate(values) if found else warm_up(values)


def warm_up(values, seconds=50):
    """Runs the game with a window that is never shown, and a throwaway save folder, so it
    meets the shaders of its intro and menus; then translates them."""
    mp.say(f"Starting the game hidden for {seconds} seconds, so it meets its first shaders.")
    env = mp.tool_env()
    WARMUP_SAVE.mkdir(parents=True, exist_ok=True)
    env.update(D3_WINDOW_HIDDEN="1", D3_SAVE_DIR=str(WARMUP_SAVE), D3_NO_SOUND="1", D3_HERO_NAME="Warmup",
               D3_INPUT_SCRIPT="15:A 20:A 25:A 30:A 35:A")
    with open(build_dir(values) / "warmup.log", "w") as log:
        p = subprocess.Popen([str(exe(values))], cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            p.wait(seconds)
        except subprocess.TimeoutExpired:
            p.terminate()
            try:
                p.wait(10)
            except subprocess.TimeoutExpired:
                p.kill()
    return translate(values)


# --- the steps together ----------------------------------------------------------------

def release_steps(values):
    """The page's steps inside a release: its tools, the player's files, and the release's setup."""
    tools_ok = release_python().exists() and release_program().exists()
    tools_text = ("This release brings its own tools (toolchain/)." if tools_ok else
                  "This release is missing its Python or its program: download the release again.")
    if tools_ok and HOST == "macos" and subprocess.run(["xcode-select", "-p"], capture_output=True).returncode != 0:
        tools_ok = False
        tools_text = ("This release brings its own tools, but a Mac also needs Apple's Command Line Tools: "
                      "press Install, and accept the dialog that opens.")
    files_ok, files_msg = files_check(values)
    built = release_game().exists() and (RELEASE_DATA / "built.txt").exists()
    return [
        {"id": "tools", "title": "Tools", "ok": tools_ok, "text": tools_text},
        {"id": "files", "title": "Your game files", "ok": files_ok, "text": files_msg},
        {"id": "build", "title": "Build", "ok": built,
         "text": f"Built in {RELEASE_DATA}." if built else
                 "Not built yet. Set up builds it with this release's own tools: a few minutes from a Switch "
                 "copy; longer from a PS4 copy, whose files are converted first (about 30 GB)."},
    ]


def status():
    values = settings()
    if IN_RELEASE:
        steps = release_steps(values)
        with lock:
            busy, result, step = state["busy"], state.get("result", ""), state.get("step", "")
        return {"settings": values, "steps": steps, "ready": all(s["ok"] for s in steps),
                "busy": busy, "step": step or busy, "result": result,
                "running": game is not None and game.poll() is None, "host": mp.HOST_NAME, "own_decomp": False}
    checks = tools_check(values["source"])
    missing = [c for c in checks if not c[1]]
    files_ok, files_msg = files_check(values)
    info = decomp_info()
    built = exe(values).exists()
    done, waiting = shader_counts(values)
    steps = [
        {"id": "tools", "title": "Tools", "ok": not missing,
         "text": "Everything the build needs is installed." if not missing else
                 "Missing: " + ", ".join(n for n, _, _ in missing) + ". " + tools_hint(missing)},
        {"id": "files", "title": "Your game files", "ok": files_ok, "text": files_msg},
        {"id": "decomp", "title": "The game's source (the decomp)", "ok": info is not None,
         "text": f"{info['path']} ({info['commit']})" if info else
                 "Not downloaded yet. Set up downloads it from GitHub (about 110 MB)."},
    ]
    if values["source"] == "switch":
        steps.append({"id": "data", "title": "Game data", "ok": data_ready(),
                      "text": "Generated from your game files." if data_ready() else
                              "Made once from your game's program, inside the decomp, and kept private there."})
    steps.append({"id": "build", "title": "Build", "ok": built,
                  "text": f"Built: {exe(values).relative_to(ROOT)}." if built else "Not built yet."})
    if values["source"] == "switch":
        steps.append({"id": "graphics", "title": "Graphics", "ok": done > 0 and not waiting,
                      "text": f"{done} shaders translated" + (f", {waiting} waiting." if waiting else ".")
                              + " New ones are translated after each game."})
    with lock:
        busy, result, step = state["busy"], state.get("result", ""), state.get("step", "")
    return {"settings": values, "steps": steps, "ready": all(s["ok"] for s in steps),
            "busy": busy, "step": step or busy, "result": result, "running": game is not None and game.poll() is None,
            "host": mp.HOST_NAME, "own_decomp": bool(info and info["own"])}


def release_set_up(values, only):
    """Inside a release: the release's own setup step, with the release's Python and tools."""
    if only in (None, "tools"):
        if HOST == "macos" and subprocess.run(["xcode-select", "-p"], capture_output=True).returncode != 0:
            mp.say("Opening Apple's installer for the command line tools; press Check again when it has finished.")
            subprocess.run(["xcode-select", "--install"])
            return False
        if not release_python().exists():
            mp.say("This release is missing toolchain/python: download the release again.")
            return False
        if only == "tools":
            mp.say("This release brings its own tools.")
            return True
    ok, msg = files_check(values)
    if not ok:
        mp.say(msg)
        return False
    folder = values["ps4_dir"] if values["source"] == "ps4" else values["switch_dir"]
    mp.say("Setting the game up with this release's own setup step (the same as NSD3Recomp's --prepare).")
    if not mp.run([release_python(), ROOT / "tools" / "release.py", "--prepare", f"--game={folder}",
                   f"--data={RELEASE_DATA}"], cwd=RELEASE):
        return False
    mp.say("Ready to play.")
    return True


def set_up(only=None):
    """Does each step not done yet, in order (or just `only`). Stops at the first that fails."""
    values = settings()
    if IN_RELEASE:
        try:
            return release_set_up(values, only)
        except Exception:
            for line in traceback.format_exc().splitlines():
                mp.say(line)
            return False
    try:
        def needed(step):
            if only is None or only == step:
                with lock:
                    state["step"] = step
                return True
            return False

        if needed("tools") and not all(c[1] for c in tools_check(values["source"])):
            if not install_tools(values["source"]):
                return False
        if only is None or only in ("data", "build", "graphics"):
            ok, msg = files_check(values)
            if not ok:
                mp.say(msg)
                return False
        if needed("decomp") and not decomp() and not get_decomp():
            return False
        if values["source"] == "switch":
            if needed("data") and (only == "data" or not data_ready()) and not make_data(values):
                return False
            if needed("build") and not build_switch(values):
                return False
            if needed("graphics"):
                if not exe(values).exists():
                    mp.say("Build the game first.")
                    return False
                if not all_shaders(values):
                    return False
        elif needed("build") and not build_ps4(values):
            return False
        if only is None:
            mp.say("Ready to play.")
        return True
    except Exception:
        for line in traceback.format_exc().splitlines():
            mp.say(line)
        return False


def start_job(name, work):
    with lock:
        if state["busy"]:
            return False
        state["busy"], state["result"] = name, ""

    def job():
        ok = False
        try:
            ok = work()
        finally:
            with lock:
                state["busy"], state["step"], state["result"] = "", "", "ok" if ok else "failed"

    threading.Thread(target=job, daemon=True).start()
    return True


def play():
    global game
    values = settings()
    if IN_RELEASE:
        if not release_game().exists():
            return "Set the game up first."
        if game is not None and game.poll() is None:
            return "The game is already running."
        # The release's program sets the game's folders, keeps its log in recompdata/logs and,
        # for a Switch build, translates the shaders met last time first.
        game = subprocess.Popen([str(release_program())], cwd=RELEASE)
        mp.say(f"Game started. Its output is in {RELEASE_DATA / 'logs' / 'd3.log'}. "
               "Mods: in the game, the pause menu's Mods entry (or F8).")
        return ""
    if not exe(values).exists():
        return "Set the game up first."
    if game is not None and game.poll() is None:
        return "The game is already running."
    translate(values)
    log = open(build_dir(values) / "game.log", "w")
    game = subprocess.Popen([str(exe(values))], cwd=ROOT, env=mp.tool_env(), stdout=log, stderr=subprocess.STDOUT)
    mp.say("Game started. Mods: in the game, the pause menu's Mods entry (or F8).")

    def after():
        game.wait()
        log.close()
        mp.say(f"The game closed (exit {game.returncode}).")
        if values["source"] == "switch":
            _, waiting = shader_counts(values)
            if waiting:
                start_job("graphics", lambda: translate(values))
    threading.Thread(target=after, daemon=True).start()
    return ""


# --- the page --------------------------------------------------------------------------

PAGE = r"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Diablo III</title>
<style>
  :root { --bg:#f6f4ef; --card:#fffdf8; --raise:#f0ece3; --ink:#1f1b16; --dim:#6b6257; --line:#ddd6c8; --accent:#9a3412; --onaccent:#fff; --ok:#166534; --bad:#b91c1c; --log:#17140f; --logink:#e9e2d3; }
  @media (prefers-color-scheme: dark) { :root { --bg:#14110d; --card:#1f1b15; --raise:#29241c; --ink:#efe8da; --dim:#a79c8b; --line:#3a3329; --accent:#f59e5b; --onaccent:#1a1208; --ok:#86efac; --bad:#fca5a5; --log:#0b0907; --logink:#d9d1c0; } }
  * { box-sizing:border-box; }
  [hidden] { display:none !important; }
  body { margin:0; background:var(--bg); color:var(--ink); font:15px/1.5 -apple-system, "Segoe UI", "Helvetica Neue", sans-serif; }
  .wrap { max-width:760px; margin:0 auto; padding:32px 20px 56px; }
  h1 { font-size:28px; margin:0; letter-spacing:.01em; }
  .sub { color:var(--dim); margin:4px 0 24px; }
  .hero { background:var(--card); border:1px solid var(--line); border-radius:14px; padding:20px; display:flex; gap:16px; align-items:center; justify-content:space-between; margin-bottom:22px; }
  .hero h2 { margin:0; font-size:19px; }
  .hero p { margin:2px 0 0; color:var(--dim); }
  button { font:inherit; border-radius:9px; border:1px solid var(--line); background:var(--raise); color:var(--ink); padding:7px 14px; cursor:pointer; }
  button:disabled { opacity:.5; cursor:default; }
  button.main { background:var(--accent); border-color:var(--accent); color:var(--onaccent); font-weight:600; padding:10px 22px; font-size:16px; }
  ol { list-style:none; margin:0; padding:0; border:1px solid var(--line); border-radius:14px; background:var(--card); overflow:hidden; }
  li { padding:14px 18px; border-top:1px solid var(--line); display:grid; grid-template-columns:28px 1fr auto; gap:4px 12px; align-items:start; }
  li:first-child { border-top:none; }
  .mark { width:22px; height:22px; border-radius:50%; border:2px solid var(--line); display:grid; place-items:center; font-size:13px; font-weight:700; color:var(--dim); margin-top:1px; }
  .mark.ok { border-color:var(--ok); color:var(--ok); }
  .mark.run { border-color:var(--accent); border-top-color:transparent; animation:spin 1s linear infinite; }
  @keyframes spin { to { transform:rotate(360deg); } }
  .title { font-weight:600; }
  .text { color:var(--dim); grid-column:2; overflow-wrap:anywhere; }
  .acts { grid-row:1 / span 2; grid-column:3; display:flex; gap:6px; }
  .extra { grid-column:2 / span 2; margin-top:6px; }
  .row { display:flex; gap:8px; align-items:center; flex-wrap:wrap; }
  input[type=text] { flex:1; min-width:220px; font:inherit; padding:6px 9px; border-radius:8px; border:1px solid var(--line); background:var(--bg); color:var(--ink); }
  label { display:inline-flex; gap:6px; align-items:center; margin-right:14px; }
  .help { color:var(--dim); font-size:13px; margin-top:6px; }
  .help a { color:var(--accent); }
  details { margin-top:22px; }
  summary { cursor:pointer; color:var(--dim); }
  pre { background:var(--log); color:var(--logink); border-radius:10px; padding:12px; max-height:360px; overflow:auto; font:12px/1.45 ui-monospace, Menlo, monospace; white-space:pre-wrap; }
  .last { font:12px/1.4 ui-monospace, Menlo, monospace; color:var(--dim); margin-top:10px; min-height:1.4em; overflow-wrap:anywhere; }
  .bad { color:var(--bad); }
</style></head><body><div class="wrap">
<h1>Diablo III</h1>
<p class="sub">Set up and play, from your own copy of the game. Everything happens on this computer.</p>

<div class="hero">
  <div><h2 id="head">Checking…</h2><p id="headtext"></p></div>
  <div class="row"><button class="main" id="go" hidden></button></div>
</div>

<ol id="steps"></ol>
<div class="last" id="last"></div>

<details id="logbox"><summary>Details</summary><pre id="log"></pre></details>
</div>
<script>
const T = new URLSearchParams(location.search).get("t");
const q = p => p + (p.includes("?") ? "&" : "?") + "t=" + T;
const post = (p, body) => fetch(q(p), {method:"POST", body:JSON.stringify(body || {})}).then(r => r.json());
let from = 0, last = null, editing = false;

const FILES_HELP = {
  switch: 'Your own Switch copy, updated to 2.7.7 (<code>C2.7.7.92380</code>), extracted into a folder holding <code>exefs/</code> and <code>romfs/</code>. The README\'s <a href="https://github.com/loremipsum1077/NSD3Recomp#getting-the-game-files" target="_blank">Getting the game files</a> says how; nothing from the game is downloaded here.',
  ps4: 'Your own PS4 copy: a folder holding the base game\'s and the update\'s folders (each with <code>CPKs/</code>), updated to 2.7.7. The first build converts it (about 30 GB). See <a href="https://github.com/loremipsum1077/NSD3Recomp/blob/dev/docs/PS4-ONLY.md" target="_blank">PS4-ONLY.md</a>.'
};

function filesExtra(s) {
  const v = s.settings, dir = v.source === "ps4" ? v.ps4_dir : v.switch_dir;
  return `<div class="row" style="margin-bottom:6px">
      <label><input type="radio" name="src" value="switch" ${v.source === "switch" ? "checked" : ""}> Switch files</label>
      <label><input type="radio" name="src" value="ps4" ${v.source === "ps4" ? "checked" : ""}> PS4 files</label></div>
    <div class="row"><input type="text" id="dir" value="${dir.replace(/"/g, "&quot;")}" spellcheck="false">
      <button id="choose">Choose…</button></div>
    <div class="help">${FILES_HELP[v.source]}</div>`;
}

function render(s) {
  const busy = s.busy;
  document.getElementById("head").textContent = s.running ? "Playing" : busy ? "Working…" : s.ready ? "Ready to play" : "Set up";
  document.getElementById("headtext").textContent = s.running ? "The game is running. Mods are in the game: the pause menu's Mods entry, or F8."
    : busy ? "This page shows each step as it goes; you can leave it open."
    : s.ready ? "Mods are chosen in the game: the pause menu's Mods entry, or F8."
    : "The steps below get the game built from your files. Set up does each one not done yet.";
  const go = document.getElementById("go");
  go.hidden = false;
  go.disabled = !!busy || s.running;
  go.textContent = s.ready ? "Play" : "Set up everything";
  go.onclick = () => s.ready ? post("/play").then(r => r.error && alert(r.error)) : post("/run", {step: "all"});

  if (editing) return;   // keep the folder field as it is being typed in
  const ol = document.getElementById("steps");
  ol.innerHTML = "";
  s.steps.forEach((st, i) => {
    const li = document.createElement("li");
    const running = busy && s.step === st.id;
    const mark = st.ok ? `<div class="mark ok">✓</div>` : running ? `<div class="mark run"></div>` : `<div class="mark">${i + 1}</div>`;
    let acts = "";
    if (st.id === "tools") acts = `<button data-run="tools">${st.ok ? "Check again" : "Install"}</button>`;
    if (st.id === "decomp" && s.own_decomp) acts = `<button data-update>Update</button>`;
    if (st.id === "data" && st.ok) acts = `<button data-run="data">Make again</button>`;
    if (st.id === "build" && st.ok) acts = `<button data-run="build">Rebuild</button>`;
    if (st.id === "graphics" && s.steps.find(x => x.id === "build").ok) acts = `<button data-run="graphics">Translate</button>`;
    li.innerHTML = `${mark}<div class="title">${st.title}</div><div class="acts">${acts}</div>
      <div class="text">${st.text.replace(/&/g, "&amp;").replace(/</g, "&lt;")}</div>
      ${st.id === "files" ? `<div class="extra">${filesExtra(s)}</div>` : ""}`;
    ol.appendChild(li);
  });
  ol.querySelectorAll("button").forEach(b => b.disabled = !!busy);
  ol.querySelectorAll("[data-run]").forEach(b => b.onclick = () => post("/run", {step: b.dataset.run}));
  ol.querySelectorAll("[data-update]").forEach(b => b.onclick = () => post("/update"));
  ol.querySelectorAll("input[name=src]").forEach(r => r.onchange = () => post("/settings", {source: r.value}).then(tick));
  const dir = document.getElementById("dir");
  if (dir) {
    dir.onfocus = () => editing = true;
    dir.onblur = () => { editing = false; const key = s.settings.source === "ps4" ? "ps4_dir" : "switch_dir";
                         post("/settings", {[key]: dir.value.trim()}).then(tick); };
    dir.onkeydown = e => { if (e.key === "Enter") dir.blur(); };
    document.getElementById("choose").onclick = () => post("/choose", {}).then(tick);
  }
}

async function tick() {
  try {
    const s = await (await fetch(q("/status?from=" + from))).json();
    const log = document.getElementById("log");
    if (s.lines.length) {
      const stick = log.scrollTop + log.clientHeight >= log.scrollHeight - 8;
      log.textContent += s.lines.join("\n") + "\n";
      from += s.lines.length;
      if (stick) log.scrollTop = log.scrollHeight;
      document.getElementById("last").textContent = s.lines[s.lines.length - 1];
    }
    if (s.result === "failed" && !s.busy) {
      document.getElementById("last").className = "last bad";
      document.getElementById("logbox").open = true;
    } else document.getElementById("last").className = "last";
    const key = JSON.stringify([s.steps, s.busy, s.step, s.running, s.ready, s.settings]);
    if (key !== last) { last = key; render(s); }
  } catch (e) {
    document.getElementById("head").textContent = "This page's program has stopped";
    document.getElementById("headtext").textContent = "Start it again (Diablo III.command, Diablo III.bat or diablo3.sh).";
  }
}
tick();
setInterval(tick, 1000);
</script></body></html>
"""


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, body, kind="application/json", code=200):
        data = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def allowed(self):
        host = self.headers.get("Host", "")
        return re.search(r"[?&]t=" + re.escape(mp.TOKEN) + r"(&|$)", self.path) and host.split(":")[0] in ("127.0.0.1", "localhost")

    def do_GET(self):
        if not self.allowed():
            return self.send({"error": "not allowed"}, code=403)
        if self.path.startswith("/status"):
            start = int((re.search(r"from=(\d+)", self.path) or [0, 0])[1])
            with lock:
                state["last_seen"], state["seen"] = time.time(), True
                lines = state["log"][start:]
            body = status()
            body["lines"] = lines
            return self.send(body)
        return self.send(PAGE.encode(), "text/html; charset=utf-8")

    def do_POST(self):
        if not self.allowed():
            return self.send({"error": "not allowed"}, code=403)
        length = int(self.headers.get("Content-Length") or 0)
        try:
            asked = json.loads(self.rfile.read(length) or b"{}") if length else {}
        except ValueError:
            asked = {}
        values = settings()
        if self.path.startswith("/settings"):
            if asked.get("source") in ("switch", "ps4"):
                values["source"] = asked["source"]
            for key in ("switch_dir", "ps4_dir"):
                if isinstance(asked.get(key), str) and "\n" not in asked[key]:
                    values[key] = os.path.expanduser(asked[key].strip())
            save_settings(values)
            return self.send({})
        if self.path.startswith("/choose"):
            key = "ps4_dir" if values["source"] == "ps4" else "switch_dir"
            prompt = ("Choose the folder holding your PS4 copy's game folders" if key == "ps4_dir"
                      else "Choose the folder holding your game's exefs and romfs folders")
            chosen = choose_folder(prompt)
            if chosen:
                values[key] = chosen
                save_settings(values)
            return self.send({"path": chosen})
        if self.path.startswith("/run"):
            step = asked.get("step")
            if step not in ("all", "tools", "decomp", "data", "build", "graphics"):
                return self.send({"error": "unknown step"}, code=400)
            ok = start_job(step, lambda: set_up(None if step == "all" else step))
            return self.send({} if ok else {"error": "busy"})
        if self.path.startswith("/update"):
            ok = start_job("decomp", update_decomp)
            return self.send({} if ok else {"error": "busy"})
        if self.path.startswith("/play"):
            error = play()
            return self.send({"error": error} if error else {})
        return self.send({"error": "unknown"}, code=404)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=0, help="port to serve on (default: any free one)")
    ap.add_argument("--no-open", action="store_true", help="do not open the browser")
    args = ap.parse_args()
    use_venv()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    url = f"http://127.0.0.1:{server.server_address[1]}/?t={mp.TOKEN}"
    print(f"Diablo III set up and play page: {url}\nClose the page (or press Ctrl-C here) to stop.", flush=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    if not args.no_open:
        webbrowser.open(url)
    try:
        while True:
            time.sleep(1)
            with lock:
                gone = (state["seen"] and not state["busy"] and time.time() - state["last_seen"] > 20
                        and not (game is not None and game.poll() is None))
            if gone:
                print("The page was closed; stopping.")
                break
    except KeyboardInterrupt:
        pass
    server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
