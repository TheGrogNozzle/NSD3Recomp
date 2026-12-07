#!/usr/bin/env python3
"""Make the macOS release: a portable folder that builds the game from the player's PS4 copy.

    python3 tools/release/make_release_macos.py --version v0.2.0 --decomp ../NSDiablo3Decomp --out dist

The Mac counterpart of make_release_linux.py, for Macs with Apple silicon. Runs on macOS on
Apple silicon with Apple's Command Line Tools (the release workflow runs it on GitHub's macos-15
runner), git and make. It writes

    dist/NSD3Recomp-<version>-macos-arm64.zip                the release
    dist/NSD3Recomp-<version>-macos-arm64-toolchain-source.tar.xz
                                                            the source of its LGPL and GPL parts

The release holds no game files and no built game. Inside its one top folder:

    NSD3Recomp.sh           the program RecompLauncher starts (tools/release/NSD3Recomp.sh, the
                            Linux release's): builds the game the first time, then plays
    NSD3Recomp.command      the same, opened in Terminal by a double-click
    Host Server.command     hosts an online server in Terminal (NSD3Recomp.sh --host, docs/HOSTING.md)
    recomplauncher.json     for RecompLauncher (the same file as the other releases')
    README.txt, LICENSE.txt, THIRD-PARTY.txt, release.txt
    src/recomp/, src/decomp/  both repositories at their commits (git archive)
    toolchain/              every tool the build needs but Apple's compiler:
        llvm/               LLVM's static libc++ and its headers (from LLVM's own release),
                            which the game links in (see CMakeLists.txt's D3_LIBCXX_ROOT)
        sdl2/               SDL2, built here as a static library, so the game needs no SDL
        cmake/, ninja/, python/ (with numpy), ffmpeg/ (built here: an LGPL build that only
        decodes ATRAC9), protoc/ (2.6.0, built here), ps4shader/ (the shader translator)

The player needs macOS 14 or newer on Apple silicon and Apple's Command Line Tools
(xcode-select --install), which bring the compiler and the macOS SDK. Neither can be shipped.
"""
import argparse
import hashlib
import os
import pathlib
import platform
import shutil
import subprocess
import sys
import urllib.request
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
import make_release as mr  # noqa: E402  fetch, unzip, git_archive, head, licenses_in
from make_release import mp, say, run, fetch, head, git_archive  # noqa: E402

# The oldest macOS the release's own programs and libraries run on (and recomplauncher.json says).
MIN_MACOS = "14.0"
LLVM_VERSION = "22.1.8"
LLVM = (f"https://github.com/llvm/llvm-project/releases/download/llvmorg-{LLVM_VERSION}/LLVM-{LLVM_VERSION}-macOS-ARM64.tar.xz",
        "f260f4f7c0d430828a81ae8a3826a1d63fc0963ec2459489308cc23b1f7eab4f")
LLVM_LICENSE = f"https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-{LLVM_VERSION}/libcxx/LICENSE.TXT"
# What the toolchain keeps of LLVM's release: libc++, libc++abi and their headers.
LLVM_KEEP = ["include/c++/v1", "lib/libc++.a", "lib/libc++abi.a"]
DOWNLOADS = {
    "cmake": ("https://github.com/Kitware/CMake/releases/download/v3.31.12/cmake-3.31.12-macos-universal.tar.gz",
              "799af7fd545db9bf1b9cfe72f8095880e727a2d4e0df0e3dffc3bc7b95c2d3b0",
              "BSD-3-Clause", "https://github.com/Kitware/CMake/releases/tag/v3.31.12"),
    "ninja": ("https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-mac.zip",
              "c99048673aa765960a99cf10c6ddb9f1fad506099ff0a0e137ad8960a88f321b",
              "Apache-2.0", "https://github.com/ninja-build/ninja/releases/tag/v1.13.2"),
    "python": ("https://github.com/astral-sh/python-build-standalone/releases/download/20261201/"
               "cpython-3.14.10%2B20261201-aarch64-apple-darwin-install_only.tar.gz",
               "ade4bddbbe48904b26c1ac6fd2f54e68e6a33c90ff8dc3f2d45e441a8a950937",
               "PSF-2.0 (and the licenses of the libraries built into it: see python/lib/python3.14/LICENSE.txt)",
               "https://github.com/astral-sh/python-build-standalone/releases/tag/20261201"),
}
SDL2 = ("https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz",
        "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165")
