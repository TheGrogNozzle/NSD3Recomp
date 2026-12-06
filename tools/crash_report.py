# SPDX-License-Identifier: GPL-3.0-or-later
"""crash_report.py: what the launchers run after the game ends, to help report a crash.

    python3 crash_report.py --log <data>/logs/d3.log --code <exit code> [--data <data>] [--ask]

NSD3Recomp.exe (tools/release/launcher.c) and NSD3Recomp.sh run it once the game has ended
with an exit code other than 0 (and 75, the game's "Restart now").

1. When the game ended in a way that left nothing in its log (Windows ends a program without
   running our crash handler for a fast-fail, a second fault in the handler or a stack it
   cannot grow; Linux and macOS for a signal the handler cannot catch), it adds an `exit:`
   line naming the exit code, so the log always says how the game ended.
2. When the exit was a crash, and with --ask, it asks the player whether to report it. On yes
   it opens NSD3Recomp's bug report form in their browser with the version, the system, their
   kind of copy and the end of the log filled in, and shows the log file so it can be dragged
   in. Nothing is sent from here: the player reads the report and presses Create on GitHub.
   NSD3RECOMP_NO_CRASH_REPORT=1 turns the question off.

It exits 0 when the exit was a crash, 1 when it was not.

Paths in the log are shortened to ~ (the home folder), so the report holds no user name.
"""
import argparse
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import urllib.parse

HERE = pathlib.Path(os.path.abspath(__file__)).parent   # not resolved: src\recomp may be a junction
# <release>/src/recomp/tools in a release; release.txt is in <release>.
RELEASE = HERE.parent.parent.parent if HERE.parent.parent.name == "src" else None

REPO = "https://github.com/loremipsum1077/NSD3Recomp"
TITLE = "Diablo III (NSD3Recomp)"
URL_LIMIT = 7500          # GitHub refuses much longer new-issue links; browsers cope with this
LOG_TAIL = 60             # lines of the log before the crash section that go in the report

# Lines the game and its crash handlers (src/host/crash.c, src/nn/diag/diag.cpp) write.
CRASH_MARKS = ("Crash:", "Game check failed:", "The game aborted:")

# Windows exit codes (NTSTATUS) that mean the program was ended by a fault.
NTSTATUS = {
    0xC0000005: "invalid memory access",
    0xC000001D: "illegal instruction",
    0xC0000094: "integer division by zero",
    0xC00000FD: "stack overflow",
    0xC0000409: "fast fail: the C library or Windows ended the game at once (often an abort or a bad argument)",
    0xC0000417: "invalid argument to a C library function",
    0xC0000374: "heap corruption",
    0xC0000135: "a DLL the game needs was not found",
    0xC0000142: "a DLL failed to start",
    0x80000003: "trap (a failed check in the game)",
    0xC0000420: "assertion failure",
}
# Signals that mean a crash when a POSIX program dies of them (the shell reports 128 + N).
SIGNALS = {4: "illegal instruction (SIGILL)", 5: "trap (SIGTRAP)", 6: "abort (SIGABRT)", 7: "bus error (SIGBUS)",
           8: "arithmetic error (SIGFPE)", 11: "invalid memory access (SIGSEGV)"}


def describe_exit(code, windows):
    """What an exit code means, or None when it is not a crash. 0, 75 (restart) and 1 (also
    what Task Manager's End task gives) are not; neither are Ctrl-C, a kill or a hang-up."""
    if code in (0, 1, 75):
        return None
    if windows:
        code &= 0xFFFFFFFF
        if code == 0xFFFFFFFF:   # ended from outside (PowerShell's Stop-Process), as launcher.c says
            return None
        if code >= 0x80000000:
            return NTSTATUS.get(code, "the program was ended by Windows")
        if code == 3:
            return "abort"
        return None
    if code > 128 and code - 128 in SIGNALS:
        return SIGNALS[code - 128]
    if code < 0 and -code in SIGNALS:     # Python's way of saying "killed by signal N"
        return SIGNALS[-code]
    return None


def read_log(path):
    try:
        return pathlib.Path(path).read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""


