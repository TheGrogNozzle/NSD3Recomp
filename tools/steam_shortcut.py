# SPDX-License-Identifier: GPL-3.0-or-later
"""steam_shortcut.py: adds the game to Steam as a non-Steam game, with its artwork.

    python3 steam_shortcut.py [--data <data>] [--exe <program>] [--name <name>]
                              [--portrait <image>] [--wide <image>] [--hero <image>]
                              [--logo <image>] [--icon <image>] [--launch-options <text>]
                              [--steam <Steam folder>] [--user <account id>] [--force]

NSD3Recomp.exe --steam-shortcut, NSD3Recomp.sh --steam-shortcut and the Windows setup window's
"Add to Steam" button run it. It writes an entry in the Steam account's shortcuts.vdf that
starts the release's own program (NSD3Recomp.exe, the AppImage or NSD3Recomp.sh: never the built
game, so the launcher keeps building it after an update), and the library artwork in the
account's grid folder:

    <appid>p.png       the library's portrait capsule, 600x900
    <appid>.png        the wide capsule, 920x430
    <appid>_hero.png   the banner at the top of the game's page, 1920x620
    <appid>_logo.png   a logo over the banner (only one the player chooses)
    <appid>_icon.png   the shortcut's icon

No artwork comes with this project. It is made on the player's PC from their own copy: a PS4
copy's sce_sys/pic1.png (or pic0.png), its home-screen background, and icon0.png, its tile,
from the folders the setup was given (<data>/built.txt; a .zar is read in place). A Switch copy
as the setup takes it has no such pictures, so its artwork is a plain dark background with this
project's own icon. --portrait, --wide, --hero, --logo and --icon take the player's own images
(PNG or JPEG, used as they are) in place of any of them.

Steam reads shortcuts.vdf when it starts and writes it when it exits, so Steam must be closed
while this runs; it says so and changes nothing when Steam is running (--force writes anyway).
The file is backed up first as shortcuts.vdf.bak. Running it again updates the same entry.

Exit codes: 0 added or updated, 2 Steam or the program not found, 3 Steam is running.
"""
import argparse
import binascii
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import zlib

HERE = pathlib.Path(os.path.abspath(__file__)).parent   # not resolved: src\recomp may be a junction
# <release>/src/recomp/tools in a release.
RELEASE = HERE.parent.parent.parent if HERE.parent.parent.name == "src" else None
NAME = "Diablo III (NSD3Recomp)"
STEAM_ID64_BASE = 76561197960265728

# --- PNG: just enough to read the copy's pictures and write the artwork -----------------------