# The game's build asks for SDL2::SDL2 (CMakeLists.txt); here it is the static library.
SDL2_CONFIG = """# SDL2 for NSD3Recomp's macOS release: a static library built by
# tools/release/make_release_macos.py, so the game carries SDL inside it.
include("${CMAKE_CURRENT_LIST_DIR}/../lib/cmake/SDL2/SDL2Config.cmake")
if(NOT TARGET SDL2::SDL2)
    add_library(SDL2::SDL2 INTERFACE IMPORTED)
    set_target_properties(SDL2::SDL2 PROPERTIES INTERFACE_LINK_LIBRARIES SDL2::SDL2-static)
endif()
set(SDL2_FOUND TRUE)
"""
FFMPEG = ("https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz",
          "1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433")
# Only what tools/ps4/ps4pack.py asks of ffmpeg: ATRAC9 sounds in WAV files decoded to raw
# 16-bit PCM. An LGPL build that links nothing but the system's own libraries.
FFMPEG_CONFIGURE = ["--disable-everything", "--disable-autodetect", "--disable-doc", "--disable-network",
                    "--disable-ffplay", "--disable-ffprobe", "--disable-debug", "--enable-decoder=atrac9",
                    "--enable-demuxer=wav", "--enable-muxer=pcm_s16le", "--enable-encoder=pcm_s16le",
                    "--enable-protocol=file,pipe", "--enable-filter=aresample,aformat,anull,format"]
PROTOBUF = ("https://github.com/protocolbuffers/protobuf/releases/download/v2.6.0/protobuf-2.6.0.tar.bz2",
            "0a2f8533b2e0587a2b4efce0c4c8aea21bbfae1c41c466634d958dedf580f6aa")
COMMAND = """#!/bin/sh
# Double-clicked in Finder, this opens in Terminal and runs NSD3Recomp.sh: setup the first time,
# then the game.
cd "$(dirname "$0")" && exec ./NSD3Recomp.sh "$@"
"""
# Double-clicked, this hosts an online server in Terminal (docs/HOSTING.md).
HOST_COMMAND = """#!/bin/sh
# Hosts an online server: builds it the first time, asks for its name and passcode, and runs
# it in this window until Ctrl-C (docs/HOSTING.md).
cd "$(dirname "$0")" && exec ./NSD3Recomp.sh --host "$@"
"""
ZIP_DATE = mr.ZIP_DATE


def env_min():
    return {**os.environ, "MACOSX_DEPLOYMENT_TARGET": MIN_MACOS}


def untar(archive, target, strip=1, members=()):
    target.mkdir(parents=True, exist_ok=True)
    run(["tar", "-xf", archive, "-C", target, f"--strip-components={strip}", *members])


def libcxx(archive, target):
    """LLVM's libc++ and libc++abi with their headers, from LLVM's macOS release."""
    top = f"LLVM-{LLVM_VERSION}-macOS-ARM64"
    say(f"Unpacking libc++ from {archive.name}")
    untar(archive, target, members=[f"{top}/{rel}" for rel in LLVM_KEEP])
    with urllib.request.urlopen(LLVM_LICENSE, timeout=60) as response:
        (target / "LICENSE.TXT").write_bytes(response.read())


def build_sdl2(work, target):
    """SDL2 from its release's source, as a static library, with a SDL2Config.cmake in
    target/cmake that names it SDL2::SDL2."""
    source = work / "SDL2-src"
    if source.exists():
        shutil.rmtree(source)
    untar(fetch(*SDL2, work / "downloads"), source)
    build = work / "SDL2-build"
    if build.exists():
        shutil.rmtree(build)
    run(["cmake", "-S", source, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         f"-DCMAKE_OSX_DEPLOYMENT_TARGET={MIN_MACOS}", "-DCMAKE_OSX_ARCHITECTURES=arm64",
         "-DSDL_SHARED=OFF", "-DSDL_STATIC=ON", "-DSDL_TEST=OFF", f"-DCMAKE_INSTALL_PREFIX={target}"])
    run(["cmake", "--build", build])
    run(["cmake", "--install", build])
    for unwanted in ("share", "bin"):
        shutil.rmtree(target / unwanted, ignore_errors=True)
    (target / "cmake").mkdir(parents=True, exist_ok=True)
    (target / "cmake" / "SDL2Config.cmake").write_text(SDL2_CONFIG)
    shutil.copy2(source / "LICENSE.txt", target / "LICENSE.txt")


