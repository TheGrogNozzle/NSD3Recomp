#!/usr/bin/env python3
"""Make the Linux release: a portable folder that builds the game from the player's PS4 copy.

    python3 tools/release/make_release_linux.py --version v0.2.0 --decomp ../NSDiablo3Decomp --out dist

The Linux counterpart of make_release.py, for x86-64 Linux and the Steam Deck. Runs on Ubuntu
22.04 for x86-64 (the release workflow runs it on GitHub's ubuntu-22.04 runner), with git, GNU
tar, xz, zstd, make and a C++ compiler (for protoc). It writes

    dist/NSD3Recomp-<version>-linux-x64.tar.xz               the release
    dist/NSD3Recomp-<version>-linux-x64.AppImage             the same folder as an AppImage
    dist/NSD3Recomp-<version>-update.zsync                   for updating the AppImage in place (AppImageUpdate)
    dist/NSD3Recomp-<version>-linux-x64-toolchain-source.tar.xz
                                                            the source of its GPL and LGPL parts

The release holds no game files and no built game. Inside its one top folder (the AppImage
holds the same files, at its top, with AppRun, a .desktop file and an icon beside them):

    NSD3Recomp.sh           the program players start (tools/release/NSD3Recomp.sh): asks for the
                            PS4 folders and builds the game the first time, then plays
    recomplauncher.json     for RecompLauncher (the same file as the Windows zip's)
    README.txt, LICENSE.txt, THIRD-PARTY.txt, release.txt
    src/recomp/, src/decomp/  both repositories at their commits (git archive)
    toolchain/              every tool the build needs, so the player installs nothing:
        llvm/               clang, lld and LLVM's static libc++ (from LLVM's own release)
        sysroot/            the C library's headers and link files, from Ubuntu 22.04
                            (glibc 2.35), and SDL2's: what the game is linked against
        cmake/, ninja/, python/ (with numpy), glslang/, ffmpeg/ (an LGPL build),
        vulkan-headers/, sdl2/cmake/ (SDL2's CMake package for the sysroot),
        protoc/ (2.6.0, built here), ps4shader/ (the shader translator, built here)

The game built with it needs glibc 2.35 or newer, SDL2 and a Vulkan driver, which SteamOS and
current desktop distributions have. The toolchain's programs need glibc 2.34, libstdc++ and zlib.
"""
import argparse
import hashlib
import json
import os
import pathlib
import platform
import shutil
import subprocess
import sys
import tarfile
import urllib.error
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
import make_release as mr  # noqa: E402  fetch, unzip, git_archive, head, licenses_in, the Vulkan headers, FFmpeg
from make_release import mp, say, run, fetch, head, git_archive  # noqa: E402

LLVM_VERSION = "23.1.7"
LLVM = (f"https://github.com/llvm/llvm-project/releases/download/llvmorg-{LLVM_VERSION}/LLVM-{LLVM_VERSION}-Linux-X64.tar.zst",
        "bfee2ae6c504a25959214f4af7bfaa7e29b4aaef54f98f59daa3385449c5baf0")
LLVM_LICENSE = (f"https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-{LLVM_VERSION}/llvm/LICENSE.TXT", None)
TRIPLE = "x86_64-unknown-linux-gnu"
# What the toolchain keeps of LLVM's release (about a tenth of it): the compiler, the linker,
# the tools the game's build calls (tools/sound_archive.py's objcopy, nm and ar), the runtime
# (compiler-rt's builtins and start files, so no GCC parts are needed) and libc++.
LLVM_KEEP = ["bin/clang", f"bin/clang-{LLVM_VERSION.split('.')[0]}", "bin/clang++", "bin/lld", "bin/ld.lld",
             "bin/llvm-ar", "bin/llvm-ranlib", "bin/llvm-nm", "bin/llvm-objcopy", "bin/llvm-strip",
             f"lib/clang/{LLVM_VERSION.split('.')[0]}/include",
             f"lib/clang/{LLVM_VERSION.split('.')[0]}/lib/{TRIPLE}/libclang_rt.builtins.a",
             f"lib/clang/{LLVM_VERSION.split('.')[0]}/lib/{TRIPLE}/clang_rt.crtbegin.o",
             f"lib/clang/{LLVM_VERSION.split('.')[0]}/lib/{TRIPLE}/clang_rt.crtend.o",
             f"lib/{TRIPLE}/libc++.a", f"lib/{TRIPLE}/libc++abi.a", f"lib/{TRIPLE}/libunwind.a",
             "include/c++/v1", f"include/{TRIPLE}/c++/v1"]
