#!/usr/bin/env python3
"""Make the Windows release: a portable zip that builds the game from the player's PS4 copy.

    python tools/release/make_release.py --version v0.2.0 --decomp ../NSDiablo3Decomp --out dist

Runs on Windows (the release workflow, .github/workflows/release.yml, runs it on GitHub's
Windows runner). It writes

    dist/NSD3Recomp-<version>-windows-x64.zip          the release
    dist/NSD3Recomp-<version>-toolchain-source.zip     the source of the GPL and LGPL programs in it

The zip holds no game files and no built game. Inside its one top folder:

    NSD3Recomp.exe            the program players start (tools/release/launcher.c): its
                              --prepare step builds the game from their copy, otherwise it plays
    Host Server.bat           hosts an online server (tools/release/host-server.bat, docs/HOSTING.md)
    recomplauncher.json       for RecompLauncher (recomplauncher.json at the top of the repo)
    README.txt, LICENSE.txt, THIRD-PARTY.txt
    release.txt               the version, and the commits of both repositories
    src/recomp/               this repository at that commit (git archive)
    src/decomp/               NSDiablo3Decomp at its commit (git archive)
    toolchain/                every tool the build needs, so the player installs nothing:
                              llvm-mingw, CMake, Ninja, Python (with numpy), SDL2, the Vulkan
                              headers, glslang, FFmpeg (an LGPL build), protoc 2.6.0, and the
                              shader translator (tools/ps4shader, built here)

Each download is checked against its SHA-256. The FFmpeg build is the newest LGPL 8.1 build of
BtbN/FFmpeg-Builds (their daily builds are deleted after a while, so none can be pinned); its
version and SHA-256 are written to THIRD-PARTY.txt, and its source goes in the source zip.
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
import io
import urllib.request
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import mods as mp  # noqa: E402  PS4SHADER_SOURCES: the translator's sources at their tested commits

# name: (url, sha256, license, source)
DOWNLOADS = {
    "llvm-mingw": ("https://github.com/mstorsjo/llvm-mingw/releases/download/20261117/llvm-mingw-20261117-ucrt-x86_64.zip",
                   "4d002e330a0f703625aa5ccbc37e96f8f824413e163bfc7336774aabd2c3a412",
                   "Apache-2.0 with LLVM exception (LLVM); mingw-w64: ZPL and others; ISC (scripts)",
                   "https://github.com/mstorsjo/llvm-mingw/releases/tag/20261117"),
    "cmake": ("https://github.com/Kitware/CMake/releases/download/v3.31.12/cmake-3.31.12-windows-x86_64.zip",
              "0c4baa40f28b3f8225eb3fdf6946c987b4fe901403b4eaf2fbbd9378100aaa0c",
              "BSD-3-Clause", "https://github.com/Kitware/CMake/releases/tag/v3.31.12"),
    "ninja": ("https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip",
              "07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65",
              "Apache-2.0", "https://github.com/ninja-build/ninja/releases/tag/v1.13.2"),
    "sdl2": ("https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.zip",
             "f15cff5fca62ec9381a016ef1d42a95c638cd72d2f226ba5781c76fe43dbd1ac",
             "Zlib", "https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10"),
    "glslang": ("https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-windows-x86_64-release.zip",
                "33ac52645145fe2f31f4d7bd451d9b5b8843a38d43efb8945aab49cc9fe28ae1",
                "BSD-3-Clause, BSD-2-Clause, MIT, Apache-2.0 (see its LICENSE.txt)",
                "https://github.com/KhronosGroup/glslang/releases/tag/16.7.0"),
    "protoc": ("https://github.com/protocolbuffers/protobuf/releases/download/v2.6.0/protoc-2.6.0-win32.zip",
               "ac837f5543ff5c318bb93d0306d12eecf1fba90001d9d6409aa18057bc6443da",
               "BSD-3-Clause", "https://github.com/protocolbuffers/protobuf/releases/tag/v2.6.0"),
    "python": ("https://api.nuget.org/v3-flatcontainer/python/3.14.10/python.3.14.10.nupkg",
               "f54ba67c9951c3d773ea47d2bb095150c037c399f0423a968bcda22809241784",
               "PSF-2.0 (and the licenses in its LICENSE.txt)", "https://www.python.org/downloads/release/python-31410/"),
}
# License files a download lacks: (url, sha256, where in the toolchain folder).
LICENSE_FILES = [
    ("https://raw.githubusercontent.com/KhronosGroup/glslang/16.7.0/LICENSE.txt",
     "17e70c676e1521ff3e4686f04a2053d93a7e28a33be8de7ec37ab0ff72feb677", "glslang/LICENSE.txt"),
]
VULKAN_HEADERS = ("https://github.com/KhronosGroup/Vulkan-Headers", "vulkan-sdk-1.4.363.0",
                  "6802bb4733b63ed5efd3adb308a6c885ef180ea1")
# zstd's source, whose decoder the game's build compiles to read a PS4 copy kept as a .zar
# (src/host/zar.cpp; CMakeLists.txt's D3_ZSTD_DIR): (url, sha256, version). The same version
# CMakeLists.txt downloads when there is no toolchain.
ZSTD = ("https://github.com/facebook/zstd/releases/download/v1.6.0/zstd-1.6.0.tar.gz",
        "2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8", "1.6.0")
FFMPEG_RELEASES = "https://api.github.com/repos/BtbN/FFmpeg-Builds/releases?per_page=10"
FFMPEG_SERIES = "8.1"
# Other targets' files in llvm-mingw, not needed to build for x86-64 (about two thirds of it).
OTHER_TARGETS = ("i686-w64-mingw32", "armv7-w64-mingw32", "aarch64-w64-mingw32", "arm64ec-w64-mingw32")


def say(line):
    print(line, flush=True)


def run(command, cwd=None, env=None):
    say("$ " + " ".join(str(c) for c in command))
    command = [str(c) for c in command]
    # Windows looks a program up on this program's PATH, not the one handed over.
    command[0] = shutil.which(command[0], path=(env or os.environ).get("PATH")) or command[0]
    subprocess.run(command, cwd=cwd, env=env, check=True)


def fetch(url, sha256, cache):
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / url.rsplit("/", 1)[1]
    if not path.exists() or hashlib.sha256(path.read_bytes()).hexdigest() != sha256:
        say(f"Downloading {url}")
        with urllib.request.urlopen(url, timeout=120) as response:
            path.write_bytes(response.read())
    got = hashlib.sha256(path.read_bytes()).hexdigest()
    if got != sha256:
        raise SystemExit(f"{url}: SHA-256 {got}, expected {sha256}")
    return path


def add_zstd(toolchain, cache, notices):
    """toolchain/zstd: zstd's lib/ folder and licences (source only; the game's build compiles
    the decoder from it)."""
    url, sha, version = ZSTD
    archive = fetch(url, sha, cache)
    say(f"Unpacking zstd {version}'s source")
    top = f"zstd-{version}/"
    with tarfile.open(archive) as t:
        for m in t.getmembers():
            rel = m.name[len(top):] if m.name.startswith(top) else ""
            if not m.isfile() or ".." in rel.split("/") or not (rel.startswith("lib/") or rel in ("LICENSE", "COPYING")):
                continue
            dest = toolchain / "zstd" / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(t.extractfile(m).read())
    notices.append(("zstd", url.rsplit("/", 1)[1], sha, "BSD-3-Clause (dual-licensed with GPL-2.0-only)",
                    f"https://github.com/facebook/zstd/releases/tag/v{version} (source; its decoder is built "
                    "into the game)"))


def add_imgui(toolchain, cache, notices):
    """toolchain/imgui: Dear ImGui's source for the overlay menu (src/host/overlay.cpp), the files
    and hashes cmake/Overlay.cmake lists, so a release builds it without a download."""
    import re
    text = (pathlib.Path(__file__).resolve().parents[2] / "cmake" / "Overlay.cmake").read_text()
    version = re.search(r'set\(D3_IMGUI_VERSION "([^"]+)"\)', text).group(1)
    files = re.findall(r'"([\w./]+) ([0-9a-f]{64})"', text)
    say(f"Dear ImGui {version}: {len(files)} files")
    for name, sha in files:
        url = f"https://raw.githubusercontent.com/ocornut/imgui/{version}/{name}"
        # Cached under a name of its own: several projects' files are called LICENSE.txt.
        path = cache / "imgui" / version / name
        if not path.exists() or hashlib.sha256(path.read_bytes()).hexdigest() != sha:
            path.parent.mkdir(parents=True, exist_ok=True)
            say(f"Downloading {url}")
            with urllib.request.urlopen(url, timeout=120) as response:
                path.write_bytes(response.read())
        got = hashlib.sha256(path.read_bytes()).hexdigest()
        if got != sha:
            raise SystemExit(f"{url}: SHA-256 {got}, expected {sha}")
        dest = toolchain / "imgui" / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, dest)
    notices.append(("imgui", version, "", "MIT", f"https://github.com/ocornut/imgui/tree/{version} (source; built into the "
                    "game for the overlay menu)"))


def unzip(archive, target, strip=True):
    """Unpacks a zip into target, without its one top folder when `strip`."""
    with zipfile.ZipFile(archive) as z:
        names = [n for n in z.namelist() if not n.endswith("/")]
        tops = {n.split("/", 1)[0] for n in z.namelist()}
        cut = strip and len(tops) == 1 and all("/" in n for n in names)
        for name in names:
            rel = name.split("/", 1)[1] if cut else name
            out = target / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            with z.open(name) as src, open(out, "wb") as dst:
                shutil.copyfileobj(src, dst)


def ffmpeg_latest(system="win64", ext="zip"):
    """The newest LGPL build of the FFmpeg series for `system` (BtbN's win64 or linux64):
    (url, sha256, version)."""
    request = urllib.request.Request(FFMPEG_RELEASES, headers={"Accept": "application/vnd.github+json"})
    if os.environ.get("GITHUB_TOKEN"):
        request.add_header("Authorization", "Bearer " + os.environ["GITHUB_TOKEN"])
    with urllib.request.urlopen(request, timeout=60) as response:
        releases = json.load(response)
    for release in releases:
        if not release["tag_name"].startswith("autobuild-"):
            continue
        for asset in release["assets"]:
            name = asset["name"]
            suffix = f"-{system}-lgpl-{FFMPEG_SERIES}.{ext}"
            if name.endswith(suffix) and (asset.get("digest") or "").startswith("sha256:"):
                version = name[len("ffmpeg-"):-len(suffix)]
                return asset["browser_download_url"], asset["digest"][7:], version
    raise SystemExit("No LGPL FFmpeg build found")


def git_archive(repo, commit, target):
    """The files of `commit` in `repo` into target, as `git archive` gives them."""
    data = subprocess.run(["git", "-C", str(repo), "archive", "--format=tar", commit], capture_output=True, check=True).stdout
    target.mkdir(parents=True, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        tar.extractall(target, filter="data")


def head(repo):
    return subprocess.run(["git", "-C", str(repo), "rev-parse", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()


def build_ps4shader(work, toolchain, env):
    """tools/ps4shader with llvm-mingw, from shadPS4's recompiler and SPIRV-Cross at the commits
    tools/mods.py names. Returns the source folders, for the source zip."""
    sources = {}
    for name, url, commit, submodules in mp.PS4SHADER_SOURCES:
        where = work / "ps4src" / name
        if not (where / ".git").exists():
            run(["git", "clone", "--filter=blob:none", url, where])
        run(["git", "-C", where, "checkout", "--force", commit])
        if submodules:
            run(["git", "-C", where, "submodule", "update", "--init", "--recursive", *submodules])
        sources[name] = (where, commit, submodules)
    build = work / "ps4shader-build"
    run(["cmake", "-S", ROOT / "tools" / "ps4shader", "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++",
         f"-DSHADPS4_DIR={sources['shadPS4'][0]}", f"-DSPIRV_CROSS_DIR={sources['SPIRV-Cross'][0]}"], env=env)
    run(["cmake", "--build", build, "--target", "ps4shader"], env=env)
    (toolchain / "ps4shader").mkdir(parents=True, exist_ok=True)
    shutil.copy2(build / "ps4shader.exe", toolchain / "ps4shader" / "ps4shader.exe")
    return sources


def licenses_in(folder, limit=12):
    found = []
    for path in sorted(folder.rglob("*")):
        name = path.name.lower()
        if path.is_file() and (name.startswith(("license", "copying", "notice")) or name in ("lgpl.txt",)):
            found.append(path)
    return found[:limit]


# Every file in the zips carries this date. A zip stores local times with no time zone, so the
# runner's times (UTC) would unzip as times in the future west of UTC, and Ninja would keep
# re-running CMake. A date long past has no such problem; tools/release.py builds afresh for
# each release, so the old date never hides a changed file from Ninja.
ZIP_DATE = (2020, 1, 1, 0, 0, 0)


def zip_folder(folder, out, top):
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for path in sorted(folder.rglob("*")):
            if path.is_file():
                info = zipfile.ZipInfo(f"{top}/{path.relative_to(folder).as_posix()}", ZIP_DATE)
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = (path.stat().st_mode & 0xFFFF) << 16
                with open(path, "rb") as src, z.open(info, "w") as dst:
                    shutil.copyfileobj(src, dst, 1 << 20)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--version", required=True, help="the release's tag, like v0.2.0")
    ap.add_argument("--decomp", required=True, type=pathlib.Path, help="the NSDiablo3Decomp checkout to ship")
    ap.add_argument("--out", type=pathlib.Path, default=ROOT / "dist")
    ap.add_argument("--work", type=pathlib.Path, default=ROOT / "build" / "release")
    args = ap.parse_args()
    if os.name != "nt":
        raise SystemExit("The Windows release is made on Windows (it builds the launcher and the shader translator there).")

    name = f"NSD3Recomp-{args.version}"
    stage = args.work / name
    if stage.exists():
        shutil.rmtree(stage)
    toolchain = stage / "toolchain"
    cache = args.work / "downloads"
    notices = []

    for tool, (url, sha, license, source) in DOWNLOADS.items():
        archive = fetch(url, sha, cache)
        target = toolchain / tool
        say(f"Unpacking {tool}")
        if tool == "python":
            with zipfile.ZipFile(archive) as z:
                for member in z.namelist():
                    if member.startswith("tools/") and not member.endswith("/"):
                        out = target / member[len("tools/"):]
                        out.parent.mkdir(parents=True, exist_ok=True)
                        out.write_bytes(z.read(member))
        elif tool == "protoc":
            unzip(archive, target / "bin", strip=False)
            (target / "bin" / "protoc.exe").rename(target / "bin" / mp.PROTOC)
        elif tool == "ninja":
            unzip(archive, target, strip=False)
        else:
            unzip(archive, target)
        notices.append((tool, url.rsplit("/", 1)[1], sha, license, source))

    for url, sha, where in LICENSE_FILES:
        shutil.copy2(fetch(url, sha, cache / "licenses" / where.split("/")[0]), toolchain / where)

    # Only what builds for x86-64.
    for other in OTHER_TARGETS:
        for path in [toolchain / "llvm-mingw" / other, *(toolchain / "llvm-mingw" / "bin").glob(other + "-*")]:
            if path.is_dir():
                shutil.rmtree(path)
            elif path.exists():
                path.unlink()
    for other in ("i686-w64-mingw32",):
        if (toolchain / "sdl2" / other).exists():
            shutil.rmtree(toolchain / "sdl2" / other)
    # glslang's programs: the pack calls glslangValidator.
    glslang_bin = toolchain / "glslang" / "bin"
    if not (glslang_bin / "glslangValidator.exe").exists() and (glslang_bin / "glslang.exe").exists():
        shutil.copy2(glslang_bin / "glslang.exe", glslang_bin / "glslangValidator.exe")

    url, sha, version = ffmpeg_latest()
    archive = fetch(url, sha, cache)
    say(f"Unpacking FFmpeg {version}")
    unzip(archive, toolchain / "ffmpeg")
    for extra in ("ffplay.exe",):
        (toolchain / "ffmpeg" / "bin" / extra).unlink(missing_ok=True)
    ffmpeg_commit = version.rsplit("-g", 1)[1] if "-g" in version else None
    notices.append(("ffmpeg", url.rsplit("/", 1)[1], sha, "LGPL-2.1-or-later (an LGPL build: no GPL parts)",
                    f"https://github.com/FFmpeg/FFmpeg/tree/{ffmpeg_commit or 'n' + FFMPEG_SERIES} "
                    "(built by https://github.com/BtbN/FFmpeg-Builds); source in the toolchain-source zip"))

    repo, tag, commit = VULKAN_HEADERS
    vk = args.work / "Vulkan-Headers"
    if not (vk / ".git").exists():
        run(["git", "clone", "--depth", "1", "--branch", tag, repo, vk])
    if head(vk) != commit:
        raise SystemExit(f"Vulkan-Headers {tag} is {head(vk)}, expected {commit}")
    shutil.copytree(vk / "include", toolchain / "vulkan-headers" / "include")
    shutil.copy2(vk / "LICENSE.md", toolchain / "vulkan-headers" / "LICENSE.md")
    notices.append(("vulkan-headers", tag, commit, "Apache-2.0 OR MIT", f"{repo}/tree/{tag}"))
    add_zstd(toolchain, cache, notices)
    add_imgui(toolchain, cache, notices)

    # The build's environment: the toolchain first on PATH, as tools/release.py sets it.
    env = dict(os.environ)
    env["PATH"] = os.pathsep.join(str(toolchain / p) for p in (
        "llvm-mingw/bin", "cmake/bin", "ninja", "python", "python/Scripts", "glslang/bin")) + os.pathsep + env["PATH"]

    python = toolchain / "python" / "python.exe"
    run([python, "-m", "pip", "install", "--no-warn-script-location", "--disable-pip-version-check",
         "-r", ROOT / "requirements.txt"], env=env)
    notices.append(("numpy", "(pip, into toolchain/python)", "", "BSD-3-Clause (its bundled libraries: see its "
                    "dist-info folder)", "https://numpy.org"))

    run([toolchain / "llvm-mingw" / "bin" / "clang.exe", "-O2", "-municode", "-mwindows", "-static",
         HERE / "launcher.c", "-o", stage / "NSD3Recomp.exe", "-lshell32", "-lcomctl32", "-lole32", "-luuid"],
        env=env)

    sources = build_ps4shader(args.work, toolchain, env)
    notices.append(("ps4shader", "built here from tools/ps4shader", "", "GPL-3.0-or-later as a whole (shadPS4's "
                    "recompiler is GPL-2.0-or-later; SPIRV-Cross Apache-2.0; sirit BSD-3-Clause; fmt, magic_enum, "
                    "half, robin-map MIT; Boost BSL-1.0; xbyak BSD-3-Clause)",
                    "; ".join(f"{url}/tree/{commit}" for _, url, commit, _ in mp.PS4SHADER_SOURCES)
                    + "; source in the toolchain-source zip"))

    recomp_commit, decomp_commit = head(ROOT), head(args.decomp)
    git_archive(ROOT, recomp_commit, stage / "src" / "recomp")
    git_archive(args.decomp, decomp_commit, stage / "src" / "decomp")
    (stage / "release.txt").write_text(f"NSD3Recomp {args.version}\nNSD3Recomp {recomp_commit}\n"
                                       f"NSDiablo3Decomp {decomp_commit}\n")
    shutil.copy2(ROOT / "recomplauncher.json", stage / "recomplauncher.json")
    shutil.copy2(HERE / "README.txt", stage / "README.txt")
    shutil.copy2(HERE / "host-server.bat", stage / "Host Server.bat")     # docs/HOSTING.md
    shutil.copy2(ROOT / "LICENSE", stage / "LICENSE.txt")

    lines = ["Third-party programs in toolchain/",
             "",
             "NSD3Recomp is GPL-3.0-or-later (LICENSE.txt). The tools below are shipped beside it, unchanged",
             "unless said, so that the game can be built on your PC. Each keeps its own license; their",
             "license files are in their folders, listed below. The source of the GPL and LGPL programs",
             f"(FFmpeg, and the shader translator's) is in NSD3Recomp-{args.version}-toolchain-source.zip on the",
             "same release page.",
             ""]
    for tool, file, sha, license, source in notices:
        lines += [f"{tool}", f"  file:    {file}"] + ([f"  sha256:  {sha}"] if sha else []) + [
            f"  license: {license}", f"  source:  {source}"]
        folder = toolchain / tool
        if folder.is_dir():
            lines += [f"  license file: {p.relative_to(stage).as_posix()}" for p in licenses_in(folder)]
        lines.append("")
    (stage / "THIRD-PARTY.txt").write_text("\n".join(lines))

    args.out.mkdir(parents=True, exist_ok=True)
    release = args.out / f"{name}-windows-x64.zip"
    say(f"Writing {release}")
    zip_folder(stage, release, name)

    # The GPL and LGPL programs' source.
    source_dir = args.work / "toolchain-source"
    if source_dir.exists():
        shutil.rmtree(source_dir)
    for src_name, (where, commit, submodules) in sources.items():
        git_archive(where, commit, source_dir / src_name)
        for sub in submodules:
            sub_commit = head(where / sub)
            git_archive(where / sub, sub_commit, source_dir / src_name / sub)
            # sirit's own submodule (SPIRV-Headers)
            for nested in (where / sub / "externals").glob("*") if (where / sub / "externals").is_dir() else []:
                if (nested / ".git").exists():
                    git_archive(nested, head(nested), source_dir / src_name / sub / "externals" / nested.name)
    if ffmpeg_commit:
        tarball = f"https://github.com/FFmpeg/FFmpeg/archive/{ffmpeg_commit}.tar.gz"
        say(f"Downloading {tarball}")
        with urllib.request.urlopen(tarball, timeout=300) as response:
            (source_dir / f"FFmpeg-{ffmpeg_commit}.tar.gz").write_bytes(response.read())
    (source_dir / "README.txt").write_text(
        f"The source of the GPL and LGPL programs in {name}-windows-x64.zip's toolchain folder.\n\n"
        "shadPS4/ and SPIRV-Cross/: tools/ps4shader's sources, at the commits tools/mods.py names; the\n"
        "translator itself is tools/ps4shader in src/recomp of the release. Built with that folder's\n"
        "CMakeLists.txt and the release's llvm-mingw (tools/release/make_release.py).\n"
        f"FFmpeg-<commit>.tar.gz: FFmpeg {version}, built by https://github.com/BtbN/FFmpeg-Builds (LGPL build).\n")
    source_zip = args.out / f"{name}-toolchain-source.zip"
    say(f"Writing {source_zip}")
    zip_folder(source_dir, source_zip, f"{name}-toolchain-source")
    for path in (release, source_zip):
        say(f"{path.name}: {path.stat().st_size >> 20} MB, sha256 {hashlib.sha256(path.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    main()