def png_read(data):
    """(width, height, RGBA bytearray) of a PNG: 8 or 16 bits, any colour type, not interlaced."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    at, idat, palette, trns = 8, [], None, None
    width = height = depth = ctype = 0
    while at + 8 <= len(data):
        n, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + n]
        at += 12 + n
        if kind == b"IHDR":
            width, height, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if interlace or depth not in (8, 16) and not (ctype == 3 and depth == 8):
                raise ValueError("an interlaced or low bit-depth PNG")
        elif kind == b"PLTE":
            palette = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bpp = channels * depth // 8
    stride = width * bpp
    raw = zlib.decompress(b"".join(idat))
    out = bytearray(stride * height)
    prev = bytearray(stride)
    pos = 0
    for y in range(height):
        f = raw[pos]
        line = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride
        if f == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif f == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif f == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    if depth == 16:
        out = out[0::2]
    rgba = bytearray(width * height * 4)
    if ctype == 6:
        rgba[:] = out
    elif ctype == 2:
        rgba[0::4], rgba[1::4], rgba[2::4] = out[0::3], out[1::3], out[2::3]
        rgba[3::4] = b"\xff" * (width * height)
    elif ctype == 0:
        rgba[0::4] = rgba[1::4] = rgba[2::4] = out
        rgba[3::4] = b"\xff" * (width * height)
    elif ctype == 4:
        rgba[0::4] = rgba[1::4] = rgba[2::4] = out[0::2]
        rgba[3::4] = out[1::2]
    else:
        alpha = trns or b""
        for i, index in enumerate(out):
            rgba[i * 4:i * 4 + 3] = palette[index * 3:index * 3 + 3]
            rgba[i * 4 + 3] = alpha[index] if index < len(alpha) else 255
    return width, height, rgba


def png_write(width, height, rgba):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", binascii.crc32(kind + body) & 0xFFFFFFFF)
    stride = width * 4
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw += rgba[y * stride:(y + 1) * stride]
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


class Image:
    def __init__(self, width, height, rgba=None, fill=(0, 0, 0, 255)):
        self.w, self.h = width, height
        self.px = rgba if rgba is not None else bytearray(bytes(fill) * (width * height))

    @staticmethod
    def load(data):
        return Image(*png_read(data))

    def png(self):
        return png_write(self.w, self.h, self.px)

    def crop(self, x, y, w, h):
        out = bytearray(w * h * 4)
        for row in range(h):
            src = ((y + row) * self.w + x) * 4
            out[row * w * 4:(row + 1) * w * 4] = self.px[src:src + w * 4]
        return Image(w, h, out)

    def cover(self, w, h):
        """Cropped about the middle to w:h, then scaled to w x h."""
        if self.w * h > self.h * w:
            cw, ch = max(1, self.h * w // h), self.h
        else:
            cw, ch = self.w, max(1, self.w * h // w)
        return self.crop((self.w - cw) // 2, (self.h - ch) // 2, cw, ch).scale(w, h)

    def scale(self, w, h):
        """Each output pixel the average of the source pixels it covers (or the nearest, when
        growing): good enough for pictures shrunk to a capsule."""
        if (w, h) == (self.w, self.h):
            return self
        out = bytearray(w * h * 4)
        xs = [(x * self.w // w, max(x * self.w // w + 1, (x + 1) * self.w // w)) for x in range(w)]
        src, sw = self.px, self.w
        for y in range(h):
            y0 = y * self.h // h
            y1 = max(y0 + 1, (y + 1) * self.h // h)
            rows = range(y0, y1)
            o = y * w * 4
            for x0, x1 in xs:
                r = g = b = a = 0
                for sy in rows:
                    base = sy * sw * 4
                    for i in range(base + x0 * 4, base + x1 * 4, 4):
                        r += src[i]
                        g += src[i + 1]
                        b += src[i + 2]
                        a += src[i + 3]
                n = (x1 - x0) * (y1 - y0)
                out[o:o + 4] = bytes((r // n, g // n, b // n, a // n))
                o += 4
        return Image(w, h, out)

    def paste(self, other, x, y):
        """Draws other over this one at (x, y), blending by its alpha."""
        for row in range(other.h):
            ty = y + row
            if not 0 <= ty < self.h:
                continue
            for col in range(other.w):
                tx = x + col
                if not 0 <= tx < self.w:
                    continue
                s = (row * other.w + col) * 4
                d = (ty * self.w + tx) * 4
                a = other.px[s + 3]
                if a == 255:
                    self.px[d:d + 3] = other.px[s:s + 3]
                elif a:
                    for k in range(3):
                        self.px[d + k] = (other.px[s + k] * a + self.px[d + k] * (255 - a)) // 255
        return self

    def darken(self, top, bottom):
        """Shades the picture from <top> to <bottom> (0 none, 255 black) down its height."""
        for y in range(self.h):
            keep = 255 - (top + (bottom - top) * y // max(1, self.h - 1))
            for i in range((y * self.w) * 4, (y + 1) * self.w * 4, 4):
                self.px[i] = self.px[i] * keep // 255
                self.px[i + 1] = self.px[i + 1] * keep // 255
                self.px[i + 2] = self.px[i + 2] * keep // 255
        return self


def gradient(w, h):
    """The plain background when the copy has no pictures: dark red to near black."""
    px = bytearray(w * h * 4)
    for y in range(h):
        t = y / max(1, h - 1)
        row = bytes((int(70 * (1 - t) + 14 * t), int(12 * (1 - t) + 10 * t), int(12 * (1 - t) + 12 * t), 255)) * w
        px[y * w * 4:(y + 1) * w * 4] = row
    return Image(w, h, px)


# --- the player's copy ------------------------------------------------------------------------


def _zar():
    sys.path.insert(0, str(HERE / "ps4"))
    try:
        import zar
        return zar
    except Exception:
        return None


def read_copy_file(path):
    """The bytes of a file, also one inside a .zar (tools/ps4/zar.py), or None."""
    path = str(path)
    if os.path.isfile(path):
        with open(path, "rb") as f:
            return f.read()
    zar = _zar()
    if zar and ".zar" in path.lower():
        try:
            if zar.isfile(path):
                with zar.open_file(path) as f:
                    return f.read()
        except Exception:
            return None
    return None


def built_copy(data):
    """The folders the setup built from (built.txt's "copy"), for each game folder under data."""
    found = []
    for folder in (data, data / "ps4", data / "switch"):
        try:
            stamp = json.loads((folder / "built.txt").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        copy = stamp.get("copy") or []
        if isinstance(copy, str):
            copy = [copy]
        found.append((folder, [c for c in copy if c]))
    return found


def copy_pictures(copies):
    """(background, tile) PNG bytes from a PS4 copy's sce_sys, either None."""
    places = []
    for copy in copies:
        places.append(copy)
        for suffix in ("-patch", "-UPDATE", "-patch.zar", "-UPDATE.zar"):
            stem = copy[:-4] if copy.lower().endswith(".zar") else copy
            places.append(stem + suffix)
    background = tile = None
    for place in places:
        for name in ("pic1.png", "pic0.png"):
            background = background or read_copy_file(os.path.join(place, "sce_sys", name))
        tile = tile or read_copy_file(os.path.join(place, "sce_sys", "icon0.png"))
    return background, tile


def make_artwork(background, tile):
    """{kind: PNG bytes} for portrait, wide, hero and icon, from the copy's pictures or not."""
    own_icon = HERE / "release" / "nsd3recomp.png"
    bg = Image.load(background) if background else None
    icon = Image.load(tile) if tile else Image.load(own_icon.read_bytes()) if own_icon.is_file() else None
    art = {}
    for kind, (w, h), size in (("portrait", (600, 900), 440), ("wide", (920, 430), 300), ("hero", (1920, 620), 0)):
        canvas = bg.cover(w, h).darken(40, 120) if bg else gradient(w, h)
        if size and icon:
            canvas.paste(icon.scale(size, size), (w - size) // 2, (h - size) // 2)
        art[kind] = canvas.png()
    if icon:
        art["icon"] = icon.scale(256, 256).png()
    return art


# --- Steam ------------------------------------------------------------------------------------


def steam_folders():
    found = []
    if sys.platform == "win32":
        try:
            import winreg
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as key:
                found.append(winreg.QueryValueEx(key, "SteamPath")[0])
        except OSError:
            pass
        for env in ("ProgramFiles(x86)", "ProgramFiles"):
            if os.environ.get(env):
                found.append(os.path.join(os.environ[env], "Steam"))
    elif sys.platform == "darwin":
        found.append(os.path.expanduser("~/Library/Application Support/Steam"))
    else:
        home = os.path.expanduser("~")
        found += [os.path.join(home, ".steam", "steam"), os.path.join(home, ".local", "share", "Steam"),
                  os.path.join(home, ".var", "app", "com.valvesoftware.Steam", ".local", "share", "Steam"),
                  os.path.join(home, "snap", "steam", "common", ".local", "share", "Steam")]
    seen, out = set(), []
    for f in found:
        p = pathlib.Path(f)
        if (p / "userdata").is_dir():
            key = os.path.realpath(p)
            if key not in seen:
                seen.add(key)
                out.append(p)
    return out


def text_vdf(text):
    """A text VDF (loginusers.vdf) as nested dicts."""
    tokens, i = [], 0
    while i < len(text):
        c = text[i]
        if c == '"':
            j, s = i + 1, []
            while j < len(text) and text[j] != '"':
                if text[j] == "\\" and j + 1 < len(text):
                    j += 1
                s.append(text[j])
                j += 1
            tokens.append("".join(s))
            i = j + 1
        elif c in "{}":
            tokens.append(c)
            i += 1
        else:
            i += 1
    root, stack, key = {}, [], None
    node = root
    for t in tokens:
        if t == "{":
            child = {}
            node[key] = child
            stack.append(node)
            node, key = child, None
        elif t == "}":
            node = stack.pop() if stack else root
        elif key is None:
            key = t
        else:
            node[key] = t
            key = None
    return root


def steam_user(steam, wanted):
    """The account folder (userdata/<id>) to add to: --user, else the one Steam last signed in."""
    users = sorted(p for p in (steam / "userdata").iterdir() if p.is_dir() and p.name.isdigit() and p.name != "0")
    if wanted:
        return next((u for u in users if u.name == str(wanted)), None)
    try:
        logins = text_vdf((steam / "config" / "loginusers.vdf").read_text(encoding="utf-8", errors="replace"))
        for id64, info in (logins.get("users") or {}).items():
            if isinstance(info, dict) and str(info.get("MostRecent", info.get("mostrecent", "0"))) == "1":
                account = str(int(id64) - STEAM_ID64_BASE)
                for u in users:
                    if u.name == account:
                        return u
    except (OSError, ValueError):
        pass
    # The account whose settings changed last.
    return max(users, key=lambda u: (u / "config").stat().st_mtime if (u / "config").exists() else 0, default=None)


def steam_running():
    try:
        if sys.platform == "win32":
            out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq steam.exe", "/NH"], capture_output=True, text=True,
                                 creationflags=0x08000000).stdout
            return "steam.exe" in out.lower()
        names = ["steam_osx"] if sys.platform == "darwin" else ["steam", "steamwebhelper"]
        return any(subprocess.run(["pgrep", "-x", n], capture_output=True).returncode == 0 for n in names)
    except OSError:
        return False


# Binary VDF (shortcuts.vdf): 0x00 a map, 0x01 a string, 0x02 a 32-bit number, 0x07 a 64-bit
# one, 0x08 the end of a map. Keys keep their order.
def bvdf_read(data, at=0):
    out = {}
    while at < len(data):
        kind = data[at]
        at += 1
        if kind == 8:
            return out, at
        end = data.index(b"\0", at)
        key = data[at:end].decode("utf-8", "replace")
        at = end + 1
        if kind == 0:
            out[key], at = bvdf_read(data, at)
        elif kind == 1:
            end = data.index(b"\0", at)
            out[key] = data[at:end].decode("utf-8", "replace")
            at = end + 1
        elif kind == 2:
            out[key] = struct.unpack_from("<i", data, at)[0]
            at += 4
        elif kind == 7:
            out[key] = ("u64", struct.unpack_from("<Q", data, at)[0])
            at += 8
        else:
            raise ValueError("unknown entry type %d in shortcuts.vdf" % kind)
    return out, at


def bvdf_write(node):
    out = bytearray()
    for key, value in node.items():
        name = key.encode("utf-8") + b"\0"
        if isinstance(value, dict):
            out += b"\x00" + name + bvdf_write(value) + b"\x08"
        elif isinstance(value, tuple):
            out += b"\x07" + name + struct.pack("<Q", value[1])
        elif isinstance(value, int):
            out += b"\x02" + name + struct.pack("<i", value)
        else:
            out += b"\x01" + name + str(value).encode("utf-8") + b"\0"
    return bytes(out)


def shortcut_appid(exe, name):
    """Steam's id for a non-Steam game: from its quoted program and its name."""
    return (binascii.crc32((exe + name).encode("utf-8")) & 0xFFFFFFFF) | 0x80000000


def default_program():
    if not RELEASE:
        return None
    if sys.platform == "win32":
        names = ["NSD3Recomp.exe"]
    else:
        if os.environ.get("APPIMAGE"):
            return pathlib.Path(os.environ["APPIMAGE"])
        names = ["NSD3Recomp-linux-x64.AppImage", "NSD3Recomp.sh"]
    for n in names:
        if (RELEASE / n).is_file():
            return RELEASE / n
    return None


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--data", default="", help="the game's data folder (default: recompdata beside the program)")
    p.add_argument("--exe", default="", help="the program the shortcut starts (default: this release's)")
    p.add_argument("--name", default=NAME, help="the name in the Steam library")
    p.add_argument("--launch-options", default="", help="arguments for the program, such as --set fps_cap=120")
    for kind in ("portrait", "wide", "hero", "logo", "icon"):
        p.add_argument("--" + kind, default="", help="your own image for the " + kind + " artwork")
    p.add_argument("--steam", default="", help="the Steam folder (default: found)")
    p.add_argument("--user", default="", help="the Steam account id (userdata/<id>; default: the last signed in)")
    p.add_argument("--force", action="store_true", help="write even while Steam is running")
    a = p.parse_args(argv)

    exe = pathlib.Path(a.exe) if a.exe else default_program()
    if not exe or not exe.is_file():
        print("The program to start was not found: give it with --exe.")
        return 2
    exe = pathlib.Path(os.path.abspath(exe))
    steams = [pathlib.Path(a.steam)] if a.steam else steam_folders()
    steams = [s for s in steams if (s / "userdata").is_dir()]
    if not steams:
        print("Steam was not found on this computer. Install Steam and sign in once, then try again.")
        return 2
    user = steam_user(steams[0], a.user)
    if not user:
        print("No Steam account was found in %s: sign in to Steam once, then try again." % steams[0])
        return 2
    if not a.force and steam_running():
        print("Steam is running. Close it first (Steam > Exit, not only its window), then try again: "
              "Steam writes its list of non-Steam games when it exits, over a new one.")
        return 3

    data = pathlib.Path(a.data or os.environ.get("RECOMPLAUNCHER_DATA") or (exe.parent / "recompdata"))
    options = a.launch_options
    if os.path.abspath(data) != os.path.abspath(exe.parent / "recompdata"):
        options = ('--data="%s" ' % os.path.abspath(data) + options).strip()

    config = user / "config"
    config.mkdir(parents=True, exist_ok=True)
    vdf = config / "shortcuts.vdf"
    shortcuts = {}
    if vdf.is_file():
        raw = vdf.read_bytes()
        shutil.copy2(vdf, config / "shortcuts.vdf.bak")
        root, _ = bvdf_read(raw)
        shortcuts = root.get("shortcuts", {})
    quoted = '"%s"' % exe
    entry, key = None, None
    for k, v in shortcuts.items():
        if isinstance(v, dict) and (v.get("Exe", v.get("exe")) == quoted or v.get("AppName", v.get("appname")) == a.name):
            entry, key = v, k
            break
    appid = shortcut_appid(quoted, a.name)
    if entry and isinstance(entry.get("appid"), int):
        appid = entry["appid"] & 0xFFFFFFFF
    grid = config / "grid"
    grid.mkdir(exist_ok=True)

    # The artwork: the player's own images as they are, the rest made from their copy.
    copies = [c for _, cs in built_copy(data) for c in cs]
    background, tile = copy_pictures(copies)
    art = make_artwork(background, tile)
    names = {"portrait": "%dp", "wide": "%d", "hero": "%d_hero", "logo": "%d_logo", "icon": "%d_icon"}
    icon_path = ""
    for kind, pattern in names.items():
        own = getattr(a, kind)
        stem = grid / (pattern % appid)
        for old in (stem.with_suffix(".png"), stem.with_suffix(".jpg")):
            if old.exists() and (own or kind in art):
                old.unlink()
        if own:
            ext = ".jpg" if pathlib.Path(own).suffix.lower() in (".jpg", ".jpeg") else ".png"
            target = stem.with_suffix(ext)
            shutil.copyfile(own, target)
        elif kind in art:
            target = stem.with_suffix(".png")
            target.write_bytes(art[kind])
        else:
            continue
        if kind == "icon":
            icon_path = str(target)

    new = {
        "appid": appid - (1 << 32) if appid >= 1 << 31 else appid,
        "AppName": a.name,
        "Exe": quoted,
        "StartDir": '"%s"' % exe.parent,
        "icon": icon_path,
        "ShortcutPath": "",
        "LaunchOptions": options,
        "IsHidden": 0,
        "AllowDesktopConfig": 1,
        "AllowOverlay": 1,
        "OpenVR": 0,
        "Devkit": 0,
        "DevkitGameID": "",
        "DevkitOverrideAppID": 0,
        "LastPlayTime": 0,
        "FlatpakAppID": "",
        "tags": {},
    }
    if entry:
        # Keep what the player or Steam added (tags, play time, Steam Input settings).
        for k in list(entry):
            if k.lower() in {n.lower() for n in new} and k not in new:
                del entry[k]
        for k in ("LastPlayTime", "tags", "IsHidden"):
            if k in entry:
                new[k] = entry[k]
        entry.update(new)
    else:
        key = str(max([int(k) for k in shortcuts if k.isdigit()], default=-1) + 1)
        shortcuts[key] = new
    vdf.write_bytes(b"\x00shortcuts\x00" + bvdf_write(shortcuts) + b"\x08\x08")

    made = "from your copy's pictures" if background else "with a plain background (your copy has no pictures to use)"
    print("%s %s in Steam as \"%s\", with artwork %s. Start Steam: it is in your library."
          % ("Updated" if entry else "Added", exe.name, a.name, made))
    return 0


if __name__ == "__main__":
    sys.exit(main())