# Read by clang and clang++ from their own folder: build against the sysroot, link with lld,
# and use LLVM's runtime and libc++ in place of GCC's, which are not shipped.
CLANG_CONFIG = """# NSD3Recomp's release toolchain (tools/release/make_release_linux.py)
--sysroot=<CFGDIR>/../../sysroot
-fuse-ld=lld
--rtlib=compiler-rt
--unwindlib=libunwind
"""
# And for C++: LLVM's libc++ (GCC's libstdc++ is not shipped). The game names its own libc++
# (D3_LIBCXX_ROOT); this is for everything else, such as CMake's check of the compiler.
CLANGXX_CONFIG = """-stdlib=libc++
"""
# The sysroot: these packages' files from the Ubuntu 22.04 machine making the release.
SYSROOT_PACKAGES = ["libc6", "libc6-dev", "linux-libc-dev", "libsdl2-dev", "libsdl2-2.0-0"]
SDL2_CONFIG = """# SDL2 for NSD3Recomp's release toolchain: Ubuntu 22.04's, in toolchain/sysroot
# (tools/release/make_release_linux.py). The game links the system's libSDL2-2.0.so.0.
get_filename_component(_sdl2_sysroot "${CMAKE_CURRENT_LIST_DIR}/../../sysroot" ABSOLUTE)
if(NOT TARGET SDL2::SDL2)
    add_library(SDL2::SDL2 SHARED IMPORTED)
    set_target_properties(SDL2::SDL2 PROPERTIES
        IMPORTED_LOCATION "${_sdl2_sysroot}/usr/lib/x86_64-linux-gnu/libSDL2.so"
        INTERFACE_INCLUDE_DIRECTORIES "${_sdl2_sysroot}/usr/include/SDL2")
endif()
set(SDL2_FOUND TRUE)
set(SDL2_INCLUDE_DIRS "${_sdl2_sysroot}/usr/include/SDL2")
set(SDL2_LIBRARIES SDL2::SDL2)
"""
DOWNLOADS = {
    "cmake": ("https://github.com/Kitware/CMake/releases/download/v3.31.12/cmake-3.31.12-linux-x86_64.tar.gz",
              "0dc2e9a6860f06bf10bd8fadc03e35d9eeb4df46e33763a7e480e987758f385c",
              "BSD-3-Clause", "https://github.com/Kitware/CMake/releases/tag/v3.31.12"),
    "ninja": ("https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-linux.zip",
              "5749cbc4e668273514150a80e387a957f933c6ed3f5f11e03fb30955e2bbead6",
              "Apache-2.0", "https://github.com/ninja-build/ninja/releases/tag/v1.13.2"),
    "glslang": ("https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-linux-x86_64-release.tar.gz",
                "d0b5b4e5c49555481787cbe609dc1852e5b3c2c077d2ff2c1c1286f2d8697b9c",
                "BSD-3-Clause, BSD-2-Clause, MIT, Apache-2.0 (see its LICENSE.txt)",
                "https://github.com/KhronosGroup/glslang/releases/tag/16.7.0"),
    "python": ("https://github.com/astral-sh/python-build-standalone/releases/download/20261201/"
               "cpython-3.14.10+20261201-x86_64-unknown-linux-gnu-install_only.tar.gz",
               "aba74de36483922c75f15c424def465a0024885e5b01bf53cb56e465329af83c",
               "PSF-2.0 (and the licenses of the libraries built into it: see python/lib/python3.14/LICENSE.txt)",
               "https://github.com/astral-sh/python-build-standalone/releases/tag/20261201"),
}
# Makes the AppImage (not shipped; it adds AppImage's type2-runtime, MIT, to the front of the
# file). Run unpacked (APPIMAGE_EXTRACT_AND_RUN), so the runner needs no FUSE.
APPIMAGETOOL = ("https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage",
                "ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0")
