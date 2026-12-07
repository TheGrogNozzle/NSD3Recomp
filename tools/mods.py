#!/usr/bin/env python3
"""A small local page for choosing mods, building, and starting the game.

    python3 tools/mods.py            (or double-click Mods.command on macOS, Mods.bat on Windows)

It serves one page on this computer only (127.0.0.1) and opens it in the browser.
The mods are listed in config/mods.json; each is a CMake option of this project
(see cmake/DecompSources.cmake). Ticking a box and pressing Build runs the same two
commands you would type: `cmake -B <build directory> -D<option>=<value> ...` (or
`cmake --preset <macos|windows|linux> ...` for a build directory not configured yet) and
`cmake --build <build directory>`. The page stops this program when it is closed.

The page builds one of two game versions:

  2.7.7  this checkout (the dev branch), for the computer the page runs on: in
         build/macos (or build/macos-277 when build/macos was configured for something
         else), build/windows or build/linux. On Windows the toolchain in
         build/win-tools/ is used when present (see the README), and the game's new
         shaders are translated to SPIR-V after each build and before each start.
  2.6.2  the 2.6.2 branch of this repository and of the decomp (macOS only). The first
         build sets them up as git worktrees under build/2.6.2/ and generates the decomp's
         game data there from your 2.6.2 dump in game/; later builds reuse them. It
         offers the mods that branch has, which are fewer.
  ps4    2.7.7 from your copy of the PS4 release alone, with no Switch files
         (docs/PS4-ONLY.md), in build/ps4only. The first build does every step of that
         guide (see set_up_ps4 and finish_ps4): a decomp worktree in build/ps4only-decomp
         with its game data generated from the PS4's, the shader translator, the converted
         pack (about 30 GB, in game/ps4only/pack unless chosen otherwise) and the shaders'
         translations; later builds reuse what is done.

--version picks the one selected at start (2.7.7 by default).

A "Secret worlds" tab starts the game in a world nothing in it leads to (any build with
dev.cpp's D3_LOAD_WORLD: Loose Files, Dev Tools, BlizzCon or a start world set).
With the Loose Files mod built, a "1.0 arenas" tab runs tools/port10/port10.py: it sets up
from the 1.0 discs in build/D3C1.0, ports arenas into the save folder's loose/ folder and
starts the game in one.
"""
import argparse
import importlib.util
import json
import os
import pathlib
import re
import secrets
import shutil
import subprocess
import sys
import threading
import time
import traceback
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = pathlib.Path(__file__).resolve().parent.parent
OLD = ROOT / "build" / "2.6.2"          # the 2.6.2 worktrees
OLD_SOURCE = OLD / "NSD3Recomp"
OLD_DECOMP = OLD / "NSDiablo3Decomp"
OLD_GAME = ROOT / "game"                 # the 2.6.2 dump (2.7.7's is game/2.7.7)
# The PS4-only build (docs/PS4-ONLY.md): its build directory, its decomp worktree, and the
# files made from the PS4 copy (all ignored by git).
PS4_BUILD = ROOT / "build" / "ps4only"
PS4_DECOMP = ROOT / "build" / "ps4only-decomp"
# The decomp's cached protoc 2.6.0 (its tools/game_protoc.py), under build/game-tools.
PROTOC = "protoc-2.6.0.exe" if os.name == "nt" else "protoc-2.6.0"
PS4_WORK = ROOT / "game" / "ps4only"
PS4_DEFAULT_COPY = ROOT / "game" / "ps4"
PS4_DEFAULT_PACK = PS4_WORK / "pack"
PS4_SAVE = ROOT / "save" / "ps4only"
PS4SHADER = ROOT / "tools" / "ps4shader"
PS4SHADER_BUILD = ROOT / "build" / "ps4shader"
# shadPS4's shader recompiler and SPIRV-Cross, at the versions the translator was tested with.
PS4SHADER_SOURCES = [
    ("shadPS4", "https://github.com/shadps4-emu/shadPS4", "8317cf44e0ac0a8f2bcde36f369ede568a1bc5a1",
     ["externals/sirit", "externals/fmt", "externals/ext-boost", "externals/magic_enum", "externals/half",
      "externals/robin-map", "externals/xbyak"]),
    ("SPIRV-Cross", "https://github.com/KhronosGroup/SPIRV-Cross", "8c854b7768200b55b4e78899c316cde37f598e96", []),
]
# The computer this runs on, which decides the build directory, preset and renderer.
HOST = "windows" if os.name == "nt" else "macos" if sys.platform == "darwin" else "linux"
HOST_NAME = {"windows": "Windows", "macos": "macOS", "linux": "Linux"}[HOST]
VERSIONS = {"2.7.7": f"Diablo III 2.7.7 ({HOST_NAME})", "ps4": f"Diablo III 2.7.7 from PS4 files only ({HOST_NAME})",
            "2.6.2": "Diablo III 2.6.2 (macOS, older, fewer mods)"}
# Versions this computer can build: the 2.6.2 branch has only the macOS renderer.
AVAILABLE = {"2.7.7", "ps4"} | ({"2.6.2"} if HOST == "macos" else set())
# Versions built from this checkout (2.7.7's code), which have every tab.
CURRENT = ("2.7.7", "ps4")
EXE = "d3.exe" if HOST == "windows" else "d3"
WIN_TOOLS = ROOT / "build" / "win-tools"
TOKEN = secrets.token_urlsafe(16)

lock = threading.Lock()
state = {"log": [], "building": False, "result": "", "last_seen": time.time(), "seen": False, "version": "2.7.7"}
game = None


def cache_text(build_dir):
    cache = build_dir / "CMakeCache.txt"
    return cache.read_text(errors="replace") if cache.exists() else ""


def cache_value(build_dir, name):
    found = re.search(rf"^{re.escape(name)}:[A-Z]+=(.*)$", cache_text(build_dir), re.M)
    return found.group(1) if found else ""


def is_277(build_dir):
    """A build directory configured from the dev branch: it reads 2.7.7's symbols."""
    return cache_value(build_dir, "D3_SYMBOLS_CSV").rstrip("/").endswith("2.7.7")


def build_dir_for(version):
    if version == "2.6.2":
        return OLD_SOURCE / "build" / "macos"
    if version == "ps4":
        return PS4_BUILD
    if HOST != "macos":
        return ROOT / "build" / HOST
    candidates = [ROOT / "build" / "macos", ROOT / "build" / "macos-277"]
    for d in candidates:
        if is_277(d):
            return d
    # Nothing configured for 2.7.7 yet: the preset's directory, unless it already holds
    # a build of something else (an older checkout's 2.6.2 build, say).
    return candidates[0] if not cache_text(candidates[0]) else candidates[1]


def current_version():
    with lock:
        return state["version"]


def current_build():
    return build_dir_for(current_version())


def mods(version=None):
    version = version or current_version()
    if version == "2.6.2":
        if (OLD_SOURCE / "config" / "mods.json").exists():
            return json.loads((OLD_SOURCE / "config" / "mods.json").read_text())
        # Not set up yet: the branch's own list.
        for ref in ("2.6.2", "origin/2.6.2"):
            try:
                return json.loads(subprocess.run(["git", "show", f"{ref}:config/mods.json"], cwd=ROOT,
                                                 capture_output=True, text=True, check=True).stdout)
            except (subprocess.CalledProcessError, ValueError, OSError):
                pass
        return []
    listed = json.loads((ROOT / "config" / "mods.json").read_text())
    if version == "ps4":
        return ps4_mods(listed)
    return listed


def versions():
    result = []
    for vid, label in VERSIONS.items():
        d = build_dir_for(vid)
        if vid not in AVAILABLE:
            note = f"Builds on macOS only, not on {HOST_NAME}."
        elif vid == "2.6.2" and not OLD_SOURCE.exists():
            note = "The first build sets up the 2.6.2 branches in build/2.6.2."
        elif vid == "ps4" and not (d / EXE).exists():
            note = ("Builds in build/ps4only from your PS4 copy alone. The first build converts it: "
                    "about 30 GB and an hour or more; see docs/PS4-ONLY.md.")
        else:
            note = f"Builds in {d.relative_to(ROOT)}."
        result.append({"id": vid, "label": label, "note": note, "available": vid in AVAILABLE})
    return result


def game_path():
    return current_build() / EXE


def save_dir():
    found = cache_value(current_build(), "D3_SAVE_DIR")
    return pathlib.Path(found) if found else ROOT / "save"


def cheats_dir():
    return save_dir() / "cheats"


def theme_dir():
    return save_dir() / "theme"


# The 1.0 arenas tab (tools/port10/port10.py).
PORT10 = ROOT / "tools" / "port10" / "port10.py"
PORT10_WORK = ROOT / "build" / "port10"
DISC = ROOT / "build" / "D3C1.0"
sys.path.insert(0, str(PORT10.parent))
try:
    from port10 import ARENAS
except ImportError:
    ARENAS = {}


# The secret worlds tab: worlds 2.7.7 ships that nothing in the game leads to (or, for the
# first two, only an entrance that never stays), started with D3_LOAD_WORLD (src/mods/dev.cpp)
# like tools/showcase/secrets.sh. They are the game's own files, so nothing needs porting.
SECRET_WORLDS = [
    ("a1dun_crypt_dev_hell", "Development Hell",
     "The developers' crypt under the Act 1 graveyard; its Unburied carry the developers' names, Jay Wilson among them."),
    ("a1trDun_Cave_QA_Well", "The Quality Well", "A small Act 1 cave, named for QA."),
    ("X1_POF_DungeonLayout_Level_01", "Pages of Fate, level 1", "Reaper of Souls' cut Pages of Fate dungeon."),
    ("X1_POF_DungeonLayout_Level_02", "Pages of Fate, level 2", "Its second level."),
    ("X1_POF_DungeonBoss_01", "Pages of Fate, the boss arena", "The Skeletal Throne, where one of the cut bosses waited."),
    ("X1_LR_HubWorld", "The rift hub", "A hub world for the rifts that the game never uses."),
    ("X1_LR_Tileset_Monster_Prototypes", "Rift monster prototypes", "A rift test tileset."),
    ("x1_fortress_TEMP_MalthaelArena", "Malthael's temporary arena", "A temporary arena for the Malthael fight, left in the files."),
    ("X1_TEST_ChallengeTestWorld", "Challenge test world", "An empty test plane."),
]
SECRET_NAMES = {n for n, _, _ in SECRET_WORLDS}


def arenas_status():
    ported = set()
    try:
        for line in (save_dir() / "loose" / "index.txt").read_text().splitlines():
            parts = line.split(None, 2)
            if len(parts) == 3 and parts[0] == "48":
                ported.add(parts[2].lower())
    except OSError:
        pass
    ready = all((PORT10_WORK / n).exists() for n in ("types10.json", "types277.json", "toc.json"))
    return {"disc": DISC.is_dir(), "ready": ready, "porting": state.get("porting", False),
            "arenas": [{"name": n, "ported": n.lower() in ported} for n in ARENAS]}


def port10(arguments):
    try:
        ok = run([sys.executable, PORT10] + arguments)
        say("Done." if ok else "port10 stopped; see above.")
    finally:
        with lock:
            state["porting"] = False


def read_json(path, fallback):
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return fallback


def theme_built(values):
    events = values.get("D3_MOD_EVENTS", "")
    return bool(values.get("D3_MOD_THEME")) or "DoubleBloodShards" in events or "DoubleRiftKeystones" in events


# The picture filters (src/mods/filters.cpp reads <save>/filters.txt, "name value" a line).
FILTER_LOOKS = ["none", "vivid", "gritty", "noir", "sepia", "warm", "cold", "bleach"]
FILTER_SLIDERS = ["strength", "vignette", "grain", "fringe", "crt", "tiltshift", "ao", "fog", "outline"]
FILTER_PIXEL = [0, 2, 3, 4, 6, 8]


def read_filters():
    values = {"look": "none", "strength": 1.0, "pixel": 0, "retro": 0, "upscale": 0}
    values.update({k: 0.0 for k in FILTER_SLIDERS if k != "strength"})
    try:
        for line in (save_dir() / "filters.txt").read_text().splitlines():
            parts = line.split()
            if len(parts) == 2 and parts[0] in values:
                values[parts[0]] = parts[1] if parts[0] == "look" else float(parts[1])
    except (OSError, ValueError):
        pass
    return values


def write_filters(asked):
    lines = []
    look = str(asked.get("look", "none"))
    if look in FILTER_LOOKS and look != "none":
        lines.append(f"look {look}")
    for k in FILTER_SLIDERS:
        try:
            v = min(1.0, max(0.0, float(asked.get(k, 1.0 if k == "strength" else 0.0))))
        except (TypeError, ValueError):
            continue
        if v != (1.0 if k == "strength" else 0.0):
            lines.append(f"{k} {v:.2f}")
    try:
        pixel = int(asked.get("pixel", 0))
    except (TypeError, ValueError):
        pixel = 0
    if pixel in FILTER_PIXEL and pixel:
        lines.append(f"pixel {pixel}")
    for k in ("retro", "upscale"):
        if asked.get(k):
            lines.append(f"{k} 1")
    folder = save_dir()
    folder.mkdir(parents=True, exist_ok=True)
    temporary = folder / "filters.txt.tmp"
    temporary.write_text("".join(l + "\n" for l in lines))
    temporary.replace(folder / "filters.txt")


# A season theme request (src/mods/theme.cpp reads the same): a season, off or default.
THEME = re.compile(r"^(1[4-9]|2[0-9]|3[0-7]|off|default)$")


def cheats_status():
    try:
        return json.loads((cheats_dir() / "status.json").read_text())
    except (OSError, ValueError):
        return None


# What the page may ask the game to do (src/mods/cheats.cpp reads the same lines).
CHEAT = re.compile(r"^(level ([1-9]|[1-6][0-9]|70)|paragon [1-9][0-9]{0,3}|item [A-Za-z0-9_\-]{1,127}( ([1-9]|[1-4][0-9]|50))?|gold [1-9][0-9]{0,10}|cube|armory list|rifts ([1-9]|[1-9][0-9]|1[0-4][0-9]|150)|cache [1-5]( ([1-9]|1[0-9]|20))?|spawn [A-Za-z0-9_\-]{1,127}( (normal|champion|rare|boss))?)$")


