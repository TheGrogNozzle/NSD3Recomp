"""Beta: the PC setup's Android step (release.py --android, NSD3Recomp.exe --android).

From the player's own Switch copy, already set up on this PC for the desktop game (release.py's
Switch steps: the decomp's game data, the desktop build, the translated shaders), it:

  1. fetches the Android tools into <data>/android/tools, only for a player who asks for this
     (the release itself does not grow): a JDK (Eclipse Temurin), Google's Android SDK
     command-line tools, and with them the NDK, CMake, the platform and the build tools.
     Google's licence for the SDK is shown to the player, who accepts it or not;
  2. finds the device on USB (USB debugging on) and reads its ABI (ARM64 on phones and tablets,
     x86-64 in the Android Studio emulator);
  3. builds libmain.so for that ABI from the same source and game data as the desktop build,
     in <data>/android/build-<abi>;
  4. makes the APK with the SDK's own tools (javac, d8, aapt2, zipalign, apksigner; no Gradle),
     signed with a key made on this PC (<data>/android/key.jks), so that a newer build installs
     over it and keeps the save;
  5. installs it with adb and copies onto the device what the app reads from its files folder
     (docs/ANDROID.md): the copy's RomFS and the translated shaders. Files already there with
     the same size are skipped, so running it again copies only what changed. Shaders the game
     met on the device and could not draw (<hash>.code) are brought back, translated here and
     sent again.

The APK holds code made from the player's own dump (tools/extract_data.py): it stays on their PC
and their device. Nothing is published, and nothing of the game is downloaded.
"""
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

PACKAGE = "com.nsd3recomp.game"
DEVICE_FILES = f"/sdcard/Android/data/{PACKAGE}/files"
MIN_SDK, TARGET_SDK = 26, 35
NDK = "28.2.13676358"
CMAKE = "3.31.6"
BUILD_TOOLS = "35.0.0"
PLATFORM = f"android-{TARGET_SDK}"
SDK_PACKAGES = ["platform-tools", f"platforms;{PLATFORM}", f"build-tools;{BUILD_TOOLS}", f"ndk;{NDK}",
                f"cmake;{CMAKE}"]
# The device ABIs a build is made for, and the CMake preset (CMakePresets.json) for each.
PRESETS = {"arm64-v8a": "android-arm64", "x86_64": "android-x64"}
VULKAN_1_3 = 0x403000          # android.hardware.vulkan.version, as the manifest asks for
ROMFS_SLACK = 1 << 30          # free space to leave on the device beside the game's files
TOOLS_SPACE = 8 << 30          # free space on the PC the Android tools and builds want

# Downloads, checked by size and SHA-256 before they are used. sdkmanager then fetches the
# SDK's packages from Google, checking each against Google's own list.
DOWNLOADS = {
    "windows": {
        "jdk": ("https://github.com/adoptium/temurin17-binaries/releases/download/jdk-17.0.21.1%2B2/"
                "OpenJDK17U-jdk_x64_windows_hotspot_17.0.21.1_2.zip",
                191150540, "eafba0944f777abdc74d5aad16049c9b5a1275b6ce99e2939ba9f7f3e6f08c87"),
        "cmdline-tools": ("https://dl.google.com/android/repository/commandlinetools-win-13114758_latest.zip",
                          143040480, "98b565cb657b012dae6794cefc0f66ae1efb4690c699b78a614b4a6a3505b003"),
    },
}
EXE = ".exe" if os.name == "nt" else ""
BAT = ".bat" if os.name == "nt" else ""

def long_path(path):
    path = pathlib.Path(path).resolve()
    if os.name == "nt" and not str(path).startswith("\\\\"):
        return pathlib.Path("\\\\?\\" + str(path))
    return path


D3_CFG = """\
# NSD3Recomp settings on this device, one KEY=VALUE per line (docs/ANDROID.md, "d3.cfg").
# Only D3_* names are read. For example:
# D3_FPS=1
"""