DESKTOP = """[Desktop Entry]
Type=Application
Name=NSD3Recomp
Comment=Diablo III, built on your PC from your own PS4 copy
Exec=AppRun
Icon=nsd3recomp
Categories=Game;
Terminal=false
"""
PROTOBUF = ("https://github.com/protocolbuffers/protobuf/releases/download/v2.6.0/protobuf-2.6.0.tar.bz2",
            "0a2f8533b2e0587a2b4efce0c4c8aea21bbfae1c41c466634d958dedf580f6aa")
UBUNTU_POOL = "http://archive.ubuntu.com/ubuntu/pool/main"
UBUNTU_LAUNCHPAD = "https://launchpad.net/ubuntu/+archive/primary/+sourcefiles"
# The files' date in the tarballs (as make_release.py's ZIP_DATE): 2020-01-01.
TAR_DATE = "2020-01-01 00:00:00 UTC"


def untar(archive, target, strip=1, members=(), extra=()):
    """Unpacks a tarball with GNU tar (it keeps the symbolic links), cutting `strip` folders."""
    target.mkdir(parents=True, exist_ok=True)
    run(["tar", "-xf", archive, "-C", target, f"--strip-components={strip}", *extra, *members])


def package_files(package):
    """The files and links a package installed (dpkg -L), without its folders."""
    listed = subprocess.run(["dpkg", "-L", package], capture_output=True, text=True, check=True).stdout.split("\n")
    return [p for p in listed if p and (os.path.islink(p) or os.path.isfile(p))]


def make_sysroot(sysroot):
    """The packages' headers, libraries and start files, with Ubuntu's merged /usr layout (lib
    and lib64 link to usr/), and each package's copyright file. Returns the versions."""
    versions = {}
    for name in ("lib", "lib64"):
        (sysroot / "usr" / name).mkdir(parents=True, exist_ok=True)
        (sysroot / name).symlink_to("usr/" + name)
    for package in SYSROOT_PACKAGES:
        versions[package] = subprocess.run(["dpkg-query", "-W", "-f=${Version}", package], capture_output=True,
                                           text=True, check=True).stdout
        for path in package_files(package):
            rel = path.lstrip("/")
            if rel.startswith(("lib/", "lib64/")):
                rel = "usr/" + rel
            keep = rel.startswith(("usr/include/", "usr/lib/", "usr/lib64/")) or rel.endswith("/copyright")
            if not keep or "/gconv/" in rel or "/audit/" in rel:
                continue
            out = sysroot / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            if os.path.islink(path):
                # A link to an absolute path (libmvec.so -> /lib/x86_64-linux-gnu/libmvec.so.1)
                # would lead to the player's own system: point it into the sysroot instead.
                link = os.readlink(path)
                if link.startswith("/"):
                    link = os.path.relpath(sysroot / link.lstrip("/"), out.parent)
                if not out.is_symlink():
                    out.symlink_to(link)
            else:
                shutil.copy2(path, out)
    return versions


def llvm_toolchain(archive, target, work):
    """LLVM's release, unpacked in full under work (the shader translator is built with it),
    and the parts LLVM_KEEP names copied into target, stripped of their symbols."""
    full = work / f"LLVM-{LLVM_VERSION}"
    if not (full / "bin" / "clang").exists():
        if full.exists():
            shutil.rmtree(full)
        full.mkdir(parents=True)
        # The archive's zstd frames want a 2 GB window, more than tar's own zstd allows.
        say(f"Unpacking {archive.name}")
        unpack = subprocess.Popen(["zstd", "-dc", "--long=31", archive], stdout=subprocess.PIPE)
        subprocess.run(["tar", "-x", "-C", full, "--strip-components=1"], stdin=unpack.stdout, check=True)
        if unpack.wait():
            raise SystemExit(f"Could not unpack {archive}")
    for rel in LLVM_KEEP:
        source, out = full / rel, target / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        if source.is_symlink():
            out.symlink_to(os.readlink(source))
        elif source.is_dir():
            shutil.copytree(source, out, symlinks=True)
        else:
            shutil.copy2(source, out)
    # libc++'s target settings beside its headers: the game's build names only include/c++/v1.
    shutil.copy2(target / "include" / TRIPLE / "c++" / "v1" / "__config_site", target / "include" / "c++" / "v1")
    (target / "bin" / "clang.cfg").write_text(CLANG_CONFIG)
    (target / "bin" / "clang++.cfg").write_text(CLANG_CONFIG + CLANGXX_CONFIG)
    strip = full / "bin" / "llvm-strip"
    for rel in LLVM_KEEP:
        path = target / rel
        if rel.startswith("bin/") and path.is_file() and not path.is_symlink():
            run([strip, "--strip-all", path])
    return full