# Game rules: the game type's own switches (GameParamFlags) and two server switches, which
# src/mods/cheats.cpp reads from rules.txt in the cheats folder while the game runs. Each is
# (name, title, what it does, on in a normal game). Left out: saving heroes, forcing new
# heroes and how actors reach the client (they lose or break saves), and the PvP-only ones.
RULES = [
    ("REVEAL_MINIMAP", "Reveal the minimap", "The whole minimap is drawn, explored or not.", False),
    ("SHOW_MONSTER_HP_BARS", "Monster health bars", "A health bar over every monster, as in the PvP arenas.", False),
    ("IGNORE_DURABILITY_LOSS", "No durability loss", "Gear never wears down.", False),
    ("GRANT_GOLD_UPON_KILL", "Gold for every kill", "Each kill also pays gold straight to you, as in the old team deathmatch.", False),
    ("RESTOCK_SHOPS_UPON_TALK", "Vendors restock on talk", "A vendor's stock is rolled again every time you talk to them.", False),
    ("KEEP_ALL_SCENES_ACTIVE", "Keep the whole map running", "Every loaded area keeps simulating, not only the ones near you. Heavier; takes effect as areas load.", False),
    ("RESURRECTION_DELAY", "Respawn timer", "Dying starts the PvP respawn countdown instead of the usual checkpoint rules.", False),
    ("NO_EXPERIENCE", "No experience", "Kills and quests give no experience.", False),
    ("LIMIT_WEAPON_EFFECTS", "Fewer weapon effects", "Weapons draw fewer of their glow and trail effects.", False),
    ("NO_AREA_DAMAGE", "No Area Damage", "The Area Damage stat does nothing (a server switch).", False),
    ("HERO_NO_DAMAGE", "Hero takes no damage", "Monsters still attack, but your life never drops (a cheat of ours).", False),
    ("NO_DOT_AREA_DAMAGE", "No Area Damage from damage over time", "Damage over time no longer sets off Area Damage (a server switch).", False),
    ("ALLOW_TOWN_PORTALS", "Town portals", "Off: Town Portal cannot be used.", True),
    ("QUEST_UI", "Quest journal", "Off: the quest journal cannot be opened.", True),
    ("CREATE_HEADSTONES_UPON_PLAYER_DEATH", "Headstones", "A headstone marks where a hero died.", True),
    ("APPLY_RESURRECTION_BUFFS", "Resurrection buffs", "Coming back to life gives the usual short protective buffs.", True),
    ("RESET_LIFE_STATS_UPON_LEVEL_UP", "Full health on level up", "Levelling up refills life and resource.", True),
    ("ADJUST_EXP_WITH_RELATIVE_LEVEL", "Experience by level difference", "Off: monsters far below or above your level give full experience.", True),
]
RULE_NAMES = {r[0] for r in RULES}


# The Armory tab. The page keeps its loadout designs in armory/designs.json in the cheats
# folder: for each class (PlayerClass 0-6) five loadouts, as the in-game armory has. "Send"
# writes one as armory/<slot>.txt and asks the game for "armory <slot> [equip]", which
# src/mods/armory.inc reads. Everything is checked here before it reaches the game.
GAME_NAME = re.compile(r"^[A-Za-z0-9_\-]{1,127}$")
QUALITIES = ("normal", "ancient", "primal")


def armory_dir():
    return cheats_dir() / "armory"


def clean_name(value):
    """A game name (an item or a power) or ""."""
    value = str(value or "")
    return value if GAME_NAME.match(value) else ""


def clean_int(value, low, high, fallback):
    try:
        return max(low, min(high, int(value)))
    except (TypeError, ValueError):
        return fallback


def clean_loadout(asked):
    """A loadout as the page sends it, with anything the game would not take dropped."""
    asked = asked if isinstance(asked, dict) else {}
    title = "".join(c for c in str(asked.get("name", "")) if c.isprintable()).strip()
    while len(title.encode("utf-8")) > 52:        # LoadoutSavedData::usName is 53 bytes
        title = title[:-1]
    slots = {}
    for key, slot in (asked.get("slots") or {}).items() if isinstance(asked.get("slots"), dict) else []:
        number = clean_int(key, 0, 99, 0)
        if 1 <= number <= 13 and isinstance(slot, dict) and clean_name(slot.get("item")):
            gems = [clean_name(g) for g in (slot.get("gems") or [])[:3] if isinstance(slot.get("gems"), list)]
            slots[str(number)] = {"item": clean_name(slot.get("item")), "gems": [g for g in gems if g]}
    skills = asked.get("skills") if isinstance(asked.get("skills"), list) else []
    skills = [[clean_name(k[0]), clean_int(k[1], -1, 4, -1)] if isinstance(k, list) and len(k) == 2 else ["", -1]
              for k in (skills + [["", -1]] * 6)[:6]]
    four = lambda key: [clean_name(v) for v in ((asked.get(key) if isinstance(asked.get(key), list) else []) + [""] * 4)[:4]]
    quality = asked.get("quality") if asked.get("quality") in QUALITIES else "ancient"
    return {"name": title, "icon": clean_int(asked.get("icon"), 0, 99, 0), "quality": quality,
            "gemrank": clean_int(asked.get("gemrank"), 0, 150, 100), "slots": slots,
            "potion": clean_name(asked.get("potion")), "skills": skills, "passives": four("passives"), "cube": four("cube")}


def armory_text(loadout, player_class):
    lines = [f"class {player_class}", f"name {loadout['name']}", f"icon {loadout['icon']}",
             f"quality {loadout['quality']}", f"gemrank {loadout['gemrank']}"]
    lines += [f"slot {n} {' '.join([s['item']] + s['gems'])}" for n, s in sorted(loadout["slots"].items(), key=lambda x: int(x[0]))]
    if loadout["potion"]:
        lines.append(f"potion {loadout['potion']}")
    lines += [f"skill {i} {power} {rune}" for i, (power, rune) in enumerate(loadout["skills"]) if power]
    lines += [f"passive {i} {power}" for i, power in enumerate(loadout["passives"]) if power]
    lines += [f"cube {i} {item}" for i, item in enumerate(loadout["cube"]) if item]
    return "\n".join(lines) + "\n"


def read_designs():
    designs = read_json(armory_dir() / "designs.json", {})
    if not isinstance(designs, dict):
        designs = {}
    return {str(c): [clean_loadout(l) for l in ((designs.get(str(c)) or []) + [{}] * 5)[:5]] for c in range(7)}


def read_rules():
    found = {}
    try:
        for line in (cheats_dir() / "rules.txt").read_text().splitlines():
            parts = line.split()
            if len(parts) == 2 and parts[0] in RULE_NAMES and parts[1] in ("on", "off"):
                found[parts[0]] = parts[1]
    except OSError:
        pass
    return found


def current_values():
    """What the build directory is configured with now."""
    build_dir = current_build()
    return {m["id"]: cache_value(build_dir, m["id"]) for m in mods()}


def say(line):
    with lock:
        state["log"].append(line.rstrip("\n"))


def tool_env():
    """The environment for builds. On Windows, the toolchain downloaded into
    build/win-tools (llvm-mingw, CMake and Ninja, glslang, SDL2) goes first on PATH,
    as build/win-tools/env.ps1 does; a toolchain already on PATH works too. The user's and
    the system's PATH are read afresh, so a tool installed while this page runs (ffmpeg with
    winget, say) is found without restarting it."""
    env = dict(os.environ)
    if HOST == "windows":
        import winreg
        fresh = []
        for root, key in ((winreg.HKEY_LOCAL_MACHINE, r"SYSTEM\CurrentControlSet\Control\Session Manager\Environment"),
                          (winreg.HKEY_CURRENT_USER, "Environment")):
            try:
                with winreg.OpenKey(root, key) as k:
                    fresh += os.path.expandvars(winreg.QueryValueEx(k, "Path")[0]).split(os.pathsep)
            except OSError:
                pass
        have = {p.lower() for p in env.get("PATH", "").split(os.pathsep)}
        added = [p for p in fresh if p and p.lower() not in have]
        if added:
            env["PATH"] = os.pathsep.join([env.get("PATH", "")] + added)
    if HOST == "windows" and WIN_TOOLS.is_dir():
        paths = [*sorted((WIN_TOOLS / "llvm-mingw").glob("*/bin")), WIN_TOOLS / "venv" / "Scripts", WIN_TOOLS / "glslang" / "bin"]
        env["PATH"] = os.pathsep.join([str(x) for x in paths if x.is_dir()] + [env.get("PATH", "")])
        sdl = sorted((WIN_TOOLS / "sdl2").glob("*/cmake"))
        if sdl and "SDL2_DIR" not in env:
            env["SDL2_DIR"] = str(sdl[-1])
    return env


def run(command, cwd=ROOT, extra_env=None):
    """Run a command, copying its output to the page; True when it succeeded."""
    say("$ " + " ".join(str(c) for c in command))
    env = tool_env()
    env.update(extra_env or {})
    command = [str(c) for c in command]
    # Windows looks programs up on this program's own PATH, not the one handed over.
    command[0] = shutil.which(command[0], path=env.get("PATH")) or command[0]
    p = subprocess.Popen(command, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, errors="replace", env=env)
    for line in p.stdout:
        say(line)
    if p.wait() != 0:
        say(f"Failed (exit {p.returncode}).")
        return False
    return True


def find_decomp():
    """The dev decomp checkout, found the way cmake/Decomp.cmake finds it."""
    for c in (cache_value(build_dir_for("2.7.7"), "D3_DECOMP_DIR"), os.environ.get("D3_DECOMP_DIR", ""),
              ROOT / "extern" / "NSDiablo3Decomp", ROOT.parent / "NSDiablo3Decomp"):
        if c and (pathlib.Path(c) / ".git").exists():
            return pathlib.Path(c)
    return None


def set_up_262():
    """Make build/2.6.2 hold the 2.6.2 branches of both repositories, with the decomp's
    game data generated from the 2.6.2 dump. Each step is skipped once done."""
    if not (OLD_GAME / "exefs" / "main").exists():
        say(f"2.6.2 needs your 2.6.2 dump in {OLD_GAME.relative_to(ROOT)}/ (exefs/ and romfs/); see the README.")
        return False
    OLD.mkdir(parents=True, exist_ok=True)
    if not OLD_SOURCE.exists():
        say("Setting up 2.6.2: this repository's 2.6.2 branch.")
        if not run(["git", "worktree", "add", OLD_SOURCE, "2.6.2"]):
            return False
    if not OLD_DECOMP.exists():
        decomp = find_decomp()
        if decomp is None:
            say("Could not find the NSDiablo3Decomp checkout (next to this one, or D3_DECOMP_DIR).")
            return False
        say(f"Setting up 2.6.2: the decomp's 2.6.2 branch, from {decomp}.")
        if not run(["git", "-C", decomp, "worktree", "add", OLD_DECOMP, "2.6.2"]):
            return False
    if not (OLD_DECOMP / "src" / "X" / "Common" / "generated-game-data").is_dir():
        say("Setting up 2.6.2: generating the decomp's game data from your 2.6.2 dump.")
        command = [sys.executable, "tools/bootstrap_game_data.py", OLD_GAME]
        decomp = find_decomp()
        protoc = decomp / "build" / "game-tools" / PROTOC if decomp else None
        command += ["--protoc", protoc] if protoc and protoc.exists() else ["--build-protoc"]
        objdump = pathlib.Path("/opt/homebrew/opt/llvm/bin/llvm-objdump")
        if not shutil.which("llvm-objdump") and objdump.exists():
            command += ["--objdump", objdump]
        if not run(command, cwd=OLD_DECOMP):
            return False
    return True


def ps4_mods(listed):
    """The mods list for the PS4-only build: the PS4 pack (which adds PS4 art to the Switch's)
    does not apply, the PS4 copy is required, and the converted files' folder can be chosen.
    Loose files is always built in (finish_ps4)."""
    result = [
        {"id": "D3_PS4_DIR", "title": "Your PS4 copy", "group": "PS4 files", "type": "path", "default": "",
         "pattern": r"^[^;\"\n\r]+$",
         "description": "Required. A folder holding the base game's and the update's folders side by side "
                        "(each with its CPKs folder), or one game folder holding CPKs. The update must be the "
                        "one to game version 2.7.7 (PS4 update 1.47), or 1.46 (game 2.7.6). Only the archives are read. "
                        "Off: game/ps4 in this folder."},
        {"id": "D3_SNO_DIR", "title": "Converted files", "group": "PS4 files", "type": "path", "default": "",
         "pattern": r"^[^;\"\n\r]+$",
         "description": "Where the first build puts the files converted from your PS4 copy (about 30 GB): "
                        "an empty folder, or one an earlier build filled. Off: game/ps4only/pack in this folder."},
    ]
    for m in listed:
        if m["id"] in ("D3_PS4_PACK", "D3_PS4_DIR"):
            continue
        if m["id"] == "D3_MOD_LOOSE_FILES":
            m = dict(m, description=m.get("description", "") + " Always built in from PS4 files, which it reads.")
        result.append(m)
    return result


def check_pack(pack):
    """Whether `pack` is a complete PS4-only pack (tools/check_desktop_pack.py)."""
    sys.path.insert(0, str(ROOT / "tools"))
    from check_desktop_pack import has_marker
    return has_marker(pathlib.Path(pack) / "ps4pack.txt")