def note_exit(log_path, text, code, windows):
    """Adds the `exit:` line when the log does not already say how the game ended. Returns
    the meaning of the code (None when it is not a crash)."""
    meaning = describe_exit(code, windows)
    if any(mark in text for mark in CRASH_MARKS):
        return meaning or "crash"
    if code in (0, 75):
        return None
    shown = f"0x{code & 0xFFFFFFFF:08X}" if windows and code & 0xFFFFFFFF >= 0x80000000 else str(code)
    line = (f"\nexit: the game ended with code {shown}"
            + (f" ({meaning}), without a crash report of its own\n" if meaning else "\n"))
    try:
        with open(log_path, "a", encoding="utf-8") as f:
            f.write(line)
    except OSError:
        pass
    return meaning


def private(text):
    """The log with the home folder (and the user name in it) shortened to ~."""
    homes = {os.path.expanduser("~"), os.environ.get("USERPROFILE", ""), os.environ.get("HOME", "")}
    for home in sorted((h for h in homes if len(h) > 3), key=len, reverse=True):
        for form in (home, home.replace("\\", "/"), home.replace("/", "\\")):
            text = re.sub(re.escape(form), "~", text, flags=re.IGNORECASE)
    user = os.environ.get("USERNAME") or os.environ.get("USER") or ""
    if len(user) > 2:
        text = re.sub(r"([\\/](?:Users|home)[\\/])" + re.escape(user) + r"(?=[\\/]|$)", r"\1<user>", text,
                      flags=re.IGNORECASE | re.MULTILINE)
    return text


def first_line(text, prefix):
    for line in text.splitlines():
        if line.startswith(prefix):
            return line[len(prefix):].strip()
    return ""


def version(text, data):
    found = first_line(text, "version:")
    if found:
        return found
    release = first_line(text, "release:")
    if release:
        return release.replace("NSD3Recomp ", "")
    for folder in filter(None, (data, RELEASE)):
        path = pathlib.Path(folder) / "release.txt"
        if path.is_file():
            return path.read_text().splitlines()[0].replace("NSD3Recomp ", "")
    return ""


def system():
    if sys.platform == "win32":
        return f"Windows ({platform.version()})"
    if sys.platform == "darwin":
        return f"macOS {platform.mac_ver()[0]} ({platform.machine()})"
    try:
        os_release = pathlib.Path("/etc/os-release").read_text()
    except OSError:
        os_release = ""
    name = re.search(r'^PRETTY_NAME="?([^"\n]*)', os_release, re.MULTILINE)
    deck = "steamos" in os_release.lower()
    return ("Steam Deck, " if deck else "Linux, ") + (name.group(1) if name else platform.release())


def copy_kind(data):
    if not data:
        return ""
    data = pathlib.Path(data)
    mark = data / "build" / "switch.txt"
    if mark.is_file():
        try:
            folder = mark.read_text().strip()
        except OSError:
            folder = ""
        return "Switch, .nup" if "switch-copy" in folder else "Switch, extracted folder"
    if (data / "built.txt").is_file():
        return "PS4"
    return ""


def install():
    if os.environ.get("RECOMPLAUNCHER_DATA"):
        return "RecompLauncher"
    if RELEASE and (RELEASE / "release.txt").is_file():
        return "A release download"
    return "Built from source"


def log_excerpt(text):
    """The lines before the first crash line and everything after it: the crash section
    (with its call stack), and what the game was doing just before."""
    lines = private(text).splitlines()
    # The crash section; else this script's own line for a silent end (the last one: the game
    # writes "exit: closing after ..." lines of its own, and a restart goes on in the same log).
    at = next((i for i, line in enumerate(lines) if line.startswith(CRASH_MARKS)), None)
    if at is None:
        at = next((i for i in range(len(lines) - 1, -1, -1) if lines[i].startswith("exit: the game ended with code")),
                  None)
    if at is None:
        return lines[-LOG_TAIL:]
    head = [line for line in lines[:8] if line.startswith(("release:", "version:"))]
    return head + ["..."] + lines[max(len(head), at - LOG_TAIL):at] + lines[at:at + 80]