def build_protoc(work, target):
    """protoc 2.6.0 from Google's source, as the decomp's tools/game_protoc.py builds it, with
    the C++ library linked in so it runs wherever the toolchain does."""
    archive = fetch(*PROTOBUF, work / "downloads")
    source = work / "protobuf-2.6.0"
    if source.exists():
        shutil.rmtree(source)
    untar(archive, source)
    env = {**os.environ, "CXXFLAGS": "-O2 -std=c++11", "LDFLAGS": "-static-libstdc++ -static-libgcc"}
    run(["./configure", "--disable-shared"], cwd=source, env=env)
    run(["make", "-C", "src", f"-j{os.cpu_count() or 4}", "protoc"], cwd=source, env=env)
    (target / "bin").mkdir(parents=True, exist_ok=True)
    shutil.copy2(source / "src" / "protoc", target / "bin" / mp.PROTOC)
    shutil.copy2(source / "COPYING.txt", target / "COPYING.txt")


def build_ps4shader(work, toolchain, env):
    """tools/ps4shader with the release's own clang and libc++, linked in."""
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
         "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++", "-DCMAKE_CXX_FLAGS=-stdlib=libc++",
         "-DCMAKE_EXE_LINKER_FLAGS=-stdlib=libc++ -static-libstdc++ -lc++abi -pthread",
         f"-DSHADPS4_DIR={sources['shadPS4'][0]}", f"-DSPIRV_CROSS_DIR={sources['SPIRV-Cross'][0]}"], env=env)
    run(["cmake", "--build", build, "--target", "ps4shader"], env=env)
    (toolchain / "ps4shader").mkdir(parents=True, exist_ok=True)
    shutil.copy2(build / "ps4shader", toolchain / "ps4shader" / "ps4shader")
    run([toolchain / "llvm" / "bin" / "llvm-strip", "--strip-all", toolchain / "ps4shader" / "ps4shader"])
    return sources


def make_tar(folder, out, top):
    """folder as out (.tar.xz) with every file under `top`, in name order, owned by root and
    dated TAR_DATE, so the same files make the same archive. The S flag keeps the rename off
    the links' targets (the sysroot's ../../lib/... would otherwise gain the folder's name)."""
    say(f"Writing {out}")
    env = {**os.environ, "XZ_OPT": "-6 -T0"}
    subprocess.run(["tar", "-cJf", out, "--sort=name", f"--mtime={TAR_DATE}", "--owner=0", "--group=0",
                    "--numeric-owner", f"--transform=s,^\\.,{top},S", "-C", folder, "."], env=env, check=True)


def make_appimage(stage, out, cache):
    """The tarball's folder as a type-2 AppImage: AppRun (tools/release/AppRun), a .desktop file
    and an icon are added at its top, beside recomplauncher.json, which RecompLauncher reads from
    there. The tarball is written first, so it does not have them."""
    tool = fetch(*APPIMAGETOOL, cache)
    tool.chmod(0o755)
    shutil.copy2(HERE / "AppRun", stage / "AppRun")
    (stage / "AppRun").chmod(0o755)
    (stage / "nsd3recomp.desktop").write_text(DESKTOP)
    shutil.copy2(HERE / "nsd3recomp.png", stage / "nsd3recomp.png")
    say(f"Writing {out}")
    env = {**os.environ, "ARCH": "x86_64", "APPIMAGE_EXTRACT_AND_RUN": "1"}
    # Update information: AppImageUpdate and similar tools find the next release's AppImage on
    # GitHub and fetch only what changed, using the .zsync file appimagetool writes beside it
    # (uploaded with the release). The player's setup and saves are outside the image
    # (tools/release/AppRun), so an update keeps them. The .zsync is renamed without "linux-x64",
    # so RecompLauncher, which picks a release's files by those words, never takes it for the
    # game; it names the AppImage itself inside.
    repo = json.loads((ROOT / "recomplauncher.json").read_text())["repo"]
    owner, project = repo.split("/")
    update = f"gh-releases-zsync|{owner}|{project}|latest|NSD3Recomp-*-update.zsync"
    subprocess.run([tool, "--no-appstream", "-u", update, stage, out], env=env, check=True, cwd=out.parent)
    written = out.with_name(out.name + ".zsync")
    if not written.is_file():
        raise SystemExit(f"appimagetool wrote no {written.name}")
    written.replace(out.with_name(out.name.replace("-linux-x64.AppImage", "-update.zsync")))
    return out


