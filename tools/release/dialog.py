# SPDX-License-Identifier: GPL-3.0-or-later
"""dialog.py: the Linux release's windows when the desktop has neither zenity nor kdialog,
drawn with Tk from the release's own Python (toolchain/python), so NSD3Recomp.sh can always
greet the player, ask for their folders and show the setup's progress in a window.

    python3 dialog.py check                 exits 0 when a Tk window can be opened here
    python3 dialog.py info|error TEXT       a message with an OK button
    python3 dialog.py question TEXT         Yes/No: exits 0 for yes
    python3 dialog.py folder QUESTION       a folder chooser: the folder on stdout, 1 if cancelled
    python3 dialog.py progress TITLE        zenity --progress's input on stdin ("NN" percent lines
                                            and "# text" lines); closes when the input ends

NSD3Recomp.sh uses zenity or kdialog first, where the desktop has one.
"""
import os
import sys
import threading

TITLE = "Diablo III (NSD3Recomp)"


def root():
    import tkinter
    r = tkinter.Tk()
    r.title(TITLE)
    return r


def check():
    try:
        r = root()
    except Exception:  # no Tk, or no display it can open
        return 1
    r.destroy()
    return 0


def message(kind, text):
    from tkinter import messagebox
    r = root()
    r.withdraw()
    (messagebox.showerror if kind == "error" else messagebox.showinfo)(TITLE, text, parent=r)
    r.destroy()
    return 0


def question(text):
    from tkinter import messagebox
    r = root()
    r.withdraw()
    yes = messagebox.askyesno(TITLE, text, parent=r)
    r.destroy()
    return 0 if yes else 1


def folder(prompt):
    from tkinter import filedialog
    r = root()
    r.withdraw()
    chosen = filedialog.askdirectory(parent=r, title=prompt, initialdir=os.path.expanduser("~"), mustexist=True)
    r.destroy()
    if not chosen:
        return 1
    print(chosen)
    return 0


def progress(title):
    """A window with a bar and a line of text, fed like zenity --progress."""
    import tkinter
    from tkinter import ttk
    r = root()
    r.title(title or TITLE)
    r.geometry("480x110")
    text = tkinter.StringVar(value="Setting up")
    ttk.Label(r, textvariable=text, wraplength=440).pack(padx=16, pady=(18, 8), anchor="w")
    bar = ttk.Progressbar(r, length=448, maximum=100)
    bar.pack(padx=16)
    updates = []

    def read():
        for line in sys.stdin:
            updates.append(line.rstrip("\n"))
        updates.append(None)

    def poll():
        while updates:
            line = updates.pop(0)
            if line is None:
                r.destroy()
                return
            if line.startswith("#"):
                text.set(line[1:].strip())
            elif line.strip().isdigit():
                bar["value"] = min(100, int(line.strip()))
        r.after(100, poll)

    # Closing the window doesn't stop the setup: it goes on and its result is shown after.
    r.protocol("WM_DELETE_WINDOW", r.iconify)
    threading.Thread(target=read, daemon=True).start()
    r.after(100, poll)
    r.mainloop()
    return 0


def main(argv):
    if not argv:
        return 2
    what, arg = argv[0], (argv[1] if len(argv) > 1 else "")
    if what == "check":
        return check()
    if what in ("info", "error"):
        return message(what, arg)
    if what == "question":
        return question(arg)
    if what == "folder":
        return folder(arg)
    if what == "progress":
        return progress(arg)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