def build_ffmpeg(work, target):
    source = work / "ffmpeg-src"
    if source.exists():
        shutil.rmtree(source)
    untar(fetch(*FFMPEG, work / "downloads"), source)
    flags = f"-mmacosx-version-min={MIN_MACOS}"
    run(["./configure", f"--prefix={target}", "--cc=clang", "--arch=arm64", f"--extra-cflags={flags}",
         f"--extra-ldflags={flags}", *FFMPEG_CONFIGURE], cwd=source)
    run(["make", f"-j{os.cpu_count() or 4}", "ffmpeg"], cwd=source)
    (target / "bin").mkdir(parents=True, exist_ok=True)
    shutil.copy2(source / "ffmpeg", target / "bin" / "ffmpeg")
    run(["strip", target / "bin" / "ffmpeg"])
    for name in ("COPYING.LGPLv2.1", "LICENSE.md"):
        shutil.copy2(source / name, target / name)


def build_protoc(work, target):
    """protoc 2.6.0 from Google's source, as the decomp's tools/game_protoc.py builds it."""
    source = work / "protobuf-2.6.0"
    if source.exists():
        shutil.rmtree(source)
    untar(fetch(*PROTOBUF, work / "downloads"), source)
    env = {**env_min(), "CXXFLAGS": "-O2 -std=c++11"}
    run(["./configure", "--disable-shared"], cwd=source, env=env)
    run(["make", "-C", "src", f"-j{os.cpu_count() or 4}", "protoc"], cwd=source, env=env)
    (target / "bin").mkdir(parents=True, exist_ok=True)
    shutil.copy2(source / "src" / "protoc", target / "bin" / mp.PROTOC)
    shutil.copy2(source / "COPYING.txt", target / "COPYING.txt")


def build_ps4shader(work, toolchain, env):
    """tools/ps4shader with Apple's compiler."""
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
    if build.exists():
        shutil.rmtree(build)
    run(["cmake", "-S", ROOT / "tools" / "ps4shader", "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         f"-DCMAKE_OSX_DEPLOYMENT_TARGET={MIN_MACOS}",
         f"-DSHADPS4_DIR={sources['shadPS4'][0]}", f"-DSPIRV_CROSS_DIR={sources['SPIRV-Cross'][0]}"], env=env)
    run(["cmake", "--build", build, "--target", "ps4shader"], env=env)
    (toolchain / "ps4shader").mkdir(parents=True, exist_ok=True)
    shutil.copy2(build / "ps4shader", toolchain / "ps4shader" / "ps4shader")
    run(["strip", toolchain / "ps4shader" / "ps4shader"])
    return sources


def zip_folder(folder, out, top):
    """folder as out with every file under `top`, in name order and dated ZIP_DATE, keeping
    each file's permissions (programs stay runnable) and symbolic links as links."""
    say(f"Writing {out}")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for path in sorted(folder.rglob("*")):
            if path.is_dir() and not path.is_symlink():
                continue
            info = zipfile.ZipInfo(f"{top}/{path.relative_to(folder).as_posix()}", ZIP_DATE)
            info.create_system = 3  # Unix: the high bits hold the mode
            if path.is_symlink():
                info.external_attr = (0o120777 << 16)
                z.writestr(info, os.readlink(path))
            else:
                info.external_attr = ((0o100755 if os.access(path, os.X_OK) else 0o100644) << 16)
                info.compress_type = zipfile.ZIP_DEFLATED
                with open(path, "rb") as f:
                    z.writestr(info, f.read())