def ubuntu_source(package, version, target):
    """A package's Ubuntu source (its .dsc and the files it names) from Ubuntu's archive.

    The archive keeps only the newest version of each package, so when Ubuntu has updated it
    since the runner's image was made, the installed version's files come from Launchpad,
    which keeps every version."""
    plain = version.split(":")[-1]
    upstream = plain.rsplit("-", 1)[0]
    folder = f"{UBUNTU_POOL}/{package[0]}/{package}"
    kept = f"{UBUNTU_LAUNCHPAD}/{package}/{plain}"
    names = [f"{package}_{plain}.dsc", f"{package}_{upstream}.orig.tar.xz", f"{package}_{plain}.debian.tar.xz"]
    target.mkdir(parents=True, exist_ok=True)
    for name in names:
        for where in (folder, kept):
            say(f"Downloading {where}/{name}")
            try:
                with urllib.request.urlopen(f"{where}/{name}", timeout=300) as response:
                    (target / name).write_bytes(response.read())
                break
            except urllib.error.HTTPError as error:
                if error.code != 404 or where == kept:
                    raise


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--version", required=True, help="the release's tag, like v0.2.0")
    ap.add_argument("--decomp", required=True, type=pathlib.Path, help="the NSDiablo3Decomp checkout to ship")
    ap.add_argument("--out", type=pathlib.Path, default=ROOT / "dist")
    ap.add_argument("--work", type=pathlib.Path, default=ROOT / "build" / "release-linux")
    args = ap.parse_args()
    if not sys.platform.startswith("linux") or platform.machine() != "x86_64" or not shutil.which("dpkg"):
        raise SystemExit("The Linux release is made on x86-64 Ubuntu 22.04 (its sysroot is that system's glibc).")
    args.out, args.work = args.out.resolve(), args.work.resolve()

    name = f"NSD3Recomp-{args.version}"
    stage = args.work / name
    if stage.exists():
        shutil.rmtree(stage)
    toolchain = stage / "toolchain"
    cache = args.work / "downloads"
    notices = []

    archive = fetch(*LLVM, cache)
    llvm_full = llvm_toolchain(archive, toolchain / "llvm", args.work)
    with urllib.request.urlopen(LLVM_LICENSE[0], timeout=60) as response:
        (toolchain / "llvm" / "LICENSE.TXT").write_bytes(response.read())
    notices.append(("llvm", archive.name, LLVM[1], "Apache-2.0 with LLVM exception (clang, lld, the LLVM tools, "
                    "compiler-rt, libc++, libc++abi, libunwind); only those parts are kept, stripped",
                    f"https://github.com/llvm/llvm-project/releases/tag/llvmorg-{LLVM_VERSION}"))

    say("Making the sysroot")
    versions = make_sysroot(toolchain / "sysroot")
    notices.append(("sysroot", "Ubuntu 22.04 packages: " + ", ".join(f"{p} {v}" for p, v in versions.items()), "",
                    "glibc: LGPL-2.1-or-later (some parts other free licenses); Linux's headers: GPL-2.0 with the "
                    "syscall note; SDL2: Zlib. Each package's copyright file is in sysroot/usr/share/doc.",
                    "https://packages.ubuntu.com/jammy/; glibc's source in the toolchain-source tarball"))
    (toolchain / "sdl2" / "cmake").mkdir(parents=True)
    (toolchain / "sdl2" / "cmake" / "SDL2Config.cmake").write_text(SDL2_CONFIG)

    for tool, (url, sha, license, source) in DOWNLOADS.items():
        archive = fetch(url, sha, cache)
        target = toolchain / tool
        say(f"Unpacking {tool}")
        if tool == "ninja":
            mr.unzip(archive, target, strip=False)
            (target / "ninja").chmod(0o755)
        else:
            untar(archive, target, strip=0 if tool == "glslang" else 1)
        notices.append((tool, url.rsplit("/", 1)[1], sha, license, source))
    for doc in ("doc", "man"):
        shutil.rmtree(toolchain / "cmake" / doc, ignore_errors=True)
    shutil.copy2(fetch(*mr.LICENSE_FILES[0][:2], cache / "licenses" / "glslang"), toolchain / "glslang" / "LICENSE.txt")

    url, sha, version = mr.ffmpeg_latest("linux64", "tar.xz")
    archive = fetch(url, sha, cache)
    say(f"Unpacking FFmpeg {version}")
    untar(archive, toolchain / "ffmpeg")
    for extra in ("ffplay",):
        (toolchain / "ffmpeg" / "bin" / extra).unlink(missing_ok=True)
    ffmpeg_ref = version.rsplit("-g", 1)[1] if "-g" in version else version.split("-")[0]
    notices.append(("ffmpeg", url.rsplit("/", 1)[1], sha, "LGPL-2.1-or-later (an LGPL build: no GPL parts)",
                    f"https://github.com/FFmpeg/FFmpeg/tree/{ffmpeg_ref} (built by "
                    "https://github.com/BtbN/FFmpeg-Builds); source in the toolchain-source tarball"))

    repo, tag, commit = mr.VULKAN_HEADERS
    vk = args.work / "Vulkan-Headers"
    if not (vk / ".git").exists():
        run(["git", "clone", "--depth", "1", "--branch", tag, repo, vk])
    if head(vk) != commit:
        raise SystemExit(f"Vulkan-Headers {tag} is {head(vk)}, expected {commit}")
    shutil.copytree(vk / "include", toolchain / "vulkan-headers" / "include")
    shutil.copy2(vk / "LICENSE.md", toolchain / "vulkan-headers" / "LICENSE.md")
    notices.append(("vulkan-headers", tag, commit, "Apache-2.0 OR MIT", f"{repo}/tree/{tag}"))
    mr.add_zstd(toolchain, cache, notices)
    mr.add_imgui(toolchain, cache, notices)

    env = dict(os.environ)
    env["PATH"] = os.pathsep.join(str(toolchain / p) for p in (
        "llvm/bin", "cmake/bin", "ninja", "python/bin", "glslang/bin")) + os.pathsep + env["PATH"]

    python = toolchain / "python" / "bin" / "python3"
    run([python, "-m", "pip", "install", "--no-warn-script-location", "--disable-pip-version-check",
         "--no-compile", "-r", ROOT / "requirements.txt"], env=env)
    notices.append(("numpy", "(pip, into toolchain/python)", "", "BSD-3-Clause (its bundled libraries: see its "
                    "dist-info folder)", "https://numpy.org"))

    build_protoc(args.work, toolchain / "protoc")
    notices.append(("protoc", PROTOBUF[0].rsplit("/", 1)[1], PROTOBUF[1], "BSD-3-Clause",
                    "https://github.com/protocolbuffers/protobuf/releases/tag/v2.6.0 (built here)"))

    sources = build_ps4shader(args.work, toolchain, env)
    notices.append(("ps4shader", "built here from tools/ps4shader", "", "GPL-3.0-or-later as a whole (shadPS4's "
                    "recompiler is GPL-2.0-or-later; SPIRV-Cross Apache-2.0; sirit BSD-3-Clause; fmt, magic_enum, "
                    "half, robin-map MIT; Boost BSL-1.0; xbyak BSD-3-Clause)",
                    "; ".join(f"{url}/tree/{commit}" for _, url, commit, _ in mp.PS4SHADER_SOURCES)
                    + "; source in the toolchain-source tarball"))
    shutil.rmtree(llvm_full)  # only the translator's build needed it all

    launcher = stage / "NSD3Recomp.sh"
    shutil.copy2(HERE / "NSD3Recomp.sh", launcher)
    launcher.chmod(0o755)
    recomp_commit, decomp_commit = head(ROOT), head(args.decomp)
    git_archive(ROOT, recomp_commit, stage / "src" / "recomp")
    git_archive(args.decomp, decomp_commit, stage / "src" / "decomp")
    (stage / "release.txt").write_text(f"NSD3Recomp {args.version}\nNSD3Recomp {recomp_commit}\n"
                                       f"NSDiablo3Decomp {decomp_commit}\n")
    shutil.copy2(ROOT / "recomplauncher.json", stage / "recomplauncher.json")
    shutil.copy2(HERE / "README-linux.txt", stage / "README.txt")
    shutil.copy2(ROOT / "LICENSE", stage / "LICENSE.txt")

    lines = ["Third-party programs in toolchain/",
             "",
             "NSD3Recomp is GPL-3.0-or-later (LICENSE.txt). The tools below are shipped beside it, unchanged",
             "unless said, so that the game can be built on your computer. Each keeps its own license; their",
             "license files are in their folders, listed below. The source of the GPL and LGPL parts",
             f"(glibc, FFmpeg, and the shader translator's) is in {name}-linux-x64-toolchain-source.tar.xz",
             "on the same release page. The AppImage of this release starts with AppImage's type2-runtime",
             "(MIT, https://github.com/AppImage/type2-runtime), which unpacks or mounts the rest.",
             ""]
    for tool, file, sha, license, source in notices:
        lines += [f"{tool}", f"  file:    {file}"] + ([f"  sha256:  {sha}"] if sha else []) + [
            f"  license: {license}", f"  source:  {source}"]
        folder = toolchain / tool
        if folder.is_dir() and tool != "sysroot":
            lines += [f"  license file: {p.relative_to(stage).as_posix()}" for p in mr.licenses_in(folder)]
        lines.append("")
    (stage / "THIRD-PARTY.txt").write_text("\n".join(lines))

    args.out.mkdir(parents=True, exist_ok=True)
    release = args.out / f"{name}-linux-x64.tar.xz"
    make_tar(stage, release, name)
    appimage = make_appimage(stage, args.out / f"{name}-linux-x64.AppImage", cache)

    # The GPL and LGPL parts' source: the translator's, FFmpeg's and glibc's.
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
    tarball = f"https://github.com/FFmpeg/FFmpeg/archive/{ffmpeg_ref}.tar.gz"
    say(f"Downloading {tarball}")
    with urllib.request.urlopen(tarball, timeout=300) as response:
        (source_dir / f"FFmpeg-{ffmpeg_ref}.tar.gz").write_bytes(response.read())
    glibc = subprocess.run(["dpkg-query", "-W", "-f=${source:Version}", "libc6"], capture_output=True, text=True,
                           check=True).stdout
    ubuntu_source("glibc", glibc, source_dir / "glibc")
    (source_dir / "README.txt").write_text(
        f"The source of the GPL and LGPL parts of {name}-linux-x64.tar.xz's toolchain folder.\n\n"
        "shadPS4/ and SPIRV-Cross/: tools/ps4shader's sources, at the commits tools/mods.py names; the\n"
        "translator itself is tools/ps4shader in src/recomp of the release. Built with that folder's\n"
        "CMakeLists.txt and the release's clang (tools/release/make_release_linux.py).\n"
        f"FFmpeg-{ffmpeg_ref}.tar.gz: FFmpeg {version}, built by https://github.com/BtbN/FFmpeg-Builds (LGPL build).\n"
        f"glibc/: Ubuntu 22.04's glibc {glibc} (its .dsc, upstream tarball and Ubuntu's changes), whose\n"
        "libraries and start files are in toolchain/sysroot.\n")
    source_tar = args.out / f"{name}-linux-x64-toolchain-source.tar.xz"
    make_tar(source_dir, source_tar, f"{name}-linux-x64-toolchain-source")
    for path in (release, appimage, source_tar):
        digest = hashlib.sha256()
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                digest.update(block)
        say(f"{path.name}: {path.stat().st_size >> 20} MB, sha256 {digest.hexdigest()}")


if __name__ == "__main__":
    main()