def report_url(text, code, meaning, data, windows):
    crash = first_line(text, "Crash:") or first_line(text, "Game check failed:") or meaning
    title = f"Crash: {crash}"[:120]
    ver = version(text, data)
    details = (f"The game crashed: {meaning}.\n\n"
               f"Found by the crash report: {system()}; copy: {copy_kind(data) or 'unknown'}; "
               f"installed with: {install()}; exit code {code if not windows else hex(code & 0xFFFFFFFF)}.\n\n"
               "What I was doing when it crashed:\n")
    fields = {"template": "bug_report.yml", "title": title, "version": ver,
              "what": details, "steps": "1. ", "log": ""}
    excerpt = log_excerpt(text)
    # The longest end of the log that keeps the link short enough.
    while True:
        fields["log"] = "\n".join(excerpt)
        url = f"{REPO}/issues/new?" + urllib.parse.urlencode(fields, quote_via=urllib.parse.quote)
        if len(url) <= URL_LIMIT or len(excerpt) <= 5:
            return url
        excerpt = excerpt[:1] + excerpt[len(excerpt) // 5 + 1:] if len(excerpt) > 20 else excerpt[1:]


# --- asking the player --------------------------------------------------------------------

QUESTION = ("Diablo III stopped because of a crash ({meaning}).\n\n"
            "Report it on GitHub? Your browser opens NSD3Recomp's bug report form with the version, "
            "your system and the end of the game's log filled in, and the log's folder opens so you "
            "can add the whole log (its file paths may show your user name: check it first). Nothing is sent "
            "until you read it and press Create.")


def in_terminal():
    return sys.stdin.isatty() and sys.stdout.isatty()


def ask(text):
    try:
        if sys.platform == "win32":
            import ctypes
            MB_YESNO, MB_ICONERROR, MB_SETFOREGROUND, IDYES = 0x4, 0x10, 0x10000, 6
            return ctypes.windll.user32.MessageBoxW(None, text, TITLE, MB_YESNO | MB_ICONERROR | MB_SETFOREGROUND) == IDYES
        if in_terminal():
            print("\n" + text, file=sys.stderr)
            return input("Report it? [y/N] ").strip().lower().startswith("y")
        if sys.platform == "darwin":
            quoted = text.replace("\\", "\\\\").replace('"', '\\"')
            script = (f'display dialog "{quoted}" with title "{TITLE}" buttons {{"Not now", "Report"}} '
                      'default button "Report" with icon caution')
            out = subprocess.run(["osascript", "-e", script], capture_output=True, text=True)
            return out.returncode == 0 and "Report" in out.stdout
        if os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
            if shutil.which("zenity"):
                return subprocess.run(["zenity", "--question", f"--title={TITLE}", "--width=480",
                                       f"--text={text}"], stderr=subprocess.DEVNULL).returncode == 0
            if shutil.which("kdialog"):
                return subprocess.run(["kdialog", "--title", TITLE, "--yesno", text],
                                      stderr=subprocess.DEVNULL).returncode == 0
            from tkinter import Tk, messagebox
            root = Tk()
            root.withdraw()
            yes = messagebox.askyesno(TITLE, text, parent=root)
            root.destroy()
            return yes
    except Exception:  # no way to ask here
        pass
    return False


def open_report(url, log):
    import webbrowser
    if sys.platform == "win32":
        os.startfile(url)
        subprocess.Popen(["explorer", f"/select,{log}"])
    elif sys.platform == "darwin":
        subprocess.run(["open", url])
        subprocess.run(["open", "-R", log])
    else:
        webbrowser.open(url)
        if shutil.which("xdg-open"):
            subprocess.Popen(["xdg-open", os.path.dirname(log)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if in_terminal():
            print(f"The report's link, if no browser opened:\n{url}\nThe log: {log}")


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--log", required=True)
    p.add_argument("--code", required=True, type=int)
    p.add_argument("--data", default="")
    p.add_argument("--ask", action="store_true", help="ask the player whether to report the crash")
    p.add_argument("--print-url", action="store_true", help="print the report's link (for tests)")
    p.add_argument("--windows", action="store_true", default=sys.platform == "win32",
                   help="read the code as a Windows one (the default on Windows)")
    args = p.parse_args(argv)
    text = read_log(args.log)
    meaning = note_exit(args.log, text, args.code, args.windows)
    if not meaning:
        return 1
    text = read_log(args.log)
    url = report_url(text, args.code, meaning, args.data, args.windows)
    if args.print_url:
        print(url)
    if args.ask and not os.environ.get("NSD3RECOMP_NO_CRASH_REPORT") \
            and ask(QUESTION.format(meaning=meaning)):
        open_report(url, os.path.abspath(args.log))
    return 0


if __name__ == "__main__":
    sys.exit(main())