class Android:
    """The Android step, run by release.py (`rel`: that module, for its say, progress, Stop,
    wrong_input, run and shader steps)."""

    def __init__(self, rel, data, folder, device=None, accept_licence=False):
        self.rel, self.mp = rel, rel.mp
        self.data, self.folder = data, pathlib.Path(folder)
        self.home = data / "android"
        self.tools = self.home / "tools"
        self.sdk = self.tools / "sdk"
        self.wanted_device = device
        self.accept_licence = accept_licence
        self.jdk = None
        self.serial = None

    # --- small helpers ---------------------------------------------------------------------

    def say(self, line):
        self.rel.say(line)

    def stop(self, text):
        raise self.rel.Stop(text)

    def env(self):
        env = self.rel.tool_env()
        env["JAVA_HOME"] = str(self.jdk)
        env["ANDROID_HOME"] = env["ANDROID_SDK_ROOT"] = str(self.sdk)
        env["ANDROID_NDK_HOME"] = str(self.sdk / "ndk" / NDK)
        env["PATH"] = os.pathsep.join([str(self.sdk / "cmake" / CMAKE / "bin"), str(self.jdk / "bin"),
                                       env.get("PATH", "")])
        return env

    def run(self, command, cwd=None, check=True, **kw):
        """A tool's output, as text; Stop when it fails (with `check`)."""
        command = [str(c) for c in command]
        done = subprocess.run(command, cwd=cwd, env=self.env(), capture_output=True, text=True, errors="replace",
                              **kw)
        if check and done.returncode != 0:
            for line in (done.stdout + done.stderr).splitlines()[-30:]:
                self.say(line)
            self.stop(f"{pathlib.Path(command[0]).name} failed (exit {done.returncode}): the lines above say why.")
        return done

    def build_tool(self, name):
        return self.sdk / "build-tools" / BUILD_TOOLS / name

    def adb(self, *args, check=True, **kw):
        serial = ["-s", self.serial] if self.serial else []
        return self.run([self.sdk / "platform-tools" / f"adb{EXE}", *serial, *args], check=check, **kw)

    def shell(self, command, check=True):
        return self.adb("shell", command, check=check).stdout

    # --- 1. the tools ------------------------------------------------------------------------

    def download(self, name):
        downloads = DOWNLOADS.get(self.mp.HOST)
        if not downloads:
            self.stop(f"The Android step runs on Windows for now; on {self.mp.HOST_NAME}, build the APK as "
                      "docs/ANDROID.md says.")
        url, size, sha256 = downloads[name]
        target = self.tools / "downloads" / url.rsplit("/", 1)[1]
        if target.exists() and target.stat().st_size == size:
            return target
        target.parent.mkdir(parents=True, exist_ok=True)
        part = target.with_suffix(target.suffix + ".part")
        self.say(f"Downloading {url}")
        digest = hashlib.sha256()
        got = 0
        with urllib.request.urlopen(url) as response, open(part, "wb") as out:
            while True:
                block = response.read(1 << 20)
                if not block:
                    break
                out.write(block)
                digest.update(block)
                got += len(block)
                self.rel.progress.show(self.rel.progress.low + (self.rel.progress.high - self.rel.progress.low)
                                       * min(got / size, 1.0))
        if got != size or digest.hexdigest() != sha256:
            part.unlink()
            self.stop(f"{url} is not the file this release expects (size {got}, SHA-256 {digest.hexdigest()}). "
                      "Try again later; if it keeps happening, report it.")
        part.replace(target)
        return target

    def unpack(self, archive, into):
        """The archive's one top folder, unpacked as `into`. On Windows through long paths: the
        command-line tools' files are deeper than Windows' usual 260 characters."""
        into = long_path(into)
        scratch = into.with_name(into.name + ".unpack")
        if scratch.exists():
            shutil.rmtree(scratch)
        with zipfile.ZipFile(archive) as z:
            z.extractall(scratch)
        tops = list(scratch.iterdir())
        if into.exists():
            shutil.rmtree(into)
        into.parent.mkdir(parents=True, exist_ok=True)
        (tops[0] if len(tops) == 1 and tops[0].is_dir() else scratch).replace(into)
        if scratch.exists():
            shutil.rmtree(scratch)

    def java(self):
        jdk = self.tools / "jdk"
        if not (jdk / "bin" / f"javac{EXE}").exists():
            self.rel.progress.stage(0.0, 0.04, "Downloading a Java runtime for the Android tools")
            self.unpack(self.download("jdk"), jdk)
        self.jdk = jdk

    def sdkmanager(self):
        tool = self.sdk / "cmdline-tools" / "latest" / "bin" / f"sdkmanager{BAT}"
        if not tool.exists():
            self.rel.progress.stage(0.04, 0.07, "Downloading Google's Android command-line tools")
            self.unpack(self.download("cmdline-tools"), tool.parent.parent)
        return tool

    def missing_packages(self):
        wanted = {"platform-tools": self.sdk / "platform-tools" / f"adb{EXE}",
                  f"platforms;{PLATFORM}": self.sdk / "platforms" / PLATFORM / "android.jar",
                  f"build-tools;{BUILD_TOOLS}": self.build_tool(f"aapt2{EXE}"),
                  f"ndk;{NDK}": self.sdk / "ndk" / NDK / "build" / "cmake" / "android.toolchain.cmake",
                  f"cmake;{CMAKE}": self.sdk / "cmake" / CMAKE / "bin" / f"cmake{EXE}"}
        return [p for p in SDK_PACKAGES if not wanted[p].exists()]

    def sdk_tools(self):
        self.java()
        missing = self.missing_packages()
        if not missing:
            return
        free = shutil.disk_usage(self.data).free
        if free < TOOLS_SPACE:
            self.stop(f"The Android tools and build need about {TOOLS_SPACE >> 30} GB free on the drive of "
                      f"{self.data}; it has {free >> 30} GB.")
        tool = self.sdkmanager()
        packages = self.home / "packages.txt"
        packages.write_text("\n".join(missing) + "\n")
        command = [tool, f"--sdk_root={self.sdk}", f"--package_file={packages}"]
        self.licence(command)
        self.rel.progress.stage(0.07, 0.30, "Downloading the Android NDK, SDK and CMake (about 3 GB)")
        self.say(f"Installing {', '.join(missing)} into {self.sdk}.")
        # Its `[===   ] 45% Downloading ...` lines, redrawn with \r, move the progress along.
        p = subprocess.Popen([str(c) for c in command], env=self.env(), stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        p.stdin.write("y\n" * 20)
        p.stdin.close()
        tail, line = [], ""
        while True:
            c = p.stdout.read(1)
            if c in ("\r", "\n", ""):
                found = re.search(r"\]\s*(\d+)%\s*(.*)", line)
                if found:
                    self.rel.progress.show(0.07 + 0.23 * int(found[1]) / 100)
                elif line.strip():
                    tail = (tail + [line])[-30:]
                line = ""
                if not c:
                    break
            else:
                line += c
        if p.wait() != 0 or self.missing_packages():
            for line in tail:
                self.say(line)
            self.stop("Could not install the Android tools: the lines above say why.")

    def licence(self, command):
        """Google's licence for what is installed, shown to the player, who accepts it here or
        with --accept-android-licence, or not: then nothing is installed."""
        shown = self.run(command, input="n\n" * 20, check=False)
        text = (shown.stdout + shown.stderr).replace("\r", "\n")
        start = text.find("License ")
        if start < 0:
            return      # accepted before (sdk/licenses)
        end = text.rfind("Accept? (y/N)")
        print(text[start:end if end > start else len(text)].rstrip(), flush=True)
        print("\nThe Android SDK's tools come from Google under the licence above. They are downloaded only "
              "for this step, into " f"{self.sdk}.", flush=True)
        if self.accept_licence:
            print("Accepted with --accept-android-licence.", flush=True)
            return
        if sys.stdin and sys.stdin.isatty():
            try:
                answer = input("Do you accept it? Type y and Enter to accept, anything else to stop: ")
            except EOFError:
                answer = ""
            if answer.strip().lower() in ("y", "yes"):
                return
        self.stop("Google's licence was not accepted, so nothing was installed. To accept it, run the Android "
                  "step again with --accept-android-licence after reading it above.")

    # --- 2. the device -------------------------------------------------------------------------

    def device(self):
        self.adb("start-server")
        lines = self.adb("devices").stdout.splitlines()[1:]
        found = [line.split()[:2] for line in lines if line.strip() and len(line.split()) >= 2]
        if self.wanted_device:
            found = [f for f in found if f[0] == self.wanted_device]
            if not found:
                self.rel.wrong_input("android-device", f"No device {self.wanted_device} on USB (adb devices).")
        if not found:
            self.stop("No Android device found. Connect it with USB, turn on Developer options and USB debugging "
                      "on it (docs/ANDROID.md), allow this PC when it asks, then run this again.")
        if len(found) > 1:
            names = ", ".join(serial for serial, _ in found)
            self.stop(f"Several devices are connected ({names}): choose one with --android-device=<one of them>.")
        serial, state = found[0]
        if state == "unauthorized":
            self.stop(f"{serial} has not allowed this PC yet: unlock it, allow USB debugging for this computer "
                      "on its screen, then run this again.")
        if state != "device":
            self.stop(f"{serial} is {state}: reconnect it, then run this again.")
        self.serial = serial
        prop = lambda name: self.shell(f"getprop {name}").strip()  # noqa: E731
        abi, sdk, model = prop("ro.product.cpu.abi"), prop("ro.build.version.sdk"), prop("ro.product.model")
        self.say(f"Device: {model or serial} ({serial}), Android API {sdk}, {abi}")
        if abi not in PRESETS:
            self.stop(f"{model or serial} is {abi}; the game builds for {', '.join(PRESETS)} only.")
        if not sdk.isdigit() or int(sdk) < MIN_SDK:
            self.stop(f"{model or serial} runs Android API {sdk}; the game needs Android 8 (API {MIN_SDK}) or newer.")
        vulkan = self.shell(f"pm has-feature android.hardware.vulkan.version {VULKAN_1_3}", check=False)
        if "true" not in vulkan:
            self.stop(f"{model or serial} has no Vulkan 1.3, which the game draws with.")
        return abi

    # --- 3. the native build -------------------------------------------------------------------

    def native(self, abi):
        build = self.home / f"build-{abi}"
        mark = build / ".release"
        wanted = f"{self.rel.release_text()}\n{self.folder}\n"
        if build.exists() and not (mark.exists() and mark.read_text() == wanted):
            self.say(f"A new release or copy: building afresh in {build}.")
            shutil.rmtree(build)
        build.mkdir(parents=True, exist_ok=True)
        mark.write_text(wanted)
        decomp = self.data / "decomp"
        configure = ["cmake", "--preset", PRESETS[abi], "-B", build] if not self.mp.cache_text(build) else \
            ["cmake", "-B", build]
        configure += ["-DD3_SIZE_HINTS=", f"-DD3_DECOMP_DIR={decomp}", f"-DD3_GAME_DIR={self.folder}",
                      "-DD3_SAVE_DIR=save", "-DD3_SHADER_CACHE=shaders", f"-DPython3_EXECUTABLE={sys.executable}"]
        env = self.env()
        extra = {k: env[k] for k in ("PATH", "JAVA_HOME", "ANDROID_HOME", "ANDROID_SDK_ROOT", "ANDROID_NDK_HOME")}
        self.rel.progress.stage(0.30, 0.33, "Configuring the Android build")
        if not self.mp.run(configure, cwd=self.rel.ROOT, extra_env=extra):
            self.stop("Configuring the Android build failed: the lines above say why.")
        self.rel.progress.stage(0.33, 0.80, f"Building the game for Android ({abi})")
        if not self.mp.run(["cmake", "--build", build], cwd=self.rel.ROOT, extra_env=extra) \
                or not (build / "libmain.so").exists():
            self.stop("The Android build failed: the lines above say why.")
        return build

    # --- 4. the APK ------------------------------------------------------------------------------

    def key(self):
        key = self.home / "key.jks"
        if not key.exists():
            self.say(f"Making this PC's signing key for the APK: {key}")
            self.run([self.jdk / "bin" / f"keytool{EXE}", "-genkeypair", "-keystore", key, "-alias", "nsd3recomp",
                      "-keyalg", "RSA", "-keysize", "3072", "-validity", "36500", "-storepass", "nsd3recomp",
                      "-keypass", "nsd3recomp", "-dname", "CN=NSD3Recomp (made on this PC)"])
        return key

    def apk(self, abi, build):
        self.rel.progress.stage(0.80, 0.84, "Making the APK")
        app = self.rel.ROOT / "android" / "app" / "src" / "main"
        work = self.home / "apk"
        if work.exists():
            shutil.rmtree(work)
        (work / "classes").mkdir(parents=True)
        (work / "dex").mkdir()
        android_jar = self.sdk / "platforms" / PLATFORM / "android.jar"

        # Java: SDL's activity (from the SDL source the CMake build downloaded) and ours.
        sdl = pathlib.Path((build / "sdl2-source.txt").read_text().strip())
        sources = sorted((sdl / "android-project" / "app" / "src" / "main" / "java").rglob("*.java")) + \
            sorted((app / "java").rglob("*.java"))
        listing = work / "sources.txt"
        listing.write_text("\n".join(f'"{s.as_posix()}"' for s in sources) + "\n")
        self.run([self.jdk / "bin" / f"javac{EXE}", "-source", "8", "-target", "8", "-bootclasspath",
                  os.pathsep.join([str(android_jar), str(self.build_tool("core-lambda-stubs.jar"))]),
                  "-nowarn", "-Xlint:-options", "-encoding", "UTF-8", "-d", work / "classes", f"@{listing}"])
        classes = [str(c) for c in (work / "classes").rglob("*.class")]
        self.run([self.build_tool(f"d8{BAT}"), "--release", "--min-api", MIN_SDK, "--lib", android_jar,
                  "--output", work / "dex", *classes])

        # Resources and the manifest, with the package name Gradle would add (namespace).
        manifest = (app / "AndroidManifest.xml").read_text()
        manifest = manifest.replace("<manifest ", f'<manifest package="{PACKAGE}" ', 1)
        (work / "AndroidManifest.xml").write_text(manifest)
        self.run([self.build_tool(f"aapt2{EXE}"), "compile", "--dir", app / "res", "-o", work / "res.zip"])
        version = re.sub(r"[^0-9A-Za-z.+-]", "-", self.rel.release_text())[:60]
        self.run([self.build_tool(f"aapt2{EXE}"), "link", "-o", work / "base.apk", "-I", android_jar,
                  "--manifest", work / "AndroidManifest.xml", "--min-sdk-version", MIN_SDK,
                  "--target-sdk-version", TARGET_SDK, "--version-code", 1, "--version-name", version,
                  work / "res.zip"])

        # The native libraries, stripped of their debug information, stored uncompressed
        # (extractNativeLibs is false: Android maps them from the APK).
        strip = self.sdk / "ndk" / NDK / "toolchains" / "llvm" / "prebuilt" / f"{self.ndk_host()}" / "bin" / \
            f"llvm-strip{EXE}"
        sdl_lib = next(build.rglob("libSDL2.so"))
        libs = []
        for lib in (build / "libmain.so", sdl_lib):
            out = work / lib.name
            self.run([strip, "--strip-unneeded", "-o", out, lib])
            libs.append(out)
        unaligned = work / "unaligned.apk"
        shutil.copy(work / "base.apk", unaligned)
        with zipfile.ZipFile(unaligned, "a") as z:
            z.write(work / "dex" / "classes.dex", "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
            for lib in libs:
                z.write(lib, f"lib/{abi}/{lib.name}", compress_type=zipfile.ZIP_STORED)
        aligned = work / "aligned.apk"
        # -P 16: libraries on 16 KB pages, which newer devices use.
        self.run([self.build_tool(f"zipalign{EXE}"), "-f", "-P", "16", "4", unaligned, aligned])
        apk = self.home / "NSD3Recomp.apk"
        self.run([self.build_tool(f"apksigner{BAT}"), "sign", "--ks", self.key(), "--ks-key-alias", "nsd3recomp",
                  "--ks-pass", "pass:nsd3recomp", "--key-pass", "pass:nsd3recomp", "--min-sdk-version", MIN_SDK,
                  "--out", apk, aligned])
        self.say(f"The APK: {apk} ({apk.stat().st_size >> 20} MB). It holds code made from your own copy: keep it "
                 "to yourself.")
        return apk

    def ndk_host(self):
        return {"windows": "windows-x86_64", "linux": "linux-x86_64", "macos": "darwin-x86_64"}[self.mp.HOST]

    # --- 5. onto the device ----------------------------------------------------------------------

    def install(self, apk):
        self.rel.progress.stage(0.84, 0.85, "Installing the app")
        done = self.adb("install", "-r", apk, check=False)
        output = done.stdout + done.stderr
        if "INSTALL_FAILED_UPDATE_INCOMPATIBLE" in output or "signatures do not match" in output:
            self.stop(f"The device has {PACKAGE} signed with another key (another PC, or a build made by hand). "
                      "Uninstall it on the device first. That deletes its files folder, the save with it: copy "
                      f"{DEVICE_FILES}/save off it first if you want to keep it.")
        if done.returncode != 0 or "Success" not in output:
            for line in output.splitlines()[-20:]:
                self.say(line)
            self.stop("adb could not install the APK: the lines above say why.")

    def remote_sizes(self, folder):
        """{path below DEVICE_FILES: size} for the files in that folder on the device."""
        listing = self.shell(f"cd {DEVICE_FILES} 2>/dev/null && find {folder} -type f -exec stat -c '%s %n' {{}} + "
                             "2>/dev/null", check=False)
        sizes = {}
        for line in listing.splitlines():
            size, _, name = line.strip().partition(" ")
            if size.isdigit():
                sizes[name] = int(size)
        return sizes

    def push(self, files, label, low, high):
        """[(local path, path below DEVICE_FILES)], pushed in batches per folder."""
        total = sum(local.stat().st_size for local, _ in files) or 1
        done = 0
        self.rel.progress.stage(low, high, label)
        by_folder = {}
        for local, remote in files:
            by_folder.setdefault(remote.rsplit("/", 1)[0], []).append((local, remote))
        for folder, group in sorted(by_folder.items()):
            self.shell(f"mkdir -p '{DEVICE_FILES}/{folder}'")
            batch, batch_bytes = [], 0
            for i, (local, _) in enumerate(group):
                batch.append(local)
                batch_bytes += local.stat().st_size
                if len(batch) >= 100 or batch_bytes >= 256 << 20 or i == len(group) - 1:
                    self.adb("push", *batch, f"{DEVICE_FILES}/{folder}/")
                    done += batch_bytes
                    self.rel.progress.text = f"{label} ({done / (1 << 30):.1f} of {total / (1 << 30):.1f} GB)"
                    self.rel.progress.show(low + (high - low) * done / total)
                    batch, batch_bytes = [], 0

    def game_files(self):
        romfs = self.folder / "romfs"
        local = {f"game/romfs/{p.relative_to(romfs).as_posix()}": p for p in sorted(romfs.rglob("*")) if p.is_file()}
        remote = self.remote_sizes("game/romfs")
        wanted = [(p, name) for name, p in local.items() if remote.get(name) != p.stat().st_size]
        need = sum(p.stat().st_size for p, _ in wanted)
        if not wanted:
            self.say("The game's files are on the device already.")
            return
        free = self.free_space()
        if free is not None and free < need + ROMFS_SLACK:
            self.stop(f"The game's files need about {(need + ROMFS_SLACK) >> 30} GB free on the device; it has "
                      f"{free >> 30} GB. Free some space on it, then run this again.")
        self.push(wanted, "Copying the game's files to the device", 0.85, 0.96)

    def free_space(self):
        out = self.shell(f"df -k {DEVICE_FILES} 2>/dev/null || df -k /sdcard", check=False).splitlines()
        fields = out[-1].split() if len(out) >= 2 else []
        return int(fields[3]) * 1024 if len(fields) >= 4 and fields[3].isdigit() else None

    def shaders(self):
        """The translated shaders: every program in the copy's shader files (a setup made
        before the setup translated them all has only those its game met), and any the game met
        on the device that this PC has not translated yet, brought back."""
        cache = self.rel.shader_cache(self.data)
        cache.mkdir(parents=True, exist_ok=True)
        from switch_shaders import extract
        self.rel.progress.stage(0.96, 0.97, "Translating the game's shaders")
        extract(str(self.folder / "romfs"), str(cache), self.say)
        remote = self.remote_sizes("shaders")
        met = [name for name in remote if name.endswith(".code")
               and not (cache / pathlib.PurePosixPath(name).name).with_suffix(".spv").exists()
               and not (cache / pathlib.PurePosixPath(name).name).with_suffix(".failed").exists()]
        if met:
            self.rel.progress.stage(0.96, 0.97, f"Translating {len(met)} shaders the game met on the device")
            with tempfile.TemporaryDirectory(dir=self.home) as scratch:
                for i in range(0, len(met), 100):
                    self.adb("pull", *[f"{DEVICE_FILES}/{n}" for n in met[i:i + 100]], scratch)
                for code in pathlib.Path(scratch).glob("*.code"):
                    if not (cache / code.name).exists():
                        shutil.copy(code, cache / code.name)
        if not self.rel.translate_shaders(self.data):
            self.stop("Could not translate the shaders: the lines above say why.")
        files = [(p, f"shaders/{p.name}") for p in sorted(cache.iterdir()) if p.suffix in (".spv", ".glsl", ".code")]
        wanted = [(p, name) for p, name in files if remote.get(name) != p.stat().st_size]
        if not [p for p, _ in files if p.suffix == ".spv"]:
            self.stop(f"No translated shaders in {cache}: the lines above say why.")
        if wanted:
            self.push(wanted, "Copying the translated shaders to the device", 0.97, 0.99)

    def settings(self):
        if "missing" in self.shell(f"test -e {DEVICE_FILES}/d3.cfg || echo missing", check=False):
            cfg = self.home / "d3.cfg"
            cfg.write_text(D3_CFG, newline="\n")
            self.adb("push", cfg, f"{DEVICE_FILES}/d3.cfg")

    def all(self):
        self.home.mkdir(parents=True, exist_ok=True)
        print("The Android step is a beta: tell us how it goes (docs/ANDROID.md).", flush=True)
        self.sdk_tools()
        self.rel.progress.stage(0.30, 0.30, "Finding the device")
        abi = self.device()
        build = self.native(abi)
        apk = self.apk(abi, build)
        self.install(apk)
        self.shell(f"mkdir -p {DEVICE_FILES}/game {DEVICE_FILES}/shaders")
        self.game_files()
        self.shaders()
        self.settings()
        # Folders adb makes are the shell user's, closed to others (2770): the app, another
        # user on the device, could not open them.
        self.shell(f"cd {DEVICE_FILES} && find game shaders -type d -exec chmod 2775 {{}} +", check=False)
        self.rel.progress.stage(1.0, 1.0, "Installed: start NSD3Recomp on the device")