def set_up_ps4(values):
    """The steps before the first PS4-only build: the game folder linking the PS4 archives
    (tools/ps4/ps4game.py), and a decomp worktree whose game data is generated from the PS4
    copy's (the Switch build's must not be mixed with it). Each is skipped once done. Returns
    the PS4 copy's folders, or None."""
    copy = pathlib.Path(values.get("D3_PS4_DIR") or PS4_DEFAULT_COPY)
    sys.path.insert(0, str(ROOT / "tools" / "ps4"))
    from ps4pack import game_folders
    import zar   # a copy kept as a .zar (tools/ps4/zar.py), as shadPS4 runs it
    folders = game_folders([str(copy)]) if copy.is_dir() or zar.is_zar(copy) else []
    if not folders:
        say(f"Your PS4 copy was not found in {copy}: set Your PS4 copy to the folder holding the base game's "
            "and the update's folders (each with CPKs/), or put them in game/ps4.")
        return None
    PS4_WORK.mkdir(parents=True, exist_ok=True)
    say("PS4 files: the game folder (links to your archives).")
    if not run([sys.executable, ROOT / "tools" / "ps4" / "ps4game.py", "--ps4", copy, "--out", PS4_WORK / "game"]):
        say("The game folder could not be made: see the message above.")
        return None
    decomp = find_decomp()
    if decomp is None:
        say("Could not find the NSDiablo3Decomp checkout (next to this one, or D3_DECOMP_DIR).")
        return None
    # The worktree follows the decomp checkout's commit, so it builds the same code.
    head = subprocess.run(["git", "-C", decomp, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    if not PS4_DECOMP.exists():
        say(f"PS4 files: a decomp worktree for them, from {decomp}.")
        if not run(["git", "-C", decomp, "worktree", "add", "--detach", PS4_DECOMP, head]):
            return None
    else:
        now = subprocess.run(["git", "-C", PS4_DECOMP, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
        if head and now != head and not run(["git", "-C", PS4_DECOMP, "checkout", "--detach", head]):
            return None
    if not (PS4_DECOMP / "src" / "X" / "Common" / "generated-game-data" / ".desktop-v1").exists():
        say("PS4 files: the decomp's game data, from your PS4 copy's metadata.")
        metadata = PS4_WORK / "metadata"
        if metadata.exists():
            shutil.rmtree(metadata)
        staging = [sys.executable, ROOT / "tools" / "stage_desktop_metadata.py"]
        for folder in folders:
            staging += ["--ps4", folder]
        if not run(staging + ["--out", metadata]):
            return None
        protoc = decomp / "build" / "game-tools" / PROTOC
        command = [sys.executable, "tools/bootstrap_game_data.py", "--no-switch", metadata]
        command += ["--protoc", protoc] if protoc.exists() else ["--build-protoc"]
        if not run(command, cwd=PS4_DECOMP):
            return None
    return folders


def ps4_configure(values, pack_ready, pack):
    """The configure command for the PS4-only build: the desktop profile (D3_NO_SWITCH), its
    decomp worktree and game folder, a save folder of its own, and the pack and translated
    shaders once they are made."""
    if cache_text(PS4_BUILD):
        command = ["cmake", "-B", PS4_BUILD]
    else:
        command = ["cmake", "--preset", HOST, "-B", PS4_BUILD]
    command += ["-DD3_NO_SWITCH=ON", "-DD3_SIZE_HINTS=", "-DD3_MOD_LOOSE_FILES=1", f"-DD3_DECOMP_DIR={PS4_DECOMP}",
                f"-DD3_GAME_DIR={PS4_WORK / 'game'}", f"-DD3_SAVE_DIR={PS4_SAVE}",
                f"-DD3_SNO_DIR={pack if pack_ready else ''}",
                f"-DD3_PS4_SHADERS={PS4_WORK / 'shaders' if pack_ready else ''}"]
    command += [f"-D{k}={v}" for k, v in values.items() if k not in ("D3_SNO_DIR", "D3_MOD_LOOSE_FILES", "D3_PS4_PACK")]
    return command


def ps4shader_exe():
    return PS4SHADER_BUILD / ("ps4shader.exe" if HOST == "windows" else "ps4shader")


def build_ps4shader():
    """The shader translator (tools/ps4shader), with its two sources checked out into
    extern/reference/ps4/ at the tested versions. Skipped once built."""
    if ps4shader_exe().exists():
        # A checkout's, older than its source: built again. A release brings its own, built.
        if (PS4SHADER_BUILD / "CMakeCache.txt").exists() \
                and (PS4SHADER / "main.cpp").stat().st_mtime > ps4shader_exe().stat().st_mtime:
            return run(["cmake", "--build", PS4SHADER_BUILD, "--target", "ps4shader"])
        return True
    say("PS4 files: the shader translator (downloads shadPS4's recompiler and SPIRV-Cross once).")
    for name, url, commit, submodules in PS4SHADER_SOURCES:
        where = ROOT / "extern" / "reference" / "ps4" / name
        if not (where / ".git").exists():
            if not run(["git", "clone", url, where]):
                return False
        if not run(["git", "-C", where, "checkout", commit]):
            return False
        # --recursive: sirit has a submodule of its own (SPIRV-Headers).
        if submodules and not run(["git", "-C", where, "submodule", "update", "--init", "--recursive", *submodules]):
            return False
    configure = ["cmake", "-S", PS4SHADER, "-B", PS4SHADER_BUILD, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
    if HOST == "windows":
        configure += ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"]
    return run(configure) and run(["cmake", "--build", PS4SHADER_BUILD])


def warm_pack(pack):
    """Windows: open every file of a new pack once, so the game's first start does not pay
    for it. Each file's first open after it is written costs about 3 ms, the virus scanner's
    check (measured with the file cache bypassed: never-opened files read at 50 MB/s, opened
    ones at 400 MB/s); the game's first start opens thousands and took 90 s, later ones 13 s.
    Reading one byte of each pays it, 16 at a time: about half a minute for the whole pack.
    Done once per pack (PS4_WORK/pack-warmed.txt names the pack and when it was made). A pack
    in one archive (data.d3pack) is a handful of files, so this is then quick and barely needed."""
    if HOST != "windows":
        return
    marker = PS4_WORK / "pack-warmed.txt"
    stamp = f"{pathlib.Path(pack).resolve()} {(pathlib.Path(pack) / 'ps4pack.txt').stat().st_mtime_ns}\n"
    if marker.exists() and marker.read_text() == stamp:
        return
    from concurrent.futures import ThreadPoolExecutor
    files = [os.path.join(d, f) for d, _, names in os.walk(pack) for f in names]
    say(f"PS4 files: opening the pack's {len(files)} files once, so the game's first start is quick "
        "(Windows checks each file the first time it is opened).")
    started = time.monotonic()

    def touch(path):
        try:
            with open(path, "rb") as f:
                f.read(1)
        except OSError:
            pass

    with ThreadPoolExecutor(16) as pool:
        for _ in pool.map(touch, files, chunksize=256):
            pass
    marker.write_text(stamp)
    say(f"PS4 files: done in {time.monotonic() - started:.0f} s.")


def pack_parts(pack):
    """The parts the pack's files come from (its ps4pack.txt: textures, models, soundbanks ...)."""
    try:
        lines = (pathlib.Path(pack) / "ps4pack.txt").read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return set()
    return {line.split("\t", 1)[0] for line in lines if "\t" in line and not line.startswith("#")}


COMPACT_AT = 1 << 30   # dead space in the pack's archive worth a rewrite (and more than a tenth of it)


def compact_pack(pack):
    """Takes the dead space out of the pack's archive (data.d3pack) when there is much of it:
    the converted sound an older release made, once dropped (update_pack), leaves 16 GB or more
    behind. Rewriting the archive needs room for its live files, so on a drive without it the
    player is told how much to free; each setup tries again, the game playing meanwhile."""
    path = pathlib.Path(pack) / "data.d3pack"
    if not path.is_file():
        return
    sys.path.insert(0, str(ROOT / "tools"))
    import make_pack_archive as packfile
    writer = packfile.ArchiveWriter(str(path))
    try:
        dead = writer.dead()
        if dead <= COMPACT_AT or dead <= writer.live // 10:
            return
        need = writer.live + (1 << 30)
        free = shutil.disk_usage(pack).free
        if free < need:
            say(f"Your converted copy ({path}) holds {dead / 1e9:.0f} GB of deleted files. Getting that space back "
                f"needs {need / 1e9:.0f} GB free on its drive for a few minutes, and it has {free / 1e9:.0f} GB: free "
                f"{(need - free) / 1e9 + 1:.0f} GB, then set up again. The game plays as it is meanwhile.")
            return
        say(f"PS4 files: taking {dead / 1e9:.0f} GB of deleted files out of {path} (a few minutes).")
        writer.compact()
    finally:
        writer.f.close()


def update_pack(pack, folders, archive, voices=None):
    """What a pack made by an older release needs now. True when it all worked.

    Its sound banks (and any other languages' voices) were the PS4's decoded to PCM, about 16 GB
    and 10 GB a language: the game now reads the banks from the PS4's own archives and decodes
    them itself (src/audio/atrac9_bank.cpp), so they are deleted and the archive compacted.
    `voices` is no longer used: every language's voices come from the copy."""
    copy = [sys.executable, ROOT / "tools" / "ps4" / "ps4pack.py", "--no-switch"]
    for folder in folders:
        copy += ["--ps4", folder]
    copy += ["--out", pack]
    if "soundbanks" in pack_parts(pack):
        say("PS4 files: the game now reads the sound from your copy; deleting the converted sound (about 16 GB, "
            "and 10 GB for each other voice language) from the pack (a few minutes).")
        if not run(copy + ["--drop", "soundbanks"]):
            say("The converted sound could not be deleted: see the messages above. The game still plays.")
    compact_pack(pack)      # (--drop compacts when it can; a full drive leaves it to a later setup)
    if not (pack / "index.txt").exists():
        # A pack made before index.txt: name the files the game's list leaves out (quick).
        run(copy + ["--index"])
    sys.path.insert(0, str(ROOT / "tools" / "ps4"))
    from ps4pack import SHADERS_STAMP, SHADERS_VERSION
    programs = PS4_WORK / "programs"
    try:
        version = int((programs / SHADERS_STAMP).read_text())
    except (OSError, ValueError):
        version = 1
    if version < SHADERS_VERSION:
        say("PS4 files: converting the shader files again, as this version draws more of them (quick).")
        command = copy + ["--shaders", programs]
        if archive or (pack / "data.d3pack").exists():
            command.append("--archive")
        if not run(command):
            say("The shader files could not be converted again: see the messages above. The game still plays.")
    return True


def finish_ps4(values, folders, archive=False, voices=None):
    """After the first PS4-only build (which has no pack yet): the 2.7.7 data layouts the pack
    needs, written by the game itself; the shader translator; the pack; the translations of its
    shader programs; and a build with them. Each is skipped once done. True when it all worked.

    archive: the pack is one archive file, data.d3pack (tools/make_pack_archive.py), so the
    game opens one file instead of tens of thousands as it starts; a pack of loose files is
    moved into one. Only for a pack this game alone uses (the release's): builds made before
    the archive cannot read it."""
    pack = pathlib.Path(values.get("D3_SNO_DIR") or PS4_DEFAULT_PACK)
    programs, shaders, types = PS4_WORK / "programs", PS4_WORK / "shaders", PS4_WORK / "types277.json"
    if not check_pack(pack):
        if not types.exists():
            say("PS4 files: the game's data layouts (the game starts with no window, writes them and quits).")
            # D3_WINDOW_HIDDEN: no window flashes up and closes again (src/host/window.cpp).
            if not run([PS4_BUILD / EXE], extra_env={"D3_DUMP_TYPES": str(types), "D3_WINDOW_HIDDEN": "1"}) \
                    or not types.exists():
                say("The game did not write its data layouts.")
                return False
        if not build_ps4shader():
            return False
        say(f"PS4 files: converting your PS4 copy into {pack} (about 16 GB; this takes a while).")
        pack.mkdir(parents=True, exist_ok=True)
        command = [sys.executable, ROOT / "tools" / "ps4" / "ps4pack.py", "--no-switch"]
        for folder in folders:
            command += ["--ps4", folder]
        # Not the sound banks: the game reads the PS4's from its archives and decodes their ATRAC9
        # itself (src/audio/atrac9_bank.cpp), in every language the copy has.
        command += ["--out", pack, "--all-textures", "--fonts", "--strings", "--ui", "--materials", "--particles",
                    "--models", "--shaders", programs, "--types", types]
        if archive:
            command.append("--archive")
        if not run(command) or not check_pack(pack):
            say("The pack is not complete: see the messages above.")
            return False
    elif not update_pack(pack, folders, archive, voices):
        return False
    # Loose files left (a pack made before the archive, or a move that stopped part-way): into
    # the archive, each deleted once it is in, so little more space is needed.
    if archive and any(p.is_dir() for p in pack.iterdir()):
        say(f"PS4 files: moving the pack's files into one archive, {pack / 'data.d3pack'} (a few minutes).")
        if not run([sys.executable, ROOT / "tools" / "make_pack_archive.py", pack, "--move"]):
            say("Could not move the pack into its archive: see the messages above.")
            return False
    warm_pack(pack)
    # Translations, for any program that has none yet (a new pack brings new ones).
    if not build_ps4shader():
        return False
    shaders.mkdir(parents=True, exist_ok=True)
    wanted = ".metal" if HOST == "macos" else ".spv"
    new = sorted(g for g in programs.glob("*.gnm") if not (shaders / (g.stem + wanted)).exists())
    if new:
        say(f"PS4 files: translating {len(new)} shader programs.")
        for i in range(0, len(new), 100):     # a few at a time: Windows limits a command's length
            run([ps4shader_exe(), shaders, *new[i:i + 100]])
    # The hand-written shaders (FXAA, gamma correction) go beside the translations.
    for f in programs.iterdir():
        if f.suffix in (".metal", ".spv", ".vk"):
            shutil.copy2(f, shaders / f.name)
    missing = [g for g in programs.glob("*.gnm") if not (shaders / (g.stem + wanted)).exists()]
    if missing:
        say(f"{len(missing)} shader programs have no translation; what they draw is left out.")
    say("PS4 files: building with the pack and the translated shaders.")
    return run(ps4_configure(values, True, pack)) and run(["cmake", "--build", PS4_BUILD])


def missing_packages():
    """The packages in requirements.txt this Python cannot import, as written there."""
    missing = []
    for line in (ROOT / "requirements.txt").read_text().splitlines():
        line = line.split("#")[0].strip()
        if line:
            name = re.split(r"[<>=!~\[; ]", line)[0]
            if importlib.util.find_spec(name) is None:
                missing.append(line)
    return missing


def build(version, values):
    try:
        build_dir = build_dir_for(version)
        if version == "ps4":
            missing = missing_packages()
            if missing:
                say("The PS4 files' tools need Python packages this Python does not have: " + ", ".join(missing))
                say(f"Install them with:  \"{sys.executable}\" -m pip install -r requirements.txt")
                say(f"(run it in {ROOT}), then press Build again.")
                with lock:
                    state["result"] = "failed"
                return
        if version == "2.6.2":
            if not set_up_262():
                with lock:
                    state["result"] = "failed"
                return
            # The 2.6.2 branch would look for the game, saves and shaders inside the
            # worktree; point it at this checkout's.
            configure = ["cmake", "-S", OLD_SOURCE, "-B", build_dir, "-G", "Ninja",
                         "-DCMAKE_BUILD_TYPE=RelWithDebInfo", f"-DD3_DECOMP_DIR={OLD_DECOMP}",
                         f"-DD3_GAME_DIR={OLD_GAME}", f"-DD3_SAVE_DIR={ROOT / 'save'}",
                         f"-DD3_SHADER_CACHE={ROOT / 'cache' / 'shaders'}"]
        elif version == "ps4":
            folders = set_up_ps4(values)
            if folders is None:
                with lock:
                    state["result"] = "failed"
                return
            pack = pathlib.Path(values.get("D3_SNO_DIR") or PS4_DEFAULT_PACK)
            ready = check_pack(pack)
            # Built once without the pack when there is none yet: the pack needs the game's
            # data layouts, which the build writes (finish_ps4).
            if not (run(ps4_configure(values, ready, pack)) and run(["cmake", "--build", build_dir])
                    and finish_ps4(values, folders)):
                with lock:
                    state["result"] = "failed"
                return
            say("Build finished.")
            with lock:
                state["result"] = "ok"
            return
        elif cache_text(build_dir):
            # An existing build directory keeps its own settings (decomp, game files).
            configure = ["cmake", "-B", build_dir]
        elif build_dir.name in ("macos", "windows", "linux"):
            configure = ["cmake", "--preset", build_dir.name]
        else:
            configure = ["cmake", "-B", build_dir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo"]
        args = [f"-D{k}={v}" for k, v in values.items()]
        for command in (configure + args, ["cmake", "--build", build_dir]):
            if not run(command):
                with lock:
                    state["result"] = "failed"
                return
        say("Build finished.")
        translate_shaders()
        shaders = ROOT / "cache" / "shaders"
        if version == "2.6.2" and not any(shaders.glob("*.metal")):
            say("2.6.2 draws nothing until its shaders are translated: start the game for half a minute, "
                f"quit, then run `python3 tools/shader_translate.py --cache {shaders}` in {OLD_SOURCE}.")
        with lock:
            state["result"] = "ok"
    except FileNotFoundError as e:
        say(f"Could not run {e.filename}: is it installed?")
        with lock:
            state["result"] = "failed"
    except Exception:
        # Anything else (a missing Python package, say) goes on the page, not only the console.
        for line in traceback.format_exc().splitlines():
            say(line)
        say("The build stopped with the error above.")
        with lock:
            state["result"] = "failed"
    finally:
        with lock:
            state["building"] = False


def shader_cache():
    found = cache_value(current_build(), "D3_SHADER_CACHE")
    return pathlib.Path(found) if found else ROOT / "cache" / "shaders-2.7.7"


def translate_shaders():
    """On Windows and Linux (Vulkan), translate the shaders the game has met since the last
    time: the game writes <hash>.code into the cache for each one it has no translation of,
    and draws them from the next start. Quick when there is nothing new."""
    if HOST == "macos" or current_version() != "2.7.7":
        return True
    cache = shader_cache()
    new = [c for c in cache.glob("*.code") if not c.with_suffix(".spv").exists() and not c.with_suffix(".failed").exists()]
    if not new:
        return True
    say(f"Translating {len(new)} new shaders for Vulkan.")
    return run([sys.executable, ROOT / "tools" / "shader_translate.py", "--cache", cache, "--glsl"])


def game_running():
    return game is not None and game.poll() is None


PAGE = r"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Mods</title>
<style>
  :root { --bg:#f6f4ef; --card:#fffdf8; --raise:#f0ece3; --ink:#1f1b16; --dim:#6b6257; --line:#ddd6c8; --accent:#9a3412; --accent-soft:#9a341214; --onaccent:#fff; --ok:#166534; --bad:#b91c1c; --log:#17140f; --logink:#e9e2d3; --leg:#c2410c; --set:#15803d; }
  @media (prefers-color-scheme: dark) { :root { --bg:#14110d; --card:#1f1b15; --raise:#29241c; --ink:#efe8da; --dim:#a79c8b; --line:#3a3329; --accent:#f59e5b; --accent-soft:#f59e5b1c; --onaccent:#1a1208; --ok:#86efac; --bad:#fca5a5; --log:#0b0907; --logink:#d9d1c0; --leg:#fb923c; --set:#4ade80; } }
  * { box-sizing:border-box; }
  [hidden] { display:none !important; }
  body { margin:0; background:var(--bg); color:var(--ink); font:15px/1.5 -apple-system, "Helvetica Neue", sans-serif; }
  .wrap { max-width:1120px; margin:0 auto; padding:24px 20px 48px; }
  header { display:flex; align-items:flex-end; justify-content:space-between; gap:16px; flex-wrap:wrap; margin-bottom:20px; }
  h1 { font:600 30px/1.1 Georgia, serif; margin:0 0 4px; }
  .sub { color:var(--dim); margin:0; }
  nav { display:flex; gap:4px; background:var(--raise); padding:4px; border-radius:10px; }
  nav button { border:0; background:none; padding:7px 16px; border-radius:7px; font-weight:600; color:var(--dim); }
  nav button[aria-selected=true] { background:var(--card); color:var(--ink); box-shadow:0 1px 2px #0002; }
  .layout { display:grid; grid-template-columns:minmax(0,1fr) 300px; gap:24px; align-items:start; }
  @media (max-width:880px) { .layout { grid-template-columns:1fr; } aside { position:static !important; order:-1; } }
  h2 { font:600 13px/1 -apple-system, sans-serif; text-transform:uppercase; letter-spacing:.08em; color:var(--dim); margin:28px 0 10px; }
  section > h2:first-child, #mods > h2:first-child { margin-top:0; }
  .grid { display:grid; grid-template-columns:repeat(auto-fill, minmax(320px, 1fr)); gap:12px; }
  .mod { background:var(--card); border:1px solid var(--line); border-radius:12px; padding:14px 16px; transition:border-color .15s; }
  .mod.on { border-color:color-mix(in srgb, var(--accent) 55%, var(--line)); box-shadow:inset 3px 0 0 var(--accent); }
  .mod.wide { grid-column:1 / -1; }
  .head { display:flex; align-items:center; gap:12px; min-height:32px; }
  .head label { font-weight:600; flex:1; cursor:pointer; }
  .desc { margin:6px 0 0 50px; color:var(--dim); font-size:13.5px; }
  .more { border:0; background:none; padding:0; color:var(--accent); font-size:13px; font-weight:600; cursor:pointer; }
  .sub-opt { margin:12px 0 0 50px; padding-top:12px; border-top:1px dashed var(--line); }
  .sub-opt .head label { font-weight:500; }
  .sub-opt .desc { margin-left:50px; }
  .ctl select, .ctl input[type=text] { font:inherit; padding:6px 8px; border:1px solid var(--line); border-radius:7px; background:var(--bg); color:var(--ink); }
  .ctl { flex:none; }
  .pick { margin:6px 0 0 50px; }
  .pick .ctl select { width:100%; max-width:420px; }
  .pick .ctl { display:block; }
  .pick .ctl input.path { width:100%; max-width:520px; text-align:left; box-sizing:border-box; }
  .ctl input[type=text] { width:72px; text-align:right; }
  .head label { min-width:90px; }
  input.switch { appearance:none; -webkit-appearance:none; flex:none; width:38px; height:22px; border-radius:11px; background:var(--line); position:relative; cursor:pointer; margin:0; transition:background .15s; }
  input.switch::before { content:""; position:absolute; top:2px; left:2px; width:18px; height:18px; border-radius:50%; background:#fff; box-shadow:0 1px 2px #0004; transition:transform .15s; }
  input.switch:checked { background:var(--accent); }
  input.switch:checked::before { transform:translateX(16px); }
  input.switch:focus-visible { outline:2px solid var(--accent); outline-offset:2px; }
  .chips { display:flex; flex-wrap:wrap; gap:6px; margin:10px 0 0 50px; }
  .chip { display:inline-flex; align-items:center; gap:6px; padding:4px 11px; border:1px solid var(--line); border-radius:999px; font-size:13px; cursor:pointer; user-select:none; background:var(--bg); }
  .chip input { margin:0; accent-color:var(--accent); }
  .chip:has(input:checked:not(:disabled)) { border-color:var(--accent); background:var(--accent-soft); }
  .chip:has(input:disabled) { cursor:default; }
  .mod :disabled, .chips:has(:disabled) { opacity:.5; }
  input.switch:disabled { opacity:.5; }
  aside { position:sticky; top:16px; }
  .panel { background:var(--card); border:1px solid var(--line); border-radius:12px; padding:16px; }
  .panel + .panel { margin-top:12px; }
  .panel label.cap { display:block; font-size:12px; font-weight:600; color:var(--dim); text-transform:uppercase; letter-spacing:.06em; margin-bottom:6px; }
  .panel select { width:100%; font:inherit; font-size:13px; padding:7px 8px; border:1px solid var(--line); border-radius:7px; background:var(--bg); color:var(--ink); }
  .hint { color:var(--dim); font-size:12.5px; margin:6px 0 0; }
  #onlist { list-style:none; padding:0; margin:8px 0 0; font-size:13.5px; max-height:220px; overflow:auto; }
  #onlist li { padding:3px 0; display:flex; justify-content:space-between; gap:8px; }
  #onlist li span { color:var(--dim); text-align:right; overflow:hidden; text-overflow:ellipsis; white-space:nowrap; max-width:55%; }
  .count { font:600 22px/1 Georgia, serif; }
  button { font:inherit; font-weight:600; padding:9px 16px; border-radius:8px; border:1px solid var(--line); background:var(--card); color:var(--ink); cursor:pointer; }
  button:hover:not(:disabled) { border-color:var(--dim); }
  button.primary { background:var(--accent); border-color:var(--accent); color:var(--onaccent); }
  button:disabled { opacity:.5; cursor:default; }
  .buttons { display:grid; grid-template-columns:1fr 1fr; gap:8px; margin-top:4px; }
  label.opt { display:flex; align-items:center; gap:8px; margin-top:10px; font-size:13px; color:var(--dim); cursor:pointer; }
  #status { display:block; margin-top:10px; font-size:13.5px; color:var(--dim); }
  #status.ok { color:var(--ok); } #status.bad { color:var(--bad); }
  #pending { color:var(--accent); font-size:13px; font-weight:600; margin-top:8px; }
  details summary { cursor:pointer; font-size:13px; font-weight:600; color:var(--dim); margin-top:12px; }
  pre { background:var(--log); color:var(--logink); border-radius:8px; padding:10px 12px; overflow:auto; font:11.5px/1.45 ui-monospace, Menlo, monospace; white-space:pre-wrap; word-break:break-word; margin:8px 0 0; }
  #log { height:260px; }
  .note { color:var(--dim); font-size:13px; margin-top:14px; }
  .tools { display:grid; grid-template-columns:repeat(auto-fill, minmax(250px, 1fr)); gap:12px; }
  .tool h3 { margin:0 0 10px; font-size:14px; }
  .tool .row { display:flex; gap:8px; align-items:center; flex-wrap:wrap; }
  .tool .row + .row { margin-top:8px; }
  .tool button { padding:7px 12px; }
  #cheats input[type=text], #cheats input[type=search], #cheats select { font:inherit; padding:7px 10px; border:1px solid var(--line); border-radius:7px; background:var(--bg); color:var(--ink); }
  .acts button { min-width:40px; padding:7px 0; }
  .finder { display:flex; gap:8px; flex-wrap:wrap; align-items:center; margin-bottom:10px; }
  .finder input[type=search] { flex:1; min-width:200px; }
  .finder label { font-size:13.5px; color:var(--dim); display:flex; gap:6px; align-items:center; }
  .tablewrap { max-height:440px; overflow:auto; border:1px solid var(--line); border-radius:10px; background:var(--card); }
  table { border-collapse:collapse; width:100%; }
  th, td { text-align:left; padding:7px 12px; border-bottom:1px solid var(--line); font-size:14px; }
  th { position:sticky; top:0; background:var(--raise); color:var(--dim); font-weight:600; font-size:12px; text-transform:uppercase; letter-spacing:.05em; z-index:1; }
  tr:last-child td { border-bottom:0; }
  #items td.n { color:var(--dim); font:12px ui-monospace, Menlo, monospace; }
  #items .legendary { color:var(--leg); } #items .set { color:var(--set); }
  #items td:last-child { text-align:right; width:1%; }
  #items button { padding:3px 12px; font-size:13px; }
  #themestate { padding:10px 14px; border-radius:10px; background:var(--raise); margin:0 0 16px; font-size:14px; }
  .filtergrid { display:grid; grid-template-columns:repeat(auto-fill, minmax(260px, 1fr)); gap:10px 18px; }
  .filtergrid label { display:flex; flex-direction:column; gap:4px; font-size:13.5px; color:var(--dim); }
  .filtergrid label.check { flex-direction:row; align-items:center; gap:8px; color:inherit; }
  #secretlist .n { color:var(--dim); font:12px ui-monospace, Menlo, monospace; }
  #themes td.n { color:var(--dim); font:12px ui-monospace, Menlo, monospace; }
  #themes td:last-child { text-align:right; width:1%; white-space:nowrap; }
  #themes button { padding:3px 12px; font-size:13px; }
  #themes tr.on td { background:var(--accent-soft); }
  #themes tr.on td:first-child { box-shadow:inset 3px 0 var(--accent); }
  #cheatstate { padding:10px 14px; border-radius:10px; background:var(--raise); margin:0 0 16px; font-size:14px; }
  .controls { max-width:560px; border:1px solid var(--line); border-radius:10px; overflow:hidden; background:var(--card); }
  .controls th { position:static; }
  #armorystate { padding:10px 14px; border-radius:10px; background:var(--raise); margin:0 0 16px; font-size:14px; }
  .armbar { display:flex; gap:10px; flex-wrap:wrap; align-items:center; margin-bottom:14px; }
  .armbar .seg { display:flex; gap:4px; background:var(--raise); padding:4px; border-radius:10px; }
  .armbar .seg button { border:0; background:none; padding:6px 12px; border-radius:7px; color:var(--dim); }
  .armbar .seg button[aria-pressed=true] { background:var(--card); color:var(--ink); box-shadow:0 1px 2px #0002; }
  .armbar .seg button.used::after { content:" \2022"; color:var(--accent); }
  #armory select, #armory input[type=text] { font:inherit; font-size:13.5px; padding:6px 8px; border:1px solid var(--line); border-radius:7px; background:var(--bg); color:var(--ink); min-width:0; }
  .armcols { display:grid; grid-template-columns:minmax(0,1.35fr) minmax(0,1fr); gap:16px; align-items:start; }
  @media (max-width:1000px) { .armcols { grid-template-columns:1fr; } }
  .armgrid { display:grid; grid-template-columns:92px minmax(0,1fr); gap:6px 10px; align-items:center; }
  .armgrid > label { font-size:13px; color:var(--dim); font-weight:600; }
  .armgrid .line { display:flex; gap:6px; flex-wrap:wrap; }
  .armgrid .line select.main { flex:1 1 220px; }
  .armgrid .line select.gem { flex:1 1 120px; font-size:12.5px; }
  .armgrid .line select.rune { flex:1 1 150px; }
  .armgrid .line input.short { width:64px; }
  .armgrid h3 { grid-column:1 / -1; margin:12px 0 2px; font-size:13px; text-transform:uppercase; letter-spacing:.06em; color:var(--dim); }
  .armgrid h3:first-child { margin-top:0; }
  .armfoot { display:flex; gap:8px; flex-wrap:wrap; margin-top:16px; align-items:center; }
  #armory option.set { color:var(--set); } #armory option.legendary { color:var(--leg); }
  kbd { font:12.5px ui-monospace, Menlo, monospace; background:var(--bg); border:1px solid var(--line); border-bottom-width:2px; border-radius:5px; padding:1px 6px; }
</style></head><body><div class="wrap">
<header>
  <div><h1>Mods</h1><p class="sub">Switch on what you want, then build. With everything off the game builds exactly as it shipped.</p></div>
  <nav role="tablist">
    <button role="tab" data-tab="mods" aria-selected="true">Mods</button>
    <button role="tab" data-tab="cheats" id="cheatstab" hidden>Cheats</button>
    <button role="tab" data-tab="armory" id="armorytab" hidden>Armory</button>
    <button role="tab" data-tab="theme" id="themetab" hidden>Season theme</button>
    <button role="tab" data-tab="arenas" id="arenastab" hidden>1.0 arenas</button>
    <button role="tab" data-tab="secrets" id="secretstab" hidden>Secret worlds</button>
    <button role="tab" data-tab="filters" id="filterstab" hidden>Filters</button>
    <button role="tab" data-tab="controls">Controls</button>
  </nav>
</header>
<div class="layout">
<div>
<section data-panel="mods"><form id="mods" onsubmit="return false"></form></section>

<section data-panel="cheats" id="cheats" hidden>
  <p id="cheatstate">Start the game and load a hero.</p>
  <div class="tools">
    <div class="panel tool"><h3>Hero</h3>
      <div class="row"><button data-cheat="level 70">Level 70</button></div>
      <div class="row"><input type="text" inputmode="numeric" id="paragon" value="100" aria-label="Paragon levels to add" style="width:80px"><button id="addparagon">Add paragon</button></div>
      <div class="row"><input type="text" inputmode="numeric" id="gold" value="10000000" aria-label="Gold to add" style="width:110px"><button id="addgold">Add gold</button></div>
    </div>
    <div class="panel tool"><h3>Account</h3>
      <div class="row"><button data-cheat="cube">Unlock Kanai's Cube</button></div>
      <div class="row"><button data-cheat="rifts 70">Greater rifts to 70</button></div>
      <p class="hint">Clearing greater rifts also opens Challenge Rifts.</p>
    </div>
    <div class="panel tool"><h3>Horadric Caches</h3>
      <div class="row"><input type="text" inputmode="numeric" id="caches" value="1" aria-label="Number of caches" style="width:56px"><span class="hint" style="margin:0">caches, from act</span></div>
      <div class="row acts"><button data-act="1">I</button><button data-act="2">II</button><button data-act="3">III</button><button data-act="4">IV</button><button data-act="5">V</button></div>
    </div>
    <div class="panel tool"><h3>Spawn a monster</h3>
      <div class="row"><input type="text" id="spawnname" value="X1_LR_Boss_MorluSpellcaster_Ice" aria-label="Monster's actor name" style="width:220px"></div>
      <div class="row"><select id="spawnrarity" aria-label="Rarity"><option value="normal">Normal</option><option value="champion">Champion</option><option value="rare">Rare</option><option value="boss" selected>Boss</option></select><button id="spawn">Spawn</button></div>
      <p class="hint">By its actor name, beside your hero. The default is Rime, the ice rift guardian of the BlizzCon 2017 rift.</p>
    </div>
  </div>
  <h2>Game rules</h2>
  <p class="hint">Switches each kind of game (the campaign, the PvP arenas, Challenge Rifts) is made with. They change while you play and are kept for later games; "Normal" leaves the game's own setting.</p>
  <div class="tablewrap" style="max-height:none"><table id="rules"></table></div>
  <h2>Items</h2>
  <div class="finder">
    <input type="search" id="itemsearch" placeholder="Find an item: name or type" aria-label="Find an item">
    <select id="rarity" aria-label="Rarity"><option value="">All items</option><option value="legendary">Legendary</option><option value="set">Set</option><option value="legset" selected>Legendary and set</option></select>
    <label><input type="checkbox" id="current" checked> Hide old versions</label>
  </div>
  <div class="tablewrap"><table id="items"></table></div>
  <p class="note" id="itemnote"></p>
  <h2>What the game did</h2>
  <pre id="cheatlog" aria-label="What the game did" style="height:140px"></pre>
</section>

<section data-panel="armory" id="armory" hidden>
  <p id="armorystate">Start the game with a hero once: the armory lists its gear and skills from the game.</p>
  <div class="armbar">
    <select id="armclass" aria-label="Class"></select>
    <div class="seg" id="armslots" role="group" aria-label="Armory slot"></div>
    <label class="hint" style="margin:0; display:flex; gap:6px; align-items:center"><input type="checkbox" id="armall"> All gear, not only legendary and set</label>
  </div>
  <div class="armcols">
    <div class="panel"><div class="armgrid" id="armgear"></div></div>
    <div class="panel"><div class="armgrid" id="armrest"></div></div>
  </div>
  <div class="armfoot">
    <button class="primary" id="armsend">Send to game</button>
    <button id="armequip">Send and equip</button>
    <button id="armcopy">Copy from game</button>
    <button id="armclear">Clear</button>
    <span class="hint" id="armnote" style="margin:0"></span>
  </div>
  <p class="note">Each class has five loadouts, as the armory in game has; they are kept on this computer as you edit them. Send to game fills that armory slot of the hero you are playing: gear the hero owns is used, the rest is made in your stash at the quality chosen (with every socket it can have, if you gave it gems), with the gems and potion the loadout needs. Equip it in game at the armory (beside the stash), or use Send and equip to put it on at once. The hero must be the loadout's class, and high enough level for the gear and skills. Copy from game takes the hero's own armory slot into this page.</p>
</section>

<section data-panel="theme" id="theme" hidden>
  <p id="themestate">Start the game to switch themes.</p>
  <div class="row" style="display:flex; gap:8px; margin-bottom:12px"><button data-theme="off">No theme</button><button data-theme="default">The build's theme</button></div>
  <div class="tablewrap"><table id="themes"></table></div>
  <p class="note">The game switches within a second, on every hero in the game, and keeps the choice for the next start. With any theme on, the Altar of Rites and Visions of Enmity portals are on too, as in 2.7.7. Season 23's theme, followers that fight like heroes, is always on and has no switch.</p>
</section>

<section data-panel="arenas" id="arenas" hidden>
  <p id="arenastate"></p>
  <div class="row" style="display:flex; gap:8px; margin-bottom:12px"><button id="arenasetup">Set up</button><button id="arenaall">Port all</button></div>
  <div class="tablewrap"><table id="arenalist"></table></div>
  <p class="note">The PvP arenas of Diablo III's 1.0 PC release (2012), converted from your own 1.0 discs by tools/port10. Put the discs' contents in build/D3C1.0 (Tome-1, Tome-2, Tome-3), then Set up once: it reads the 1.0 and 2.7.7 file layouts and takes a few minutes. Its first step needs the Unicorn emulator in a private Python environment: run python3 -m venv build/port10/venv, then build/port10/venv/bin/python3 -m pip install unicorn. Port converts an arena into the loose folder in your save folder (Port all does every arena in one go); Play starts the game in it with a throwaway developer hero, and in a normal game Nek the Brawler in New Tristram sends heroes to the ported arenas that look finished, starting at a random one. Each arena's area is called by its own name (1.0's, from your disc, for the four that had one). The list also has four other 1.0 worlds 2.7.7 lacks: the PvP Training Inn and Training Ground, Diablo's Taunt Realm in the Spire, and the ruined cathedral room 1.0's title screen showed (Tod_LoadScreen; a backdrop, its walls do not block). The Neph arena brings 1.0's BlizzCon PvP music. After updating, run Set up again (quick) before porting. Nothing converted leaves your computer. A few 1.0 actors are still left out (Keep's steam vents, the crypts' barricades). Progress shows in the build output.</p>
</section>

<section data-panel="secrets" id="secrets" hidden>
  <p id="secretstate"></p>
  <div class="tablewrap"><table id="secretlist"></table></div>
  <p class="note">Worlds the game ships that nothing in it leads to. Play starts the game straight in one with a throwaway developer hero of each class, as the 1.0 arenas' Play does; quit to leave. They are the game's own files, so nothing is ported. Development Hell and the Quality Well can also be found in adventure mode with the SecretAreas event on: Development Hell at a crypt entrance in the Cemetery of the Forsaken, the Quality Well in the Old Ruins (each only in some layouts). Some are dark or unfinished: they were never lit or dressed for play.</p>
</section>

<section data-panel="filters" id="filters" hidden>
  <p class="hint">Changes reach the game within a second, while you play, and are kept for the next start. They are drawn under the HUD, so menus and text stay sharp.</p>
  <div class="filtergrid">
    <label>Look <select id="f_look"></select></label>
    <label>Look strength <input type="range" id="f_strength" min="0" max="1" step="0.05"></label>
    <label>Vignette <input type="range" id="f_vignette" min="0" max="1" step="0.05"></label>
    <label>Film grain <input type="range" id="f_grain" min="0" max="1" step="0.05"></label>
    <label>Colour fringing <input type="range" id="f_fringe" min="0" max="1" step="0.05"></label>
    <label>Scanlines (CRT) <input type="range" id="f_crt" min="0" max="1" step="0.05"></label>
    <label>Pixel art <select id="f_pixel"></select></label>
    <label>Tilt-shift (miniature) <input type="range" id="f_tiltshift" min="0" max="1" step="0.05"></label>
    <label>Ambient occlusion <input type="range" id="f_ao" min="0" max="1" step="0.05"></label>
    <label>Distance fog <input type="range" id="f_fog" min="0" max="1" step="0.05"></label>
    <label>Outlines <input type="range" id="f_outline" min="0" max="1" step="0.05"></label>
    <label class="check"><input type="checkbox" id="f_retro"> Darkening of Tristram (Diablo 1 look)</label>
    <label class="check"><input type="checkbox" id="f_upscale"> MetalFX upscaling</label>
  </div>
  <div class="row" style="display:flex; gap:8px; margin-top:12px"><button id="f_reset">All off</button></div>
  <p id="filterstate" class="sub"></p>
  <p class="note">Looks: vivid (richer colour), gritty (muted and brown, like Diablo II), noir (black and white), sepia, warm, cold and bleach bypass. Tilt-shift blurs the top and bottom of the picture so the world looks like a model. Ambient occlusion darkens corners and where things meet the ground, which the game itself never draws; fog and outlines also read the depth of the picture. The Darkening of Tristram look is the 2017 anniversary event's own filter (low resolution, dithering, fewer animation frames), switched on for every area. MetalFX upscaling scales the game's picture to the window with Apple's upscaler when the window is larger than the picture; pair it with a lower resolution under Higher resolution for speed.</p>
</section>

<section data-panel="controls" hidden>
<p class="sub" style="margin-bottom:12px">The game shows Switch button names on screen. On the keyboard they are these keys; a connected controller also works.</p>
<div class="controls"><table>
  <tr><th>Switch</th><th>Keyboard</th></tr>
  <tr><td>Left stick (move)</td><td><kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd></td></tr>
  <tr><td>Right stick</td><td><kbd>I</kbd> <kbd>J</kbd> <kbd>K</kbd> <kbd>L</kbd></td></tr>
  <tr><td>Directional buttons</td><td>Arrow keys</td></tr>
  <tr><td>A (accept)</td><td><kbd>Space</kbd> or <kbd>Return</kbd></td></tr>
  <tr><td>B (back)</td><td><kbd>Esc</kbd></td></tr>
  <tr><td>X</td><td><kbd>E</kbd></td></tr>
  <tr><td>Y</td><td><kbd>Q</kbd></td></tr>
  <tr><td>L</td><td><kbd>1</kbd></td></tr>
  <tr><td>R</td><td><kbd>2</kbd></td></tr>
  <tr><td>ZL</td><td><kbd>3</kbd></td></tr>
  <tr><td>ZR</td><td><kbd>4</kbd></td></tr>
  <tr><td>+ (plus)</td><td><kbd>Tab</kbd></td></tr>
  <tr><td>&minus; (minus)</td><td><kbd>Backspace</kbd></td></tr>
  <tr><td>Cheats mod: level 70 / +100 paragon / +10 million gold</td><td><kbd>F1</kbd> <kbd>F2</kbd> <kbd>F3</kbd></td></tr>
</table></div>
</section>
<p class="note">This page runs on your computer only. Closing it stops the helper program; a game you started keeps running.</p>
</div>

<aside>
  <div class="panel">
    <div id="versionbox" hidden style="margin-bottom:14px">
      <label class="cap" for="version">Game version</label>
      <select id="version"></select>
      <p class="hint" id="versionnote"></p>
    </div>
    <label class="cap">Switched on</label>
    <div class="count" id="count">0 mods</div>
    <ul id="onlist"></ul>
    <div id="pending" hidden>Changes not built yet.</div>
  </div>
  <div class="panel">
    <div class="buttons">
      <button class="primary" id="build">Build</button>
      <button id="play">Start game</button>
    </div>
    <label class="opt" for="fullscreen"><input type="checkbox" id="fullscreen"> Start full screen</label>
    <span id="status"></span>
    <details id="logbox"><summary>Build output</summary><pre id="log" aria-label="Build output"></pre></details>
  </div>
</aside>
</div>
</div><script>
const T = new URLSearchParams(location.search).get("t");
// Full screen or a window when the page starts the game (D3_WINDOWED), remembered by the browser.
const playBody = (extra = {}) => JSON.stringify(Object.assign({fullscreen: document.getElementById("fullscreen").checked}, extra));
const $ = id => document.getElementById(id);
const esc = t => String(t).replace(/[&<>"]/g, c => ({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));
let mods = [], built = {}, shown = 0, drawn = false, drawnBuild = null, wasBuilding = false, lastResult = "";

// Tabs.
document.querySelector("nav").addEventListener("click", e => {
  const b = e.target.closest("button[data-tab]");
  if (b) showTab(b.dataset.tab);
});
function showTab(name) {
  document.querySelectorAll("nav button").forEach(b => b.setAttribute("aria-selected", b.dataset.tab === name));
  document.querySelectorAll("[data-panel]").forEach(p => { p.hidden = p.dataset.panel !== name; });
}

// One option: its switch, its value control and its description (first sentence shown,
// the rest behind "More").
const labelOf = (m, c) => m.labels && m.choices.indexOf(c) >= 0 ? m.labels[m.choices.indexOf(c)] : c;
function control(m, v) {
  if (m.type === "toggle") return "";
  if (m.type === "multi") return "";
  if (m.type === "choice") {
    const all = m.choices.includes(v) ? m.choices : m.choices.concat([v]);
    return `<span class="ctl"><select data-v="${m.id}" aria-label="${esc(m.title)}">` +
      all.map(c => `<option value="${esc(c)}"${c === v ? " selected" : ""}>${esc(labelOf(m, c))}</option>`).join("") + `</select></span>`;
  }
  if (m.type === "path")
    return `<span class="ctl"><input type="text" class="path" data-v="${m.id}" value="${esc(v)}" placeholder="/path/to/folder" aria-label="${esc(m.title)}"></span>`;
  return `<span class="ctl"><input type="text" inputmode="decimal" data-v="${m.id}" value="${esc(v)}" aria-label="${esc(m.title)} value"></span>`;
}
function describe(m) {
  const d = m.description, cut = d.search(/[.!?]\s/);
  if (cut < 0 || cut > d.length - 40) return `<p class="desc">${esc(d)}</p>`;
  return `<p class="desc">${esc(d.slice(0, cut + 1))} <button type="button" class="more" data-more>More</button>` +
    `<span hidden> ${esc(d.slice(cut + 2))}</span></p>`;
}
function option(m, value) {
  const on = value !== "", v = on ? value : m.default;
  let chips = "";
  if (m.type === "multi") {
    const picked = v.split(",");
    chips = `<div class="chips" data-v="${m.id}">` + m.choices.map(c =>
      `<label class="chip"><input type="checkbox" value="${esc(c)}"${picked.includes(c) ? " checked" : ""}> ${esc(labelOf(m, c))}</label>`).join("") + `</div>`;
  }
  // A dropdown or a folder goes on its own line under the title; a number fits beside it.
  const ctl = control(m, v), below = m.type === "choice" || m.type === "path";
  return `<div class="head"><input type="checkbox" class="switch" id="c_${m.id}" data-c="${m.id}"${on ? " checked" : ""}>` +
    `<label for="c_${m.id}">${esc(m.title)}</label>${below ? "" : ctl}</div>${below ? `<div class="pick">${ctl}</div>` : ""}${describe(m)}${chips}`;
}
function drawMods(values) {
  const groups = [];
  mods.filter(m => !m.parent && !m.follows).forEach(m => {
    let g = groups.find(g => g.name === (m.group || "Mods"));
    if (!g) groups.push(g = {name: m.group || "Mods", mods: []});
    g.mods.push(m);
  });
  $("mods").innerHTML = groups.map(g => `<h2>${esc(g.name)}</h2><div class="grid">` + g.mods.map(m => {
    const kids = mods.filter(k => k.parent === m.id);
    const wide = m.type === "multi" || kids.length;
    return `<div class="mod${wide ? " wide" : ""}" data-mod="${m.id}">${option(m, values[m.id] || "")}` +
      kids.map(k => `<div class="sub-opt">${option(k, values[k.id] || "")}</div>`).join("") + `</div>`;
  }).join("") + `</div>`).join("");
}
$("mods").addEventListener("click", e => {
  const b = e.target.closest("[data-more]");
  if (!b) return;
  const rest = b.nextElementSibling;
  rest.hidden = !rest.hidden;
  b.textContent = rest.hidden ? "More" : "Less";
});

// A field's value: a multi field's ticked choices, comma-separated.
const fieldValue = v => v.classList.contains("chips")
  ? [...v.querySelectorAll("input:checked")].map(i => i.value).join(",") : v.value.trim();
function formValues() {
  const values = {};
  document.querySelectorAll("[data-c]").forEach(c => {
    const v = document.querySelector(`[data-v="${c.dataset.c}"]`);
    values[c.dataset.c] = c.checked ? (v ? fieldValue(v) : "1") : "";
  });
  // An option with "follows" is not shown: it is its default while that mod is on.
  mods.filter(m => m.follows).forEach(m => { values[m.id] = values[m.follows] ? m.default : ""; });
  return values;
}
function sync() {
  document.querySelectorAll("[data-c]").forEach(c => {
    const v = document.querySelector(`[data-v="${c.dataset.c}"]`);
    if (v && v.classList.contains("chips")) v.querySelectorAll("input").forEach(i => { i.disabled = !c.checked; });
    else if (v) v.disabled = !c.checked;
  });
  document.querySelectorAll("[data-mod]").forEach(card => {
    card.classList.toggle("on", !!card.querySelector("input.switch:checked"));
  });
  const values = formValues();
  const on = mods.filter(m => values[m.id] && !m.follows);
  $("count").textContent = on.length === 1 ? "1 mod" : `${on.length} mods`;
  $("onlist").innerHTML = on.map(m => {
    const v = values[m.id];
    const shownValue = m.type === "toggle" ? "" : m.type === "multi" ? `${v.split(",").length} of ${m.choices.length}` : labelOf(m, v);
    return `<li>${esc(m.title)}<span title="${esc(shownValue)}">${esc(shownValue)}</span></li>`;
  }).join("") || `<li style="color:var(--dim)">None: the game as it shipped.</li>`;
  $("pending").hidden = mods.every(m => (values[m.id] || "") === (built[m.id] || ""));
}
$("mods").addEventListener("change", sync);
$("mods").addEventListener("input", sync);

// Cheats.
let items = null, cheatsShown = false;
async function cheat(command) {
  const r = await (await fetch(`/cheat?t=${T}`, {method: "POST", body: JSON.stringify({command})})).json();
  $("itemnote").textContent = r.error ? r.error : `Sent: ${command}. The game does it within a second.`;
}
async function loadItems() {
  try { items = await (await fetch(`/items?t=${T}`)).json(); } catch (e) { items = []; }
  // A legendary or set item whose name also belongs to one that drops is an old copy.
  const dropping = new Set(items.filter(i => i.drops).map(i => i.display));
  items.forEach(i => { i.old = i.rarity && !i.drops && dropping.has(i.display); });
  drawItems();
}
const LIMIT = 200;
function drawItems() {
  if (!items) return;
  if (!items.length) { $("items").innerHTML = ""; $("items").parentElement.hidden = true; $("itemnote").textContent = "The item list appears once the game has started with this mod."; return; }
  $("items").parentElement.hidden = false;
  const words = $("itemsearch").value.toLowerCase().split(/\s+/).filter(Boolean);
  const r = $("rarity").value, current = $("current").checked;
  const hits = items.filter(i => i.display &&
    (!r || (r === "legset" ? i.rarity : i.rarity === r)) && (!current || !i.old) &&
    words.every(w => (i.display + " " + i.name + " " + i.type).toLowerCase().includes(w)));
  $("items").innerHTML = `<tr><th>Item</th><th>Type</th><th>Game name</th><th></th></tr>` + hits.slice(0, LIMIT).map(i =>
    `<tr><td class="${i.rarity}">${esc(i.display)}</td><td>${esc(i.type)}</td><td class="n">${esc(i.name)}</td>` +
    `<td><button data-item="${esc(i.name)}">Give</button></td></tr>`).join("");
  $("itemnote").textContent = hits.length > LIMIT ? `Showing ${LIMIT} of ${hits.length}. Type more to narrow it down.` : `${hits.length} items.`;
}
function drawCheats(s) {
  $("cheatstab").hidden = !s.cheats;
  if (!s.cheats) { if (!$("cheats").hidden) showTab("mods"); return; }
  if (!cheatsShown) { cheatsShown = true; loadItems(); }
  const st = s.cheat_status, fresh = st && Date.now() / 1000 - st.updated < 10;
  $("cheatstate").textContent = !s.running && !fresh ? "Start the game and load a hero. Requests made now wait until you are in a game." :
    fresh && st.in_game ? `In game: level ${st.level}, paragon ${st.paragon}, gold ${(st.gold || 0).toLocaleString()}.` : "Waiting for you to enter a game; requests wait until then.";
  if (st && st.log) $("cheatlog").textContent = st.log.join("\n");
  if (items && !items.length && fresh) loadItems();
  drawRules(s);
}
let rulesDrawn = false;
function drawRules(s) {
  if (!s.rules) return;
  if (!rulesDrawn) {
    rulesDrawn = true;
    $("rules").innerHTML = "<tr><th>Rule</th><th>What it does</th><th>Setting</th></tr>" + s.rules.map(r =>
      `<tr><td>${esc(r.title)}</td><td>${esc(r.text)}</td><td><select data-rule="${esc(r.name)}" aria-label="${esc(r.title)}">` +
      `<option value="default">Normal (${r.normal ? "on" : "off"})</option><option value="on">On</option><option value="off">Off</option></select></td></tr>`).join("");
  }
  document.querySelectorAll("#rules select").forEach(sel => {
    if (sel !== document.activeElement) sel.value = s.rule_states[sel.dataset.rule] || "default";
  });
}
$("rules").addEventListener("change", async e => {
  const sel = e.target.closest("select[data-rule]");
  if (!sel) return;
  const r = await (await fetch(`/rules?t=${T}`, {method: "POST", body: JSON.stringify({name: sel.dataset.rule, state: sel.value})})).json();
  if (r.error) $("cheatstate").textContent = r.error;
});
$("cheats").addEventListener("click", e => {
  const b = e.target.closest("button");
  if (!b) return;
  if (b.dataset.cheat) cheat(b.dataset.cheat);
  else if (b.id === "addparagon") cheat(`paragon ${parseInt($("paragon").value, 10) || 0}`);
  else if (b.id === "addgold") cheat(`gold ${parseInt($("gold").value, 10) || 0}`);
  else if (b.dataset.item) cheat(`item ${b.dataset.item}`);
  else if (b.id === "spawn") cheat(`spawn ${$("spawnname").value.trim()} ${$("spawnrarity").value}`);
  else if (b.dataset.act) cheat(`cache ${b.dataset.act} ${Math.min(20, Math.max(1, parseInt($("caches").value, 10) || 1))}`);
});
["itemsearch", "rarity", "current"].forEach(id => $(id).addEventListener("input", drawItems));

// Armory.
const SLOTS = [[1, "Head"], [8, "Shoulders"], [13, "Neck"], [2, "Chest"], [10, "Bracers"], [5, "Hands"], [6, "Waist"],
  [9, "Legs"], [7, "Feet"], [4, "Main hand"], [3, "Off hand"], [11, "Ring"], [12, "Ring"]];
const CUBE = ["Weapon", "Armor", "Jewelry", "Fourth slot"];
const QUALITY = [["normal", "Normal"], ["ancient", "Ancient"], ["primal", "Primal ancient"]];
let arm = null, armCls = null, armSlot = 1, armShown = false, armSave = null, armCache = {};
const emptyLoadout = () => ({name: "", icon: 0, quality: "ancient", gemrank: 100, slots: {}, potion: "", skills: Array.from({length: 6}, () => ["", -1]), passives: ["", "", "", ""], cube: ["", "", "", ""]});
const armLoadout = () => arm.designs[armCls][armSlot - 1];
async function loadArmory() {
  try { arm = await (await fetch(`/armory?t=${T}`)).json(); } catch (e) { return; }
  const c = arm.catalogue;
  if (c) {
    const dropping = new Set(c.gear.filter(g => g.drops).map(g => g.display));
    c.gear.forEach(g => { g.old = g.rarity && !g.drops && dropping.has(g.display); });
    const byName = {};
    c.gear.forEach(g => { byName[g.name] = g; });
    c.byName = byName;
  }
  if (armCls === null) armCls = arm.hero ? String(arm.hero.class) : "1";
  armCache = {};
  drawArmory();
}
function opts(list, chosen, none) {
  const seen = {};
  list.forEach(i => { seen[i.display] = (seen[i.display] || 0) + 1; });
  let found = !chosen;
  const html = list.map(i => {
    if (i.name === chosen) found = true;
    const label = seen[i.display] > 1 ? `${i.display} · ${i.name}` : i.display;
    return `<option value="${esc(i.name)}" class="${i.rarity || ""}"${i.name === chosen ? " selected" : ""}>${esc(label)}</option>`;
  }).join("");
  // Keep a choice the lists no longer show (another filter), so nothing is lost silently.
  return `<option value="">${none}</option>` + (found ? "" : `<option value="${esc(chosen)}" selected>${esc(chosen)}</option>`) + html;
}
function gearFor(slot) {
  const key = `${armCls}/${slot}/${$("armall").checked}`;
  if (armCache[key]) return armCache[key];
  const all = $("armall").checked, bit = 1 << Number(armCls);
  const list = arm.catalogue.gear.filter(g => (g.slots & (1 << slot)) && (g.classes & bit) && !g.old && g.display && (all || g.rarity));
  const rank = g => g.rarity === "set" ? 0 : g.rarity === "legendary" ? 1 : 2;
  list.sort((a, b) => rank(a) - rank(b) || a.display.localeCompare(b.display));
  return armCache[key] = list;
}
// One gem per name: the game keeps old copies (Diablo III's own before Reaper of Souls, test
// ones, Whisper of Atonement's many), so prefer the newest-looking name.
function armGems(c) {
  if (c.gemList) return c.gemList;
  const score = n => (/_PTR$/i.test(n) ? 100 : 0) + (/^x1_|_x1$/.test(n) ? 0 : 10) + n.length / 100;
  const best = {};
  c.gems.forEach(g => { const b = best[g.display]; if (!b || score(g.name) < score(b.name)) best[g.display] = g; });
  return c.gemList = Object.values(best).sort((a, b) => (a.legendary - b.legendary) || a.display.localeCompare(b.display));
}
function drawArmory() {
  if (!arm) return;
  const c = arm.catalogue, h = arm.hero;
  $("armclass").innerHTML = (c ? c.classes : [0, 1, 2, 3, 4, 5, 6].map(i => ({id: i, name: ["Demon Hunter", "Barbarian", "Wizard", "Witch Doctor", "Monk", "Crusader", "Necromancer"][i]})))
    .map(k => `<option value="${k.id}"${String(k.id) === armCls ? " selected" : ""}>${esc(k.name)}</option>`).join("");
  $("armslots").innerHTML = [1, 2, 3, 4, 5].map(n => {
    const l = arm.designs[armCls][n - 1], used = l.name || Object.keys(l.slots).length || l.skills.some(k => k[0]);
    return `<button data-armslot="${n}" aria-pressed="${n === armSlot}" class="${used ? "used" : ""}">${esc(l.name || `Loadout ${n}`)}</button>`;
  }).join("");
  const heroText = h ? `${h.hero || "Your hero"}: level ${h.level} ${c ? c.classes[h.class].name : ""}.` : "";
  $("armorystate").textContent = !c ? "Start the game with this mod once: the armory lists its gear and skills from the game." :
    h ? heroText + (String(h.class) !== armCls ? " These loadouts are for another class; Send needs a hero of this class." : "") : "Load a hero to send loadouts.";
  ["armsend", "armequip", "armcopy", "armclear"].forEach(id => { $(id).disabled = !c; });
  if (!c) { $("armgear").innerHTML = ""; $("armrest").innerHTML = ""; return; }
  const l = armLoadout(), cls = c.classes[Number(armCls)];
  const gems = armGems(c);
  $("armgear").innerHTML = "<h3>Gear</h3>" + SLOTS.map(([slot, title]) => {
    const pick = l.slots[slot] || {item: "", gems: []}, item = c.byName[pick.item];
    const sockets = Math.min(3, item ? item.sockets : 0), jewelry = slot >= 11;
    let gemSel = "";
    for (let g = 0; g < sockets; g++)
      gemSel += `<select class="gem" data-gem="${slot}/${g}" aria-label="${title} gem ${g + 1}">${opts(gems.filter(x => jewelry || !x.legendary), pick.gems[g] || "", "No gem")}</select>`;
    return `<label for="arm_s${slot}">${title}</label><div class="line"><select class="main" id="arm_s${slot}" data-slot="${slot}">${opts(gearFor(slot), pick.item, "Nothing")}</select>${gemSel}</div>`;
  }).join("");
  const skillList = cls.skills.filter(k => k.name).slice().sort((a, b) => a.name.localeCompare(b.name));
  const passiveList = cls.passives.filter(k => k.name).slice().sort((a, b) => a.name.localeCompare(b.name));
  const named = list => list.map(k => ({name: k.power, display: k.name}));
  const skillRows = l.skills.map(([power, rune], i) => {
    const k = cls.skills.find(x => x.power === power);
    const runes = k ? `<select class="rune" data-rune="${i}" aria-label="Skill ${i + 1} rune"><option value="-1">No rune</option>` +
      k.runes.map((r, j) => r ? `<option value="${j}"${j === rune ? " selected" : ""}>${esc(r)}</option>` : "").join("") + `</select>` : "";
    return `<label for="arm_k${i}">Skill ${i + 1}</label><div class="line"><select class="main" id="arm_k${i}" data-skill="${i}">${opts(named(skillList), power, "None")}</select>${runes}</div>`;
  }).join("");
  const passiveRows = l.passives.map((power, i) =>
    `<label for="arm_p${i}">Passive ${i + 1}</label><div class="line"><select class="main" id="arm_p${i}" data-passive="${i}">${opts(named(passiveList), power, "None")}</select></div>`).join("");
  const bit = 1 << Number(armCls);
  const cubeRows = l.cube.map((item, i) => {
    const list = c.cube.filter(p => (i === 3 || p.slot === i) && (p.classes & bit)).sort((a, b) => a.display.localeCompare(b.display));
    return `<label for="arm_c${i}">${CUBE[i]}</label><div class="line"><select class="main" id="arm_c${i}" data-cube="${i}">${opts(list, item, "None")}</select></div>`;
  }).join("");
  const potions = c.potions.slice().sort((a, b) => a.display.localeCompare(b.display));
  $("armrest").innerHTML = `<h3>Loadout</h3>` +
    `<label for="arm_name">Name</label><div class="line"><input type="text" id="arm_name" maxlength="40" value="${esc(l.name)}" placeholder="Loadout ${armSlot}" style="flex:1"></div>` +
    `<label for="arm_icon">Tab icon</label><div class="line"><input type="text" class="short" inputmode="numeric" id="arm_icon" value="${l.icon}"></div>` +
    `<label for="arm_quality">New gear</label><div class="line"><select id="arm_quality">${QUALITY.map(([v, t]) => `<option value="${v}"${v === l.quality ? " selected" : ""}>${t}</option>`).join("")}</select></div>` +
    `<label for="arm_gemrank">Gem rank</label><div class="line"><input type="text" class="short" inputmode="numeric" id="arm_gemrank" value="${l.gemrank}"><span class="hint" style="margin:0">for new legendary gems</span></div>` +
    `<label for="arm_potion">Potion</label><div class="line"><select class="main" id="arm_potion">${opts(potions, l.potion, "The usual potion")}</select></div>` +
    `<h3>Skills</h3>` + skillRows + `<h3>Passives</h3>` + passiveRows + `<h3>Kanai's Cube</h3>` + cubeRows;
}
function armChanged() {
  clearTimeout(armSave);
  armSave = setTimeout(() => armPost("/armorysave"), 400);
}
async function armPost(path, extra) {
  clearTimeout(armSave);
  const r = await (await fetch(`${path}?t=${T}`, {method: "POST", body: JSON.stringify(Object.assign({class: Number(armCls), slot: armSlot, loadout: armLoadout()}, extra || {}))})).json();
  if (r.error) $("armnote").textContent = r.error;
  else if (path === "/armorysend") $("armnote").textContent = "Sent. The game fills the armory slot within a second; see the Cheats tab's log.";
  return r;
}
$("armory").addEventListener("change", e => {
  const t = e.target, l = arm && arm.catalogue ? armLoadout() : null;
  if (t.id === "armclass") { armCls = t.value; drawArmory(); return; }
  if (t.id === "armall") { drawArmory(); return; }
  if (!l) return;
  if (t.dataset.slot) {
    if (t.value) l.slots[t.dataset.slot] = {item: t.value, gems: (l.slots[t.dataset.slot] || {gems: []}).gems};
    else delete l.slots[t.dataset.slot];
  } else if (t.dataset.gem) {
    const [slot, g] = t.dataset.gem.split("/").map(Number), pick = l.slots[slot];
    if (pick) { pick.gems[g] = t.value; pick.gems = pick.gems.map(x => x || ""); while (pick.gems.length && !pick.gems[pick.gems.length - 1]) pick.gems.pop(); }
  } else if (t.dataset.skill) l.skills[t.dataset.skill] = [t.value, -1];
  else if (t.dataset.rune) l.skills[t.dataset.rune][1] = Number(t.value);
  else if (t.dataset.passive) l.passives[t.dataset.passive] = t.value;
  else if (t.dataset.cube) l.cube[t.dataset.cube] = t.value;
  else if (t.id === "arm_quality") l.quality = t.value;
  else if (t.id === "arm_potion") l.potion = t.value;
  else if (t.id === "arm_name") l.name = t.value;
  else if (t.id === "arm_icon") l.icon = Math.max(0, parseInt(t.value, 10) || 0);
  else if (t.id === "arm_gemrank") l.gemrank = Math.max(0, Math.min(150, parseInt(t.value, 10) || 0));
  else return;
  drawArmory();
  armChanged();
});
$("armory").addEventListener("click", async e => {
  const b = e.target.closest("button");
  if (!b || !arm) return;
  if (b.dataset.armslot) { armSlot = Number(b.dataset.armslot); drawArmory(); return; }
  if (b.id === "armsend" || b.id === "armequip") {
    await armPost("/armorysend", {equip: b.id === "armequip"});
    setTimeout(loadArmory, 2500);
  } else if (b.id === "armclear") {
    arm.designs[armCls][armSlot - 1] = emptyLoadout();
    drawArmory(); armChanged();
  } else if (b.id === "armcopy") {
    await cheat("armory list");
    setTimeout(async () => {
      await loadArmory();
      const h = arm.hero, g = h && h.loadouts[armSlot - 1];
      if (!g || g.empty) { $("armnote").textContent = "That armory slot of your hero is empty."; return; }
      if (String(h.class) !== armCls) { $("armnote").textContent = "Your hero is another class: pick that class first."; return; }
      const l = armLoadout();
      l.name = g.name; l.icon = g.icon; l.slots = {};
      Object.entries(g.slots).forEach(([n, x]) => { l.slots[n] = {item: x.item, gems: x.gems}; });
      l.potion = g.potion; l.skills = g.skills; l.passives = g.passives; l.cube = g.cube;
      drawArmory(); await armPost("/armorysave");
      $("armnote").textContent = "Copied from your hero's armory.";
    }, 1500);
  }
});
function drawArmoryTab(s) {
  const on = s.cheats && s.build !== "2.6.2";   // the 2.6.2 branch's cheats have no armory
  $("armorytab").hidden = !on;
  if (!on) { if (!$("armory").hidden) showTab("mods"); return; }
  if (!armShown) { armShown = true; loadArmory(); }
  else if (arm && !arm.catalogue && s.cheat_status && Date.now() / 1000 - s.cheat_status.updated < 10) loadArmory();
}

// Season theme.
let themesDrawn = false;
function drawTheme(s) {
  $("themetab").hidden = !s.theme;
  if (!s.theme) { if (!$("theme").hidden) showTab("mods"); return; }
  const st = s.theme_status, fresh = st && Date.now() / 1000 - st.updated < 15;
  if (!themesDrawn && s.themes.length) {
    themesDrawn = true;
    $("themes").innerHTML = "<tr><th>Season</th><th>Theme</th><th>Buffs</th><th></th></tr>" + s.themes.map(t =>
      `<tr data-season="${t.season}"><td>${t.season}</td><td>${esc(t.name)}</td><td class="n">${esc(t.buffs)}</td>` +
      `<td><button data-theme="${t.season}">Use</button></td></tr>`).join("");
  }
  if (!s.themes.length) $("themes").innerHTML = "<tr><td>The list of themes appears once the game has started with this mod.</td></tr>";
  document.querySelectorAll("#themes tr[data-season]").forEach(r => r.classList.toggle("on", !!st && String(st.season) === r.dataset.season));
  $("themestate").textContent = st ? (st.message || "") + (s.running ? "" : " The game is not running; a request waits until it starts.") :
    "Start the game to switch themes. A request made now waits until it starts.";
}
$("theme").addEventListener("click", async e => {
  const b = e.target.closest("button[data-theme]");
  if (!b) return;
  const r = await (await fetch(`/theme?t=${T}`, {method: "POST", body: JSON.stringify({request: b.dataset.theme})})).json();
  $("themestate").textContent = r.error ? r.error : "Sent. The game switches within a second.";
});

// 1.0 arenas.
let arenasDrawn = "";
function drawArenas(s) {
  $("arenastab").hidden = !s.loose;
  if (!s.loose) { if (!$("arenas").hidden) showTab("mods"); return; }
  const a = s.arenas;
  $("arenastate").textContent = a.porting ? "Working… see the build output." :
    !a.disc ? "Put the 1.0 discs' contents in build/D3C1.0 first." :
    !a.ready ? (s.built ? "Set up once to read the two versions' layouts." : "Build first, then set up.") : "Ready.";
  $("arenasetup").disabled = a.porting || !a.disc || !s.built || s.running;
  $("arenaall").disabled = a.porting || !a.ready || s.running;
  const key = JSON.stringify([a, s.running]);
  if (key === arenasDrawn) return;
  arenasDrawn = key;
  $("arenalist").innerHTML = "<tr><th>Arena</th><th></th></tr>" + a.arenas.map(r =>
    `<tr><td>${esc(r.name)}</td><td><button data-port="${esc(r.name)}"${a.porting || !a.ready ? " disabled" : ""}>${r.ported ? "Port again" : "Port"}</button> ` +
    `<button data-arena="${esc(r.name)}"${!r.ported || s.running || a.porting ? " disabled" : ""}>Play</button></td></tr>`).join("");
}
$("arenas").addEventListener("click", async e => {
  const b = e.target.closest("button");
  if (!b) return;
  let r;
  if (b.id === "arenasetup") r = await (await fetch(`/port10?t=${T}`, {method: "POST", body: JSON.stringify({action: "setup"})})).json();
  else if (b.id === "arenaall") r = await (await fetch(`/port10?t=${T}`, {method: "POST", body: JSON.stringify({action: "portall"})})).json();
  else if (b.dataset.port) r = await (await fetch(`/port10?t=${T}`, {method: "POST", body: JSON.stringify({action: "port", arena: b.dataset.port})})).json();
  else if (b.dataset.arena) r = await (await fetch(`/play?t=${T}`, {method: "POST", body: playBody({world: b.dataset.arena})})).json();
  if (r && r.error) $("arenastate").textContent = r.error;
  else if (r && !b.dataset.arena) $("logbox").open = true;
});

// Picture filters.
const F_SLIDERS = ["strength", "vignette", "grain", "fringe", "crt", "tiltshift", "ao", "fog", "outline"];
let filtersDrawn = false, filterTimer = 0;
function drawFilters(s) {
  $("filterstab").hidden = !s.filters;
  if (!s.filters) { if (!$("filters").hidden) showTab("mods"); return; }
  if (filtersDrawn) return;
  filtersDrawn = true;
  $("f_look").innerHTML = ["none", "vivid", "gritty", "noir", "sepia", "warm", "cold", "bleach"].map(l =>
    `<option value="${l}">${l === "bleach" ? "bleach bypass" : l}</option>`).join("");
  $("f_pixel").innerHTML = [0, 2, 3, 4, 6, 8].map(n => `<option value="${n}">${n ? n + " px" : "off"}</option>`).join("");
  setFilters(s.filter_values);
}
function setFilters(v) {
  $("f_look").value = v.look; $("f_pixel").value = String(v.pixel | 0);
  F_SLIDERS.forEach(k => $("f_" + k).value = v[k]);
  $("f_retro").checked = !!v.retro; $("f_upscale").checked = !!v.upscale;
}
function sendFilters() {
  clearTimeout(filterTimer);
  filterTimer = setTimeout(async () => {
    const v = {look: $("f_look").value, pixel: +$("f_pixel").value, retro: $("f_retro").checked, upscale: $("f_upscale").checked};
    F_SLIDERS.forEach(k => v[k] = +$("f_" + k).value);
    const r = await (await fetch(`/filters?t=${T}`, {method: "POST", body: JSON.stringify(v)})).json();
    $("filterstate").textContent = r.error ? r.error : "Sent.";
  }, 150);
}
$("filters").addEventListener("input", sendFilters);
$("f_reset").addEventListener("click", () => {
  setFilters({look: "none", strength: 1, pixel: 0, retro: 0, upscale: 0, vignette: 0, grain: 0, fringe: 0, crt: 0, tiltshift: 0, ao: 0, fog: 0, outline: 0});
  sendFilters();
});

// Secret worlds.
let secretsDrawn = "";
function drawSecrets(s) {
  $("secretstab").hidden = !s.secrets;
  if (!s.secrets) { if (!$("secrets").hidden) showTab("mods"); return; }
  $("secretstate").textContent = !s.built ? "Build first." : s.running ? "The game is running; quit it to start another world." : "Ready.";
  const key = JSON.stringify([s.built, s.running, s.building]);
  if (key === secretsDrawn) return;
  secretsDrawn = key;
  const off = !s.built || s.running || s.building;
  $("secretlist").innerHTML = "<tr><th>World</th><th></th><th></th></tr>" + s.secret_worlds.map(w =>
    `<tr><td>${esc(w.title)}<br><span class="n">${esc(w.name)}</span></td><td>${esc(w.text)}</td>` +
    `<td><button data-world="${esc(w.name)}"${off ? " disabled" : ""}>Play</button></td></tr>`).join("");
}
$("secrets").addEventListener("click", async e => {
  const b = e.target.closest("button[data-world]");
  if (!b) return;
  const r = await (await fetch(`/play?t=${T}`, {method: "POST", body: playBody({world: b.dataset.world})})).json();
  $("secretstate").textContent = r.error ? r.error : "Starting…";
});

// Build and play.
async function poll() {
  let s;
  try { s = await (await fetch(`/state?t=${T}&from=${shown}`)).json(); }
  catch (e) { $("status").textContent = "The helper program has stopped. Run Mods.command (Mods.bat on Windows) again."; $("status").className = "bad"; return; }
  built = s.values;
  if (!drawn || s.build !== drawnBuild) {
    mods = s.mods;
    drawMods(s.values);
    if (drawn) { items = null; cheatsShown = false; themesDrawn = false; arm = null; armShown = false; armCls = null; }  // another build has its own save folder
    drawn = true; drawnBuild = s.build;
    $("version").innerHTML = s.builds.map(b => `<option value="${esc(b.id)}"${b.id === s.build ? " selected" : ""}${b.available === false ? " disabled" : ""}>${esc(b.label)}</option>`).join("");
    $("versionbox").hidden = s.builds.length < 2;
  }
  const chosen = s.builds.find(b => b.id === s.build);
  $("versionnote").textContent = chosen ? chosen.note : "";
  sync();
  $("version").disabled = s.building || s.running;
  drawCheats(s);
  drawArmoryTab(s);
  drawTheme(s);
  drawArenas(s);
  drawSecrets(s);
  drawFilters(s);
  if (s.lines.length) {
    const log = $("log");
    log.textContent += s.lines.join("\n") + "\n"; shown += s.lines.length; log.scrollTop = log.scrollHeight;
  }
  if (s.building && !wasBuilding) $("logbox").open = true;
  // A build can fail between two looks (a missing package, say): open the output then too.
  if (!s.building && s.result === "failed" && (wasBuilding || lastResult !== "failed")) $("logbox").open = true;
  wasBuilding = s.building; lastResult = s.result;
  $("build").disabled = s.building || s.arenas.porting;
  $("play").disabled = s.building || !s.built || s.running;
  $("play").textContent = s.running ? "Running" : "Start game";
  const st = $("status");
  if (s.building) { st.textContent = "Building…"; st.className = ""; }
  else if (s.result === "ok") { st.textContent = "Built. Ready to play."; st.className = "ok"; }
  else if (s.result === "failed") { st.textContent = "Build failed. See the build output."; st.className = "bad"; }
  else if (!s.built) { st.textContent = "Not built yet."; st.className = ""; }
  else { st.textContent = s.running ? "The game is running." : "Built."; st.className = ""; }
  setTimeout(poll, s.building ? 400 : 1000);
}
$("build").addEventListener("click", async e => {
  e.preventDefault();
  const r = await (await fetch(`/build?t=${T}`, {method: "POST", body: JSON.stringify(formValues())})).json();
  if (r.error) { $("status").textContent = r.error; $("status").className = "bad"; }
});
$("version").addEventListener("change", async e => {
  const r = await (await fetch(`/select?t=${T}`, {method: "POST", body: JSON.stringify({build: e.target.value})})).json();
  if (r.error) { $("status").textContent = r.error; $("status").className = "bad"; }
});
$("play").addEventListener("click", async e => {
  e.preventDefault();
  const r = await (await fetch(`/play?t=${T}`, {method: "POST", body: playBody()})).json();
  if (r.error) { $("status").textContent = r.error; $("status").className = "bad"; }
});
$("fullscreen").checked = localStorage.getItem("d3-fullscreen") === "1";
$("fullscreen").addEventListener("change", e => localStorage.setItem("d3-fullscreen", e.target.checked ? "1" : "0"));
poll();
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
        # Only this computer's browser, on the address printed at start-up.
        host = self.headers.get("Host", "")
        return re.search(r"[?&]t=" + re.escape(TOKEN) + r"(&|$)", self.path) and host.split(":")[0] in ("127.0.0.1", "localhost")

    def do_GET(self):
        if not self.allowed():
            return self.send({"error": "not allowed"}, code=403)
        if self.path.startswith("/state"):
            start = int((re.search(r"from=(\d+)", self.path) or [0, 0])[1])
            with lock:
                state["last_seen"], state["seen"] = time.time(), True
                body = {"lines": state["log"][start:], "building": state["building"], "result": state["result"]}
            values = current_values()
            body.update(mods=mods(), values=values, built=game_path().exists(), running=game_running(),
                        builds=versions(), build=current_version(),
                        cheats=bool(values.get("D3_MOD_CHEATS")), cheat_status=cheats_status(),
                        theme=theme_built(values), theme_status=read_json(theme_dir() / "status.json", None),
                        themes=read_json(theme_dir() / "themes.json", []),
                        rules=[{"name": n, "title": t, "text": d, "normal": on} for n, t, d, on in RULES], rule_states=read_rules(),
                        loose=bool(values.get("D3_MOD_LOOSE_FILES")) and current_version() in CURRENT, arenas=arenas_status(),
                        # D3_LOAD_WORLD is read by dev.cpp, built with any of these (DecompSources.cmake).
                        secrets=current_version() in CURRENT and any(values.get(k) for k in
                            ("D3_MOD_LOAD_WORLD", "D3_MOD_BLIZZCON", "D3_MOD_DEV_TOOLS", "D3_MOD_LOOSE_FILES")),
                        secret_worlds=[{"name": n, "title": t, "text": d} for n, t, d in SECRET_WORLDS],
                        filters=bool(values.get("D3_MOD_FILTERS")) and current_version() in CURRENT, filter_values=read_filters())
            return self.send(body)
        if self.path.startswith("/armory"):
            return self.send({"catalogue": read_json(cheats_dir() / "armory.json", None),
                              "hero": read_json(cheats_dir() / "loadouts.json", None), "designs": read_designs()})
        if self.path.startswith("/items"):
            try:
                return self.send((cheats_dir() / "items.json").read_bytes())
            except OSError:
                return self.send([])
        return self.send(PAGE.encode(), "text/html; charset=utf-8")

    def do_POST(self):
        global game
        if not self.allowed():
            return self.send({"error": "not allowed"}, code=403)
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else b""
        if self.path.startswith("/build"):
            try:
                asked = json.loads(body or b"{}")
            except ValueError:
                return self.send({"error": "bad request"}, code=400)
            values = {}
            for m in mods():
                v = str(asked.get(m["id"], "")).strip()
                if v and not re.match(m["pattern"], v):
                    return self.send({"error": f"{m['title']}: '{v}' is not a valid value."})
                values[m["id"]] = v
            if game_running():
                return self.send({"error": "Close the game before building."})
            with lock:
                if state["building"] or state.get("porting"):
                    return self.send({"error": "A build is already running."})
                state["building"], state["result"] = True, ""
            threading.Thread(target=build, args=(current_version(), values), daemon=True).start()
            return self.send({"ok": True})
        if self.path.startswith("/cheat"):
            try:
                command = str(json.loads(body or b"{}").get("command", "")).strip()
            except ValueError:
                command = ""
            if not CHEAT.match(command):
                return self.send({"error": "That is not a cheat the game understands."}, code=400)
            folder = cheats_dir()
            folder.mkdir(parents=True, exist_ok=True)
            with open(folder / "commands.txt", "a") as f:
                f.write(command + "\n")
            return self.send({"ok": True})
        if self.path.startswith("/armorysave") or self.path.startswith("/armorysend"):
            try:
                asked = json.loads(body or b"{}")
                player_class, slot = clean_int(asked.get("class"), -1, 6, -1), clean_int(asked.get("slot"), 0, 5, 0)
            except (ValueError, AttributeError):
                player_class, slot = -1, 0
            if player_class < 0 or not 1 <= slot <= 5:
                return self.send({"error": "unknown class or armory slot"}, code=400)
            loadout = clean_loadout(asked.get("loadout"))
            designs = read_designs()
            designs[str(player_class)][slot - 1] = loadout
            folder = armory_dir()
            folder.mkdir(parents=True, exist_ok=True)
            temporary = folder / "designs.json.tmp"
            temporary.write_text(json.dumps(designs, indent=1))
            temporary.replace(folder / "designs.json")
            if self.path.startswith("/armorysend"):
                temporary = folder / f"{slot}.txt.tmp"
                temporary.write_text(armory_text(loadout, player_class))
                temporary.replace(folder / f"{slot}.txt")
                with open(cheats_dir() / "commands.txt", "a") as f:
                    f.write(f"armory {slot}{' equip' if asked.get('equip') else ''}\n")
            return self.send({"ok": True, "loadout": loadout})
        if self.path.startswith("/theme"):
            try:
                request = str(json.loads(body or b"{}").get("request", "")).strip()
            except (ValueError, AttributeError):
                request = ""
            if not THEME.match(request):
                return self.send({"error": "That is not a season theme the game knows."}, code=400)
            folder = theme_dir()
            folder.mkdir(parents=True, exist_ok=True)
            temporary = folder / "request.txt.tmp"
            temporary.write_text(request + "\n")
            temporary.replace(folder / "request.txt")
            return self.send({"ok": True})
        if self.path.startswith("/filters"):
            try:
                asked = json.loads(body or b"{}")
                if not isinstance(asked, dict):
                    raise ValueError
            except ValueError:
                return self.send({"error": "bad request"}, code=400)
            write_filters(asked)
            return self.send({"ok": True})
        if self.path.startswith("/rules"):
            try:
                asked = json.loads(body or b"{}")
                name, value = str(asked.get("name", "")), str(asked.get("state", ""))
            except (ValueError, AttributeError):
                name, value = "", ""
            if name not in RULE_NAMES or value not in ("default", "on", "off"):
                return self.send({"error": "unknown rule"}, code=400)
            states = read_rules()
            states.pop(name, None)
            if value != "default":
                states[name] = value
            folder = cheats_dir()
            folder.mkdir(parents=True, exist_ok=True)
            temporary = folder / "rules.txt.tmp"
            temporary.write_text("".join(f"{n} {v}\n" for n, v in states.items()))
            temporary.replace(folder / "rules.txt")
            return self.send({"ok": True})
        if self.path.startswith("/select"):
            try:
                chosen = str(json.loads(body or b"{}").get("build", ""))
            except ValueError:
                chosen = ""
            if chosen not in VERSIONS:
                return self.send({"error": "unknown game version"}, code=400)
            if chosen not in AVAILABLE:
                return self.send({"error": f"{VERSIONS[chosen]} builds on macOS only."})
            if game_running():
                return self.send({"error": "Close the game before switching versions."})
            with lock:
                if state["building"]:
                    return self.send({"error": "Wait for the build to finish."})
                state["version"], state["result"] = chosen, ""
            return self.send({"ok": True})
        if self.path.startswith("/port10"):
            try:
                asked = json.loads(body or b"{}")
                action, arena = str(asked.get("action", "")), str(asked.get("arena", ""))
            except (ValueError, AttributeError):
                action, arena = "", ""
            if action == "setup":
                if not game_path().exists():
                    return self.send({"error": "Build first."})
                arguments = ["setup", "--d3", str(game_path())]
            elif action == "port" and arena in ARENAS:
                arguments = ["port", arena, "--out", str(save_dir() / "loose")]
            elif action == "portall":
                arguments = ["port", *ARENAS, "--out", str(save_dir() / "loose")]
            else:
                return self.send({"error": "unknown request"}, code=400)
            if game_running():
                return self.send({"error": "Close the game first."})
            with lock:
                if state["building"] or state.get("porting"):
                    return self.send({"error": "Wait for the current job to finish."})
                state["porting"] = True
            threading.Thread(target=port10, args=(arguments,), daemon=True).start()
            return self.send({"ok": True})
        if self.path.startswith("/play"):
            if state["building"] or state.get("porting") or not game_path().exists():
                return self.send({"error": "Build first."})
            try:
                asked = json.loads(body or b"{}")
                world = str(asked.get("world", ""))
                fullscreen = asked.get("fullscreen")
            except (ValueError, AttributeError):
                world, fullscreen = "", None
            if world and world not in ARENAS and world not in SECRET_NAMES:
                return self.send({"error": "unknown world"}, code=400)
            if not game_running():
                translate_shaders()
                # The game's output, including the crash handler's call stack, goes to
                # game.log in the build directory; the run before is kept as game.prev.log.
                log = current_build() / "game.log"
                if log.exists():
                    log.replace(log.with_name("game.prev.log"))
                with open(log, "wb") as out:
                    env = dict(os.environ)
                    if world:
                        env["D3_LOAD_WORLD"] = world  # src/mods/dev.cpp
                    if isinstance(fullscreen, bool):
                        env["D3_WINDOWED"] = "0" if fullscreen else "1"  # src/host/window.cpp
                    detach = ({"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if HOST == "windows"
                              else {"start_new_session": True})
                    game = subprocess.Popen([str(game_path())], cwd=ROOT, stdout=out, stderr=subprocess.STDOUT,
                                            env=env, **detach)
            return self.send({"ok": True})
        return self.send({"error": "unknown"}, code=404)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=0, help="port to serve on (default: any free one)")
    ap.add_argument("--no-open", action="store_true", help="do not open the browser")
    ap.add_argument("--version", choices=sorted(VERSIONS), default="2.7.7", help="game version selected at start")
    args = ap.parse_args()
    state["version"] = args.version
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    url = f"http://127.0.0.1:{server.server_address[1]}/?t={TOKEN}"
    print(f"Mods page: {url}\nClose the page (or press Ctrl-C here) to stop.", flush=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    if not args.no_open:
        webbrowser.open(url)
    try:
        while True:
            time.sleep(1)
            with lock:
                gone = state["seen"] and not state["building"] and time.time() - state["last_seen"] > 20
            if gone:
                print("The page was closed; stopping.")
                break
    except KeyboardInterrupt:
        pass
    server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