def make_tar(folder, out, top):
    say(f"Writing {out}")
    run(["tar", "-cJf", out, "-s", f",^\\.,{top},", "-C", folder, "."])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--version", required=True, help="the release's tag, like v0.2.0")
    ap.add_argument("--decomp", required=True, type=pathlib.Path, help="the NSDiablo3Decomp checkout to ship")
    ap.add_argument("--out", type=pathlib.Path, default=ROOT / "dist")
    ap.add_argument("--work", type=pathlib.Path, default=ROOT / "build" / "release-macos")
    args = ap.parse_args()
    if sys.platform != "darwin" or platform.machine() != "arm64":
        raise SystemExit("The macOS release is made on a Mac with Apple silicon.")
    args.out, args.work = args.out.resolve(), args.work.resolve()

    name = f"NSD3Recomp-{args.version}"
    stage = args.work / name
    if stage.exists():
        shutil.rmtree(stage)
    toolchain = stage / "toolchain"
    cache = args.work / "downloads"
    notices = []

    libcxx(fetch(*LLVM, cache), toolchain / "llvm")
    notices.append(("llvm", LLVM[0].rsplit("/", 1)[1], LLVM[1], "Apache-2.0 with LLVM exception (libc++ and "
                    "libc++abi only, with their headers)",
                    f"https://github.com/llvm/llvm-project/releases/tag/llvmorg-{LLVM_VERSION}"))

    for tool, (url, sha, license, source) in DOWNLOADS.items():
        archive = fetch(url, sha, cache)
        target = toolchain / tool
        say(f"Unpacking {tool}")
        if tool == "ninja":
            mr.unzip(archive, target, strip=False)
            (target / "ninja").chmod(0o755)
        elif tool == "cmake":
            # cmake-<version>-macos-universal/CMake.app/Contents/{bin,share}: bin/ and share/ only.
            untar(archive, target, strip=3)
            for extra in ("doc", "man", "Frameworks", "Resources", "MacOS", "Info.plist", "PkgInfo",
                          "_CodeSignature", "CodeResources"):
                p = target / extra
                shutil.rmtree(p, ignore_errors=True) if p.is_dir() else p.unlink(missing_ok=True)
        else:
            untar(archive, target)
        notices.append((tool, url.rsplit("/", 1)[1].replace("%2B", "+"), sha, license, source))
    mr.add_zstd(toolchain, cache, notices)
    mr.add_imgui(toolchain, cache, notices)

    env = env_min()
    env["PATH"] = os.pathsep.join(str(toolchain / p) for p in ("cmake/bin", "ninja", "python/bin")) + \
        os.pathsep + env["PATH"]

    python = toolchain / "python" / "bin" / "python3"
    run([python, "-m", "pip", "install", "--no-warn-script-location", "--disable-pip-version-check",
         "--no-compile", "-r", ROOT / "requirements.txt"], env=env)
    notices.append(("numpy", "(pip, into toolchain/python)", "", "BSD-3-Clause (its bundled libraries: see its "
                    "dist-info folder)", "https://numpy.org"))

    os.environ.update(env)  # run() takes no env: the builds below use these tools
    build_sdl2(args.work, toolchain / "sdl2")
    notices.append(("sdl2", SDL2[0].rsplit("/", 1)[1], SDL2[1], "Zlib", SDL2[0].rsplit("/download/", 1)[0]
                    + "/tag/release-2.32.10 (built here as a static library)"))
    build_ffmpeg(args.work, toolchain / "ffmpeg")
    notices.append(("ffmpeg", FFMPEG[0].rsplit("/", 1)[1], FFMPEG[1], "LGPL-2.1-or-later (an LGPL build, only "
                    "its ATRAC9 decoder and WAV and PCM formats)", FFMPEG[0] + " (built here; source in the "
                    "toolchain-source tarball)"))
    build_protoc(args.work, toolchain / "protoc")
    notices.append(("protoc", PROTOBUF[0].rsplit("/", 1)[1], PROTOBUF[1], "BSD-3-Clause",
                    "https://github.com/protocolbuffers/protobuf/releases/tag/v2.6.0 (built here)"))
    sources = build_ps4shader(args.work, toolchain, env)
    notices.append(("ps4shader", "built here from tools/ps4shader", "", "GPL-3.0-or-later as a whole (shadPS4's "
                    "recompiler is GPL-2.0-or-later; SPIRV-Cross Apache-2.0; sirit BSD-3-Clause; fmt, magic_enum, "
                    "half, robin-map MIT; Boost BSL-1.0; xbyak BSD-3-Clause)",
                    "; ".join(f"{url}/tree/{commit}" for _, url, commit, _ in mp.PS4SHADER_SOURCES)
                    + "; source in the toolchain-source tarball"))

    for program, text in (("NSD3Recomp.sh", (HERE / "NSD3Recomp.sh").read_text()), ("NSD3Recomp.command", COMMAND),
                          ("Host Server.command", HOST_COMMAND)):
        (stage / program).write_text(text)
        (stage / program).chmod(0o755)
    recomp_commit, decomp_commit = head(ROOT), head(args.decomp)
    git_archive(ROOT, recomp_commit, stage / "src" / "recomp")
    git_archive(args.decomp, decomp_commit, stage / "src" / "decomp")
    (stage / "release.txt").write_text(f"NSD3Recomp {args.version}\nNSD3Recomp {recomp_commit}\n"
                                       f"NSDiablo3Decomp {decomp_commit}\n")
    shutil.copy2(ROOT / "recomplauncher.json", stage / "recomplauncher.json")
    shutil.copy2(HERE / "README-macos.txt", stage / "README.txt")
    shutil.copy2(ROOT / "LICENSE", stage / "LICENSE.txt")

    lines = ["Third-party programs in toolchain/",
             "",
             "NSD3Recomp is GPL-3.0-or-later (LICENSE.txt). The tools below are shipped beside it, unchanged",
             "unless said, so that the game can be built on your Mac with Apple's own compiler. Each keeps",
             "its own license; their license files are in their folders, listed below. The source of the GPL",
             f"and LGPL parts (FFmpeg and the shader translator's) is in {name}-macos-arm64-toolchain-source.tar.xz",
             "on the same release page.",
             ""]
    for tool, file, sha, license, source in notices:
        lines += [f"{tool}", f"  file:    {file}"] + ([f"  sha256:  {sha}"] if sha else []) + [
            f"  license: {license}", f"  source:  {source}"]
        folder = toolchain / tool
        if folder.is_dir():
            lines += [f"  license file: {p.relative_to(stage).as_posix()}" for p in mr.licenses_in(folder)]
        lines.append("")
    (stage / "THIRD-PARTY.txt").write_text("\n".join(lines))

    args.out.mkdir(parents=True, exist_ok=True)
    release = args.out / f"{name}-macos-arm64.zip"
    zip_folder(stage, release, name)

    source_dir = args.work / "toolchain-source"
    if source_dir.exists():
        shutil.rmtree(source_dir)
    for src_name, (where, commit, submodules) in sources.items():
        git_archive(where, commit, source_dir / src_name)
        for sub in submodules:
            git_archive(where / sub, head(where / sub), source_dir / src_name / sub)
            for nested in (where / sub / "externals").glob("*") if (where / sub / "externals").is_dir() else []:
                if (nested / ".git").exists():
                    git_archive(nested, head(nested), source_dir / src_name / sub / "externals" / nested.name)
    shutil.copy2(fetch(*FFMPEG, cache), source_dir / FFMPEG[0].rsplit("/", 1)[1])
    (source_dir / "README.txt").write_text(
        f"The source of the GPL and LGPL parts of {name}-macos-arm64.zip's toolchain folder.\n\n"
        "shadPS4/ and SPIRV-Cross/: tools/ps4shader's sources, at the commits tools/mods.py names; the\n"
        "translator itself is tools/ps4shader in src/recomp of the release.\n"
        f"{FFMPEG[0].rsplit('/', 1)[1]}: FFmpeg's release, configured by tools/release/make_release_macos.py with\n"
        "  " + " ".join(FFMPEG_CONFIGURE) + "\n")
    source_tar = args.out / f"{name}-macos-arm64-toolchain-source.tar.xz"
    make_tar(source_dir, source_tar, f"{name}-macos-arm64-toolchain-source")
    for path in (release, source_tar):
        digest = hashlib.sha256()
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                digest.update(block)
        say(f"{path.name}: {path.stat().st_size >> 20} MB, sha256 {digest.hexdigest()}")


if __name__ == "__main__":
    main()
